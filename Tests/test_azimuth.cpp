// Azimuth: the stereo imager, and the four claims it makes.
//
// Rotation turns the image without costing energy, which is the whole reason it is not a pan. Asymmetry moves
// the middle and leaves the edges. Width is the familiar side gain, with unity at 100% and the sides swapped
// below zero. And Shuffle lifts the sides BELOW its corner only, which is the one thing here with no equivalent
// anywhere else in the rack -- and the exact opposite of what Sway's Anchor does.
#include <juce_audio_processors/juce_audio_processors.h>

#include "Azimuth.h"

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
    double left = 0, right = 0, mid = 0, side = 0, power = 0;
};

Measured run(rack::AzimuthControls controls, double hertz, float leftGain, float rightGain, int samples = 24000)
{
    rack::Azimuth card;
    card.prepare(sampleRate, controls);
    double l = 0, r = 0, m = 0, s = 0;
    auto counted = 0;
    for (int i = 0; i < samples; ++i)
    {
        const auto phase = juce::MathConstants<double>::twoPi * hertz * i / sampleRate;
        const auto tone = static_cast<float>(std::sin(phase));
        std::array frame { tone * leftGain, tone * rightGain };
        card.process(frame, 2, 1.0f);
        // The smoothers and the shuffler's pole both need a moment; what is measured is the settled card.
        if (i < samples / 4)
            continue;
        l += static_cast<double>(frame[0]) * frame[0];
        r += static_cast<double>(frame[1]) * frame[1];
        const auto mono = .5f * (frame[0] + frame[1]), difference = .5f * (frame[0] - frame[1]);
        m += static_cast<double>(mono) * mono;
        s += static_cast<double>(difference) * difference;
        ++counted;
    }
    const auto norm = [counted](double sum) { return std::sqrt(sum / juce::jmax(1, counted)); };
    Measured out { norm(l), norm(r), norm(m), norm(s), 0 };
    out.power = out.left * out.left + out.right * out.right;
    return out;
}

bool near(double a, double b, double tolerance = .02)
{
    return std::abs(a - b) <= tolerance * juce::jmax(1.0, juce::jmax(std::abs(a), std::abs(b)));
}

void verifyTheDefaultsDoNothing()
{
    const auto plain = run({}, 440, 1.0f, .4f);
    check(near(plain.left, std::sqrt(.5)) && near(plain.right, .4 * std::sqrt(.5)),
          "Azimuth at its defaults changed the sound: left " + std::to_string(plain.left)
          + ", right " + std::to_string(plain.right));
}

// Rotation is an orthogonal turn of the mid/side pair, so it moves the image at no cost in energy. That is the
// property that separates it from a pan, and it is the one worth asserting.
void verifyRotationTurnsWithoutCost()
{
    const auto reference = run({}, 440, 1.0f, .4f).power;
    for (int step = -4; step <= 4; ++step)
    {
        rack::AzimuthControls turned;
        turned.rotation = static_cast<float>(step) * .25f;
        const auto swept = run(turned, 440, 1.0f, .4f);
        check(near(swept.power, reference, .02),
              "Rotation at " + std::to_string(turned.rotation) + " changed the card's energy by "
              + std::to_string(10 * std::log10(swept.power / reference)) + " dB; a rotation must not");
    }

    // A centred sound turned fully right arrives on the right alone -- which is what a pan also does.
    rack::AzimuthControls hard;
    hard.rotation = 1;
    const auto centred = run(hard, 440, 1.0f, 1.0f);
    check(centred.left < 1.0e-4, "Turned fully right, a centred sound still carried "
                                 + std::to_string(centred.left) + " on the left");

    // And this is where it stops being a pan: a WIDE sound turned fully right keeps its width, where a pan
    // would have thrown one side's worth of it away.
    const auto wide = run(hard, 440, 1.0f, -.5f);
    const auto still = run({}, 440, 1.0f, -.5f);
    check(near(wide.power, still.power, .02),
          "A wide sound lost energy when it was turned: " + std::to_string(wide.power)
          + " against " + std::to_string(still.power));
    check(wide.side > .2 * still.side,
          "A wide sound turned hard right collapsed to a point; rotation must keep the image intact");
}

