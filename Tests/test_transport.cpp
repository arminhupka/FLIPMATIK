#include <juce_audio_processors/juce_audio_processors.h>

#include "Modulation.h"
#include "SpatialEffects.h"
#include "Convolver.h"
#include "Resonator.h"
#include "Vocoder.h"
#include "PitchShifter.h"
#include "Destructor.h"
#include "Tonewheel.h"
#include "Slurry.h"
#include "TimeStretch.h"
#include "EffectNames.h"

#include <cmath>
#include <iostream>
#include <algorithm>
#include <memory>
#include <vector>
#include <stdexcept>
#include <thread>

#if JUCE_WINDOWS
 #include <Windows.h>
 #undef min
 #undef max
#elif JUCE_MAC
 #include <CoreFoundation/CoreFoundation.h>
#endif

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int blockSize = 240;

class PlayHead final : public juce::AudioPlayHead
{
public:
    juce::Optional<PositionInfo> getPosition() const override { return position; }

    void set(double bpm, double ppq)
    {
        position.setBpm(bpm);
        position.setPpqPosition(ppq);
        position.setIsPlaying(true);
    }

    void setBar(double ppq) { position.setPpqPositionOfLastBarStart(ppq); }

    // Cards that watch for a loop read the sample clock, not the bar: see SonicCell::beginBlock.
    void setSamples(int64_t samples) { position.setTimeInSamples(samples); }

    void setMeter(int numerator, int denominator)
    {
        position.setTimeSignature(TimeSignature { numerator, denominator });
    }

private:
    PositionInfo position;
};

void setParameter(juce::AudioProcessor& processor, const juce::String& id, float value)
{
    for (auto* parameter : processor.getParameters())
    {
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameter); ranged != nullptr && ranged->paramID == id)
        {
            ranged->setValueNotifyingHost(ranged->convertTo0to1(value));
            return;
        }
    }
    throw std::runtime_error("Missing parameter: " + id.toStdString());
}

void verifyPhase(juce::AudioProcessor& processor, PlayHead& playHead, double bpm, double firstPpq, double noteLength)
{
    juce::AudioBuffer<float> audio(2, blockSize);
    juce::MidiBuffer midi;
    for (int block = 0; block < 200; ++block)
    {
        const auto ppq = firstPpq + block * blockSize * bpm / (60.0 * sampleRate);
        playHead.set(bpm, ppq);
        for (int channel = 0; channel < 2; ++channel)
            std::fill_n(audio.getWritePointer(channel), blockSize, 0.5f);
        processor.processBlock(audio, midi);
        const auto cycles = (ppq + (blockSize - 1) * bpm / (60.0 * sampleRate)) / noteLength;
        const auto phase = cycles - std::floor(cycles);
        const auto expected = phase < 0.5 ? phase : 1.0 - phase;
        if (std::abs(audio.getSample(0, blockSize - 1) - expected) > 0.018)
            throw std::runtime_error("Tremolo phase did not follow BPM and PPQ from the host");
    }
}

void verifyDelayTiming(juce::AudioProcessor& processor, PlayHead& playHead, double bpm, int timing, double noteLength)
{
    processor.releaseResources();
    setParameter(processor, "tremolo_active", 0.0f);
    setParameter(processor, "delay_active", 1.0f);
    setParameter(processor, "delay_note", 3.0f);
    setParameter(processor, "delay_timing", static_cast<float>(timing));
    setParameter(processor, "delay_mix", 100.0f);
    setParameter(processor, "delay_feedback", 0.0f);
    setParameter(processor, "delay_saturation", 0.0f);
    processor.prepareToPlay(sampleRate, blockSize);

    constexpr int pulse = 24000;
    juce::AudioBuffer<float> audio(2, blockSize);
    juce::MidiBuffer midi;
    float peak = 0;
    int actual = 0;
    for (int start = 0; start < 60000; start += blockSize)
    {
        playHead.set(bpm, start * bpm / (60.0 * sampleRate));
        audio.clear();
        if (start == pulse)
            audio.setSample(0, 0, .25f);
        processor.processBlock(audio, midi);
        for (int i = 0; i < blockSize; ++i)
        {
            const auto sample = std::abs(audio.getSample(0, i));
            if (sample > peak)
            {
                peak = sample;
                actual = start + i;
            }
            if (std::abs(audio.getSample(1, i)) > 1.0e-7f)
                throw std::runtime_error("Standard Delay must preserve the echo channel");
        }
    }
    const auto expected = pulse + std::lround(sampleRate * 60.0 / bpm * noteLength);
    if (peak < .02f || std::abs(actual - expected) > 10)
        throw std::runtime_error("Delay repeat did not follow tempo and note timing");
}

// Echolot's two sides: linked, both channels repeat on the left side's Time and Feedback; unlinked, the right channel
// runs on its own Time R and Feedback R.
void verifyDelaySides(juce::AudioProcessor& processor, PlayHead& playHead)
{
    struct Echo { int peakAt[2] {}; float peak[2] {}, tail[2] {}; };
    const auto run = [&](bool link, float timeMs, float timeRightMs, float feedback, float feedbackRight)
    {
        processor.releaseResources();
        setParameter(processor, "tremolo_active", 0.0f);
        setParameter(processor, "delay_active", 1.0f);
        setParameter(processor, "delay_sync", 0.0f);
        setParameter(processor, "delay_link", link ? 1.0f : 0.0f);
        setParameter(processor, "delay_time", timeMs);
        setParameter(processor, "delay_time_right", timeRightMs);
        setParameter(processor, "delay_mix", 100.0f);
        setParameter(processor, "delay_feedback", feedback);
        setParameter(processor, "delay_feedback_right", feedbackRight);
        setParameter(processor, "delay_saturation", 0.0f);
        processor.prepareToPlay(sampleRate, blockSize);
        constexpr int pulse = 24000;
        juce::AudioBuffer<float> audio(2, blockSize);
        juce::MidiBuffer midi;
        Echo echo;
        for (int start = 0; start < 96000; start += blockSize)
        {
            playHead.set(120.0, start * 120.0 / (60.0 * sampleRate));
            audio.clear();
            if (start == pulse)
                for (int channel = 0; channel < 2; ++channel)
                    audio.setSample(channel, 0, .25f);
            processor.processBlock(audio, midi);
            for (int channel = 0; channel < 2; ++channel)
                for (int i = 0; i < blockSize; ++i)
                {
                    const auto sample = std::abs(audio.getSample(channel, i));
                    const auto at = start + i;
                    // The first repeat is the loudest; what comes after the second left-side repeat is the tail.
                    if (sample > echo.peak[channel])
                    {
                        echo.peak[channel] = sample;
                        echo.peakAt[channel] = at;
                    }
                    if (at > pulse + 2 * static_cast<int>(sampleRate * timeMs * .001) + 200)
                        echo.tail[channel] = std::max(echo.tail[channel], sample);
                }
        }
        return echo;
    };
    const auto samples = [](float ms) { return static_cast<int>(std::lround(sampleRate * ms * .001)); };
    constexpr int pulse = 24000;

    // Unlinked, each channel repeats on its own time.
    const auto sides = run(false, 100.0f, 250.0f, 0.0f, 0.0f);
    if (std::abs(sides.peakAt[0] - (pulse + samples(100.0f))) > 10 || std::abs(sides.peakAt[1] - (pulse + samples(250.0f))) > 10)
        throw std::runtime_error("Echolot's right side did not repeat on its own Time R");
    // Linked, the right side follows the left whatever Time R says.
    const auto linked = run(true, 100.0f, 250.0f, 0.0f, 0.0f);
    if (std::abs(linked.peakAt[0] - (pulse + samples(100.0f))) > 10 || std::abs(linked.peakAt[1] - (pulse + samples(100.0f))) > 10)
        throw std::runtime_error("Linked Echolot did not repeat both channels on the left side's Time");
    // Unlinked, only the side with feedback keeps repeating.
    const auto feeding = run(false, 100.0f, 100.0f, 0.0f, 60.0f);
    if (feeding.tail[0] > 1.0e-4f || feeding.tail[1] < .01f)
        throw std::runtime_error("Echolot's Feedback R did not act on the right side alone");
    // Linked, Feedback R is ignored and the left side's Feedback runs both.
    const auto both = run(true, 100.0f, 100.0f, 60.0f, 0.0f);
    if (both.tail[0] < .01f || both.tail[1] < .01f)
        throw std::runtime_error("Linked Echolot did not feed both channels from the left side's Feedback");
    // Back to how the other checks leave Echolot: tempo-synced, no feedback, sides linked.
    setParameter(processor, "delay_link", 1.0f);
    setParameter(processor, "delay_sync", 1.0f);
    setParameter(processor, "delay_feedback", 0.0f);
}

