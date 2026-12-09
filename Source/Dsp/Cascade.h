#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <cmath>

// Butterworth cascades in double precision, for the two cards that run a nonlinearity inside an oversampled
// loop. Small on purpose: a prewarped biquad and a cascade of up to four of them, with two channels of state,
// designed outside the callback and never reallocated.
//
// Why these and not a linear-phase halfband: a halfband steep enough to reconstruct to 20 kHz costs tens of
// samples of latency in each direction, and both cards would then have to be wired into the rack's latency
// compensation and have their own dry branches delayed. These are minimum phase, so they add phase rotation
// and no delay, and the price is paid instead by bounding the bands the nonlinearity is allowed to see. That
// bound is measured against a high-rate reference in each card's tests rather than assumed.

namespace rack
{
struct CascadeSection
{
    void design(double cutoff, double rate, double q, bool highPass)
    {
        const auto k = std::tan(juce::MathConstants<double>::pi
                                * juce::jlimit(1.0, rate * .49, cutoff) / rate);
        const auto kk = k * k;
        const auto norm = 1.0 / (1.0 + k / q + kk);
        b0 = (highPass ? 1.0 : kk) * norm;
        b1 = (highPass ? -2.0 : 2.0) * b0;
        b2 = b0;
        a1 = 2.0 * (kk - 1.0) * norm;
        a2 = (1.0 - k / q + kk) * norm;
    }

    double process(double x, size_t channel)
    {
        auto& s = z[channel];
        const auto y = x * b0 + s[0];
        s[0] = x * b1 + s[1] - y * a1;
        s[1] = x * b2 - y * a2;
        return y;
    }

    void reset() { for (auto& s : z) s = { 0.0, 0.0 }; }

    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    std::array<std::array<double, 2>, 2> z {};
};

// An even-order Butterworth, built from the pole-pair Q values 1/(2 sin((2k+1) pi / (4N))). Order 2 gives the
// familiar 0.707; order 4 gives 0.541 and 1.307.
struct Cascade
{
    void design(int order, double cutoff, double rate, bool highPass = false)
    {
        count = juce::jlimit(1, 4, (juce::jmax(2, order) + 1) / 2);
        for (int k = 0; k < count; ++k)
        {
            const auto angle = (2.0 * k + 1.0) * juce::MathConstants<double>::pi / (4.0 * count);
            sections[static_cast<size_t>(k)].design(cutoff, rate, 1.0 / (2.0 * std::sin(angle)), highPass);
        }
        reset();
    }

    // A Linkwitz-Riley fourth order: two second-order Butterworths in series, both at q = 1/sqrt(2). This is
    // NOT the same as a fourth-order Butterworth (whose pole pairs sit at .541 and 1.307), and the difference
    // matters for a crossover: a low and a high half built this way sum to a flat magnitude, which is what a
    // band split needs and what an order-4 Butterworth pair does not give.
    void designCrossover(double cutoff, double rate, bool highPass)
    {
        count = 2;
        for (int k = 0; k < 2; ++k)
            sections[static_cast<size_t>(k)].design(cutoff, rate, 0.7071067811865476, highPass);
        reset();
    }

    double process(double x, size_t channel)
    {
        for (int k = 0; k < count; ++k)
            x = sections[static_cast<size_t>(k)].process(x, channel);
        return x;
    }

    void reset() { for (auto& section : sections) section.reset(); }

    std::array<CascadeSection, 4> sections {};
    int count = 1;
};
}   // namespace rack
