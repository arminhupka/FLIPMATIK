#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "SpatialEffects.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace rack
{
struct SwayControls
{
    float pan = 0;      // -1..1, where the sound sits
    float width = .5f;  // 0..1, mapped to 0..2x the stereo difference
    float anchorHz = 20;// below this the sound stays mono however wide the rest is
    float mix = 1;      // 0..1
};

// Where the sound sits and how far it spreads, as a card, so both can be modulated.
//
// The rack has had width and placement since it existed, but only once, at the very end, on the whole output.
// What it has never had is a pan and a width you can put at a chosen point in the chain, cable an LFO to and
// have move -- which is the difference between a mix decision and an effect. It is deliberately the smallest
// piece of DSP in the rack: mid and side, a gain on the side, a constant-power pan on the pair, and one filter.
//
// The filter is the part that is not obvious. Widening a mix widens its bass with it, and a wide bass is the
// one thing that will not survive a club system or a cut: the two sides cancel in mono and the low end goes
// hollow. ANCHOR holds everything below it in the middle, so the width happens where it is heard and the
// bottom stays where it has to be.
class Sway
{
public:
    void prepare(double rate, SwayControls controls)
    {
        sampleRate = rate;
        for (auto& state : anchored)
            state = 0;
        initialise(pan, rate, std::clamp(controls.pan, -1.0f, 1.0f), .02);
        initialise(width, rate, std::clamp(controls.width, 0.0f, 1.0f), .02);
        initialise(mix, rate, std::clamp(controls.mix, 0.0f, 1.0f), .02);
        anchorHz = std::clamp(controls.anchorHz, 20.0f, 500.0f);
        setTargets(controls);
    }

    void setTargets(SwayControls controls)
    {
        pan.setTargetValue(std::clamp(controls.pan, -1.0f, 1.0f));
        width.setTargetValue(std::clamp(controls.width, 0.0f, 1.0f));
        mix.setTargetValue(std::clamp(controls.mix, 0.0f, 1.0f));
        anchorHz = std::clamp(controls.anchorHz, 20.0f, 500.0f);
    }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto place = pan.getNextValue();
        // The knob's top half spreads and its bottom half collapses: at nothing the card is mono, at the middle
        // it is exactly what came in, at the top the difference between the sides is doubled.
        const auto spread = 2.0f * width.getNextValue();
        const auto blend = mix.getNextValue() * wet;
        if (blend <= 0.0f || channelCount < 2)
            return;

        const auto left = samples[0], right = samples[1];
        const auto mid = .5f * (left + right);
        auto side = .5f * (left - right);

        // One pole, so the anchor is a slope rather than a wall; what it takes out of the side it puts back in
        // the middle, which is the whole point -- nothing is lost, it is only moved to where it is safe.
        //
        // Trapezoidal, not the usual `state += coeff * (x - state)`. That form is impulse-invariant and its
        // phase runs away towards Nyquist, so what it hands back high up is partly in phase with the input
        // rather than a quarter turn behind it -- which here means the anchor quietly narrows frequencies it
        // was told to leave alone. See the same note in Azimuth.h, where it was measured.
        const auto g = std::tan(juce::MathConstants<float>::pi * anchorHz / static_cast<float>(sampleRate));
        const auto step = (side - anchored[0]) * g / (1.0f + g);
        const auto held = anchored[0] + step;
        anchored[0] = held + step;
        side = (side - held) * spread + held * std::min(spread, 1.0f);

        // Constant power, so a sound swept across the field keeps its weight instead of dipping in the middle.
        const auto angle = (place * .5f + .5f) * 1.5707963f;
        const auto toLeft = std::cos(angle) * 1.4142136f, toRight = std::sin(angle) * 1.4142136f;
        const std::array wide { (mid + side) * toLeft, (mid - side) * toRight };
        mixFrames(samples, wide, channelCount, blend);
    }

private:
    std::array<float, 1> anchored {};
    juce::SmoothedValue<float> pan, width, mix;
    double sampleRate = 48000;
    float anchorHz = 20;
};
}