void verifyReverseTiming(juce::AudioProcessor& processor, PlayHead& playHead, bool seek)
{
    processor.releaseResources();
    setParameter(processor, "delay_active", 0.0f);
    setParameter(processor, "reverse_active", 1.0f);
    setParameter(processor, "reverse_note", 3.0f);
    setParameter(processor, "reverse_mix", 100.0f);
    setParameter(processor, "reverse_forward", 0.0f);
    processor.prepareToPlay(sampleRate, blockSize);
    juce::AudioBuffer<float> audio(2, blockSize);
    juce::MidiBuffer midi;
    float peak = 0;
    int actual = 0;
    for (int start = 0; start < 30000; start += blockSize)
    {
        const auto ppq = .125 + start * 2 / sampleRate + (seek && start >= 5760 ? 8 : 0);
        playHead.set(120.0, ppq);
        audio.clear();
        if (start == 4800)
            audio.setSample(0, 0, .25f);
        processor.processBlock(audio, midi);
        for (int i = 0; i < blockSize; ++i)
        {
            const auto sample = std::abs(audio.getSample(0, i));
            if (sample > peak)
            {
                peak = sample;
                actual = start + i;
            }
        }
    }
    if (seek ? peak > 1e-6f : (peak < .03f || std::abs(actual - 13200) > 10))
        throw std::runtime_error("Reverse Delay did not follow beat position or transport seek");
}

// A 440 Hz tone steps up to 880 Hz after 0.25 s. At 4x the stretched output must keep playing the 440 Hz
// material, at its original pitch, until the LIVE point at half a bar, then rejoin the input exactly.
void verifyStretch(PlayHead& playHead, int engine)
{
    rack::StretchControls controls;
    controls.ratio = 4;
    controls.start = 0;
    controls.land = .5f;
    controls.length = 2;
    controls.engine = engine;
    rack::TimeStretch stretch;
    stretch.prepare(sampleRate, controls);
    playHead.setMeter(4, 4);

    constexpr int total = 96000;
    std::vector<float> input(total), output(total);
    double phase = 0;
    for (int i = 0; i < total; ++i)
    {
        phase += (i < 12000 ? 440.0 : 880.0) / sampleRate;
        input[static_cast<size_t>(i)] = .5f * static_cast<float>(std::sin(juce::MathConstants<double>::twoPi * phase));
    }
    for (int start = 0; start < total; start += blockSize)
    {
        playHead.set(120.0, start * 2 / sampleRate);
        stretch.beginBlock(controls, &playHead, blockSize);
        for (int i = start; i < start + blockSize; ++i)
        {
            std::array frame { input[static_cast<size_t>(i)], input[static_cast<size_t>(i)] };
            stretch.process(frame, 2, 1.0f);
            if (!std::isfinite(frame[0]) || std::abs(frame[0] - frame[1]) > 1.0e-6f)
                throw std::runtime_error("Stretch produced a non-finite or unbalanced sample");
            output[static_cast<size_t>(i)] = frame[0];
        }
    }

    const auto frequency = [&output](int from, int to)
    {
        int crossings = 0;
        double energy = 0;
        for (int i = from + 1; i < to; ++i)
        {
            crossings += output[static_cast<size_t>(i - 1)] < 0 && output[static_cast<size_t>(i)] >= 0;
            energy += output[static_cast<size_t>(i)] * output[static_cast<size_t>(i)];
        }
        return std::pair { crossings * sampleRate / (to - from), std::sqrt(energy / (to - from)) };
    };
    const auto power = [&output](double hz, int from, int to)
    {
        const auto coefficient = 2 * std::cos(juce::MathConstants<double>::twoPi * hz / sampleRate);
        double previous = 0, older = 0;
        for (int i = from; i < to; ++i)
        {
            const auto next = output[static_cast<size_t>(i)] + coefficient * previous - older;
            older = previous;
            previous = next;
        }
        return previous * previous + older * older - coefficient * previous * older;
    };
    // Aligned engines join cycles in phase, so even zero crossings stay at 440 Hz. Every engine must put the
    // held material at 440 Hz rather than at the current input (880 Hz) or a tape-style slowdown (110 Hz).
    const auto [held, heldLevel] = frequency(28800, 45600);
    const auto aligned = engine == rack::TimeStretch::smooth || engine == rack::TimeStretch::nuskool;
    const auto original = power(440, 28800, 45600);
    if ((aligned && std::abs(held - 440.0) > 440.0 * .03) || original < 10 * power(880, 28800, 45600)
        || original < 10 * power(110, 28800, 45600) || heldLevel < .5 * .3536 || heldLevel > 1.5 * .3536)
        throw std::runtime_error("Stretch did not hold the earlier material at its original pitch (engine "
                                 + std::to_string(engine) + ", " + std::to_string(held) + " Hz)");
    for (int i = 49200; i < 95000; ++i)
        if (std::abs(output[static_cast<size_t>(i)] - input[static_cast<size_t>(i)]) > 1.0e-5f)
            throw std::runtime_error("Stretch did not land back on LIVE audio (engine " + std::to_string(engine) + ")");
}

void verifyLfoPosition(PlayHead& playHead)
{
    rack::ModulationSettings settings;
    settings.lfos[0].division = 6;
    settings.lfos[0].routes[0] = { rack::saturationMixTarget, .5f };
    settings.lfos[1].division = 4;
    settings.lfos[1].routes[0] = { rack::reverseForwardTarget, -.5f };
    rack::Modulation modulation;
    modulation.prepare(sampleRate, settings);
    playHead.setMeter(3, 4);
    playHead.set(96, .75);
    modulation.beginBlock(settings, &playHead);
    modulation.update(0);
    if (std::abs(modulation.offsets()[rack::saturationMixTarget] - .5f) > .0001f ||
        std::abs(modulation.offsets()[rack::reverseForwardTarget] - .5f) > .0001f)
        throw std::runtime_error("LFOs did not align to their own host divisions and meter");
    modulation.endBlock(32);
    playHead.set(96, 2.25);
    modulation.beginBlock(settings, &playHead);
    for (int i = 0; i < 32; ++i)
        modulation.update(i);
    if (std::abs(modulation.offsets()[rack::saturationMixTarget] + .5f) > .002f ||
        std::abs(modulation.offsets()[rack::reverseForwardTarget] + .5f) > .002f)
        throw std::runtime_error("LFO phase did not resync after a transport jump");
}

float parameterValue(juce::AudioProcessor& processor, const juce::String& id)
{
    for (auto* parameter : processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameter); ranged != nullptr && ranged->paramID == id)
            return ranged->convertFrom0to1(ranged->getValue());
    throw std::runtime_error("Missing parameter: " + id.toStdString());
}

// Runs pending message-thread callbacks (runDispatchLoopUntil is compiled out without JUCE_MODAL_LOOPS_PERMITTED).
void dispatch()
{
#if JUCE_WINDOWS
    for (int i = 0; i < 4; ++i)
    {
        MSG message {};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        juce::Thread::sleep(10);
    }
#elif JUCE_MAC
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
#endif
}

void verifyResamplerMachine()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    setParameter(*processor, "resampler_machine", 1.0f);
    dispatch();
    if (parameterValue(*processor, "resampler_rate") != 26040.0f || parameterValue(*processor, "resampler_bits") != 12.0f
        || parameterValue(*processor, "resampler_pre_filter") > .5f)
        throw std::runtime_error("Choosing SP-1200 did not set the Resampler to its rate, bits and filter");

    setParameter(*processor, "resampler_rate", 5000.0f);
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);
    std::unique_ptr<juce::AudioProcessor> reopened(createPluginFilter());
    reopened->setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
    dispatch();
    if (parameterValue(*reopened, "resampler_rate") != 5000.0f)
        throw std::runtime_error("Loading a session reset the Resampler's knobs to its machine");
}

