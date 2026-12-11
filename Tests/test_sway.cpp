// Sway: where the sound sits and how far it spreads.
//
// The card is small enough that every one of its claims can be checked exactly, so they are. Left alone it is
// not there at all; at the bottom of Width it is mono; at the top the sides are twice as far apart; a sweep
// across the field keeps its weight; and whatever Width does above the Anchor, below it the sound stays in the
// middle -- which is the one thing that stops a widened mix falling apart on a system that sums.
#include <juce_audio_processors/juce_audio_processors.h>

#include "Sway.h"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
constexpr double sampleRate = 48000.0;

void check(bool ok, const std::string& complaint)
{
    if (!ok)
        throw std::runtime_error(complaint);
}

struct Measured
{
    double left = 0, right = 0, mid = 0, side = 0;
};

// Runs a stereo tone through the card and reports what came out, in RMS.
Measured run(rack::SwayControls controls, double hertz, float leftGain, float rightGain, int samples = 24000)
{
    rack::Sway card;
    card.prepare(sampleRate, controls);
    double l = 0, r = 0, m = 0, s = 0;
    auto counted = 0;
    for (int i = 0; i < samples; ++i)
    {
        const auto phase = juce::MathConstants<double>::twoPi * hertz * i / sampleRate;
        const auto tone = static_cast<float>(std::sin(phase));
        std::array frame { tone * leftGain, tone * rightGain };
        card.process(frame, 2, 1.0f);
        // The first tenth of a second is the smoothers arriving; what is measured is the settled card.
        if (i < samples / 10)
            continue;
        l += static_cast<double>(frame[0]) * frame[0];
        r += static_cast<double>(frame[1]) * frame[1];
        const auto mono = .5f * (frame[0] + frame[1]), difference = .5f * (frame[0] - frame[1]);
        m += static_cast<double>(mono) * mono;
        s += static_cast<double>(difference) * difference;
        ++counted;
    }
    const auto norm = [counted](double sum) { return std::sqrt(sum / juce::jmax(1, counted)); };
    return { norm(l), norm(r), norm(m), norm(s) };
}

bool near(double a, double b, double tolerance = .02)
{
    return std::abs(a - b) <= tolerance * juce::jmax(1.0, juce::jmax(std::abs(a), std::abs(b)));
}

// A card dropped in the rack and left alone has to be inaudible, or nobody can insert one to see what it does.
void verifyTheDefaultsDoNothing()
{
    const auto plain = run({}, 440, 1.0f, .4f);
    check(near(plain.left, std::sqrt(.5)) && near(plain.right, .4 * std::sqrt(.5)),
          "Sway at its defaults changed the sound: left " + std::to_string(plain.left)
          + ", right " + std::to_string(plain.right));
}

void verifyWidth()
{
    // Width at nothing: the two sides are the same signal, so the difference between them is gone.
    rack::SwayControls mono;
    mono.width = 0;
    const auto collapsed = run(mono, 440, 1.0f, .4f);
    check(collapsed.side < 1.0e-4, "Width at nothing left " + std::to_string(collapsed.side)
                                   + " of difference between the sides; it should be mono");
    check(near(collapsed.left, collapsed.right), "Width at nothing left the two sides at different levels");

    // Width at the top: twice the difference, with the middle untouched.
    rack::SwayControls wide;
    wide.width = 1;
    const auto spread = run(wide, 440, 1.0f, .4f);
    const auto plain = run({}, 440, 1.0f, .4f);
    check(near(spread.side, 2 * plain.side), "Width at the top gave " + std::to_string(spread.side)
                                             + " of difference against the " + std::to_string(2 * plain.side)
                                             + " it should be");
    check(near(spread.mid, plain.mid), "Widening moved the middle, which it must leave alone");
}

