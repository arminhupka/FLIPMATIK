#pragma once

#include "Effects.h"
#include "SpatialEffects.h"
#include "Tuned.h"

#include <atomic>

namespace rack
{
struct VocoderControls
{
    int carrier = 0;          // VocoderBank::carrierNames()
    int chord = 0;            // Harmony::chordNames()
    int key = 9;              // C..B
    int octave = 0;           // -2..+2
    int bands = 1;            // 0, 1, 2 -> 8, 16, 24 bands
    float formant = 0;        // semitones the voice's resonances move, -12..+12
    float responseMs = 20;    // how quickly the bands let go, 2..200 ms
    float sibilance = .3f;    // 0..1, the input's hiss let through on top
    float mix = .8f;          // 0..1
};

// What the card's screen draws: the level of each band of the voice, lowest first.
struct VocoderPicture
{
    std::array<float, 24> levels {};
    int bands = 16;
};

// Vocoder card: a channel vocoder. The input's spectrum, measured band by band, shapes a carrier the card plays
// itself (a detuned saw choir on the chosen chord, a single robot saw, a buzz, whisper noise or an organ), so
// voices and drums come out singing that chord. The carrier is flattened band by band before the voice shapes it,
// which keeps words clear whatever the carrier.
class VocoderBank
{
public:
    // APPEND ONLY. The host parameter is a choice built straight from this list and saved sessions store the
    // index, so inserting a name would repoint every preset's carrier to a different sound.
    static juce::StringArray carrierNames()
    {
        return { "Choir", "Robot", "Buzz", "Whisper", "Organ", "Glass", "Reed", "Sub", "Metal" };
    }
    static juce::StringArray bandNames() { return { "8", "16", "24" }; }

    // What a carrier is, beyond its waveform.
    //
    // A channel vocoder flattens the carrier band by band before the voice shapes it, which is what keeps words
    // clear -- and which also erases the carrier's own spectrum completely. Nine carriers were flattened to
    // nothing and then given the same envelope, so all that was left to tell them apart was their fine structure
    // inside a band: they came out as nine very slightly different versions of one sound. Letting a carrier keep
    // some of its own spectrum is what makes Glass hollow and Sub bass and Metal clangy, and it costs exactly the
    // intelligibility the flattening was buying -- which is a trade the carrier itself should make, not the card.
    struct Character
    {
        float flatten;   // 1 flattened to nothing, as all nine were; less lets the carrier's own spectrum through
        float tilt;      // -1 the voice leans low .. +1 it leans high
        float response;  // multiplies how long the bands take to let go
        float drive;     // 0 clean .. 1 dirty on the way out
        float breath;    // noise mixed into the carrier before the bands see it
        float trim;      // output trim, so no carrier is conspicuously louder. Held to by a test.
    };

    static const Character& character(int which)
    {
        // The five carriers the card shipped with keep the sound they shipped with: fully flattened and neutral
        // in every other respect, which is exactly what the code did to all nine.
        static const std::array<Character, 9> all {{
            { 1, 0, 1, 0, 0, 1 },                    // Choir
            { 1, 0, 1, 0, 0, 1 },                    // Robot
            { 1, 0, 1, 0, 0, 1 },                    // Buzz
            { 1, 0, 1, 0, 0, 1 },                    // Whisper
            { 1, 0, 1, 0, 0, 1 },                    // Organ
            // Glass keeps three quarters of its own spectrum, which is a sine and two odd partials: almost
            // nothing between them, so the voice comes out hollow and glassy instead of full. Bright, and its
            // bands let go quickly enough to chime.
            { .25f, .55f, .7f, 0, 0, 1.23f },        // Glass
            // Reed breathes. Half its own pulse spectrum, a little air mixed in, dirt on the way out and bands
            // that hold nearly twice as long, so it slurs between words the way a reed instrument does.
            { .45f, -.10f, 1.8f, .35f, .12f, .51f },  // Reed
            // Sub is bass and nothing else: it keeps almost all of its own spectrum, which is a sine an octave
            // under the root, and leans the voice hard downwards on top of that.
            { .15f, -.85f, 1.3f, .15f, 0, .58f },    // Sub
            // Metal keeps its inharmonic ring-modulated spectrum, lets go fast and arrives dirty: struck metal
            // singing the chord rather than a choir with a metallic tint.
            { .30f, .30f, .45f, .55f, 0, .44f }       // Metal
        }};
        return all[static_cast<size_t>(juce::jlimit(0, carrierNames().size() - 1, which))];
    }