std::vector<std::array<float, 2>> resample(rack::ResamplerControls controls, float level)
{
    rack::Resampler resampler;
    resampler.prepare(sampleRate, controls);
    std::vector<std::array<float, 2>> output(static_cast<size_t>(sampleRate));
    for (size_t i = 0; i < output.size(); ++i)
    {
        const auto sample = level * static_cast<float>(std::sin(2 * juce::MathConstants<double>::pi * 220 * i / sampleRate));
        output[i] = { sample, sample };
        resampler.process(output[i], 2, 1);
        if (!std::isfinite(output[i][0]) || !std::isfinite(output[i][1]) || std::abs(output[i][0]) > 2)
            throw std::runtime_error("Resampler produced a bad sample");
    }
    return output;
}

void verifyResamplerCharacter()
{
    const rack::ResamplerControls plain { 11025, 0, 0, false, true, false, 24 };
    const auto difference = [](const auto& a, const auto& b, int left, int right)
    {
        double sum = 0;
        for (size_t i = a.size() / 2; i < a.size(); ++i)
            sum += std::abs(a[i][static_cast<size_t>(left)] - b[i][static_cast<size_t>(right)]);
        return sum / static_cast<double>(a.size() / 2);
    };

    auto skewed = plain;
    skewed.skew = 1;
    const auto wide = resample(skewed, .5f);
    if (difference(wide, wide, 0, 1) < .001)
        throw std::runtime_error("Skew left both channels sampling together");
    const auto same = resample(plain, .5f);
    if (difference(same, same, 0, 1) != 0)
        throw std::runtime_error("Without Skew the channels drifted apart");

    auto starved = plain;
    starved.starve = 1;
    const auto clean = resample(plain, .01f), crumbled = resample(starved, .01f);
    if (difference(clean, crumbled, 0, 0) < .0005)
        throw std::runtime_error("Starve did not wear down a quiet signal");

    auto linear = plain, companded = plain;
    linear.bits = companded.bits = 8;
    companded.machine = 2;
    if (difference(resample(linear, .02f), resample(companded, .02f), 0, 0) < .0002)
        throw std::runtime_error("The Emulator II's mu-law sounded the same as linear 8-bit");

    // Stutter catches at random moments (about five a second at full amount); `difference` looks at the last half
    // second, so allow a few tries before calling it broken.
    auto skipping = plain;
    skipping.stutter = 1;
    auto caught = false;
    for (int attempt = 0; attempt < 6 && !caught; ++attempt)
        caught = difference(same, resample(skipping, .5f), 0, 0) >= .001;
    if (!caught)
        throw std::runtime_error("Stutter never caught on a loop");
}

// Runs `input` through a Convolver; returns the left channel.
std::vector<float> convolve(rack::ConvolverControls controls, const std::vector<float>& input, double rate = sampleRate)
{
    rack::Convolver convolver;
    convolver.prepare(rate, controls);
    std::vector<float> output(input.size());
    for (size_t i = 0; i < input.size(); ++i)
    {
        std::array<float, 2> frame { input[i], input[i] };
        convolver.process(frame, 2, 1);
        if (!std::isfinite(frame[0]) || !std::isfinite(frame[1]) || std::abs(frame[0]) > 8)
            throw std::runtime_error("Convolution produced a bad sample");
        output[i] = frame[0];
    }
    return output;
}

double energy(const std::vector<float>& signal, size_t from, size_t to)
{
    double sum = 0;
    for (auto i = from; i < std::min(to, signal.size()); ++i)
        sum += static_cast<double>(signal[i]) * signal[i];
    return sum;
}

void verifyConvolution()
{
    constexpr auto latency = static_cast<size_t>(rack::Convolver::block);
    juce::Random random(7);
    std::vector<float> noise(static_cast<size_t>(sampleRate / 2));
    for (auto& sample : noise)
        sample = .5f * (random.nextFloat() * 2 - 1);

    // Mix 0 is the dry signal, one block late.
    rack::ConvolverControls dry;
    dry.mix = 0;
    const auto passed = convolve(dry, noise);
    for (size_t i = latency; i < noise.size(); ++i)
        if (passed[i] != noise[i - latency])
            throw std::runtime_error("Convolution at Mix 0 is not the dry signal delayed by one block");

    // The recorded library is bundled and readable, with the spring tank after it.
    if (rack::impulses::names().size() != 67 || rack::ImpulseLibrary::names()[rack::ImpulseLibrary::count() - 1] != "Spring Tank")
        throw std::runtime_error("The bundled impulse library is missing or incomplete");
    for (int i = 0; i < rack::impulses::names().size(); ++i)
    {
        juce::AudioBuffer<float> impulse;
        double rate = 0;
        if (!rack::impulses::read(i, impulse, rate) || rate != 48000 || impulse.getNumSamples() < 480
            || impulse.findMinMax(0, 0, impulse.getNumSamples()).getEnd() <= 0)
            throw std::runtime_error("Bundled impulse " + rack::impulses::names()[i].toStdString() + " did not decode");
    }

    // An impulse rings on long after it, longer for a hall than a small room, and shorter again with less Decay.
    std::vector<float> click(static_cast<size_t>(sampleRate * 4));
    click[0] = 1;
    rack::ConvolverControls hall;
    hall.impulse = rack::ImpulseLibrary::indexOf("Hall Vast");
    hall.mix = 1;
    auto room = hall, cut = hall;
    room.impulse = rack::ImpulseLibrary::indexOf("Room Cupboard");
    cut.decay = .2f;
    const auto hallTail = convolve(hall, click), roomTail = convolve(room, click), cutTail = convolve(cut, click);
    const auto second = static_cast<size_t>(sampleRate);
    if (energy(hallTail, 0, latency) != 0)
        throw std::runtime_error("Convolution answered before its block of latency");
    if (energy(hallTail, second, 2 * second) < 1.0e-6)
        throw std::runtime_error("The Hall impulse died out within a second");
    if (energy(roomTail, second, 2 * second) > .05 * energy(hallTail, second, 2 * second))
        throw std::runtime_error("The Room rang on as long as the Hall");
    if (energy(cutTail, second, 2 * second) > .05 * energy(hallTail, second, 2 * second))
        throw std::runtime_error("Decay did not shorten the tail");

    // Every impulse stays bounded with loud input, at any rate.
    for (const auto rate : { 44100.0, 96000.0 })
        for (int impulse = 0; impulse < rack::ImpulseLibrary::count(); impulse += rate == 44100.0 ? 1 : 11)
        {
            rack::ConvolverControls loud;
            loud.impulse = impulse;
            loud.mix = 1;
            std::vector<float> hot(noise.size());
            for (size_t i = 0; i < hot.size(); ++i)
                hot[i] = 4 * noise[i];
            convolve(loud, hot, rate);
        }
}

// The host plays the card on one thread while the editor changes its impulse on another (picking an IR, Size or
// Decay, a preset, Generate). Doing so for a second must not corrupt anything; it once crashed Studio One.
void verifyConvolutionChangedWhilePlaying()
{
    rack::Convolver convolver;
    rack::ConvolverControls controls;
    controls.mix = 1;
    convolver.prepare(sampleRate, controls);
    std::atomic<bool> playing { true };
    std::thread audio([&]
    {
        juce::Random random(11);
        while (playing.load())
        {
            std::array<float, 2> frame { random.nextFloat() - .5f, random.nextFloat() - .5f };
            convolver.process(frame, 2, 1);
            if (!std::isfinite(frame[0]))
                throw std::runtime_error("Convolution went bad while its impulse changed");
        }
    });
    const auto until = juce::Time::getMillisecondCounterHiRes() + 1500;
    for (int change = 0; juce::Time::getMillisecondCounterHiRes() < until; ++change)
    {
        auto next = controls;
        next.impulse = change % rack::ImpulseLibrary::count();
        next.size = change % 2 == 0 ? .7f : 1.2f;
        next.decay = .2f + .1f * static_cast<float>(change % 8);
        convolver.refreshImpulse(next);
    }
    playing.store(false);
    audio.join();

    // A change made while playing is taken up between blocks: a long hall switched to a cupboard rings short.
    rack::ConvolverControls hall;
    hall.impulse = rack::ImpulseLibrary::indexOf("Hall Vast");
    hall.mix = 1;
    auto cupboard = hall;
    cupboard.impulse = rack::ImpulseLibrary::indexOf("Room Cupboard");
    rack::Convolver live;
    live.prepare(sampleRate, hall);
    live.refreshImpulse(cupboard);
    const auto run = [&live](std::vector<float> signal)
    {
        for (auto& sample : signal)
        {
            std::array<float, 2> frame { sample, sample };
            live.process(frame, 2, 1);
            sample = frame[0];
        }
        return signal;
    };
    run(std::vector<float>(4800));
    juce::Thread::sleep(400); // JUCE builds the new engine on its own thread
    run(std::vector<float>(static_cast<size_t>(sampleRate / 2)));
    std::vector<float> click(static_cast<size_t>(sampleRate * 2));
    click[0] = 1;
    const auto second = static_cast<size_t>(sampleRate);
    if (energy(run(click), second, 2 * second) > .05 * energy(convolve(hall, click), second, 2 * second))
        throw std::runtime_error("An impulse changed while playing was never taken up");
}

