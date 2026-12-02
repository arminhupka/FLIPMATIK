#pragma once

#include "SpatialEffects.h"
#include "../ImpulsePack.h"

#include <juce_dsp/juce_dsp.h>

#include <atomic>
#include <cmath>
#include <vector>

namespace rack
{
struct ConvolverControls
{
    int impulse = 0;          // index into ImpulseLibrary::names()
    float size = 1.0f;        // 0.5..1.5: plays the impulse slower (bigger, darker) or faster (smaller, brighter)
    float decay = 1.0f;       // 0.1..1: how much of the impulse's tail is kept
    float preDelayMs = 0.0f;  // 0..250
    float lowCut = 20.0f;     // Hz, on the reverb only
    float highCut = 20000.0f; // Hz, on the reverb only
    float width = 1.0f;       // 0..1.5, stereo width of the reverb
    float dry = 1.0f;         // 0..1, level of the untouched signal
    float mix = .35f;         // 0..1, level of the reverb (the Wet knob)
};

// The impulse responses the Convolution card offers: the recorded library bundled with the plug-in (ImpulsePack),
// then a spring tank grown in code.
struct ImpulseLibrary
{
    struct Impulse
    {
        juce::AudioBuffer<float> buffer;
        double rate = 48000;
    };

    static juce::StringArray names()
    {
        auto list = impulses::names();
        list.add("Spring Tank");
        return list;
    }

    static int count() { return impulses::names().size() + 1; }
    static int indexOf(const juce::String& name) { return juce::jmax(0, names().indexOf(name)); }

    // A stereo impulse at its own sample rate. Not for the audio thread: it allocates.
    static Impulse make(int index, double rate)
    {
        Impulse result;
        if (index >= 0 && index < impulses::names().size() && impulses::read(index, result.buffer, result.rate))
            return result;
        result.buffer = spring(rate);
        result.rate = rate;
        return result;
    }

private:
    // Each trip along the spring returns as a downward chirp, high notes first, ringing a little longer.
    static juce::AudioBuffer<float> spring(double rate)
    {
        constexpr auto seconds = 2.2f;
        const auto length = static_cast<int>(rate * (seconds * 1.1 + .05));
        juce::AudioBuffer<float> impulse(2, length);
        impulse.clear();
        juce::Random random(0x51a7);
        const auto decayRate = 6.9078f / seconds; // ln(1000): 60 dB over `seconds`
        for (int channel = 0; channel < 2; ++channel)
        {
            auto* data = impulse.getWritePointer(channel);
            const auto period = (channel == 0 ? .031 : .037) * rate;
            for (int trip = 0; trip * period < length; ++trip)
            {
                const auto at = static_cast<int>(trip * period);
                const auto gain = std::exp(-decayRate * static_cast<float>(at / rate)) * (trip == 0 ? .6f : 1.0f);
                const auto chirp = static_cast<int>(.024 * rate);
                double phase = 0;
                for (int i = 0; i < chirp && at + i < length; ++i)
                {
                    const auto u = static_cast<double>(i) / chirp;
                    phase += juce::MathConstants<double>::twoPi * (4200.0 * std::pow(.06, u)) / rate;
                    const auto envelope = std::sin(juce::MathConstants<double>::pi * u);
                    data[at + i] += gain * static_cast<float>(envelope * std::sin(phase))
                                  + gain * .08f * (random.nextFloat() * 2 - 1);
                }
            }
        }
        return impulse;
    }
};

// What the card's screen draws: the outline of the impulse being played, loudest at the top.
struct ImpulsePicture
{
    std::array<float, 64> envelope {};
    float seconds = 0;
};

// Convolution reverb card. The engine (juce::dsp::Convolution, zero latency) runs on blocks of 64 samples, so the card
// delays everything by one block; the rack reports that to the host like the Spectral card's latency. Changing the
// impulse, Size or Decay rebuilds the impulse off the audio thread (refreshImpulse) and the engine crossfades to it.
class Convolver
{
public:
    static constexpr int block = 64;