    void prepare(double sampleRate, VocoderControls controls)
    {
        rate = sampleRate;
        voices = {};
        filters = {};
        modulatorLevels = {};
        carrierLevels = {};
        built = {};
        built.bands = -1;
        random.setSeed(0x70c0);
        lean.fill(1.0f);
        leanFor = -1;
        sibilant = {};
        attack = static_cast<float>(1.0 - std::exp(-1.0 / (rate * .002)));
        carrierFollow = static_cast<float>(1.0 - std::exp(-1.0 / (rate * .01)));
        auxPhase = {};
        pwmPhase = 0;
        pwmStep = .3 / rate;   // Reed's pulse width breathes at 0.3 Hz
        match.prepare(rate);
        const auto corner = std::tan(juce::MathConstants<double>::pi * std::min(5500.0, .45 * rate) / rate);
        sibilantCoefficients = BiquadCoefficients::pass(corner, .7071, true);
        initialise(formant, rate, controls.formant, .05);
        initialise(sibilance, rate, controls.sibilance, .02);
        initialise(mix, rate, controls.mix, .02);
        setTargets(controls);
    }

    // Audio thread, once per block.
    void setTargets(VocoderControls controls)
    {
        carrier = juce::jlimit(0, carrierNames().size() - 1, controls.carrier);
        release = static_cast<float>(1.0 - std::exp(-1.0 / (rate * juce::jlimit(2.0f, 400.0f, controls.responseMs
                                                                                 * character(carrier).response) * .001)));
        formant.setTargetValue(juce::jlimit(-12.0f, 12.0f, controls.formant));
        sibilance.setTargetValue(controls.sibilance);
        mix.setTargetValue(controls.mix);
        const Shape shape { juce::jlimit(0, 2, controls.bands), controls.chord, controls.key, controls.octave };
        if (!(shape == built))
        {
            const auto bandsChanged = shape.bands != built.bands;
            built = shape;
            if (bandsChanged)
                layOutBands();
            tuneVoices(controls);
        }
        if (formant.getTargetValue() != shiftedFor)
            moveFormants(formant.getTargetValue());
        if (leanFor != carrier)
            leanBands();
    }

