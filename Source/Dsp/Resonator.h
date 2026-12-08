#pragma once

#include "Effects.h"
#include "Tuned.h"

#include <atomic>

namespace rack
{
struct ResonatorControls
{
    int chord = 0;         // Harmony::chordNames()
    int key = 9;           // C..B
    int octave = 0;        // -2..+2
    int body = 0;          // ResonatorBank::bodyNames()
    float decay = 1.2f;    // seconds for the fundamentals to fall 60 dB
    float tone = .5f;      // 0 dark .. .5 neutral .. 1 bright
    float spread = 5.0f;   // cents of random detune per resonator
    float width = .6f;     // 0..1, resonators spread left and right
    float mix = .5f;       // 0..1
    float gainDb = 0.0f;   // level of the ringing the bank adds, before it is mixed in
};

// What the card's screen draws: how hard each note of the chord is ringing, lowest note first.
struct ResonatorPicture
{
    std::array<float, 12> levels {};
    int notes = 0;
};

// Resonator card: the input excites a bank of tuned two-pole resonators, one per note of a chord or scale and per
// partial of a "body" (a string, a bell, a synth pluck, a resonant squeal), so drums, voices or noise come
// out playing that chord.
// Ported from the auditioned spike in Tools/mutation-spike (resonate()).
class ResonatorBank
{
public:
    // APPEND ONLY. The host parameter is a choice built from this list and sessions save the index, so
    // inserting a name would retune every saved preset to a different body.
    static juce::StringArray bodyNames()
    {
        return { "Strings", "Bell", "Kalimba", "Glass", "Pipe",
                 "Marimba", "Steel", "Tube", "Gamelan", "Can",
                 "Pluck", "Acid", "Sub" };
    }

    void prepare(double sampleRate, ResonatorControls controls)
    {
        rate = sampleRate;
        resonators = {};
        count = 0;
        built = {};
        built.chord = -1;
        excitation = {};
        match.prepare(rate);
        toneCoefficient = static_cast<float>(1.0 - std::exp(-juce::MathConstants<double>::twoPi * 700.0 / rate));
        const auto coefficientFor = [sampleRate](double seconds)
        { return static_cast<float>(1.0 - std::exp(-1.0 / std::max(1.0, seconds * sampleRate))); };
        fastRise = coefficientFor(.0012);
        fastFall = coefficientFor(.020);
        slowRise = coefficientFor(.030);
        slowFall = coefficientFor(.150);
        strikeGap = std::max(8, static_cast<int>(sampleRate * .012));
        meterRelease = static_cast<float>(std::exp(-1.0 / (rate * .25)));
        meters = {};
        initialise(tone, rate, controls.tone, .02);
        initialise(width, rate, controls.width, .02);
        initialise(mix, rate, controls.mix, .02);
        initialise(gain, rate, juce::Decibels::decibelsToGain(controls.gainDb), .02);
        setTargets(controls);
    }

    // Audio thread, once per block: retunes the bank when the chord, key, body, Decay or Spread changed.
    void setTargets(ResonatorControls controls)
    {
        tone.setTargetValue(controls.tone);
        width.setTargetValue(controls.width);
        mix.setTargetValue(controls.mix);
        gain.setTargetValue(juce::Decibels::decibelsToGain(controls.gainDb));
        const Shape shape { controls.chord, controls.key, controls.octave, controls.body, controls.decay, controls.spread };
        if (shape == built)
            return;
        built = shape;
        tune(controls);
    }