    Convolver() : convolution(juce::dsp::Convolution::NonUniform { 1024 }) {}

    // Not on the audio thread.
    void prepare(double sampleRate, ConvolverControls controls)
    {
        rate.store(sampleRate);
        {
            const juce::ScopedLock lock(loading);
            built = {};
            built.impulse = -1;
            // Audio is not running here, so the impulse goes straight into the engine (prepare below applies it).
            loadImpulse(controls, true);
        }
        convolution.prepare({ sampleRate, static_cast<juce::uint32>(block), 2 });
        convolution.reset();
        input.setSize(2, block);
        output.setSize(2, block);
        input.clear();
        output.clear();
        dryRing = {};
        fill = 0;
        delayLine.assign(static_cast<size_t>(std::ceil(sampleRate * .3)) + 2, {});
        delayWrite = 0;
        filters = {};
        initialise(preDelay, sampleRate, controls.preDelayMs * .001f * static_cast<float>(sampleRate), .05);
        initialise(width, sampleRate, controls.width, .02);
        initialise(mix, sampleRate, controls.mix, .02);
        initialise(dryLevel, sampleRate, controls.dry, .02);
        initialise(presence, sampleRate, wasPresent ? 1.0f : 0.0f, .025);
        idle = 0;
        setTargets(controls);
    }

    // Audio thread: the controls that need no new impulse.
    void setTargets(ConvolverControls controls)
    {
        const auto sampleRate = rate.load();
        preDelay.setTargetValue(juce::jlimit(0.0f, .25f, controls.preDelayMs * .001f) * static_cast<float>(sampleRate));
        width.setTargetValue(controls.width);
        mix.setTargetValue(controls.mix);
        dryLevel.setTargetValue(controls.dry);
        if (controls.lowCut != lowCut || controls.highCut != highCut)
        {
            lowCut = controls.lowCut;
            highCut = controls.highCut;
            const auto corner = [sampleRate](float hertz)
            {
                return std::tan(juce::MathConstants<double>::pi * std::min(static_cast<double>(hertz), .45 * sampleRate) / sampleRate);
            };
            lowCoefficients = BiquadCoefficients::pass(corner(lowCut), .7071, true);
            highCoefficients = BiquadCoefficients::pass(corner(highCut), .7071);
        }
    }

    // Message thread (or any thread but the audio one): builds a new impulse when the impulse, Size or Decay changed
    // since the last one, and leaves it for the audio thread to load. Returns whether it built one.
    bool refreshImpulse(ConvolverControls controls)
    {
        const juce::ScopedLock lock(loading);
        return loadImpulse(controls, false);
    }

    // Whether the card is in the signal path and adds its block of latency. A card that is not passes the input
    // through untouched; the change crossfades over a few milliseconds. Put back, it starts from silence.
    void setPresent(bool inPath, bool immediately = false)
    {
        if (inPath && !wasPresent)
            restart = true;
        wasPresent = inPath;
        if (immediately)
            presence.setCurrentAndTargetValue(inPath ? 1.0f : 0.0f);
        else
            presence.setTargetValue(inPath ? 1.0f : 0.0f);
    }