    void process(std::array<float, 2>& frame, int channelCount, float wet)
    {
        formant.getNextValue();
        const auto input = channelCount > 1 ? .5f * (frame[0] + frame[1]) : frame[0];
        const auto& voicing = character(carrier);
        auto carriers = carrierFrame();
        if (voicing.breath > 0)
            for (auto& value : carriers)
                value += (random.nextFloat() * 2.0f - 1.0f) * voicing.breath;

        std::array<float, 2> voice {};
        for (int b = 0; b < bandCount; ++b)
        {
            const auto band = static_cast<size_t>(b);
            auto& filter = filters[band];
            // How loud the input is in this band.
            const auto analysed = static_cast<float>(filter.analysis[1].process(filter.analysis[0].process(input, analysis[band]), analysis[band]));
            auto& level = modulatorLevels[band];
            const auto rectified = std::abs(analysed);
            level += (rectified > level ? attack : release) * (rectified - level);
            const auto weight = level * lean[band];

            for (size_t c = 0; c < 2; ++c)
            {
                // The carrier in this band, flattened as far as this carrier asks to be, then given the input's
                // level. Dividing by the band's own level all the way is what used to make every carrier the
                // same; dividing part of the way leaves the carrier's own spectrum in the sound. Interpolating
                // the divisor towards one rather than taking a power of it keeps it cheap and, where the carrier
                // has nothing in a band, keeps it from dividing by nearly nothing.
                const auto shaped = static_cast<float>(filter.synthesis[c][1].process(
                    filter.synthesis[c][0].process(carriers[c], synthesis[band]), synthesis[band]));
                auto& carrierLevel = carrierLevels[band][c];
                carrierLevel += carrierFollow * (std::abs(shaped) - carrierLevel);
                const auto divisor = std::max(.02f, 1.0f + voicing.flatten * (std::max(carrierLevel, 1.0e-3f) - 1.0f));
                voice[c] += shaped / divisor * weight;
            }
        }

        // Matched to the input's loudness, whatever the number of bands or the carrier.
        const auto gain = match.next(std::abs(input), .5f * (std::abs(voice[0]) + std::abs(voice[1])));
        voice[0] *= gain;
        voice[1] *= gain;
        const auto hiss = static_cast<float>(sibilant.process(input, sibilantCoefficients)) * sibilance.getNextValue() * 2.0f;
        const auto amount = mix.getNextValue();
        for (int channel = 0; channel < channelCount; ++channel)
        {
            const auto index = static_cast<size_t>(channel);
            auto sung = std::tanh((.9f + 3.5f * voicing.drive)
                                      * (channelCount > 1 ? voice[index] : .5f * (voice[0] + voice[1])) + hiss)
                      * voicing.trim;
            if (!std::isfinite(sung))
                sung = 0;
            frame[index] = std::lerp(frame[index], std::lerp(frame[index], sung, amount), wet);
        }
        if (!std::isfinite(voice[0] + voice[1]))
            reset();

        if (++meterCountdown >= 256)
        {
            meterCountdown = 0;
            for (size_t b = 0; b < shown.size(); ++b)
                shown[b].store(b < static_cast<size_t>(bandCount) ? modulatorLevels[b] : 0.0f, std::memory_order_relaxed);
            shownBands.store(bandCount, std::memory_order_relaxed);
        }
    }

    double tailSeconds() const { return .25; }

    VocoderPicture picture() const
    {
        VocoderPicture result;
        result.bands = shownBands.load(std::memory_order_relaxed);
        for (size_t b = 0; b < result.levels.size(); ++b)
            result.levels[b] = juce::jlimit(0.0f, 1.0f, 1.0f + juce::Decibels::gainToDecibels(shown[b].load(std::memory_order_relaxed) * 4.0f, -54.0f) / 54.0f);
        return result;
    }

private:
    static constexpr int maxBands = 24, maxVoices = 10;
    struct Voice { double phase = 0, step = 0; float pan = 0; };
    struct BandFilters
    {
        std::array<Biquad, 2> analysis;
        std::array<std::array<Biquad, 2>, 2> synthesis;
    };
    struct Shape
    {
        int bands = 0, chord = 0, key = 0, octave = 0;
        bool operator==(const Shape&) const = default;
    };

    // Peak-normalised (0 dB at the centre) band-pass.
    static BiquadCoefficients bandPass(double hertz, double q, double rate)
    {
        const auto w = juce::MathConstants<double>::twoPi * hertz / rate;
        const auto alpha = std::sin(w) / (2.0 * q);
        const auto a0 = 1.0 + alpha;
        return { alpha / a0, 0.0, -alpha / a0, -2.0 * std::cos(w) / a0, (1.0 - alpha) / a0 };
    }

    void layOutBands()
    {
        bandCount = 8 * (built.bands + 1);
        const auto low = 90.0, high = std::min(9000.0, rate * .42);
        const auto ratio = std::pow(high / low, 1.0 / (bandCount - 1));
        q = std::sqrt(ratio) / (ratio - 1.0) * 1.2;
        for (int b = 0; b < bandCount; ++b)
        {
            centres[static_cast<size_t>(b)] = low * std::pow(ratio, b);
            analysis[static_cast<size_t>(b)] = bandPass(centres[static_cast<size_t>(b)], q, rate);
        }
        leanBands();
        filters = {};
        modulatorLevels = {};
        carrierLevels = {};
        moveFormants(formant.getTargetValue());
    }