// In the rack, an inserted Convolution card adds one block of latency, reported to the host.
void verifyConvolutionInRack()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    setParameter(*processor, "tape_active", 0.0f);
    setParameter(*processor, "convolution_active", 1.0f);
    processor->prepareToPlay(sampleRate, blockSize);
    juce::AudioBuffer<float> audio(2, blockSize);
    juce::MidiBuffer midi;
    for (int block = 0; block < 20; ++block)
    {
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < blockSize; ++i)
                audio.setSample(channel, i, .3f * std::sin(.05f * static_cast<float>(block * blockSize + i)));
        processor->processBlock(audio, midi);
    }
    if (processor->getLatencySamples() != rack::Convolver::block)
        throw std::runtime_error("The rack did not report the Convolution card's latency: " + std::to_string(processor->getLatencySamples()));
    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < blockSize; ++i)
            if (!std::isfinite(audio.getSample(channel, i)))
                throw std::runtime_error("The rack's Convolution output is not finite");
}

// The SHAPE curve: editing keeps its ends, text round-trips, bends move the change; played through the modulation
// engine it follows the transport (Loop), restarts at the bar (Bar) or on a hit (Transient).
void verifyShape(PlayHead& playHead)
{
    rack::ShapeCurve curve;
    if (curve.valueAt(0) != 0 || std::abs(curve.valueAt(.04f) - 1) > .001f || curve.valueAt(1) != 0)
        throw std::runtime_error("The default SHAPE curve is not a pluck");
    const auto index = curve.add(.5f, .5f);
    curve.move(0, .3f, .2f);
    curve.remove(0);
    if (curve.point(0).t != 0 || curve.point(0).value != .2f || curve.point(index).value != .5f)
        throw std::runtime_error("Editing the SHAPE curve moved or removed its ends");
    if (!(rack::ShapeCurve::fromText(curve.toText()) == rack::ShapeCurve::fromText(rack::ShapeCurve::fromText(curve.toText()).toText())))
        throw std::runtime_error("The SHAPE curve does not survive being saved as text");
    auto ramp = rack::ShapeCurve::preset(2);
    ramp.setBend(0, .8f);
    if (ramp.valueAt(.5f) > .2f)
        throw std::runtime_error("A positive bend did not hold the change back to the end of the segment");
    for (int p = 0; p < rack::ShapeCurve::presetNames().size(); ++p)
    {
        const auto shape = rack::ShapeCurve::preset(p);
        for (int i = 0; i <= 100; ++i)
            if (const auto v = shape.valueAt(static_cast<float>(i) / 100.f); !(v >= 0 && v <= 1))
                throw std::runtime_error("A SHAPE preset leaves 0..1");
    }

    // A rising ramp over one bar of 4/4, patched to Tape Depth at full depth.
    rack::ModulationSettings settings;
    settings.shapes[0].table = rack::bake(rack::ShapeCurve::preset(2));
    settings.shapes[0].length = 4;
    settings.shapes[0].routes[0] = { rack::tapeDepthTarget, 1.f, static_cast<int>(rack::Polarity::positive) };
    const auto at = [&](int trigger, double ppq, double bar)
    {
        settings.shapes[0].trigger = trigger;
        rack::Modulation modulation;
        modulation.prepare(sampleRate, settings);
        playHead.setMeter(4, 4);
        playHead.set(120, ppq);
        playHead.setBar(bar);
        modulation.beginBlock(settings, &playHead);
        modulation.update(0);
        return modulation.offsets()[rack::tapeDepthTarget];
    };
    if (std::abs(at(0, 6.0, 4.0) - .5f) > .01f)
        throw std::runtime_error("SHAPE Loop did not follow the transport");
    if (std::abs(at(1, 5.0, 4.0) - .25f) > .01f)
        throw std::runtime_error("SHAPE Bar did not restart at the bar");

    // Transient: holds its end until the input hits, then starts over.
    settings.shapes[0].trigger = 2;
    settings.shapes[0].table = rack::bake(rack::ShapeCurve::preset(3)); // falls from 1 to 0
    rack::Modulation modulation;
    modulation.prepare(sampleRate, settings);
    modulation.beginBlock(settings, nullptr);
    modulation.update(0);
    if (std::abs(modulation.offsets()[rack::tapeDepthTarget]) > .01f)
        throw std::runtime_error("SHAPE Transient did not rest at the curve's end");
    // 100 ms of a loud hit: the ENV follower (10 ms attack) crosses half way within it.
    for (int i = 0; i < 4800; ++i)
    {
        modulation.feed(1.f);
        modulation.update(i);
    }
    if (modulation.offsets()[rack::tapeDepthTarget] < .9f)
        throw std::runtime_error("SHAPE Transient did not start over on a hit");

    // The second SHAPE plays its own curve over its own length, and only the first one's routes follow the first.
    rack::ModulationSettings both;
    both.shapes[0].table = rack::bake(rack::ShapeCurve::preset(2));
    both.shapes[0].length = 4;
    both.shapes[0].routes[0] = { rack::tapeDepthTarget, 1.f, static_cast<int>(rack::Polarity::positive) };
    both.shapes[1].table = rack::bake(rack::ShapeCurve::preset(3)); // falls from 1 to 0
    both.shapes[1].length = 4;
    both.shapes[1].routes[0] = { rack::tremoloDepthTarget, 1.f, static_cast<int>(rack::Polarity::positive) };
    rack::Modulation pair;
    pair.prepare(sampleRate, both);
    playHead.setMeter(4, 4);
    playHead.set(120, 6.0);
    playHead.setBar(4.0);
    pair.beginBlock(both, &playHead);
    pair.update(0);
    if (std::abs(pair.offsets()[rack::tapeDepthTarget] - .5f) > .01f
        || std::abs(pair.offsets()[rack::tremoloDepthTarget] - .5f) > .01f)
        throw std::runtime_error("SHAPE 2 did not play beside SHAPE");
    both.shapes[0].routes[0] = {};
    pair.beginBlock(both, &playHead);
    for (int i = 0; i < 40; ++i)
        pair.update(i);
    if (pair.offsets()[rack::tapeDepthTarget] != 0.f || pair.offsets()[rack::tremoloDepthTarget] == 0.f)
        throw std::runtime_error("SHAPE 2 stopped with SHAPE's routes");
}