    void process(std::array<float, 2>& frame, int channelCount, float wet)
    {
        const auto input = channelCount > 1 ? .5f * (frame[0] + frame[1]) : frame[0];

        const auto& shape = body(built.body);
        // Tone tilts what excites the bank: dark keeps the lows, bright the highs. Each body leans the knob its
        // own way first, so a marimba is warm and a steel plate bright with the control left in the middle.
        const auto tilt = juce::jlimit(0.0f, 1.0f, tone.getNextValue() + shape.tilt * .45f);
        excitation.low += toneCoefficient * (input - excitation.low);
        const auto high = input - excitation.low;
        const auto drive = std::min(1.5f, 2.0f * (1.0f - tilt)) * excitation.low + std::min(1.5f, 2.0f * tilt) * high;

        // Struck or driven. A fast envelope pulling away from a slow one is an attack; the gap afterwards keeps
        // one drum hit from being counted as five. The strike is a short raised cosine rather than one sample,
        // because a single sample is the same value in every resonator at once and arrives as a click standing
        // above the ring it started.
        auto into = drive;
        if (shape.bite > 0)
        {
            const auto rectified = std::abs(drive);
            excitation.fast += (rectified - excitation.fast) * (rectified > excitation.fast ? fastRise : fastFall);
            excitation.slow += (rectified - excitation.slow) * (rectified > excitation.slow ? slowRise : slowFall);
            if (excitation.refractory > 0)
                --excitation.refractory;
            else if (excitation.fast > excitation.slow * 1.3f + 1.0e-5f)
            {
                excitation.strikeLevel = std::min(1.0f, rectified);
                excitation.strikeLeft = strikeSamples;
                excitation.refractory = strikeGap;
            }
            auto pulse = 0.0f;
            if (excitation.strikeLeft > 0)
            {
                const auto through = static_cast<float>(strikeSamples - excitation.strikeLeft)
                                   / static_cast<float>(strikeSamples);
                pulse = excitation.strikeLevel * .5f
                      * (1.0f - std::cos(juce::MathConstants<float>::twoPi * through));
                --excitation.strikeLeft;
            }
            // A strike deposits its energy once, so it is handed in at a weight that leaves a struck body about
            // as loud as a driven one; the trims below hold the rest.
            into = drive * (1.0f - shape.bite) + pulse * shape.bite * 2.6f;
        }

        const auto spreadAmount = width.getNextValue();
        auto left = 0.0f, right = 0.0f;
        for (int i = 0; i < count; ++i)
        {
            auto& r = resonators[static_cast<size_t>(i)];
            const auto y = r.gain * into + r.a1 * r.y1 + r.a2 * r.y2;
            r.y2 = r.y1;
            r.y1 = y;
            const auto out = y * r.level;
            left += out * (1.0f - spreadAmount * r.pan);
            right += out * (1.0f + spreadAmount * r.pan);
            if (r.partial == 0)
            {
                auto& meter = meters[static_cast<size_t>(r.note)];
                meter = std::max(std::abs(y), meter * meterRelease);
            }
        }
        if (!std::isfinite(left) || !std::isfinite(right))
        {
            for (auto& r : resonators)
                r.y1 = r.y2 = 0;
            left = right = 0;
        }

        const auto level = match.next(std::abs(input), .5f * (std::abs(left) + std::abs(right)));
        lastGain = level;
        // How dirty the body gets when it is hit hard. A clean body is exactly the tanh it always was; a dirty
        // one is driven into it, which is what a struck tin can does and a string does not.
        const auto hardness = 1.0f + 5.0f * shape.drive;
        left = std::tanh(left * level * hardness) * shape.trim;
        right = std::tanh(right * level * hardness) * shape.trim;

        const auto amount = mix.getNextValue();
        const auto level2 = gain.getNextValue();
        const std::array<float, 2> effect { left * level2, right * level2 };
        for (int channel = 0; channel < channelCount; ++channel)
        {
            const auto index = static_cast<size_t>(channel);
            const auto ringing = channelCount > 1 ? effect[index] : .5f * (left + right);
            frame[index] = std::lerp(frame[index], std::lerp(frame[index], ringing, amount), wet);
        }

        if (++meterCountdown >= 256)
        {
            meterCountdown = 0;
            for (size_t n = 0; n < shown.size(); ++n)
                shown[n].store(meters[n] * lastGain, std::memory_order_relaxed);
        }
    }

    // The longest any partial of this body rings, not the note's own decay: a body whose partials outlast the
    // note (struck bronze) needs longer than its Decay knob says before the card can be called silent.
    double tailSeconds() const
    {
        auto slowest = 1.0f;
        for (const auto& partial : body(built.body).partials)
            slowest = std::min(slowest, std::max(.05f, partial.damp));
        return static_cast<double>(built.decay) / slowest * 1.3 + .1;
    }

    ResonatorPicture picture() const
    {
        ResonatorPicture result;
        result.notes = notes.load(std::memory_order_relaxed);
        for (size_t n = 0; n < result.levels.size(); ++n)
            result.levels[n] = juce::jlimit(0.0f, 1.0f, 1.0f + juce::Decibels::gainToDecibels(shown[n].load(std::memory_order_relaxed), -48.0f) / 48.0f);
        return result;
    }

private:
    struct Partial { float ratio, level, damp; };
    struct Resonator
    {
        float gain = 0, a1 = 0, a2 = 0, y1 = 0, y2 = 0, level = 0, pan = 0;
        int note = 0, partial = 0;
    };
    struct Shape
    {
        int chord = 0, key = 0, octave = 0, body = 0;
        float decay = 0, spread = 0;
        bool operator==(const Shape&) const = default;
    };
    // The body's own excitation. A string or a pipe is driven by whatever arrives and holds as long as it keeps
    // arriving; a marimba bar or a tin can is struck once and then left alone. That difference tells two
    // instruments apart more plainly than their partials do, and every body here was driven.
    struct Excitation
    {
        float low = 0;
        float fast = 0, slow = 0;
        float strikeLevel = 0;
        int strikeLeft = 0, refractory = 0;
    };

    static constexpr int maximum = 64;