    // Which end of the voice a carrier leans on: nine decibels either way across the bank, which is a tilt a
    // listener hears as the carrier's own weight rather than as an equaliser somebody left on.
    void leanBands()
    {
        const auto tilt = character(carrier).tilt;
        for (int b = 0; b < bandCount; ++b)
        {
            const auto u = bandCount > 1 ? static_cast<float>(b) / static_cast<float>(bandCount - 1) : .5f;
            lean[static_cast<size_t>(b)] = std::exp2(tilt * (2.0f * u - 1.0f) * 1.5f);
        }
        leanFor = carrier;
    }

    // Formant moves the bands the carrier is shaped in, so the voice's resonances sit higher or lower.
    void moveFormants(float semitones)
    {
        shiftedFor = semitones;
        const auto factor = std::pow(2.0, semitones / 12.0);
        for (int b = 0; b < bandCount; ++b)
            synthesis[static_cast<size_t>(b)] = bandPass(std::min(centres[static_cast<size_t>(b)] * factor, rate * .45), q, rate);
    }

    void tuneVoices(const VocoderControls& controls)
    {
        const auto& chord = Harmony::intervals(controls.chord);
        const auto root = Harmony::root(controls.key, controls.octave) + 12; // a sung register
        voiceCount = 0;
        for (size_t n = 0; n < chord.size() && n < 5; ++n)
            for (int side = 0; side < 2 && voiceCount < maxVoices; ++side)
            {
                auto& voice = voices[static_cast<size_t>(voiceCount++)];
                const auto cents = side == 0 ? -7.0 : 7.0;
                voice.step = Harmony::hertz(root + chord[n]) * std::pow(2.0, cents / 1200.0) / rate;
                voice.pan = side == 0 ? -1.0f : 1.0f;
            }
        rootStep = Harmony::hertz(root) / rate;
    }

    // Saw and square with polyBLEP edges, so the carrier does not alias.
    static double blep(double t, double dt)
    {
        if (t < dt)
        {
            t /= dt;
            return t + t - t * t - 1.0;
        }
        if (t > 1.0 - dt)
        {
            t = (t - 1.0) / dt;
            return t * t + t + t + 1.0;
        }
        return 0.0;
    }

    static double saw(double phase, double step) { return 2.0 * phase - 1.0 - blep(phase, step); }

    static double square(double phase, double step)
    {
        auto value = phase < .5 ? 1.0 : -1.0;
        value += blep(phase, step);
        auto shifted = phase + .5;
        shifted -= std::floor(shifted);
        return value - blep(shifted, step);
    }