// The sequencer counts its steps in semitones or octaves of the pitch knob it drives: the grid follows the route's
// depth, polarity and knob, and the steps the audio thread plays sit on it.
void verifyStepGrid()
{
    using rack::Route;
    const auto close = [](float a, float b) { return std::abs(a - b) < 1.0e-4f; };
    const auto semitones = static_cast<int>(rack::StepUnit::semitones), octaves = static_cast<int>(rack::StepUnit::octaves);
    const auto bipolar = static_cast<int>(rack::Polarity::bipolar), positive = static_cast<int>(rack::Polarity::positive);

    std::array<Route, 4> routes;
    if (rack::stepQuantum(static_cast<int>(rack::StepUnit::percent), routes) != 0.f)
        throw std::runtime_error("Percent steps should be free, not on a grid");
    // Nothing patched to a pitch: read as Pitch at full depth, 24 semitones to a whole step.
    if (!close(rack::stepQuantum(semitones, routes), 1.f / 24.f) || !close(rack::stepQuantum(octaves, routes), .5f))
        throw std::runtime_error("An unpatched sequencer should count 24 semitones to a whole step");
    // A knob that is not a pitch does not set the grid; one that is, does, through its depth, span and polarity.
    routes[0] = { rack::delayMixTarget, .5f, bipolar };
    routes[1] = { rack::pitchSemitonesTarget, .25f, bipolar };
    if (!close(rack::semitonesPerStep(routes), 12.f))
        throw std::runtime_error("Pitch at 50% depth should be 12 semitones to a whole step");
    routes[1] = { rack::reversePitchTarget, .5f, bipolar };
    if (!close(rack::semitonesPerStep(routes), 12.f))
        throw std::runtime_error("Reverse Pitch at full depth should be 12 semitones to a whole step");
    routes[1] = { rack::pitchSemitonesTarget, .5f, positive };
    if (!close(rack::semitonesPerStep(routes), 12.f))
        throw std::runtime_error("A Positive route should use half the swing of a Bipolar one");

    // Steps snap to the nearest line, and never past the last whole line inside -1..1.
    const auto quantum = 1.f / 24.f;
    if (!close(rack::snapStep(.3f, quantum), 7.f / 24.f) || !close(rack::snapStep(-.3f, quantum), -7.f / 24.f)
        || !close(rack::snapStep(1.f, quantum), 1.f) || rack::snapStep(.3f, 0.f) != .3f)
        throw std::runtime_error("A sequencer step did not snap to the nearest semitone");
    const auto awkward = 1.f / 6.96f; // 29% depth on Pitch: 6.96 semitones to a whole step
    if (rack::snapStep(1.f, awkward) > 1.f || !close(rack::snapStep(1.f, awkward), 6.f * awkward))
        throw std::runtime_error("A snapped step went past the end of the scale");

    // The sequencer plays the snapped step: 0.3 of 24 semitones is 7.2, which it holds to 7 (or to the octave, 12).
    rack::ModulationSettings settings;
    settings.seq.length = 1;
    settings.seq.glide = 0.f;
    settings.seq.steps[0] = .3f;
    settings.seq.routes[0] = { rack::pitchSemitonesTarget, .5f, bipolar };
    for (const auto unit : { 0, semitones, octaves })
    {
        settings.seq.quantum = rack::stepQuantum(unit, settings.seq.routes);
        rack::Modulation modulation;
        modulation.prepare(sampleRate, settings);
        modulation.beginBlock(settings, nullptr);
        modulation.update(0);
        const auto played = modulation.offsets()[rack::pitchSemitonesTarget] * 48.f;
        const auto expected = unit == 0 ? 7.2f : unit == semitones ? 7.f : 12.f;
        if (std::abs(played - expected) > .01f)
            throw std::runtime_error("The sequencer did not play its step on the unit's grid: unit " + std::to_string(unit)
                                     + " played " + std::to_string(played) + " expected " + std::to_string(expected));
    }
}