    // What makes two instruments sound unalike is mostly not which partials they have. It is how fast each one
    // dies, whether the thing is struck or driven, what colour it is before anybody touches a tone control, how
    // much it beats against itself and how dirty it gets when it is hit hard. Bodies that differed only in
    // their partial ratios all came out as "a resonator on that chord", which is what they were: every one of
    // them led with the fundamental at full level, every partial died by the same law, and every one was driven
    // by the same filtered input. These are the five numbers that were missing.
    struct Body
    {
        std::vector<Partial> partials;
        float bite;    // 0 driven by whatever arrives, 1 struck by its transients and then left alone
        float tilt;    // -1 dark .. 0 as the Tone knob leaves it .. +1 bright: the body's own colour
        float spread;  // multiplies Spread: how much this body beats against itself
        float drive;   // 0 clean .. 1 clanks when it is hit hard
        float trim;    // output trim, so no body is conspicuously louder than another. Held to by a test.
    };

    static const Body& body(int which)
    {
        // A ratio is the partial's frequency against the note: whole numbers ring harmonic and musical, anything
        // between them reads as struck metal, wood or glass. `damp` divides the Decay knob for that partial, so 1
        // is the note's own ring, 9 is a partial that is gone almost before it is heard, and less than 1 is one
        // that outlasts the note -- which is what makes struck bronze shimmer.
        //
        // The first five bodies keep the sound they shipped with: their damp values are exactly the law that used
        // to be applied to every partial (1 + .6 * (ratio - 1)), and their five numbers are all neutral.
        static const std::array<Body, 13> all {{
            // Strings
            { { { 1, 1, 1 }, { 2, .55f, 1.6f }, { 3, .3f, 2.2f }, { 4, .15f, 2.8f } }, 0, 0, 1, 0, 1 },
            // Bell
            { { { 1, 1, 1 }, { 2.76f, .7f, 2.056f }, { 5.40f, .5f, 3.64f }, { 8.93f, .35f, 5.758f },
                { 13.3f, .2f, 8.38f } }, 0, 0, 1, 0, 1 },
            // Kalimba
            { { { 1, 1, 1 }, { 4, .25f, 2.8f } }, 0, 0, 1, 0, 1 },
            // Glass
            { { { 1, 1, 1 }, { 2.32f, .6f, 1.792f }, { 4.25f, .4f, 2.95f }, { 6.63f, .25f, 4.378f } }, 0, 0, 1, 0, 1 },
            // Pipe
            { { { 1, 1, 1 }, { 3, .45f, 2.2f }, { 5, .25f, 3.4f }, { 7, .12f, 4.6f } }, 0, 0, 1, 0, 1 },

            // A wooden bar. Its partials are almost a click: struck, warm, barely beating, and the fundamental is
            // the only thing left after a tenth of a second. That is a marimba, and nothing else here is.
            { { { 1, 1, 1 }, { 3.90f, .52f, 9.0f }, { 9.20f, .24f, 22.0f } }, .82f, -.28f, .3f, .12f, 1 },

            // Tuned steel. Two partials a whole tone apart in ratio, so the note beats hard against itself, and
            // everything rings on into the next bar. Bright, shimmering, unmistakably metal.
            { { { 1, 1, 1 }, { 2, .60f, 1.25f }, { 2.40f, .58f, 1.4f }, { 3.60f, .42f, 1.9f },
                { 4.80f, .28f, 2.5f } }, .3f, .5f, 2.4f, .3f, .72f },

            // A blown pipe: octaves only, no beating at all, driven rather than struck, and -- the thing that
            // makes it a pipe and not a dark string -- it does not decay on the beat. Its damp is well under one,
            // so every partial outlasts the Decay knob by better than twice and the body holds through the bar
            // like an organ while everything else here is dying away.
            { { { 1, 1, .42f }, { 2, .52f, .46f }, { 4, .24f, .62f }, { 8, .09f, .9f } }, 0, -.7f, .12f, 0, 1 },

            // Struck bronze. Partials stretched well past harmonic that OUTLAST the note they came from, which is
            // the whole sound of a gamelan: the strike goes, the shimmer stays.
            { { { 1, 1, 1 }, { 2.40f, .72f, .85f }, { 4.90f, .52f, .95f }, { 7.30f, .36f, 1.15f },
                { 10.1f, .20f, 1.5f } }, .62f, .2f, 3.0f, .1f, 1 },

            // Struck junk metal, and the only body whose loudest partial is not the note: it reads as an object
            // being hit rather than as a pitch, which is exactly what a tin can is. Short, dense, dirty.
            { { { 1, .68f, 2.4f }, { 1.59f, 1, 2.8f }, { 2.14f, .80f, 3.4f }, { 2.92f, .55f, 4.2f },
                { 3.50f, .34f, 5.2f } }, 1, .35f, 1.6f, .85f, .45f },

            // Pluck. A synth pluck is not a struck metal thing and it is not a string either: it is a full
            // harmonic stack with a filter closing over it, so the top of the stack is gone while the note is
            // still ringing. That is what the damps do here -- the fundamental holds, the sixth partial is gone
            // in a twentieth of its time -- and it is why this reads as an envelope rather than as a material.
            // Struck almost outright, barely beats, only enough dirt to give the attack an edge.
            { { { 1, 1, 1.6f }, { 2, .62f, 3.2f }, { 3, .40f, 5.5f }, { 4, .26f, 8.5f }, { 5, .16f, 13.0f },
                { 6, .10f, 19.0f } }, .95f, .18f, .08f, .08f, 1.10f },

            // Acid. The loudest thing in it is not the note but a peak two and a half times above it that rings
            // longer than the note does, which is what a resonant filter screaming does, and it is filthy. The
            // only other body whose loudest partial is not the fundamental is Can, and Can is a short dirty
            // thud -- its partials are gone in a tenth of a second. This one holds and squeals.
            { { { 1, .45f, 2.0f }, { 2.50f, 1, 1.1f }, { 5.00f, .55f, 1.6f }, { 7.50f, .30f, 2.4f } },
              .55f, .8f, .9f, .92f, .34f },

            // Sub. The only body here with a partial BELOW the note it was given: an octave under, louder than
            // the note itself, with a fifth over the top to keep it pitched rather than just heavy. Driven, not
            // struck, so it holds under whatever arrives, and dark enough to sit beneath a mix rather than in
            // it. Nothing else on this knob adds weight under the part you played.
            { { { .5f, 1, .55f }, { 1, .70f, .8f }, { 1.50f, .34f, 1.3f }, { 3, .14f, 2.2f } },
              .12f, -.82f, .25f, .35f, .38f }
        }};
        return all[static_cast<size_t>(juce::jlimit(0, bodyNames().size() - 1, which))];
    }

