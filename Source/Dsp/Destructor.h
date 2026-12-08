#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Effects.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace rack
{
enum class DestructorMode { hard, diode, fuzz, fold, rectify };

struct DestructorControls
{
    int mode = 0;          // DestructorMode
    float drive = .5f;     // 0..1, up to 40 dB of gain into the shaper
    float tone = .5f;      // 0 dark, .5 flat, 1 bright
    float levelDb = 0;     // output trim
    float mix = 1.0f;      // 0..1
    float bias = 0;        // -1..1, pushes the signal off centre so the shaper clips one side harder
    float tightHz = 60;    // low cut before the shaper, so bass does not choke it
    float gateDb = -80;    // noise gate before the shaper; -80 is off
};

// A distortion with five characters of its own, separate from Saturation's soft curves and RAT pedal:
//   Hard      a hard clip, bright and hollow
//   Diode     two diodes with different knees: asymmetric, even harmonics
//   Fuzz      two cascaded stages and a gate, spitty and thick
//   Fold      a wavefolder: past full scale the wave folds back on itself, metallic overtones
//   Rectify   a half-and-full-wave rectifier that blends an octave up under the original
// The shaper runs at four times the sample rate behind short linear-phase half-band filters, and the memoryless
// curves (Hard, Diode and Fold) are also antiderivative antialiased (Parker, Zavalishin and Le Bivic), so their
// harmonics fold back into the audio band far less than a plain clipper's would. The filters delay the card by about
// sixteen and a half samples, which the dry path of Mix follows.
class Destructor
{
public:
    // What the half-band filters cost, in samples. The card's own Mix already waits this long (see `dryLine`
    // below); the rack needs the same number so the dry it subtracts to recover the Wet dot is the dry this
    // card actually produced, and not the one that arrived.
    static constexpr double latencySamples() { return 16.5; }

    void prepare(double rate, DestructorControls controls)
    {
        sampleRate = rate;
        channels = {};
        for (auto& channel : channels)
            channel.reset();
        gateEnvelope = {};
        gateGain = {};
        dryLine = {};
        dryWrite = 0;
        attack = coefficient(.001);
        release = coefficient(.08);
        postCoefficient = coefficient(1.0 / (juce::MathConstants<double>::twoPi * 9500.0));
        blockCoefficient = coefficient(1.0 / (juce::MathConstants<double>::twoPi * 20.0));
        toneCoefficient = coefficient(1.0 / (juce::MathConstants<double>::twoPi * 1200.0));
        initialise(drive, rate, driveGain(controls.drive), .02);
        initialise(level, rate, juce::Decibels::decibelsToGain(controls.levelDb), .02);
        initialise(mix, rate, controls.mix, .02);
        initialise(bias, rate, controls.bias, .02);
        initialise(tone, rate, controls.tone, .02);
        initialise(tight, rate, tightCoefficient(controls.tightHz), .02);
        setTargets(controls);
        mode = juce::jlimit(0, 4, controls.mode);
    }

    void setTargets(DestructorControls controls)
    {
        mode = juce::jlimit(0, 4, controls.mode);
        drive.setTargetValue(driveGain(controls.drive));
        level.setTargetValue(juce::Decibels::decibelsToGain(controls.levelDb));
        mix.setTargetValue(controls.mix);
        bias.setTargetValue(controls.bias);
        tone.setTargetValue(controls.tone);
        tight.setTargetValue(tightCoefficient(controls.tightHz));
        gateThreshold = controls.gateDb <= -79.5f ? 0.0f : juce::Decibels::decibelsToGain(controls.gateDb);
    }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto gain = drive.getNextValue();
        const auto trim = level.getNextValue();
        const auto amount = mix.getNextValue();
        const auto offset = bias.getNextValue() * .9f;
        const auto balance = (tone.getNextValue() - .5f) * 2.0f;
        const auto highPass = tight.getNextValue();

        const auto delayed = dryWrite;
        dryWrite = (dryWrite + 1) & dryMask;
        for (int c = 0; c < juce::jlimit(1, 2, channelCount); ++c)
        {
            const auto index = static_cast<size_t>(c);
            auto& state = channels[index];
            const auto input = samples[index];
            dryLine[index][static_cast<size_t>(delayed)] = input;
            // The dry path waits as long as the shaper's filters do, 16.5 samples.
            const auto early = dryLine[index][static_cast<size_t>((delayed - 16) & dryMask)];
            const auto late = dryLine[index][static_cast<size_t>((delayed - 17) & dryMask)];
            const auto dry = .5f * (early + late);
            if (wet <= 0.0f || amount <= 0.0f)
            {
                // Idle: keep the filters' history current and pass the (delayed) input.
                runIdle(state, input);
                samples[index] = std::lerp(input, dry, wet);
                continue;
            }

            // Low cut, so the lows do not choke the shaper, and the gate that quiets the hiss between notes.
            state.lowCut += highPass * (input - state.lowCut);
            auto signal = input - state.lowCut;
            if (gateThreshold > 0.0f)
            {
                const auto magnitude = std::abs(input);
                const auto follow = magnitude > gateEnvelope[index] ? attack : release;
                gateEnvelope[index] += follow * (magnitude - gateEnvelope[index]);
                const auto open = juce::jlimit(0.0f, 1.0f, (gateEnvelope[index] - gateThreshold) / (gateThreshold + 1e-6f));
                gateGain[index] += .01f * (open - gateGain[index]);
                signal *= gateGain[index];
            }
            else
                gateGain[index] = 1.0f;

            const auto shaped = shape(state, signal * gain, offset);

            // Remove the DC an asymmetric curve leaves, take the fizz off the top and tilt the tone.
            state.blocker += blockCoefficient * (shaped - state.blocker);
            auto out = shaped - state.blocker;
            state.post += postCoefficient * (out - state.post);
            state.tilt += toneCoefficient * (state.post - state.tilt);
            const auto lows = state.tilt, highs = state.post - state.tilt;
            const auto lean = balance * .9f;
            out = lows * std::exp(-lean) + highs * std::exp(lean);
            out *= trim * modeLevel();
            if (!std::isfinite(out))
                out = 0.0f;
            out = std::clamp(out, -4.0f, 4.0f);
            samples[index] = std::lerp(input, std::lerp(dry, out, amount), wet);
        }
    }

private:
    // A short linear-phase half-band filter: 23 taps, every second one zero. Used to go up by two (the zero-stuffed
    // signal's gain is made up) and down by two.
    struct Halfband
    {
        static constexpr int taps = 23;

        static const std::array<float, taps>& coefficients()
        {
            static const auto table = []
            {
                std::array<float, taps> h {};
                constexpr int middle = taps / 2;
                for (int n = 0; n < taps; ++n)
                {
                    const auto k = n - middle;
                    const auto sinc = k == 0 ? .5 : std::sin(juce::MathConstants<double>::pi * k / 2.0) / (juce::MathConstants<double>::pi * k);
                    const auto x = static_cast<double>(n) / (taps - 1);
                    const auto window = .42 - .5 * std::cos(2 * juce::MathConstants<double>::pi * x)
                                        + .08 * std::cos(4 * juce::MathConstants<double>::pi * x);
                    h[static_cast<size_t>(n)] = static_cast<float>(sinc * window);
                }
                return h;
            }();
            return table;
        }

        void reset()
        {
            history.fill(0.0f);
            position = 0;
        }

        void push(float value)
        {
            position = (position + 1) % taps;
            history[static_cast<size_t>(position)] = value;
        }

        float filter() const
        {
            const auto& h = coefficients();
            auto total = 0.0f;
            for (int n = 0; n < taps; ++n)
            {
                if (h[static_cast<size_t>(n)] == 0.0f)
                    continue;
                total += h[static_cast<size_t>(n)] * history[static_cast<size_t>((position - n + taps) % taps)];
            }
            return total;
        }

        std::array<float, taps> history {};
        int position = 0;
    };

    // Everything one channel keeps between samples.
    struct Channel
    {
        Halfband up1, up2, down1, down2;
        float lowCut = 0, blocker = 0, post = 0, tilt = 0;
        // Antiderivative antialiasing keeps the last input of each curve at the high rate.
        float lastHard = 0, lastDiode = 0, lastFold = 0;
        float fuzzLow = 0;

        void reset()
        {
            for (auto* band : { &up1, &up2, &down1, &down2 })
                band->reset();
            lowCut = blocker = post = tilt = lastHard = lastDiode = lastFold = fuzzLow = 0.0f;
        }
    };

    static constexpr int dryMask = 31;

    void runIdle(Channel& state, float input)
    {
        state.lowCut += tight.getCurrentValue() * (input - state.lowCut);
    }

    // The loudness each character comes out at, evened out so switching modes does not jump.
    float modeLevel() const
    {
        constexpr std::array<float, 5> levels { .55f, .75f, .5f, .7f, .8f };
        return levels[static_cast<size_t>(juce::jlimit(0, 4, mode))];
    }

    float coefficient(double seconds) const { return static_cast<float>(1.0 - std::exp(-1.0 / (sampleRate * juce::jmax(1e-6, seconds)))); }
    float tightCoefficient(float hertz) const
    {
        return static_cast<float>(1.0 - std::exp(-juce::MathConstants<double>::twoPi * juce::jlimit(10.0f, 800.0f, hertz) / sampleRate));
    }
    static float driveGain(float amount) { return juce::Decibels::decibelsToGain(juce::jlimit(0.0f, 1.0f, amount) * 40.0f); }

    // Runs `signal` through the shaper at four times the rate: up two stages, shape, down two stages.
    float shape(Channel& c, float signal, float offset)
    {
        // Two high-rate pairs per input sample: the first stage makes two samples, the second makes two from each.
        std::array<float, 2> halves {};
        c.up1.push(2.0f * signal);
        const std::array<float, 2> twice { c.up1.filter(), (c.up1.push(0.0f), c.up1.filter()) };
        for (int h = 0; h < 2; ++h)
        {
            c.up2.push(2.0f * twice[static_cast<size_t>(h)]);
            const auto first = c.up2.filter();
            c.up2.push(0.0f);
            const auto second = c.up2.filter();
            c.down2.push(curve(c, first, offset));
            c.down2.push(curve(c, second, offset));
            halves[static_cast<size_t>(h)] = c.down2.filter();
        }
        c.down1.push(halves[0]);
        c.down1.push(halves[1]);
        return c.down1.filter();
    }

    // The antiderivative of a curve between two samples, divided by their distance: the average value of the curve
    // as the input travelled from the last sample to this one, which is what a continuous signal would have had.
    template <typename Curve, typename Antiderivative>
    static float averaged(float x, float& last, Curve curveAt, Antiderivative integral)
    {
        const auto step = x - last;
        const auto result = std::abs(step) < 1e-4f ? curveAt(.5f * (x + last)) : (integral(x) - integral(last)) / step;
        last = x;
        return std::isfinite(result) ? result : curveAt(x);
    }

    float curve(Channel& c, float x, float offset)
    {
        const auto u = x + offset;
        switch (static_cast<DestructorMode>(mode))
        {
            case DestructorMode::hard:
                return averaged(u, c.lastHard, [](float v) { return std::clamp(v, -1.0f, 1.0f); },
                                [](float v) { return std::abs(v) <= 1.0f ? .5f * v * v : std::abs(v) - .5f; });
            case DestructorMode::diode:
            {
                // Forward knee soft, reverse knee harder: a silicon pair against a germanium one.
                constexpr float reverse = 2.2f, shift = .3f;
                return averaged(u + shift, c.lastDiode,
                                [](float v) { return v >= 0 ? 1.0f - std::exp(-v) : std::exp(reverse * v) - 1.0f; },
                                [](float v) { return v >= 0 ? v + std::exp(-v) - 1.0f : std::exp(reverse * v) / reverse - v - 1.0f / reverse; });
            }
            case DestructorMode::fuzz:
            {
                // A big, slightly lopsided first stage into a harder second one, with the lows thinned between them
                // the way a fuzz's coupling capacitors do.
                const auto first = std::tanh(3.0f * u);
                c.fuzzLow += .02f * (first - c.fuzzLow);
                const auto second = first - c.fuzzLow;
                return std::tanh(4.0f * second + .3f * second * second);
            }
            case DestructorMode::fold:
            {
                const auto fold = [](float v) { return std::sin(v); };
                return averaged(u, c.lastFold, fold, [](float v) { return -std::cos(v); });
            }
            case DestructorMode::rectify:
            {
                const auto saturated = std::tanh(1.5f * u);
                return .55f * saturated + 1.0f * std::abs(saturated) - .5f;
            }
        }
        return u;
    }

    std::array<Channel, 2> channels;
    std::array<float, 2> gateEnvelope {}, gateGain {};
    std::array<std::array<float, 32>, 2> dryLine {};
    int dryWrite = 0;
    juce::SmoothedValue<float> drive, level, mix, bias, tone, tight;
    double sampleRate = 44100;
    float attack = .02f, release = .0003f, postCoefficient = .5f, blockCoefficient = .001f, toneCoefficient = .15f;
    float gateThreshold = 0;
    int mode = 0;
};
}