// Strength of one frequency in a stretch of signal (Goertzel).
double strength(const std::vector<float>& signal, size_t from, size_t to, double hertz)
{
    const auto w = 2 * juce::MathConstants<double>::pi * hertz / sampleRate;
    double s1 = 0, s2 = 0;
    for (auto i = from; i < std::min(to, signal.size()); ++i)
    {
        const auto s0 = signal[i] + 2 * std::cos(w) * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return std::sqrt(s1 * s1 + s2 * s2 - 2 * std::cos(w) * s1 * s2);
}

// Runs `input` through any tuned card (prepare / setTargets / process); returns the left channel.
template <typename Card, typename Controls>
std::vector<float> play(Controls controls, const std::vector<float>& input, double rate = sampleRate)
{
    auto card = std::make_unique<Card>();
    card->prepare(rate, controls);
    std::vector<float> output(input.size());
    for (size_t i = 0; i < input.size(); ++i)
    {
        if (i % 256 == 0)
            card->setTargets(controls);
        std::array<float, 2> frame { input[i], input[i] };
        card->process(frame, 2, 1);
        if (!std::isfinite(frame[0]) || !std::isfinite(frame[1]) || std::abs(frame[0]) > 4)
            throw std::runtime_error("A tuned card produced a bad sample");
        output[i] = frame[0];
    }
    return output;
}

void verifyResonator()
{
    juce::Random random(3);
    std::vector<float> burst(static_cast<size_t>(sampleRate));
    for (size_t i = 0; i < burst.size() / 5; ++i)
        burst[i] = .5f * (random.nextFloat() * 2 - 1);

    // A noise burst through a single A2 string rings on at 110 Hz after the noise stops.
    rack::ResonatorControls note;
    note.chord = 11;
    note.key = 9;
    note.mix = 1;
    note.decay = 2;
    const auto rung = play<rack::ResonatorBank>(note, burst);
    const auto after = static_cast<size_t>(sampleRate * .3), until = static_cast<size_t>(sampleRate * .8);
    if (strength(rung, after, until, 110) < 8 * strength(rung, after, until, 155))
        throw std::runtime_error("The Resonator did not ring at its note");
    if (energy(rung, after, until) < 1.0e-3)
        throw std::runtime_error("The Resonator stopped ringing when its input did");

    // Mix 0 is the input untouched.
    auto dry = note;
    dry.mix = 0;
    const auto passed = play<rack::ResonatorBank>(dry, burst);
    for (size_t i = 0; i < burst.size(); ++i)
        if (passed[i] != burst[i])
            throw std::runtime_error("The Resonator at Mix 0 changed the input");

    // Every chord and body stays bounded with loud input.
    std::vector<float> hot(burst.size() / 4);
    for (auto& sample : hot)
        sample = 4 * (random.nextFloat() * 2 - 1);
    for (int chord = 0; chord < 12; ++chord)
        for (int body = 0; body < 5; ++body)
        {
            rack::ResonatorControls loud;
            loud.chord = chord;
            loud.body = body;
            loud.decay = 8;
            loud.mix = 1;
            play<rack::ResonatorBank>(loud, hot, chord % 2 == 0 ? 48000.0 : 96000.0);
        }
}

// The Pitch card moves a tone by the set interval, passes the input at Mix 0 and lets Formant tilt a voice's spectrum.
void verifyPitchShifter()
{
    const auto length = static_cast<size_t>(sampleRate * 1.6);
    std::vector<float> tone(length);
    for (size_t i = 0; i < length; ++i)
        tone[i] = .5f * std::sin(2 * juce::MathConstants<double>::pi * 440.0 * static_cast<double>(i) / sampleRate);
    const auto from = static_cast<size_t>(sampleRate * .8), to = length;

    rack::PitchControls up;
    up.semitones = 12;
    const auto lifted = play<rack::PitchShifter>(up, tone);
    if (strength(lifted, from, to, 880.0) < 4 * strength(lifted, from, to, 440.0))
        throw std::runtime_error("The Pitch card did not move a tone up an octave");

    rack::PitchControls down;
    down.semitones = -12;
    const auto lowered = play<rack::PitchShifter>(down, tone);
    if (strength(lowered, from, to, 220.0) < 4 * strength(lowered, from, to, 440.0))
        throw std::runtime_error("The Pitch card did not move a tone down an octave");

    rack::PitchControls unchanged;
    const auto same = play<rack::PitchShifter>(unchanged, tone);
    const auto kept = strength(same, from, to, 440.0) / strength(tone, from, to, 440.0);
    if (kept < .7 || kept > 1.3)
        throw std::runtime_error("The Pitch card at zero changed the level of a tone");

    rack::PitchControls dry;
    dry.semitones = 7;
    dry.mix = 0;
    const auto passed = play<rack::PitchShifter>(dry, tone);
    constexpr size_t latency = 2048;
    for (size_t i = latency; i < length; i += 97)
        if (std::abs(passed[i] - tone[i - latency]) > 1e-4f)
            throw std::runtime_error("The Pitch card at Mix 0 did not pass the input through");

    // A rolled-off buzz: letting its formants climb adds high harmonics, letting them fall takes them away.
    std::vector<float> buzz(length);
    for (size_t i = 0; i < length; ++i)
        for (int h = 1; h <= 60; ++h)
            buzz[i] += .2f / static_cast<float>(h)
                       * static_cast<float>(std::sin(2 * juce::MathConstants<double>::pi * 150.0 * h * static_cast<double>(i) / sampleRate));
    const auto highs = [&](const std::vector<float>& signal)
    {
        double total = 0;
        for (int h = 17; h <= 30; ++h)
            total += strength(signal, from, to, 150.0 * h);
        return total;
    };
    rack::PitchControls bright, dark;
    bright.formant = 12;
    dark.formant = -12;
    if (highs(play<rack::PitchShifter>(bright, buzz)) < 1.5 * highs(play<rack::PitchShifter>(dark, buzz)))
        throw std::runtime_error("The Pitch card's Formant did not tilt the spectrum");
}

// The Distortion card's characters differ: a hard clip makes odd harmonics, a diode pair also makes the second, a
// wavefolder and a rectifier make their own; Mix 0 passes the input, delayed by the card's filters.
void verifyDestructor()
{
    const auto length = static_cast<size_t>(sampleRate * 1.2);
    std::vector<float> tone(length);
    for (size_t i = 0; i < length; ++i)
        tone[i] = .5f * std::sin(2 * juce::MathConstants<double>::pi * 300.0 * static_cast<double>(i) / sampleRate);
    const auto from = static_cast<size_t>(sampleRate * .4), to = length;
    const auto harmonic = [&](const std::vector<float>& signal, int n) { return strength(signal, from, to, 300.0 * n); };

    rack::DestructorControls hard;
    hard.mode = 0;
    hard.drive = .8f;
    const auto clipped = play<rack::Destructor>(hard, tone);
    if (harmonic(clipped, 3) < 3 * harmonic(clipped, 2))
        throw std::runtime_error("A hard clip did not make odd harmonics");
    if (harmonic(clipped, 3) < .1 * harmonic(clipped, 1))
        throw std::runtime_error("A hard clip at high drive did not distort");

    rack::DestructorControls diode = hard;
    diode.mode = 1;
    diode.drive = .3f;
    const auto lopsided = play<rack::Destructor>(diode, tone);
    if (harmonic(lopsided, 2) < .05 * harmonic(lopsided, 1))
        throw std::runtime_error("The diode mode did not make even harmonics: " + std::to_string(harmonic(lopsided, 1)) + " "
                                 + std::to_string(harmonic(lopsided, 2)) + " " + std::to_string(harmonic(lopsided, 3)));

    rack::DestructorControls moderate = hard;
    moderate.drive = .4f;
    rack::DestructorControls biased = moderate;
    biased.bias = .6f;
    const auto centred = play<rack::Destructor>(moderate, tone);
    const auto pushed = play<rack::Destructor>(biased, tone);
    if (harmonic(pushed, 2) < 3 * harmonic(centred, 2) + 1.0)
        throw std::runtime_error("Bias did not add even harmonics to the hard clip");

    for (int mode = 2; mode < 5; ++mode)
    {
        rack::DestructorControls other = hard;
        other.mode = mode;
        const auto shaped = play<rack::Destructor>(other, tone);
        if (harmonic(shaped, 2) + harmonic(shaped, 3) < .05 * harmonic(shaped, 1))
            throw std::runtime_error("Destructor mode " + std::to_string(mode) + " did not distort");
    }

    rack::DestructorControls dry = hard;
    dry.mix = 0;
    const auto passed = play<rack::Destructor>(dry, tone);
    for (size_t i = 64; i < length; i += 89)
        if (std::abs(passed[i] - .5f * (tone[i - 16] + tone[i - 17])) > 1e-4f)
            throw std::runtime_error("The Destructor at Mix 0 did not pass the input through");

    // Heavy distortion of a high tone keeps its harmonics out of the audio band's gaps: what lands between the
    // harmonics (aliasing) stays well under the harmonics themselves.
    std::vector<float> high(length);
    for (size_t i = 0; i < length; ++i)
        high[i] = .5f * std::sin(2 * juce::MathConstants<double>::pi * 3100.0 * static_cast<double>(i) / sampleRate);
    rack::DestructorControls loud = hard;
    loud.drive = 1.0f;
    const auto bright = play<rack::Destructor>(loud, high);
    const auto fundamental = strength(bright, from, to, 3100.0);
    for (const auto between : { 4700.0, 7900.0, 11000.0, 14100.0 })
        if (strength(bright, from, to, between) > .08 * fundamental)
            throw std::runtime_error("The Destructor aliased: " + std::to_string(between) + " Hz");
}

std::vector<float> sineWave(double hertz, double seconds = 1.0, float level = .3f)
{
    std::vector<float> wave(static_cast<size_t>(sampleRate * seconds));
    for (size_t i = 0; i < wave.size(); ++i)
        wave[i] = level * static_cast<float>(std::sin(2 * juce::MathConstants<double>::pi * hertz * static_cast<double>(i) / sampleRate));
    return wave;
}

double decibelsBetween(const std::vector<float>& output, const std::vector<float>& input, double hertz)
{
    const auto from = static_cast<size_t>(sampleRate * .5);
    return 20 * std::log10(strength(output, from, output.size(), hertz) / strength(input, from, input.size(), hertz));
}

// The Tonewheel boosts and cuts the band it is set to and leaves the rest; at flat gains it is transparent.
void verifyTonewheel()
{
    const auto fail = [](const char* what) { throw std::runtime_error(std::string("Tonewheel: ") + what); };
    const auto one = sineWave(1000), low = sineWave(60), high = sineWave(8000);
    rack::TonewheelControls flat;
    if (std::abs(decibelsBetween(play<rack::Tonewheel>(flat, one), one, 1000)) > .1)
        fail("flat gains changed the level");

    rack::TonewheelControls boost;
    boost.mid1GainDb = 12;
    boost.mid1Hz = 1000;
    const auto lifted = decibelsBetween(play<rack::Tonewheel>(boost, one), one, 1000);
    if (lifted < 11 || lifted > 13)
        fail("a +12 dB peak did not lift its centre by 12 dB");
    if (std::abs(decibelsBetween(play<rack::Tonewheel>(boost, low), low, 60)) > 1)
        fail("a mid peak moved the lows");

    rack::TonewheelControls shelf;
    shelf.lowGainDb = 12;
    shelf.lowHz = 120;
    if (decibelsBetween(play<rack::Tonewheel>(shelf, low), low, 60) < 10)
        fail("the low shelf did not lift 60 Hz");
    if (std::abs(decibelsBetween(play<rack::Tonewheel>(shelf, high), high, 8000)) > 1)
        fail("the low shelf moved 8 kHz");

    rack::TonewheelControls cut;
    cut.highGainDb = -12;
    cut.highHz = 4000;
    if (decibelsBetween(play<rack::Tonewheel>(cut, high), high, 8000) > -10)
        fail("the high shelf did not cut 8 kHz");

    // The curve the editor draws is the curve the filter has.
    rack::TonewheelControls curve;
    curve.lowGainDb = 6;  curve.mid1GainDb = -9; curve.mid1Hz = 700; curve.mid2GainDb = 8; curve.mid2Hz = 3000;
    curve.highGainDb = -5;
    for (const auto hertz : { 80.0, 700.0, 1500.0, 3000.0, 9000.0 })
    {
        const auto tone = sineWave(hertz);
        const auto heard = decibelsBetween(play<rack::Tonewheel>(curve, tone), tone, hertz);
        if (std::abs(heard - rack::Tonewheel::responseDb(curve, hertz)) > .3)
            fail("the drawn response differs from the heard one");
    }

    rack::TonewheelControls louder;
    louder.outputDb = 6;
    const auto trimmed = decibelsBetween(play<rack::Tonewheel>(louder, one), one, 1000);
    if (trimmed < 5.5 || trimmed > 6.5)
        fail("Output did not trim the level");
}

// The Slurry's five shapes, its stability at full resonance and its Mix.
void verifySlurry()
{
    const auto fail = [](const char* what) { throw std::runtime_error(std::string("Slurry: ") + what); };
    const auto hundred = sineWave(100), one = sineWave(1000), five = sineWave(5000);
    rack::SlurryControls lowpass;
    lowpass.type = 0;
    lowpass.cutoffHz = 500;
    lowpass.resonance = 0;
    if (decibelsBetween(play<rack::Slurry>(lowpass, five), five, 5000) > -20)
        fail("the low pass let 5 kHz through");
    if (std::abs(decibelsBetween(play<rack::Slurry>(lowpass, hundred), hundred, 100)) > 1)
        fail("the low pass changed 100 Hz");

    auto steep = lowpass;
    steep.type = 1;
    if (decibelsBetween(play<rack::Slurry>(steep, five), five, 5000)
        > decibelsBetween(play<rack::Slurry>(lowpass, five), five, 5000) - 10)
        fail("the 24 dB low pass was not steeper than the 12 dB one");

    auto highpass = lowpass;
    highpass.type = 2;
    if (decibelsBetween(play<rack::Slurry>(highpass, hundred), hundred, 100) > -20)
        fail("the high pass let 100 Hz through");
    if (std::abs(decibelsBetween(play<rack::Slurry>(highpass, five), five, 5000)) > 1)
        fail("the high pass changed 5 kHz");

    auto notch = lowpass;
    notch.type = 4;
    notch.cutoffHz = 1000;
    if (decibelsBetween(play<rack::Slurry>(notch, one), one, 1000) > -20)
        fail("the notch did not cut its centre");
    auto band = notch;
    band.type = 3;
    band.resonance = .6f;
    if (decibelsBetween(play<rack::Slurry>(band, one), one, 1000) < -1.5
        || decibelsBetween(play<rack::Slurry>(band, five), five, 5000) > -15)
        fail("the band pass did not pass its centre and cut far away");

    // Full resonance at the cutoff extremes on loud noise stays finite and bounded (`play` rejects NaN and > 4).
    juce::Random random(11);
    std::vector<float> noise(static_cast<size_t>(sampleRate));
    for (auto& sample : noise)
        sample = random.nextFloat() - .5f;
    for (const auto hertz : { 20.0f, 200.0f, 5000.0f, 20000.0f })
        for (int type = 0; type < 5; ++type)
        {
            rack::SlurryControls extreme;
            extreme.type = type;
            extreme.cutoffHz = hertz;
            extreme.resonance = 1;
            extreme.drive = 1;
            play<rack::Slurry>(extreme, noise);
        }

    // The curve the editor draws is the curve the filter has, for every shape.
    for (int type = 0; type < 5; ++type)
        for (const auto hertz : { 150.0, 700.0, 900.0, 1400.0, 4000.0 })
        {
            rack::SlurryControls shape;
            shape.type = type;
            shape.cutoffHz = 1000;
            shape.resonance = .5f;
            const auto tone = sineWave(hertz, 1.0, .05f);
            const auto heard = decibelsBetween(play<rack::Slurry>(shape, tone), tone, hertz);
            if (std::abs(heard - rack::Slurry::responseDb(shape, hertz)) > .5)
                fail(("the drawn response differs from the heard one: type " + std::to_string(type) + " at "
                      + std::to_string(hertz) + " Hz heard " + std::to_string(heard) + " drawn "
                      + std::to_string(rack::Slurry::responseDb(shape, hertz))).c_str());
        }

    auto dry = lowpass;
    dry.mix = 0;
    const auto passed = play<rack::Slurry>(dry, five);
    for (size_t i = 100; i < passed.size(); i += 97)
        if (std::abs(passed[i] - five[i]) > 1e-4f)
            fail("Mix 0 did not pass the input through");
}

void verifyVocoder()
{
    // A pulsing noise through the Robot carrier sings at the carrier's pitch (A3, 220 Hz) and goes quiet between
    // pulses.
    juce::Random random(5);
    std::vector<float> speech(static_cast<size_t>(sampleRate));
    for (size_t i = 0; i < speech.size(); ++i)
        speech[i] = (i / 6000) % 2 == 0 ? .4f * (random.nextFloat() * 2 - 1) : 0.0f;
    rack::VocoderControls robot;
    robot.carrier = 1;
    robot.key = 9;
    robot.mix = 1;
    robot.sibilance = 0;
    const auto sung = play<rack::VocoderBank>(robot, speech);
    if (strength(sung, 12000, 18000, 220) < 6 * strength(sung, 12000, 18000, 250))
        throw std::runtime_error("The Vocoder did not sing at its carrier's pitch");
    if (energy(sung, 12000, 18000) < 20 * energy(sung, 6000 + 2400, 12000))
        throw std::runtime_error("The Vocoder did not follow the input's level");

    auto dry = robot;
    dry.mix = 0;
    const auto passed = play<rack::VocoderBank>(dry, speech);
    for (size_t i = 0; i < speech.size(); ++i)
        if (passed[i] != speech[i])
            throw std::runtime_error("The Vocoder at Mix 0 changed the input");

    std::vector<float> hot(speech.size() / 4);
    for (auto& sample : hot)
        sample = 4 * (random.nextFloat() * 2 - 1);
    for (int carrier = 0; carrier < 5; ++carrier)
        for (int bands = 0; bands < 3; ++bands)
        {
            rack::VocoderControls loud;
            loud.carrier = carrier;
            loud.bands = bands;
            loud.formant = carrier * 6.0f - 12.0f;
            loud.mix = 1;
            play<rack::VocoderBank>(loud, hot, bands == 1 ? 96000.0 : 44100.0);
        }
}

// A cable drives only the copy of the effect it was dropped on, never the other copy of the same effect.
void verifyRouteCopy()
{
    rack::ModulationSettings settings;
    settings.macro = 1;
    settings.macroRoutes[0] = { rack::reversePitchTarget, .5f, 0, 0 };
    settings.macroRoutes[1] = { rack::grainPitchTarget, .5f, 0, 1 };
    rack::Modulation modulation;
    modulation.prepare(sampleRate, settings);
    if (modulation.offsets(0)[rack::reversePitchTarget] == 0 || modulation.offsets(1)[rack::reversePitchTarget] != 0
        || modulation.offsets(1)[rack::grainPitchTarget] == 0 || modulation.offsets(0)[rack::grainPitchTarget] != 0
        || !modulation.changes(rack::reversePitchTarget, 0) || modulation.changes(rack::reversePitchTarget, 1))
        throw std::runtime_error("A cable modulated a copy of the effect it was not patched to");

    // Any copy up to the last can be patched, and only that one moves.
    const auto last = rack::cartridgeCopies - 1;
    settings.macroRoutes[2] = { rack::slurryCutoffTarget, .5f, 0, last };
    rack::Modulation many;
    many.prepare(sampleRate, settings);
    if (many.offsets(last)[rack::slurryCutoffTarget] == 0 || many.offsets(2)[rack::slurryCutoffTarget] != 0
        || !many.changes(rack::slurryCutoffTarget, last) || many.changes(rack::slurryCutoffTarget, 2))
        throw std::runtime_error("A cable did not reach the last copy of an effect");

    // Every copy has its own parameters, named like the first and second copies' were.
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    for (int copy = 0; copy < rack::cartridgeCopies; ++copy)
        for (const auto* id : { "grain_size", "tonewheel_output", "delay_time_right", "resampler_machine" })
            if (juce::AudioProcessorParameterWithID* found = nullptr; true)
            {
                for (auto* parameter : processor->getParameters())
                    if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(parameter);
                        withId != nullptr && withId->paramID == rack::copyPrefix(copy) + id)
                        found = withId;
                if (found == nullptr)
                    throw std::runtime_error("A copy of an effect has no parameters of its own");
            }
}
}

