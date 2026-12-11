#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "SpatialEffects.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace rack
{
struct AzimuthControls
{
    float rotation = 0;     // -1..1, mapped to +-45 degrees of turn
    float width = 1;        // -1..2, the gain on the stereo difference
    float asymmetry = 0;    // -1..1, moves the middle of the image without moving its edges
    float shuffle = 0;      // 0..1, how much the low end is widened
    float shuffleHz = 700;  // the corner it is widened below
    float mix = 1;          // 0..1
};

// A stereo imager in the Gerzon/Blumlein tradition, which is a different instrument from Sway.
//
// Sway answers "where does this sit and how wide is it" -- a pan and a width, the two things a mix engineer
// reaches for. This card answers the questions underneath that, the ones a BALANCE engineer reaches for, and it
// is deliberately modelled on the controls Michael Gerzon worked out and Waves later shipped as S1:
//
//   ROTATION turns the whole image rather than levelling the two sides. Panning a wide source left just makes
//   the right side quieter; rotating it brings the right edge of the image around towards the centre and pushes
//   the left edge off the left. It is an orthogonal rotation in the mid/side plane, so it costs no energy and
//   loses no detail -- at the extremes a centred sound arrives fully on one side with its width intact, which a
//   pan can never do.
//
//   ASYMMETRY moves the MIDDLE of the image and leaves the edges where they are. It is a balance, and that is
//   the point: a gain difference between the two sides holds a hard-left sound hard left while a centred one
//   slides across. Rotation moves everything; asymmetry moves what is in the middle. Having both is what makes
//   this a corrective tool rather than another pan.
//
//   SHUFFLE is Gerzon shuffling, and it is the one control here with no equivalent anywhere else in the rack.
//   Below a few hundred hertz the ear stops reading level differences between the two sides and reads phase
//   instead, so a stereo recording's bottom end arrives narrower than the rest of it even when the microphones
//   captured it correctly. Shuffling puts that back by lifting the side signal only below a corner, up to about
//   6 dB. It is the exact opposite of Sway's Anchor, which holds the bottom in the middle -- one card widens
//   the low end for a record that will be heard in stereo, the other collapses it for one that will not.
//
// Order matters and is fixed: shuffle, then width, then rotation, then asymmetry. Shuffling has to come before
// the width gain or a card set to mono would quietly leak its low end back into the sides; asymmetry comes last
// because it is a placement of the finished image, not an ingredient of it.
class Azimuth
{
public:
    void prepare(double rate, AzimuthControls controls)
    {
        sampleRate = rate > 0 ? rate : 48000;
        low = 0;
        initialise(rotation, sampleRate, turnOf(controls));
        initialise(width, sampleRate, widthOf(controls));
        initialise(asymmetry, sampleRate, leanOf(controls));
        initialise(shuffle, sampleRate, shuffleOf(controls));
        initialise(corner, sampleRate, cornerOf(controls));
        initialise(mix, sampleRate, mixOf(controls));
    }

    void setTargets(AzimuthControls controls)
    {
        rotation.setTargetValue(turnOf(controls));
        width.setTargetValue(widthOf(controls));
        asymmetry.setTargetValue(leanOf(controls));
        shuffle.setTargetValue(shuffleOf(controls));
        corner.setTargetValue(cornerOf(controls));
        mix.setTargetValue(mixOf(controls));
    }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto turn = rotation.getNextValue();
        const auto spread = width.getNextValue();
        const auto lean = asymmetry.getNextValue();
        const auto lift = shuffle.getNextValue();
        const auto hertz = corner.getNextValue();
        const auto blend = mix.getNextValue() * wet;
        // A mono chain has no image to work on, and every smoother has already been advanced, so the card stays
        // in step whether or not it is audible this sample.
        if (blend <= 0.0f || channelCount < 2)
            return;

        const auto mid = .5f * (samples[0] + samples[1]);
        auto side = .5f * (samples[0] - samples[1]);

        // Shuffling: one pole picks the bottom out of the side signal, and that bottom is added back on top of
        // itself. `lift` runs 0..1 for 0..+6 dB, which is where Gerzon's correction lands for ordinary spacing.
        //
        // The pole is trapezoidal rather than the usual `state += coeff * (x - state)`. That naive form is
        // impulse-invariant: its phase runs away as it approaches Nyquist, so the lowpass output it hands back
        // at high frequencies is partly IN phase with the input instead of a quarter turn behind it, and adding
        // it lifts what it was supposed to leave alone. Measured, the naive pole at a 700 Hz corner lifted
        // 8 kHz by .46 dB -- a decade and a half above where the shelf was told to stop. This one lifts it
        // by .08 dB.
        const auto g = std::tan(juce::MathConstants<float>::pi * hertz / static_cast<float>(sampleRate));
        const auto step = (side - low) * g / (1.0f + g);
        const auto bottom = low + step;
        low = bottom + step;
        side += lift * bottom * .9953f;

        side *= spread;

        // The rotation, in the mid/side plane: mid and side are an orthogonal pair, so turning them is a
        // rotation matrix and nothing is gained or lost. A positive angle sends the image to the right.
        const auto angle = turn * .7853982f;
        const auto cosine = std::cos(angle), sine = std::sin(angle);
        const auto turnedMid = mid * cosine + side * sine;
        const auto turnedSide = side * cosine - mid * sine;

        // Asymmetry attenuates one side rather than boosting the other, so the card cannot be made to clip by
        // moving the image; what it costs in level the wet dot on the patch bay gives back.
        const std::array placed { (turnedMid + turnedSide) * std::min(1.0f, 1.0f - lean),
                                  (turnedMid - turnedSide) * std::min(1.0f, 1.0f + lean) };
        mixFrames(samples, placed, channelCount, blend);
    }

private:
    static float turnOf(const AzimuthControls& c) { return juce::jlimit(-1.0f, 1.0f, c.rotation); }
    static float widthOf(const AzimuthControls& c) { return juce::jlimit(-1.0f, 2.0f, c.width); }
    static float leanOf(const AzimuthControls& c) { return juce::jlimit(-1.0f, 1.0f, c.asymmetry); }
    static float shuffleOf(const AzimuthControls& c) { return juce::jlimit(0.0f, 1.0f, c.shuffle); }
    static float cornerOf(const AzimuthControls& c) { return juce::jlimit(100.0f, 2000.0f, c.shuffleHz); }
    static float mixOf(const AzimuthControls& c) { return juce::jlimit(0.0f, 1.0f, c.mix); }

    float low = 0;
    juce::SmoothedValue<float> rotation, width, asymmetry, shuffle, corner, mix;
    double sampleRate = 48000;
};
}
