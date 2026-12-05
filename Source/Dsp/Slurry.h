#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Effects.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>

namespace rack
{
enum class SlurryType { lowpass12, lowpass24, highpass, bandpass, notch };

struct SlurryControls
{
    int type = 0;           // SlurryType
    float cutoffHz = 1000;  // 20..20000
    float resonance = .3f;  // 0..1 (Q from .7 to 20)
    float drive = 0;        // 0..1, saturation ahead of the filter
    float mix = 1;          // 0..1
};

// A resonant filter with five shapes (12 and 24 dB low pass, high pass, band pass and notch): a zero-delay-feedback
// state-variable filter that stays stable when it is swept fast and at full resonance. Drive saturates the signal on
// its way in, so a driven filter squeals and thickens instead of just getting louder. The cutoff is smoothed in
// octaves, so a sweep is even.
class Slurry
{
public:
    void prepare(double rate, SlurryControls controls)
    {
        sampleRate = rate;
        for (auto& channel : channels)
            channel = {};
        initialise(octave, rate, toOctave(controls.cutoffHz), .02);
        initialise(resonance, rate, controls.resonance, .02);
        initialise(drive, rate, controls.drive, .02);
        initialise(mix, rate, controls.mix, .02);
        setTargets(controls);
    }

    void setTargets(SlurryControls controls)
    {
        type = juce::jlimit(0, 4, controls.type);
        octave.setTargetValue(toOctave(controls.cutoffHz));
        resonance.setTargetValue(controls.resonance);
        drive.setTargetValue(controls.drive);
        mix.setTargetValue(controls.mix);
    }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto hertz = std::min(20.0 * std::exp2(static_cast<double>(octave.getNextValue())), sampleRate * .45);
        const auto q = juce::jlimit(0.0f, 1.0f, resonance.getNextValue());
        const auto k = resonanceDamping(q);
        const auto amount = drive.getNextValue();
        const auto blend = mix.getNextValue();
        const auto g = std::tan(juce::MathConstants<double>::pi * hertz / sampleRate);
        const auto gain = 1.0 + 9.0 * amount;
        for (int c = 0; c < juce::jlimit(1, 2, channelCount); ++c)
        {
            const auto index = static_cast<size_t>(c);
            auto& state = channels[index];
            const auto input = samples[index];
            auto x = static_cast<double>(input);
            if (amount > .001f)
                x = std::tanh(x * gain) / gain;
            double out;
            switch (static_cast<SlurryType>(type))
            {
                case SlurryType::lowpass12: out = tick(state.first, x, g, k).lp; break;
                case SlurryType::lowpass24:
                {
                    // The first stage is a plain Butterworth, the second carries the resonance.
                    const auto first = tick(state.first, x, g, 1.4142).lp;
                    out = tick(state.second, first, g, k).lp;
                    break;
                }
                case SlurryType::highpass: out = tick(state.first, x, g, k).hp; break;
                case SlurryType::bandpass: out = tick(state.first, x, g, k).bp * k; break;
                default: out = x - k * tick(state.first, x, g, k).bp; break;
            }
            if (!std::isfinite(out))
            {
                state = {};
                out = 0;
            }
            // A soft knee past +-2 keeps a screaming resonance from running away.
            if (std::abs(out) > 2.0)
                out = std::copysign(2.0 + std::tanh(std::abs(out) - 2.0), out);
            samples[index] = std::lerp(input, std::lerp(input, static_cast<float>(out), blend), wet);
        }
    }

    // The gain in dB the filter gives at `hertz` (Drive and Mix are left out): the curve the editor draws. It is the
    // analogue prototype seen through the same frequency warping as the filter itself, so it matches what is heard.
    static double responseDb(const SlurryControls& c, double hertz, double rate = 48000.0)
    {
        const auto cutoff = std::min(20.0 * std::exp2(static_cast<double>(toOctave(c.cutoffHz))), rate * .45);
        const auto x = std::tan(juce::MathConstants<double>::pi * std::min(hertz, rate * .499) / rate)
                     / std::tan(juce::MathConstants<double>::pi * cutoff / rate);
        const auto k = resonanceDamping(c.resonance);
        const auto stage = [x](double damping, int shape)
        {
            const std::complex<double> low(1 - x * x, 0), band(0, damping * x);
            const auto denominator = low + band;
            switch (shape)
            {
                case 0: return std::complex<double>(1, 0) / denominator;       // low pass
                case 1: return std::complex<double>(-x * x, 0) / denominator;   // high pass
                case 2: return band / denominator;                              // band pass (peak gain 1)
                default: return low / denominator;                              // notch
            }
        };
        std::complex<double> response;
        switch (static_cast<SlurryType>(juce::jlimit(0, 4, c.type)))
        {
            case SlurryType::lowpass12: response = stage(k, 0); break;
            case SlurryType::lowpass24: response = stage(1.4142, 0) * stage(k, 0); break;
            case SlurryType::highpass: response = stage(k, 1); break;
            case SlurryType::bandpass: response = stage(k, 2); break;
            default: response = stage(k, 3); break;
        }
        return 20 * std::log10(std::max(std::abs(response), 1e-6));
    }

private:
    static double resonanceDamping(float resonance)
    {
        return 1.4142 * std::pow(.05 / 1.4142, static_cast<double>(juce::jlimit(0.0f, 1.0f, resonance)));
    }

    struct Output { double lp, bp, hp; };
    struct Stage { double ic1 = 0, ic2 = 0; };
    struct Channel
    {
        Stage first, second;
    };

    static Output tick(Stage& s, double x, double g, double k)
    {
        const auto a1 = 1.0 / (1.0 + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const auto v3 = x - s.ic2;
        const auto v1 = a1 * s.ic1 + a2 * v3;
        const auto v2 = s.ic2 + a2 * s.ic1 + a3 * v3;
        s.ic1 = 2 * v1 - s.ic1;
        s.ic2 = 2 * v2 - s.ic2;
        return { v2, v1, x - k * v1 - v2 };
    }

    static float toOctave(float hertz) { return std::log2(juce::jlimit(20.0f, 20000.0f, hertz) / 20.0f); }

    double sampleRate = 48000;
    int type = 0;
    juce::SmoothedValue<float> octave, resonance, drive, mix;
    std::array<Channel, 2> channels {};
};
}