// Every card's Wet dot, with that card's Mix all the way down.
//
// The rack recovers what a card ADDED by subtracting the card's own input from its output. That subtraction is
// only sound if the input it subtracts has been through whatever delay the card imposes, which is what
// `alignedDry` is for; a card that is late by even a fraction of a sample and does not say so turns the
// subtraction into a comb filter, and the comb's output is the DRY, sitting in the Wet dot where no dry should
// be. It is easy to miss, because the card sounds right: the error only shows on the dot.
//
// So this is the claim, for every card with a Mix of its own: WITH THAT MIX AT ZERO THE CARD ADDS NOTHING, SO
// ITS WET DOT MUST BE SILENT. It is one line per card and it would have caught both of the cards that had this
// wrong -- Paradox, whose Wet dot carried its whole input, and the Destructor, whose sixteen-and-a-half-sample
// filter delay put TWICE the input into the dot at the comb's peaks while the card itself was doing nothing.
//
// Cards with no Mix of their own (Warbler, Shiver, Bitrot, Tonewheel) are left out: their output IS their
// effect, there is no setting at which they add nothing, and the rack knows it (see `mixParameters`).
void verifyWetDotsCarryNoDry()
{
    constexpr double seconds = 4.0;
    const size_t total = static_cast<size_t>(sampleRate * seconds);
    std::vector<float> input(total, 0.0f);
    // Four tones spread over the band, so a comb cannot hide in a null the way a single tone can.
    for (size_t i = 0; i < total; ++i)
    {
        const auto t = static_cast<double>(i) / sampleRate;
        for (const double hz : { 180.0, 620.0, 1450.0, 4350.0 })
            input[i] += static_cast<float>(.14 * std::sin(6.283185307179586 * hz * t));
    }
    const auto measure = [&](const std::vector<float>& signal)
    {
        // The last second only: long after any card's entry fade, its latency and its smoothing.
        auto sum = 0.0;
        for (size_t i = total - static_cast<size_t>(sampleRate); i < total; ++i)
            sum += static_cast<double>(signal[i]) * signal[i];
        return std::sqrt(sum / sampleRate);
    };
    const auto dryLevel = measure(input);

    for (const auto& effect : rack::effectNames)
    {
        const juce::String prefix(effect.prefix);
        std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
        const auto hasMix = [&]
        {
            for (auto* parameter : owner->getParameters())
                if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameter);
                    ranged != nullptr && ranged->paramID == prefix + "_mix")
                    return true;
            return false;
        }();
        // No Mix of its own: its output IS its effect, so there is no setting at which it adds nothing.
        if (!hasMix)
            continue;
        setParameter(*owner, "tape_active", 0.0f);
        setParameter(*owner, prefix + "_active", 1.0f);
        setParameter(*owner, prefix + "_mix", 0.0f);
        setParameter(*owner, prefix + "_dry_dot", 0.0f);
        setParameter(*owner, prefix + "_wet_dot", 100.0f);
        owner->prepareToPlay(sampleRate, blockSize);
        juce::AudioBuffer<float> buffer(2, blockSize);
        juce::MidiBuffer midi;
        std::vector<float> output(total, 0.0f);
        for (size_t at = 0; at + static_cast<size_t>(blockSize) <= total; at += static_cast<size_t>(blockSize))
        {
            for (int channel = 0; channel < 2; ++channel)
                std::copy_n(input.begin() + static_cast<long>(at), blockSize, buffer.getWritePointer(channel));
            owner->processBlock(buffer, midi);
            std::copy_n(buffer.getReadPointer(0), blockSize, output.begin() + static_cast<long>(at));
        }
        const auto leak = measure(output);
        std::cout << "  " << effect.name << " wet dot at Mix 0: " << leak << " against the input's "
                  << dryLevel << "\n";
        if (leak > dryLevel * .01)
            throw std::runtime_error(juce::String(effect.name).toStdString()
                                     + "'s Wet dot handed back the dry with its Mix at zero: "
                                     + std::to_string(leak) + " against the input's " + std::to_string(dryLevel));
    }
}