    // Lays out the bank: every note of the chord times every partial of the body. Each resonator keeps its ringing
    // state when retuned, so changing chords mid-note glides rather than cutting off.
    void tune(const ResonatorControls& controls)
    {
        const auto& chord = Harmony::intervals(controls.chord);
        const auto& shape = body(controls.body);
        const auto& partials = shape.partials;
        const auto root = Harmony::root(controls.key, controls.octave);
        juce::Random detune(0x5e50);
        auto next = 0;
        for (size_t n = 0; n < chord.size() && n < meters.size(); ++n)
        {
            for (size_t p = 0; p < partials.size() && next < maximum; ++p)
            {
                // Spread is the knob; how far this body beats against itself at that setting is the body's own.
                const auto cents = controls.spread * shape.spread * (detune.nextFloat() * 2.0f - 1.0f);
                const auto hertz = Harmony::hertz(root + chord[n]) * partials[p].ratio * std::pow(2.0, cents / 1200.0);
                if (hertz > rate * .45)
                    continue;
                const auto seconds = std::max(.02f, controls.decay) / std::max(.05f, partials[p].damp);
                const auto r = std::exp(-6.908 / (seconds * rate));
                const auto w = juce::MathConstants<double>::twoPi * hertz / rate;
                auto& resonator = resonators[static_cast<size_t>(next++)];
                resonator.a1 = static_cast<float>(2.0 * r * std::cos(w));
                resonator.a2 = static_cast<float>(-r * r);
                resonator.gain = static_cast<float>((1.0 - r) * std::sqrt(1.0 + r * r - 2.0 * r * std::cos(2.0 * w)));
                resonator.level = partials[p].level;
                resonator.pan = (n % 2 == 0 ? -1.0f : 1.0f)
                              * (.4f + .6f * static_cast<float>(p) / static_cast<float>(partials.size()));
                resonator.note = static_cast<int>(n);
                resonator.partial = static_cast<int>(p);
            }
        }
        for (auto i = next; i < count; ++i)
            resonators[static_cast<size_t>(i)].y1 = resonators[static_cast<size_t>(i)].y2 = 0;
        count = next;
        notes.store(static_cast<int>(std::min(chord.size(), meters.size())), std::memory_order_relaxed);
    }

    std::array<Resonator, maximum> resonators;
    int count = 0;
    Shape built;
    Excitation excitation;
    LoudnessMatch match;
    juce::SmoothedValue<float> tone, width, mix, gain;
    double rate = 48000;
    float toneCoefficient = 1, meterRelease = 0, lastGain = 1;
    float fastRise = 0, fastFall = 0, slowRise = 0, slowFall = 0;
    int strikeGap = 512;
    static constexpr int strikeSamples = 18;
    std::array<float, 12> meters {};
    std::array<std::atomic<float>, 12> shown {};
    std::atomic<int> notes { 0 };
    int meterCountdown = 0;
};
}