// Asymmetry is a balance: it moves what is in the middle and leaves what is already at an edge where it is.
void verifyAsymmetryMovesTheMiddleOnly()
{
    rack::AzimuthControls lean;
    lean.asymmetry = .5f;

    // A centred sound slides: the left side comes down by exactly the asymmetry.
    const auto centred = run(lean, 440, 1.0f, 1.0f);
    const auto plainCentred = run({}, 440, 1.0f, 1.0f);
    check(near(centred.left, .5 * plainCentred.left),
          "Asymmetry at half should halve a centred sound's left side, and gave "
          + std::to_string(centred.left) + " against " + std::to_string(plainCentred.left));
    check(near(centred.right, plainCentred.right), "Asymmetry boosted the far side instead of trimming the near one");

    // A sound already hard right does not move, because there is nowhere further right for it to go.
    const auto edge = run(lean, 440, 0.0f, 1.0f);
    const auto plainEdge = run({}, 440, 0.0f, 1.0f);
    check(near(edge.right, plainEdge.right) && edge.left < 1.0e-4,
          "Asymmetry moved a sound that was already at the right edge");
}

void verifyWidth()
{
    rack::AzimuthControls mono;
    mono.width = 0;
    const auto collapsed = run(mono, 440, 1.0f, .4f);
    check(collapsed.side < 1.0e-4, "Width at nothing left " + std::to_string(collapsed.side)
                                   + " of difference between the sides");

    rack::AzimuthControls wide;
    wide.width = 2;
    const auto spread = run(wide, 440, 1.0f, .4f);
    const auto plain = run({}, 440, 1.0f, .4f);
    check(near(spread.side, 2 * plain.side), "Width at 200% gave " + std::to_string(spread.side)
                                             + " of difference against the " + std::to_string(2 * plain.side)
                                             + " it should be");
    check(near(spread.mid, plain.mid), "Widening moved the middle, which it must leave alone");

    // Below zero the sides swap, which is an imager behaviour and not an accident.
    rack::AzimuthControls reversed;
    reversed.width = -1;
    const auto flipped = run(reversed, 440, 1.0f, .4f);
    check(near(flipped.left, plain.right) && near(flipped.right, plain.left),
          "Width below zero should swap the two sides, and did not");
}

// Gerzon shuffling: the sides are lifted below the corner and left alone above it.
void verifyShufflingLiftsTheBottomOnly()
{
    rack::AzimuthControls shuffled;
    shuffled.shuffle = 1;
    shuffled.shuffleHz = 700;

    const auto low = run(shuffled, 60, 1.0f, -1.0f, 96000);
    const auto plainLow = run({}, 60, 1.0f, -1.0f, 96000);
    const auto lift = 20 * std::log10(low.side / plainLow.side);
    check(lift > 5.0 && lift < 6.5,
          "Shuffle at the top should lift a 60 Hz side by about 6 dB, and lifted it by "
          + std::to_string(lift) + " dB");

    const auto high = run(shuffled, 8000, 1.0f, -1.0f);
    const auto plainHigh = run({}, 8000, 1.0f, -1.0f);
    const auto spill = 20 * std::log10(high.side / plainHigh.side);
    check(spill < .15,
          "Shuffle lifted 8 kHz by " + std::to_string(spill) + " dB, far above its 700 Hz corner. A first-order "
          "shelf has a tail, but .46 dB up there means the pole is the impulse-invariant one again");

    // The middle is never touched, whatever the shuffler does -- it works on the sides alone.
    const auto mono = run(shuffled, 60, 1.0f, 1.0f, 96000);
    const auto plainMono = run({}, 60, 1.0f, 1.0f, 96000);
    check(near(mono.mid, plainMono.mid), "Shuffling moved a mono signal, and it has no sides to lift");

    // Shuffling comes BEFORE the width gain, so a card set to mono cannot leak its low end back out.
    rack::AzimuthControls both;
    both.shuffle = 1;
    both.width = 0;
    const auto collapsed = run(both, 60, 1.0f, -1.0f, 96000);
    check(collapsed.side < 1.0e-4, "A shuffled card set to mono leaked " + std::to_string(collapsed.side)
                                   + " back into the sides");
}

void verifyMixAndPower()
{
    rack::AzimuthControls off;
    off.width = 0;
    off.mix = 0;
    const auto dry = run(off, 440, 1.0f, .4f);
    const auto plain = run({}, 440, 1.0f, .4f);
    check(near(dry.side, plain.side), "Mix at nothing still collapsed the stereo field");

    rack::Azimuth card;
    rack::AzimuthControls mono;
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
        verifyRotationTurnsWithoutCost();
        verifyAsymmetryMovesTheMiddleOnly();
        verifyWidth();
        verifyShufflingLiftsTheBottomOnly();
        verifyMixAndPower();
        std::cout << "Azimuth: rotation turns at no cost and keeps a wide image, asymmetry moves the middle "
                     "only, width swaps below zero, and shuffling lifts the bottom alone.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