void verifyPanKeepsItsWeight()
{
    // Hard left is the left side alone, and the sweep across the field holds its power rather than dipping in
    // the middle the way a linear law does.
    rack::SwayControls hard;
    hard.pan = -1;
    const auto left = run(hard, 440, 1.0f, 1.0f);
    check(left.right < 1.0e-4, "Panned hard left, the right side still carried " + std::to_string(left.right));
    check(near(left.left, std::sqrt(.5) * 1.4142136), "Panned hard left, the left side came out at "
                                                      + std::to_string(left.left) + " rather than constant power");

    auto quietest = 1.0e9, loudest = 0.0;
    for (int step = -4; step <= 4; ++step)
    {
        rack::SwayControls place;
        place.pan = static_cast<float>(step) * .25f;
        const auto swept = run(place, 440, 1.0f, 1.0f);
        const auto power = swept.left * swept.left + swept.right * swept.right;
        quietest = juce::jmin(quietest, power);
        loudest = juce::jmax(loudest, power);
    }
    check(loudest / quietest < 1.02, "A sweep across the field changed the card's weight by "
                                     + std::to_string(10 * std::log10(loudest / quietest)) + " dB");
}

// The point of Anchor: widen a mix and its bass widens with it, and a wide bass is what will not survive a
// system that sums. Below the Anchor the sound stays in the middle however wide the rest is told to be.
void verifyTheAnchorHoldsTheBottom()
{
    rack::SwayControls wide;
    wide.width = 1;
    wide.anchorHz = 200;

    const auto low = run(wide, 40, 1.0f, .4f, 96000);
    const auto plainLow = run({}, 40, 1.0f, .4f, 96000);
    check(low.side < 1.2 * plainLow.side,
          "With the Anchor at 200 Hz a 40 Hz tone was still widened: " + std::to_string(low.side)
          + " of difference against the " + std::to_string(plainLow.side) + " that went in");

    const auto high = run(wide, 5000, 1.0f, .4f);
    const auto plainHigh = run({}, 5000, 1.0f, .4f);
    // A tenth of a percent, not the five percent this once allowed: the Anchor's pole is trapezoidal, so what
    // it hands back at 5 kHz is a quarter turn behind the input and cancels out of the width almost exactly.
    // Loosen this and the impulse-invariant pole, which narrowed frequencies it was told to leave alone, walks
    // back in unnoticed.
    check(near(high.side, 2 * plainHigh.side, .001),
          "With the Anchor at 200 Hz a 5 kHz tone should still widen fully, and gave "
          + std::to_string(high.side) + " against " + std::to_string(2 * plainHigh.side));

    // And what the Anchor keeps out of the sides it puts in the middle, rather than losing it.
    check(near(low.mid, plainLow.mid, .05), "The Anchor lost the low end instead of moving it to the middle: "
                                            + std::to_string(low.mid) + " against " + std::to_string(plainLow.mid));
}

// Mix and the card's own power fade both scale what it does, and at nothing the card is a wire.
void verifyMixAndPower()
{
    rack::SwayControls off;
    off.width = 0;
    off.mix = 0;
    const auto dry = run(off, 440, 1.0f, .4f);
    const auto plain = run({}, 440, 1.0f, .4f);
    check(near(dry.side, plain.side), "Mix at nothing still collapsed the stereo field");

    rack::Sway card;
    rack::SwayControls mono;
    mono.width = 0;
    card.prepare(sampleRate, mono);
    std::array frame { 1.0f, -1.0f };
    card.process(frame, 2, 0.0f);
    check(frame[0] == 1.0f && frame[1] == -1.0f, "A card switched off still touched the sound");
}
}

int main()
{
    try
    {
        verifyTheDefaultsDoNothing();
        verifyWidth();
        verifyPanKeepsItsWeight();
        verifyTheAnchorHoldsTheBottom();
        verifyMixAndPower();
        std::cout << "Sway: defaults are a wire, Width collapses and doubles, the pan keeps its weight, "
                     "the Anchor holds the bottom in the middle.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