    void process(std::array<float, 2>& frame, int channelCount, float wet)
    {
        const auto inPath = presence.getNextValue();
        if (inPath <= 0.0f && !presence.isSmoothing())
            return;
        if (restart)
        {
            restart = false;
            convolution.reset();
            input.clear();
            output.clear();
            dryRing = {};
            std::fill(delayLine.begin(), delayLine.end(), std::array<float, 2> {});
            filters = {};
            fill = 0;
            idle = 0;
        }
        // Switched off, the engine keeps running until its tail has died away, then rests.
        idle = wet > 0.0f ? 0 : idle + 1;
        const auto resting = idle > static_cast<juce::int64>((static_cast<double>(tail.load()) + .5) * rate.load());
        const auto untouched = frame;

        // Pre-delay, then into the block the engine will take next.
        const auto size = delayLine.size();
        delayLine[delayWrite] = { frame[0], channelCount > 1 ? frame[1] : frame[0] };
        const auto delay = preDelay.getNextValue();
        const auto whole = static_cast<size_t>(delay);
        const auto fraction = delay - static_cast<float>(whole);
        const auto& newer = delayLine[(delayWrite + size - whole) % size];
        const auto& older = delayLine[(delayWrite + size - whole - 1) % size];
        delayWrite = (delayWrite + 1) % size;

        const auto position = static_cast<size_t>(fill);
        std::array<float, 2> reverb {};
        for (size_t channel = 0; channel < 2; ++channel)
        {
            input.setSample(static_cast<int>(channel), fill, std::lerp(newer[channel], older[channel], fraction));
            auto sample = static_cast<double>(output.getSample(static_cast<int>(channel), fill));
            auto& state = filters[channel];
            sample = state.high.process(state.low.process(sample, lowCoefficients), highCoefficients);
            reverb[channel] = static_cast<float>(sample);
        }

        // Width on the reverb alone: 0 is mono, 1 as recorded, above 1 wider.
        const auto spread = width.getNextValue();
        const auto mid = .5f * (reverb[0] + reverb[1]), side = .5f * (reverb[0] - reverb[1]) * spread;
        reverb = { mid + side, mid - side };

        const auto amount = mix.getNextValue();
        const auto dryAmount = dryLevel.getNextValue();
        for (int channel = 0; channel < channelCount; ++channel)
        {
            const auto index = static_cast<size_t>(channel);
            const auto dry = dryRing[index][position];
            dryRing[index][position] = frame[index];
            // Dry and wet are two levels of their own: the untouched signal and the reverb.
            const auto effect = dry * dryAmount + (channelCount > 1 ? reverb[index] : mid) * amount;
            frame[index] = std::lerp(untouched[index], std::lerp(dry, effect, wet), inPath);
        }

        if (++fill == block)
        {
            fill = 0;
            takeHandedImpulse();
            if (resting)
            {
                output.clear();
                return;
            }
            juce::dsp::AudioBlock<float> in(input), out(output);
            convolution.process(juce::dsp::ProcessContextNonReplacing<float>(in, out));
            for (int channel = 0; channel < 2; ++channel)
                for (int i = 0; i < block; ++i)
                    if (!std::isfinite(output.getSample(channel, i)))
                        output.setSample(channel, i, 0.0f);
        }
    }

    int latencySamples() const { return block; }
    double tailSeconds() const { return static_cast<double>(tail.load()) + .3; }

    ImpulsePicture picture() const
    {
        const juce::SpinLock::ScopedLockType lock(pictureLock);
        return shown;
    }

private:
    struct Filters { Biquad low, high; };

    // juce::dsp::Convolution must not have its methods called from two threads at once: a new impulse is loaded from
    // the audio thread, between blocks. The editor's thread builds it and leaves it here; handing it over moves the
    // buffer, so the audio thread neither allocates nor waits (if the editor is mid-handover it tries next block).
    void takeHandedImpulse()
    {
        if (!handoffLock.tryEnter())
            return;
        if (handoff.ready)
        {
            convolution.loadImpulseResponse(std::move(handoff.buffer), handoff.rate, juce::dsp::Convolution::Stereo::yes,
                                            juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::yes);
            handoff.ready = false;
        }
        handoffLock.exit();
    }