    std::array<float, 2> carrierFrame()
    {
        std::array<float, 2> out {};
        const auto advance = [](Voice& voice)
        {
            voice.phase += voice.step;
            voice.phase -= std::floor(voice.phase);
        };
        switch (carrier)
        {
            case 0: // Choir: two detuned saws per note, one each side.
            case 4: // Organ: square waves on the chord.
                for (int v = 0; v < voiceCount; ++v)
                {
                    auto& voice = voices[static_cast<size_t>(v)];
                    const auto sample = static_cast<float>(carrier == 0 ? saw(voice.phase, voice.step) : square(voice.phase, voice.step));
                    out[voice.pan < 0 ? 0 : 1] += sample;
                    advance(voice);
                }
                break;
            case 1: // Robot: one saw on the root.
            {
                single.step = rootStep;
                const auto sample = static_cast<float>(saw(single.phase, single.step));
                out = { sample, sample };
                advance(single);
                break;
            }
            case 2: // Buzz: a narrow pulse train on the root, every harmonic equally loud.
            {
                single.step = rootStep;
                const auto sample = single.phase < single.step ? 1.0f : 0.0f;
                out = { sample, sample };
                advance(single);
                break;
            }
            case 5: // Glass: a sine with odd partials over it, hollow and bell-like. Integer ratios only, so a
                    // partial stays continuous across a phase wrap without needing its own accumulator.
                for (int v = 0; v < voiceCount; ++v)
                {
                    auto& voice = voices[static_cast<size_t>(v)];
                    const auto angle = juce::MathConstants<double>::twoPi * voice.phase;
                    const auto limit = .5 / std::max(voice.step, 1.0e-9);   // highest harmonic below Nyquist
                    auto sample = std::sin(angle);
                    if (3.0 < limit) sample += .30 * std::sin(3.0 * angle);
                    if (5.0 < limit) sample += .12 * std::sin(5.0 * angle);
                    out[voice.pan < 0 ? 0 : 1] += static_cast<float>(.8 * sample);
                    advance(voice);
                }
                break;
            case 6: // Reed: a pulse whose width breathes, built as the difference of two saws so it stays
                    // band-limited by the same polyBLEP edges.
            {
                pwmPhase += pwmStep;
                pwmPhase -= std::floor(pwmPhase);
                const auto width = .5 + .35 * std::sin(juce::MathConstants<double>::twoPi * pwmPhase);
                for (int v = 0; v < voiceCount; ++v)
                {
                    auto& voice = voices[static_cast<size_t>(v)];
                    auto shifted = voice.phase + width;
                    shifted -= std::floor(shifted);
                    const auto sample = .5 * (saw(voice.phase, voice.step) - saw(shifted, voice.step));
                    out[voice.pan < 0 ? 0 : 1] += static_cast<float>(sample);
                    advance(voice);
                }
                break;
            }
            case 7: // Sub: a sine an octave under the root with the root itself over it, so the input sings
                    // as bass instead of as a voice.
            {
                single.step = .5 * rootStep;
                const auto angle = juce::MathConstants<double>::twoPi * single.phase;
                const auto sample = static_cast<float>(std::sin(angle) + .35 * std::sin(2.0 * angle));
                out = { sample, sample };
                advance(single);
                break;
            }
            case 8: // Metal: every note ring-modulated by an inharmonic partner a tritone-ish ratio above, which
                    // turns the chord tuned-metallic. Needs its own accumulator because the ratio is irrational.
                for (int v = 0; v < voiceCount; ++v)
                {
                    auto& voice = voices[static_cast<size_t>(v)];
                    auto& aux = auxPhase[static_cast<size_t>(v)];
                    aux += std::min(voice.step * 1.4142135623730951, .49);
                    aux -= std::floor(aux);
                    const auto sample = std::sin(juce::MathConstants<double>::twoPi * voice.phase)
                                      * std::sin(juce::MathConstants<double>::twoPi * aux);
                    out[voice.pan < 0 ? 0 : 1] += static_cast<float>(sample);
                    advance(voice);
                }
                break;
            case 3:  // Whisper: noise. Also the safe landing for a carrier index from a newer session.
            default:
                out = { random.nextFloat() * 2.0f - 1.0f, random.nextFloat() * 2.0f - 1.0f };
                break;
        }
        return out;
    }

    void reset()
    {
        filters = {};
        modulatorLevels = {};
        carrierLevels = {};
        sibilant = {};
        auxPhase = {};
        pwmPhase = 0;
    }

    std::array<Voice, maxVoices> voices;
    std::array<double, maxVoices> auxPhase {};   // Metal's inharmonic partner, one per voice
    double pwmPhase = 0, pwmStep = 0;            // Reed's pulse-width LFO
    Voice single;
    int voiceCount = 0, carrier = 0, bandCount = 16;
    double rootStep = 0, q = 4;
    std::array<double, maxBands> centres {};
    std::array<BiquadCoefficients, maxBands> analysis, synthesis;
    std::array<BandFilters, maxBands> filters;
    std::array<float, maxBands> modulatorLevels {};
    std::array<std::array<float, 2>, maxBands> carrierLevels {};
    Biquad sibilant;
    BiquadCoefficients sibilantCoefficients;
    Shape built;
    juce::SmoothedValue<float> formant, sibilance, mix;
    juce::Random random;
    double rate = 48000;
    float attack = 1, release = 1, carrierFollow = 1, shiftedFor = 1000;
    LoudnessMatch match;
    std::array<std::atomic<float>, maxBands> shown {};
    std::atomic<int> shownBands { 16 };
    std::array<float, maxBands> lean {};
    int leanFor = -1;
    int meterCountdown = 0;
};
}