// The SONIC CELL at a loop point.
//
// A host looping says nothing about the audio: the samples go on arriving one after the last, and the card's
// output has to go on with them. The card watches the transport so it can forget what it has LEARNED at the
// top of a take -- a donor bank full of the last take is not what the next one should be reshaped by -- but it
// used to wipe the signal path at the same time: the input ring, the overlap-add tail already due to be
// played, the frame clock and the vocoder's phase. Measured, that cost forty decibels at the loop point and
// four tenths of a second to climb back, which is the "reload" heard at the top of every loop.
void verifyTheCellSurvivesALoop()
{
    constexpr double seconds = 6.0, loopAt = 3.0;
    const size_t total = static_cast<size_t>(sampleRate * seconds);
    std::vector<float> input(total, 0.0f);
    for (size_t i = 0; i < total; ++i)
    {
        const auto t = static_cast<double>(i) / sampleRate;
        for (const double hz : { 180.0, 270.0, 405.0, 610.0, 915.0 })
            input[i] += static_cast<float>(.11 * std::sin(6.283185307179586 * hz * t + hz));
    }

    std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    PlayHead playHead;
    owner->setPlayHead(&playHead);
    setParameter(*owner, "tape_active", 0.0f);
    setParameter(*owner, "cell_active", 1.0f);
    setParameter(*owner, "cell_mix", 100.0f);
    owner->prepareToPlay(sampleRate, blockSize);
    juce::AudioBuffer<float> buffer(2, blockSize);
    juce::MidiBuffer midi;
    std::vector<float> output(total, 0.0f);
    const auto loopPoint = static_cast<size_t>(sampleRate * loopAt);
    int64_t clock = 0;
    for (size_t at = 0; at + static_cast<size_t>(blockSize) <= total; at += static_cast<size_t>(blockSize))
    {
        if (at == loopPoint)
            clock = 0;                                   // the host goes back to the top
        playHead.set(120.0, static_cast<double>(clock) / sampleRate * 2.0);
        playHead.setSamples(clock);
        clock += blockSize;
        for (int channel = 0; channel < 2; ++channel)
            std::copy_n(input.begin() + static_cast<long>(at), blockSize, buffer.getWritePointer(channel));
        owner->processBlock(buffer, midi);
        std::copy_n(buffer.getReadPointer(0), blockSize, output.begin() + static_cast<long>(at));
    }
    owner->setPlayHead(nullptr);

    const auto level = [&](double from, double length)
    {
        const auto begin = static_cast<size_t>(sampleRate * from);
        const auto count = static_cast<size_t>(sampleRate * length);
        auto sum = 0.0;
        for (size_t i = begin; i < begin + count && i < output.size(); ++i)
            sum += static_cast<double>(output[i]) * output[i];
        return std::sqrt(sum / static_cast<double>(count));
    };
    const auto before = level(loopAt - .5, .4);
    // The card must not go quiet at the loop point. Half the level it was holding is already generous -- it
    // measured one hundredth before the fix, and about nine tenths after it.
    for (const double after : { 0.0, .05, .1, .2 })
    {
        const auto now = level(loopAt + after, .05);
        std::cout << "  cell at the loop point +" << after << " s: " << now << " against " << before << "\n";
        if (now < before * .5)
            throw std::runtime_error("The Sonic Cell fell silent at a loop point: " + std::to_string(now)
                                     + " against the " + std::to_string(before) + " it was holding");
    }
    // And no step larger than the material's own: a wipe of the overlap-add tail is heard as a click.
    const auto worst = [&](size_t from, size_t to)
    {
        auto step = 0.0f;
        for (size_t i = (from < 1 ? size_t { 1 } : from); i < to && i < output.size(); ++i)
            step = juce::jmax(step, std::abs(output[i] - output[i - 1]));
        return step;
    };
    const auto settled = worst(static_cast<size_t>(sampleRate * 2.0), static_cast<size_t>(sampleRate * 2.9));
    const auto crossing = worst(loopPoint - 2, loopPoint + static_cast<size_t>(sampleRate * .05));
    std::cout << "  cell largest step across the loop: " << crossing << " against " << settled << " settled\n";
    if (crossing > settled * 2.0f)
        throw std::runtime_error("The Sonic Cell clicked at a loop point: a step of " + std::to_string(crossing)
                                 + " against the " + std::to_string(settled) + " it makes while settled");
}

int main()
{
    try
    {
        juce::ScopedJuceInitialiser_GUI runtime;
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        PlayHead playHead;
        processor->setPlayHead(&playHead);
        setParameter(*processor, "tape_active", 0.0f);
        setParameter(*processor, "tremolo_active", 1.0f);
        setParameter(*processor, "tremolo_depth", 100.0f);
        setParameter(*processor, "tremolo_note", 4.0f);
        processor->prepareToPlay(sampleRate, blockSize);
        verifyPhase(*processor, playHead, 90.0, 0.25, 1.0);
        setParameter(*processor, "tremolo_timing", 1.0f);
        verifyPhase(*processor, playHead, 137.0, 4.25, 2.0 / 3.0);
        verifyDelayTiming(*processor, playHead, 96.0, 0, .50);
        verifyDelayTiming(*processor, playHead, 135.0, 2, .75);
        verifyDelaySides(*processor, playHead);
        verifyReverseTiming(*processor, playHead, false);
        verifyReverseTiming(*processor, playHead, true);
        verifyLfoPosition(playHead);
        verifyRouteCopy();
        for (int engine = 0; engine < 4; ++engine)
            verifyStretch(playHead, engine);
        processor->setPlayHead(nullptr);
        verifyResamplerMachine();
        verifyResamplerCharacter();
        verifyConvolution();
        verifyConvolutionInRack();
        verifyConvolutionChangedWhilePlaying();
        verifyShape(playHead);
        verifyStepGrid();
        verifyResonator();
        verifyVocoder();
        verifyPitchShifter();
        verifyDestructor();
        verifyTonewheel();
        verifySlurry();
        verifyWetDotsCarryNoDry();
        verifyTheCellSurvivesALoop();
        std::cout << "Host BPM, PPQ, LFO meter/seek, Tremolo, Delay, Reverse timing, Stretch, Resampler, Convolution, Resonator, Vocoder, Pitch, Destructor, Tonewheel and Slurry passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
