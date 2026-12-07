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
// partial of a "body" (string, bell, kalimba, glass, pipe), so drums, voices or noise come out playing that chord.
// Ported from the auditioned spike in Tools/mutation-spike (resonate()).
class ResonatorBank
{
public:
    // APPEND ONLY. The host parameter is a choice built from this list and sessions save the index, so
    // inserting a name would retune every saved preset to a different body.
    static juce::StringArray bodyNames()
    {
        return { "Strings", "Bell", "Kalimba", "Glass", "Pipe",
                 "Marimba", "Steel", "Tube", "Gamelan", "Can" };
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

        // Tone tilts what excites the bank: dark keeps the lows, bright the highs.
        const auto tilt = tone.getNextValue();
        excitation.low += toneCoefficient * (input - excitation.low);
        const auto high = input - excitation.low;
        const auto drive = std::min(1.5f, 2.0f * (1.0f - tilt)) * excitation.low + std::min(1.5f, 2.0f * tilt) * high;

        const auto spreadAmount = width.getNextValue();
        auto left = 0.0f, right = 0.0f;
        for (int i = 0; i < count; ++i)
        {
            auto& r = resonators[static_cast<size_t>(i)];
            const auto y = r.gain * drive + r.a1 * r.y1 + r.a2 * r.y2;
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
        left = std::tanh(left * level);
        right = std::tanh(right * level);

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

    double tailSeconds() const { return static_cast<double>(built.decay) * 1.3 + .1; }

    ResonatorPicture picture() const
    {
        ResonatorPicture result;
        result.notes = notes.load(std::memory_order_relaxed);
        for (size_t n = 0; n < result.levels.size(); ++n)
            result.levels[n] = juce::jlimit(0.0f, 1.0f, 1.0f + juce::Decibels::gainToDecibels(shown[n].load(std::memory_order_relaxed), -48.0f) / 48.0f);
        return result;
    }

private:
    struct Partial { float ratio, level; };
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
    struct Excitation { float low = 0; };

    static constexpr int maximum = 64;

    static const std::vector<Partial>& partials(int body)
    {
        // Ratio, then level. A ratio is the partial's frequency against the note: whole numbers ring
        // harmonic and musical, anything between them reads as struck metal, wood or glass.
        static const std::array<std::vector<Partial>, 10> all {{
            { { 1, 1 }, { 2, .55f }, { 3, .3f }, { 4, .15f } },                                     // Strings
            { { 1, 1 }, { 2.76f, .7f }, { 5.40f, .5f }, { 8.93f, .35f }, { 13.3f, .2f } },          // Bell
            { { 1, 1 }, { 4, .25f } },                                                              // Kalimba
            { { 1, 1 }, { 2.32f, .6f }, { 4.25f, .4f }, { 6.63f, .25f } },                          // Glass
            { { 1, 1 }, { 3, .45f }, { 5, .25f }, { 7, .12f } },                                    // Pipe
            // A wooden bar: a strong partial near four times the note and a faint one near ten, which is
            // what makes a marimba read as wood rather than metal.
            { { 1, 1 }, { 3.90f, .42f }, { 9.20f, .14f } },                                         // Marimba
            // Tuned steel: clusters sitting just off the harmonics, so the note beats against itself.
            { { 1, 1 }, { 2, .6f }, { 2.40f, .45f }, { 3.60f, .3f }, { 4.80f, .18f } },             // Steel
            // Octaves only. Hollow and clean, and the one body that stays usable far down in the bass.
            { { 1, 1 }, { 2, .5f }, { 4, .22f }, { 8, .08f } },                                     // Tube
            // Stretched well past harmonic, the shimmering mistuned ring of struck bronze.
            { { 1, 1 }, { 2.40f, .66f }, { 4.90f, .46f }, { 7.30f, .3f }, { 10.1f, .16f } },        // Gamelan
            // Dense and barely tuned at all: struck junk metal. Percussive input turns to hollow clank.
            { { 1, 1 }, { 1.59f, .72f }, { 2.14f, .55f }, { 2.92f, .4f }, { 3.50f, .26f } }         // Can
        }};
        return all[static_cast<size_t>(juce::jlimit(0, bodyNames().size() - 1, body))];
    }

    // Lays out the bank: every note of the chord times every partial of the body. Each resonator keeps its ringing
    // state when retuned, so changing chords mid-note glides rather than cutting off.
    void tune(const ResonatorControls& controls)
    {
        const auto& chord = Harmony::intervals(controls.chord);
        const auto& body = partials(controls.body);
        const auto root = Harmony::root(controls.key, controls.octave);
        juce::Random detune(0x5e50);
        auto next = 0;
        for (size_t n = 0; n < chord.size() && n < meters.size(); ++n)
        {
            for (size_t p = 0; p < body.size() && next < maximum; ++p)
            {
                const auto cents = controls.spread * (detune.nextFloat() * 2.0f - 1.0f);
                const auto hertz = Harmony::hertz(root + chord[n]) * body[p].ratio * std::pow(2.0, cents / 1200.0);
                if (hertz > rate * .45)
                    continue;
                const auto seconds = std::max(.02f, controls.decay) / (1.0f + .6f * (body[p].ratio - 1.0f));
                const auto r = std::exp(-6.908 / (seconds * rate));
                const auto w = juce::MathConstants<double>::twoPi * hertz / rate;
                auto& resonator = resonators[static_cast<size_t>(next++)];
                resonator.a1 = static_cast<float>(2.0 * r * std::cos(w));
                resonator.a2 = static_cast<float>(-r * r);
                resonator.gain = static_cast<float>((1.0 - r) * std::sqrt(1.0 + r * r - 2.0 * r * std::cos(2.0 * w)));
                resonator.level = body[p].level;
                resonator.pan = (n % 2 == 0 ? -1.0f : 1.0f) * (.4f + .6f * static_cast<float>(p) / static_cast<float>(body.size()));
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
    std::array<float, 12> meters {};
    std::array<std::atomic<float>, 12> shown {};
    std::atomic<int> notes { 0 };
    int meterCountdown = 0;
};
}
