#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <array>
#include <cmath>

// The rack's monophonic pitch tracker, shared by every card that wants to know what note is playing: Pigment's
// Material body tunes itself to it, and PARADOX follows it when its pitch mode is Follow.
namespace rack
{
// The signal is lowpassed and decimated to a sixteenth of the sample rate -- a one-pole at 1.2 kHz and then the
// mean of sixteen samples, whose nulls land exactly on the multiples of the decimated rate, so the decimation is
// anti-aliased for nothing. Over the last fifty milliseconds it runs YIN's cumulative mean normalised difference,
// which is an autocorrelation written so that twice the period reads as a worse match rather than an equally good
// one, and takes the FIRST lag that matches well: the first is the fundamental and a later one is a multiple of
// it. Anything that is not a note -- a drum, noise, a chord -- matches nothing well, so it reports no pitch and
// the body keeps the picture's own ladder, which is the right answer for percussion.
struct PitchFollower
{
    static constexpr int decimation = 16;
    static constexpr int window = 150;      // samples of the decimated signal: about 50 ms at 3 kHz
    static constexpr int shortestLag = 4;   // the highest note it will report
    static constexpr int longestLag = 75;   // the lowest
    static constexpr int capacity = window + longestLag;
    static constexpr int hop = 48;          // a fresh reading every sixteen milliseconds
    static constexpr double threshold = .16;

    void prepare(double rate)
    {
        decimatedRate = juce::jmax(1.0, rate) / decimation;
        history.fill(0.0f);
        write = 0;
        filled = 0;
        sinceHop = 0;
        lowpass = 0;
        boxcar = 0;
        inBox = 0;
        hertz = 0;
        strength = 0;
        pole = static_cast<float>(1.0 - std::exp(-juce::MathConstants<double>::twoPi * 1200.0 / juce::jmax(1.0, rate)));
    }

    // One input sample in. Costs three operations; the search itself runs once every `hop` decimated samples.
    void push(float x)
    {
        lowpass += (x - lowpass) * pole;
        boxcar += lowpass;
        if (++inBox < decimation)
            return;
        history[static_cast<size_t>(write)] = boxcar / static_cast<float>(decimation);
        boxcar = 0;
        inBox = 0;
        write = (write + 1) % capacity;
        if (filled < capacity)
            ++filled;
        if (++sinceHop < hop)
            return;
        sinceHop = 0;
        if (filled >= capacity)
            estimate();
    }

    // The note playing, in hertz, and how sure of it the follower is (0 to 1). A reading is held through the gaps
    // between notes and fades rather than dropping out, so the body glides between notes instead of snapping back
    // to the picture's ladder in every pause.
    float pitch() const { return hertz; }
    float confidence() const { return strength; }

private:
    // The i-th oldest sample held. `write` is where the next one goes, which is also the oldest one there is.
    float at(int i) const { return history[static_cast<size_t>((write + i) % capacity)]; }

    void estimate()
    {
        double energy = 0;
        for (int j = 0; j < window; ++j)
            energy += static_cast<double>(at(j)) * at(j);
        if (energy < 1.0e-8 * window)
        {
            // Silence says nothing about the note. Let the last reading fade instead of reporting a wrong one.
            strength *= .5f;
            return;
        }

        std::array<double, longestLag + 1> raw {}, normalised {};
        double running = 0;
        for (int lag = 1; lag <= longestLag; ++lag)
        {
            double total = 0;
            for (int j = 0; j < window; ++j)
            {
                const auto difference = static_cast<double>(at(j)) - static_cast<double>(at(j + lag));
                total += difference * difference;
            }
            raw[static_cast<size_t>(lag)] = total;
            running += total;
            normalised[static_cast<size_t>(lag)] = total * static_cast<double>(lag) / juce::jmax(1.0e-18, running);
        }

        // The first lag that matches well, carried forward to the bottom of its own dip. Taking the global
        // minimum instead is what makes a tracker jump an octave down on a strong second harmonic.
        auto chosen = -1;
        for (int lag = shortestLag; lag <= longestLag; ++lag)
            if (normalised[static_cast<size_t>(lag)] < threshold)
            {
                chosen = lag;
                while (chosen + 1 <= longestLag
                       && normalised[static_cast<size_t>(chosen + 1)] < normalised[static_cast<size_t>(chosen)])
                    ++chosen;
                break;
            }
        if (chosen < 0)
        {
            // Nothing in it was periodic: a drum, a chord, noise. Let go of the last note rather than hold it.
            strength *= .6f;
            return;
        }

        // Sub-sample period, from a parabola through the raw difference at the chosen lag and its neighbours.
        auto period = static_cast<double>(chosen);
        if (chosen > 1 && chosen < longestLag)
        {
            const auto a = raw[static_cast<size_t>(chosen - 1)], b = raw[static_cast<size_t>(chosen)],
                       c = raw[static_cast<size_t>(chosen + 1)];
            if (const auto curve = a + c - 2.0 * b; curve > 0)
                period += juce::jlimit(-.5, .5, .5 * (a - c) / curve);
        }
        const auto reading = static_cast<float>(decimatedRate / juce::jmax(1.0, period));
        const auto sure = static_cast<float>(juce::jlimit(0.0, 1.0, 1.0 - normalised[static_cast<size_t>(chosen)]));
        // A note arrives at once and a wrong reading should not: the pitch jumps to a confident reading and the
        // confidence itself rises over a few readings, so one stray frame cannot retune the whole body.
        hertz = hertz > 20.0f && std::abs(std::log2(reading / hertz)) < .08f ? hertz + (reading - hertz) * .4f : reading;
        strength += (sure - strength) * .5f;
    }

    std::array<float, capacity> history {};
    double decimatedRate = 3000;
    float lowpass = 0, boxcar = 0, pole = .1f, hertz = 0, strength = 0;
    int write = 0, filled = 0, sinceHop = 0, inBox = 0;
};
}