    bool loadImpulse(ConvolverControls controls, bool immediately)
    {
        const auto sampleRate = rate.load();
        const Shape shape { controls.impulse, controls.size, controls.decay, sampleRate };
        if (shape == built)
            return false;
        built = shape;

        const auto made = ImpulseLibrary::make(controls.impulse, sampleRate);
        const auto& source = made.buffer;
        const auto sourceRate = made.rate;
        // Size: read the impulse slower or faster, so the space grows (and darkens) or shrinks.
        const auto stretch = juce::jlimit(.5, 1.5, static_cast<double>(controls.size));
        const auto stretched = static_cast<int>(source.getNumSamples() * stretch);
        // Decay: keep only part of the tail, easing out over its last half.
        const auto kept = juce::jmax(block, static_cast<int>(stretched * juce::jlimit(.1, 1.0, static_cast<double>(controls.decay))));
        juce::AudioBuffer<float> impulse(2, kept);
        for (int channel = 0; channel < 2; ++channel)
        {
            const auto* from = source.getReadPointer(channel);
            auto* to = impulse.getWritePointer(channel);
            for (int i = 0; i < kept; ++i)
            {
                const auto at = i / stretch;
                const auto index = static_cast<int>(at);
                const auto next = std::min(index + 1, source.getNumSamples() - 1);
                const auto sample = std::lerp(from[std::min(index, source.getNumSamples() - 1)], from[next],
                                              static_cast<float>(at - index));
                const auto u = static_cast<float>(i) / static_cast<float>(kept);
                const auto ease = u < .5f ? 1.0f : .5f + .5f * std::cos(juce::MathConstants<float>::pi * (u - .5f) * 2.0f);
                to[i] = sample * ease;
            }
        }

        ImpulsePicture picture;
        picture.seconds = static_cast<float>(kept / sourceRate);
        const auto segment = juce::jmax(1, kept / static_cast<int>(picture.envelope.size()));
        auto loudest = 1.0e-9f;
        for (size_t s = 0; s < picture.envelope.size(); ++s)
        {
            auto peak = 0.0f;
            for (int i = static_cast<int>(s) * segment; i < juce::jmin(kept, static_cast<int>(s + 1) * segment); ++i)
                peak = std::max({ peak, std::abs(impulse.getSample(0, i)), std::abs(impulse.getSample(1, i)) });
            picture.envelope[s] = peak;
            loudest = std::max(loudest, peak);
        }
        for (auto& level : picture.envelope) // 60 dB shown top to bottom
            level = juce::jlimit(0.0f, 1.0f, 1.0f + juce::Decibels::gainToDecibels(level / loudest, -60.0f) / 60.0f);
        {
            const juce::SpinLock::ScopedLockType hold(pictureLock);
            shown = picture;
        }
        tail.store(picture.seconds);

        if (immediately)
        {
            const juce::SpinLock::ScopedLockType hold(handoffLock);
            handoff.ready = false;
            convolution.loadImpulseResponse(std::move(impulse), sourceRate, juce::dsp::Convolution::Stereo::yes,
                                            juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::yes);
            return true;
        }
        // Replacing an impulse the audio thread has not taken yet frees that one here, off the audio thread.
        const juce::SpinLock::ScopedLockType hold(handoffLock);
        handoff.buffer = std::move(impulse);
        handoff.rate = sourceRate;
        handoff.ready = true;
        return true;
    }

    struct Handoff
    {
        juce::AudioBuffer<float> buffer;
        double rate = 48000;
        bool ready = false;
    };

    struct Shape
    {
        int impulse = -1;
        float size = 0, decay = 0;
        double rate = 0;
        bool operator==(const Shape&) const = default;
    };

    juce::dsp::Convolution convolution;
    juce::CriticalSection loading;
    juce::SpinLock handoffLock;
    Handoff handoff;
    Shape built;
    std::atomic<double> rate { 48000.0 };
    std::atomic<float> tail { 0.0f };
    juce::AudioBuffer<float> input, output;
    std::array<std::array<float, block>, 2> dryRing {};
    std::vector<std::array<float, 2>> delayLine;
    size_t delayWrite = 0;
    int fill = 0;
    std::array<Filters, 2> filters;
    BiquadCoefficients lowCoefficients, highCoefficients;
    float lowCut = -1, highCut = -1;
    juce::SmoothedValue<float> preDelay, width, mix, dryLevel, presence;
    mutable juce::SpinLock pictureLock;
    ImpulsePicture shown;
    juce::int64 idle = 0;
    bool wasPresent = true, restart = false;
};
}
