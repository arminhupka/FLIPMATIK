#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Effects.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>

namespace rack
{
struct TonewheelControls
{
    float lowGainDb = 0, lowHz = 100;                   // low shelf
    float mid1GainDb = 0, mid1Hz = 400, mid1Q = 1;      // first peak
    float mid2GainDb = 0, mid2Hz = 2500, mid2Q = 1;     // second peak
    float highGainDb = 0, highHz = 8000;                // high shelf
    float outputDb = 0;
};

// A four-band equaliser: a low shelf, two peaking bands and a high shelf (RBJ biquads), each with +-15 dB of gain.
// The knobs are smoothed and the coefficients refreshed every sixteen samples, so sweeping a band does not zip.
class Tonewheel
{
public:
    void prepare(double rate, TonewheelControls controls)
    {
        sampleRate = rate;
        for (auto& channel : channels)
            for (auto& band : channel)
                band = {};
        const auto set = [&](auto& value, float target) { initialise(value, rate, target, .03); };
        set(lowGain, controls.lowGainDb);   set(lowHz, controls.lowHz);
        set(mid1Gain, controls.mid1GainDb); set(mid1Hz, controls.mid1Hz); set(mid1Q, controls.mid1Q);
        set(mid2Gain, controls.mid2GainDb); set(mid2Hz, controls.mid2Hz); set(mid2Q, controls.mid2Q);
        set(highGain, controls.highGainDb); set(highHz, controls.highHz);
        set(output, controls.outputDb);
        counter = 0;
        refresh();
    }

    void setTargets(TonewheelControls controls)
    {
        lowGain.setTargetValue(controls.lowGainDb);   lowHz.setTargetValue(controls.lowHz);
        mid1Gain.setTargetValue(controls.mid1GainDb); mid1Hz.setTargetValue(controls.mid1Hz);
        mid1Q.setTargetValue(controls.mid1Q);
        mid2Gain.setTargetValue(controls.mid2GainDb); mid2Hz.setTargetValue(controls.mid2Hz);
        mid2Q.setTargetValue(controls.mid2Q);
        highGain.setTargetValue(controls.highGainDb); highHz.setTargetValue(controls.highHz);
        output.setTargetValue(controls.outputDb);
    }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        if ((counter++ & 15) == 0)
            refresh();
        else
            skip();
        const auto trim = juce::Decibels::decibelsToGain(outputDbNow);
        for (int c = 0; c < juce::jlimit(1, 2, channelCount); ++c)
        {
            const auto index = static_cast<size_t>(c);
            const auto input = samples[index];
            auto signal = static_cast<double>(input);
            for (size_t b = 0; b < bands.size(); ++b)
                signal = run(channels[index][b], bands[b], signal);
            auto out = static_cast<float>(signal) * trim;
            if (!std::isfinite(out))
            {
                for (auto& band : channels[index])
                    band = {};
                out = input;
            }
            samples[index] = std::lerp(input, std::clamp(out, -4.0f, 4.0f), wet);
        }
    }

    // The gain in dB the four bands together give at `hertz` (the Output trim is left out): the curve the editor draws.
    static double responseDb(const TonewheelControls& c, double hertz, double rate = 48000.0)
    {
        const auto w = juce::MathConstants<double>::twoPi * hertz / rate;
        const std::complex<double> z1(std::cos(-w), std::sin(-w)), z2(std::cos(-2 * w), std::sin(-2 * w));
        const std::array bands {
            design(rate, -1, c.lowHz, c.lowGainDb, 1), design(rate, 0, c.mid1Hz, c.mid1GainDb, c.mid1Q),
            design(rate, 0, c.mid2Hz, c.mid2GainDb, c.mid2Q), design(rate, 1, c.highHz, c.highGainDb, 1) };
        auto total = 0.0;
        for (const auto& k : bands)
            total += 20 * std::log10(std::abs(k.b0 + k.b1 * z1 + k.b2 * z2) / std::abs(1.0 + k.a1 * z1 + k.a2 * z2));
        return total;
    }

private:
    struct Coefficients { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; };
    struct State { double z1 = 0, z2 = 0; };

    static double run(State& s, const Coefficients& k, double x)
    {
        const auto y = k.b0 * x + s.z1;
        s.z1 = k.b1 * x - k.a1 * y + s.z2;
        s.z2 = k.b2 * x - k.a2 * y;
        return y;
    }

    // RBJ cookbook. `shelf` -1 low shelf, +1 high shelf, 0 peaking.
    static Coefficients design(double sampleRate, int shelf, double hertz, double gainDb, double q)
    {
        if (std::abs(gainDb) < 1e-3)
            return {};
        const auto pi = juce::MathConstants<double>::pi;
        const auto a = std::pow(10.0, gainDb / 40.0);
        const auto w = 2 * pi * std::clamp(hertz, 20.0, sampleRate * .45) / sampleRate;
        const auto cosw = std::cos(w), sinw = std::sin(w);
        double b0, b1, b2, a0, a1, a2;
        if (shelf == 0)
        {
            const auto alpha = sinw / (2 * std::max(.1, q));
            b0 = 1 + alpha * a; b1 = -2 * cosw; b2 = 1 - alpha * a;
            a0 = 1 + alpha / a; a1 = -2 * cosw; a2 = 1 - alpha / a;
        }
        else
        {
            const auto beta = 2 * std::sqrt(a) * sinw / std::sqrt(2.0);   // shelf slope of 1
            if (shelf < 0)
            {
                b0 = a * ((a + 1) - (a - 1) * cosw + beta); b1 = 2 * a * ((a - 1) - (a + 1) * cosw);
                b2 = a * ((a + 1) - (a - 1) * cosw - beta);
                a0 = (a + 1) + (a - 1) * cosw + beta; a1 = -2 * ((a - 1) + (a + 1) * cosw);
                a2 = (a + 1) + (a - 1) * cosw - beta;
            }
            else
            {
                b0 = a * ((a + 1) + (a - 1) * cosw + beta); b1 = -2 * a * ((a - 1) + (a + 1) * cosw);
                b2 = a * ((a + 1) + (a - 1) * cosw - beta);
                a0 = (a + 1) - (a - 1) * cosw + beta; a1 = 2 * ((a - 1) - (a + 1) * cosw);
                a2 = (a + 1) - (a - 1) * cosw - beta;
            }
        }
        return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
    }

    // Advances every smoother by the sixteen samples since the last refresh (a block step, not a per-sample one).
    void refresh()
    {
        const auto step = [](auto& value) { return value.skip(16); };
        bands[0] = design(sampleRate, -1, step(lowHz), step(lowGain), 1);
        bands[1] = design(sampleRate, 0, step(mid1Hz), step(mid1Gain), step(mid1Q));
        bands[2] = design(sampleRate, 0, step(mid2Hz), step(mid2Gain), step(mid2Q));
        bands[3] = design(sampleRate, 1, step(highHz), step(highGain), 1);
        outputDbNow = step(output);
    }
    void skip() {}

    double sampleRate = 48000;
    juce::SmoothedValue<float> lowGain, lowHz, mid1Gain, mid1Hz, mid1Q, mid2Gain, mid2Hz, mid2Q, highGain, highHz, output;
    std::array<Coefficients, 4> bands {};
    std::array<std::array<State, 4>, 2> channels {};
    float outputDbNow = 0;
    unsigned counter = 0;
};
}
