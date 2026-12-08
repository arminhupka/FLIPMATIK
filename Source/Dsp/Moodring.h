#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "Effects.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

// MOODRING. The card changes a sample's chord without changing anything else: the loop keeps its tempo, its
// groove, its drums and its key centre, and the third of the chord walks down a semitone, so a major loop is
// now a minor one.
//
// Every tool that can do this today is an offline note editor -- Melodyne's direct note access, SpectraLayers,
// RipX -- where a producer finds the third by hand, drags it, and renders. Nothing does it live, as an effect,
// on a channel. That is the whole point of this card, and it is why the mechanism below is a sinusoidal model
// rather than a pitch shifter: a pitch shifter moves EVERYTHING by one interval, which is a transposition and
// not a change of mood, and no amount of it will turn a major third into a minor one.
//
// What happens to one frame:
//
//   1. A 4096-point analysis, with each bin's instantaneous frequency from its phase advance. That resolution
//      is what lets a chord's notes be told apart at all; a bin number alone is far too coarse.
//   2. Peaks are picked against the frame's own local mean, so a tonal partial is distinguished from the noise
//      floor and a snare does not arrive as four hundred notes.
//   3. Peaks are sieved into NOTES: the strongest unclaimed peak proposes a fundamental, its sub-multiples are
//      checked in case it is really somebody's harmonic, and then every peak near a multiple of it is claimed.
//      This grouping is the part that makes the card sound like music instead of like a spectral accident: a
//      note's whole harmonic stack has to travel together or its timbre is left behind.
//   4. The note's pitch class, taken against the key, is looked up in the chosen mood, which says how many
//      semitones it moves. Most classes move by nothing; that is the point.
//   5. Each claimed bin is deposited at its new frequency with a phase accumulator advancing at the NEW rate,
//      summed as complex numbers. A magnitude copy alone cancels across the overlapping frames.
//   6. Everything no note claimed -- drums, breath, noise, room -- passes through untouched. That is what keeps
//      the beat where it was while the harmony moves.
//
// Known limits, stated rather than hidden: two partials closer together than about 12 Hz cannot be separated,
// so a dense chord voiced below C2 will move as one object. Anything inharmonic (a cymbal, a heavily distorted
// guitar) has no fundamental to find and is left in the residual, which is the right answer but means the card
// does nothing to it.
namespace rack
{
inline constexpr int moodWindow = 4096;
inline constexpr int moodHop = moodWindow / 4;
inline constexpr int moodBins = moodWindow / 2 + 1;
inline constexpr int moodPeaks = 64;       // the strongest peaks a frame may consider
inline constexpr int moodVoices = 8;       // notes a frame may move
inline constexpr int moodPartials = 16;    // harmonics that travel with a note
inline constexpr int moodClasses = 12;

struct MoodringControls
{
    float flip = 1;    // 0 to 1; how far the notes move toward the new mood. 0 is the input exactly.
    float grip = .5f;  // 0 to 1; how much of the spectrum counts as tonal and may be moved
    float body = 1;    // 0 to 1; how much of each note's harmonic stack travels with its fundamental
    float sift = .5f;  // 0 only what no note claimed, 1 only the moved notes, .5 both at full level
    float mix = 1;
    int mood = 0;      // see moodNames()
    int key = 0;       // 0 Auto, then the twelve roots; see keyNames()
    int voices = 6;    // 1 to moodVoices
};

// What the card's screen shows: how much of each pitch class is sounding, where each one is being sent, and
// which root the card is working against.
struct MoodringPicture
{
    std::array<float, moodClasses> chroma {};
    std::array<float, moodClasses> offset {};
    int root = 0;
    bool active = false;
};

class Moodring
{
public:
    // APPEND ONLY: a saved session stores the index.
    static juce::StringArray moodNames()
    {
        return { "Minor", "Major", "Dorian", "Phrygian", "Lydian", "Mixolydian", "Harmonic", "Suspend",
                 "Diminish", "Augment" };
    }

    static juce::StringArray keyNames()
    {
        return { "Auto", "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    }

    // Semitones each pitch class moves, indexed from the key's root. Written as the alteration a musician would
    // name: Minor is "flatten the third, the sixth and the seventh", which is what turns a major loop minor.
    static const std::array<float, moodClasses>& mood(int which)
    {
        //                                  1   b2   2   b3   3   4  b5   5  b6   6  b7   7
        static const std::array<std::array<float, moodClasses>, 10> moods {{
            { 0,  0,  0,  0, -1,  0,  0,  0,  0, -1,  0, -1 },   // Minor: major becomes natural minor
            { 0,  0,  0, +1,  0,  0,  0,  0, +1,  0, +1,  0 },   // Major: minor becomes major
            { 0,  0,  0,  0, -1,  0,  0,  0,  0,  0,  0, -1 },   // Dorian: minor third, major sixth
            { 0,  0, -1,  0, -1,  0,  0,  0,  0, -1,  0, -1 },   // Phrygian: the flat second as well
            { 0,  0,  0,  0,  0, +1,  0,  0,  0,  0,  0,  0 },   // Lydian: the sharp fourth alone
            { 0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0, -1 },   // Mixolydian: the flat seventh alone
            { 0,  0,  0,  0, -1,  0,  0,  0,  0, -1,  0,  0 },   // Harmonic: minor with its major seventh kept
            { 0,  0,  0, +2,  0,  0,  0,  0,  0,  0,  0,  0 },   // Suspend: either third becomes the fourth
            { 0,  0,  0,  0, -1,  0,  0, -1,  0,  0,  0,  0 },   // Diminish: flat third and flat fifth
            { 0,  0,  0,  0,  0,  0,  0, +1,  0,  0,  0,  0 }    // Augment: the sharp fifth
        }};
        auto& chosen = moods[static_cast<size_t>(juce::jlimit(0, static_cast<int>(moods.size()) - 1, which))];
        return chosen;
    }

    void prepare(double rate, MoodringControls controls)
    {
        sampleRate = juce::jmax(8000.0, rate);
        fft = std::make_unique<juce::dsp::FFT>(12);   // 4096
        hann.assign(moodWindow, 0.0f);
        auto squared = 0.0;
        for (int i = 0; i < moodWindow; ++i)
        {
            hann[static_cast<size_t>(i)] = .5f - .5f * std::cos(juce::MathConstants<float>::twoPi
                                                                * static_cast<float>(i) / static_cast<float>(moodWindow));
            squared += static_cast<double>(hann[static_cast<size_t>(i)]) * hann[static_cast<size_t>(i)];
        }
        // The window's own overlap-add gain, and the transform's own scaling, both measured rather than
        // assumed: a unit impulse must come back as one, so Flip 0 is the input at unity and not at some
        // factor of the window length.
        std::vector<float> probe(2 * moodWindow, 0.0f);
        probe[0] = 1.0f;
        fft->performRealOnlyForwardTransform(probe.data(), true);
        fft->performRealOnlyInverseTransform(probe.data());
        const auto roundTrip = std::abs(probe[0]) > 1e-9f ? 1.0f / probe[0] : 1.0f;
        overlapScale = roundTrip * static_cast<float>(moodHop / (squared / moodWindow) / moodWindow);

        ringMask = 2 * static_cast<int64_t>(moodWindow) - 1;
        for (auto& channel : channels)
        {
            channel.ring.assign(static_cast<size_t>(2 * moodWindow), 0.0f);
            channel.out.assign(static_cast<size_t>(2 * moodWindow), 0.0f);
            channel.work.assign(static_cast<size_t>(2 * moodWindow), 0.0f);
            for (auto* v : { &channel.mag, &channel.ph, &channel.prevPh, &channel.inst, &channel.prevInst,
                             &channel.acc, &channel.outRe, &channel.outIm, &channel.mean })
                v->assign(moodBins, 0.0f);
            channel.running.assign(moodBins + 1, 0.0f);
            channel.claimed.assign(moodBins, 0);
            channel.nextStart = 0;
            channel.cold = true;
        }
        // Each channel's frames land on a different sample, so the heavy work is never on one callback edge.
        channels[0].nextStart = 0;
        channels[1].nextStart = moodHop / 2;
        written = 0;
        chroma.fill(0.0f);
        detected = 0;
        initialise(flip, sampleRate, juce::jlimit(0.0f, 1.0f, controls.flip), .03);
        initialise(grip, sampleRate, juce::jlimit(0.0f, 1.0f, controls.grip), .05);
        initialise(body, sampleRate, juce::jlimit(0.0f, 1.0f, controls.body), .05);
        initialise(sift, sampleRate, juce::jlimit(0.0f, 1.0f, controls.sift), .05);
        initialise(mix, sampleRate, juce::jlimit(0.0f, 1.0f, controls.mix), .02);
        initialise(presentValue, sampleRate, 1.0f, .05);
        setTargets(controls);
    }

    void setPresent(bool inPath, bool immediately = false)
    {
        if (immediately)
            presentValue.setCurrentAndTargetValue(inPath ? 1.0f : 0.0f);
        else
            presentValue.setTargetValue(inPath ? 1.0f : 0.0f);
    }

    void beginBlock(MoodringControls controls, const juce::AudioPlayHead*) { setTargets(controls); }

    void setTargets(MoodringControls controls)
    {
        flip.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.flip));
        grip.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.grip));
        body.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.body));
        sift.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.sift));
        mix.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.mix));
        moodIndex = juce::jlimit(0, moodNames().size() - 1, controls.mood);
        keyIndex = juce::jlimit(0, moodClasses, controls.key);
        voices = juce::jlimit(1, moodVoices, controls.voices);
    }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto count = juce::jlimit(1, 2, channelCount);
        const auto flipping = flip.getNextValue();
        const auto gripping = grip.getNextValue();
        const auto bodying = body.getNextValue();
        const auto sifting = sift.getNextValue();
        const auto blend = mix.getNextValue() * juce::jlimit(0.0f, 1.0f, wet);
        // While the card is out of the signal path it must add no latency at all, exactly as Prism and Postcard
        // do: the host is told the card's latency only while it is present, so a card that kept delaying after
        // being taken out would push the whole rack a window late against a compensation that had gone.
        const auto presence = presentValue.getNextValue();
        const std::array<float, 2> live { samples[0], samples[1] };

        for (int c = 0; c < count; ++c)
            channels[static_cast<size_t>(c)].ring[static_cast<size_t>(written & ringMask)] = samples[static_cast<size_t>(c)];
        ++written;

        for (int c = 0; c < count; ++c)
        {
            auto& channel = channels[static_cast<size_t>(c)];
            while (channel.nextStart + moodWindow <= written)
            {
                frame(channel, channel.nextStart, flipping, gripping, bodying, sifting, c == 0);
                channel.nextStart += moodHop;
            }
        }

        // The card's own latency: one whole window, so every output sample has all four frames over it.
        const auto read = written - 1 - moodWindow;
        for (int c = 0; c < count; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            auto& channel = channels[cs];
            const auto slot = static_cast<size_t>(read & ringMask);
            const auto delayed = read >= 0 ? channel.ring[slot] : 0.0f;
            auto processed = delayed;
            if (read >= 0)
            {
                processed = channel.out[slot];
                channel.out[slot] = 0.0f;
            }
            auto result = delayed + (processed - delayed) * blend;
            result = std::lerp(live[cs], result, presence);
            samples[cs] = std::isfinite(result) ? result : live[cs];
        }

        if (--publishIn <= 0)
        {
            publishIn = static_cast<int>(sampleRate / 60.0);
            const auto& mapping = mood(moodIndex);
            const auto root = workingRoot();
            for (int p = 0; p < moodClasses; ++p)
            {
                shownChroma[static_cast<size_t>(p)].store(chroma[static_cast<size_t>(p)], std::memory_order_relaxed);
                const auto degree = ((p - root) % moodClasses + moodClasses) % moodClasses;
                shownOffset[static_cast<size_t>(p)].store(mapping[static_cast<size_t>(degree)] * flipping,
                                                          std::memory_order_relaxed);
            }
            shownRoot.store(root, std::memory_order_relaxed);
        }
    }

    int latencySamples() const { return moodWindow; }

    // Which root the card is working against: the one the producer chose, or the one it heard.
    int workingRoot() const { return keyIndex == 0 ? detected : keyIndex - 1; }

    MoodringPicture picture() const
    {
        MoodringPicture result;
        for (int p = 0; p < moodClasses; ++p)
        {
            result.chroma[static_cast<size_t>(p)] = shownChroma[static_cast<size_t>(p)].load(std::memory_order_relaxed);
            result.offset[static_cast<size_t>(p)] = shownOffset[static_cast<size_t>(p)].load(std::memory_order_relaxed);
        }
        result.root = shownRoot.load(std::memory_order_relaxed);
        return result;
    }

private:
    struct Channel
    {
        std::vector<float> ring, out, work, mag, ph, prevPh, inst, prevInst, acc, outRe, outIm, mean, running;
        std::vector<uint8_t> claimed;
        int64_t nextStart = 0;
        bool cold = true;
    };

    static float wrap(float x)
    {
        return x - juce::MathConstants<float>::twoPi * std::round(x / juce::MathConstants<float>::twoPi);
    }

    void frame(Channel& c, int64_t start, float flipping, float gripping, float bodying, float sifting, bool picture)
    {
        for (int i = 0; i < moodWindow; ++i)
            c.work[static_cast<size_t>(i)] = c.ring[static_cast<size_t>((start + i) & ringMask)] * hann[static_cast<size_t>(i)];
        std::fill(c.work.begin() + moodWindow, c.work.end(), 0.0f);
        fft->performRealOnlyForwardTransform(c.work.data(), true);

        const auto step = juce::MathConstants<float>::twoPi * static_cast<float>(moodHop) / static_cast<float>(moodWindow);
        const auto perHop = static_cast<float>(sampleRate) / (juce::MathConstants<float>::twoPi * moodHop);
        const auto perBin = static_cast<float>(sampleRate) / static_cast<float>(moodWindow);
        auto loudest = 1.0e-12f;
        for (int k = 0; k < moodBins; ++k)
        {
            const auto ks = static_cast<size_t>(k);
            const auto re = c.work[2 * ks], im = c.work[2 * ks + 1];
            c.mag[ks] = std::sqrt(re * re + im * im);
            c.ph[ks] = std::atan2(im, re);
            const auto expected = step * static_cast<float>(k);
            const auto before = c.inst[ks];
            c.inst[ks] = expected + wrap(c.ph[ks] - c.prevPh[ks] - expected);
            c.prevInst[ks] = before;
            c.prevPh[ks] = c.ph[ks];
            loudest = juce::jmax(loudest, c.mag[ks]);
        }
        if (c.cold)
        {
            c.cold = false;
            c.acc = c.ph;
        }

        // The neighbourhood floor each bin is judged against: the mean over the thirty-one bins around it,
        // from a prefix sum. Wide on purpose. A narrow smoother is dominated by the peak it is meant to be the
        // background of, so an isolated sine reads barely twice its own floor and cannot be told from noise;
        // over thirty-one bins a pure partial reads about twelve times its floor and a noise peak about three.
        {
            constexpr auto half = 15;
            c.running[0] = 0.0f;
            for (int k = 0; k < moodBins; ++k)
                c.running[static_cast<size_t>(k + 1)] = c.running[static_cast<size_t>(k)] + c.mag[static_cast<size_t>(k)];
            for (int k = 0; k < moodBins; ++k)
            {
                const auto from = juce::jmax(0, k - half), to = juce::jmin(moodBins, k + half + 1);
                c.mean[static_cast<size_t>(k)] = (c.running[static_cast<size_t>(to)] - c.running[static_cast<size_t>(from)])
                                               / static_cast<float>(to - from);
            }
        }

        std::fill(c.claimed.begin(), c.claimed.end(), static_cast<uint8_t>(0));
        std::fill(c.outRe.begin(), c.outRe.end(), 0.0f);
        std::fill(c.outIm.begin(), c.outIm.end(), 0.0f);

        // ---- peaks ---------------------------------------------------------------------------------------
        // What makes a bin a NOTE rather than a bump.
        //
        // The obvious test -- stands well above its neighbourhood -- does not work, and it is worth saying why,
        // because it looks like it should. Measured over a wide window, a chord's own partials inflate each
        // other's floor: the thirty-one bins around the third of a triad contain the root and the fifth, so the
        // third reads four times its "background" while an isolated sine reads twelve, and no threshold can
        // hold both. Narrow the window and the peak becomes its own background instead. Either way a tonal
        // partial and a noise peak end up on the same side of the line.
        //
        // What actually separates them is STEADINESS. A partial holds its instantaneous frequency from one
        // frame to the next to a small fraction of a bin; a noise peak wanders by a bin or more every hop,
        // because there is no oscillator under it. So the gate is mostly a frequency-stability test, with only
        // a weak level test beside it. The side effect is a good one: during the first frames of a transient
        // nothing is steady yet, so attacks are left exactly where they are.
        const auto steadyBins = .06f + .5f * gripping;
        const auto overLocal = 2.2f - 1.0f * gripping;
        const auto overFrame = loudest * (.02f - .019f * gripping);
        std::array<int, moodPeaks> peak {};
        std::array<float, moodPeaks> peakLevel {};
        auto peaks = 0;
        const auto lowestBin = juce::jmax(2, static_cast<int>(30.0 * moodWindow / sampleRate));
        const auto highestBin = juce::jmin(moodBins - 2, static_cast<int>(6000.0 * moodWindow / sampleRate));
        for (int k = lowestBin; k <= highestBin; ++k)
        {
            const auto ks = static_cast<size_t>(k);
            const auto here = c.mag[ks];
            if (here <= c.mag[ks - 1] || here < c.mag[ks + 1] || here < overFrame
                || here < c.mean[ks] * overLocal
                || std::abs(c.inst[ks] - c.prevInst[ks]) > steadyBins * step)
                continue;
            if (peaks < moodPeaks)
            {
                peak[static_cast<size_t>(peaks)] = k;
                peakLevel[static_cast<size_t>(peaks)] = here;
                ++peaks;
            }
            else
            {
                // Keep the strongest: find the weakest held and replace it if this one beats it.
                auto weakest = 0;
                for (int p = 1; p < moodPeaks; ++p)
                    if (peakLevel[static_cast<size_t>(p)] < peakLevel[static_cast<size_t>(weakest)])
                        weakest = p;
                if (here > peakLevel[static_cast<size_t>(weakest)])
                {
                    peak[static_cast<size_t>(weakest)] = k;
                    peakLevel[static_cast<size_t>(weakest)] = here;
                }
            }
        }

        // Strongest first, so the loudest thing in the frame gets to be a fundamental before anything else.
        std::array<int, moodPeaks> order {};
        for (int p = 0; p < peaks; ++p)
            order[static_cast<size_t>(p)] = p;
        std::sort(order.begin(), order.begin() + peaks, [&](int a, int b)
                  { return peakLevel[static_cast<size_t>(a)] > peakLevel[static_cast<size_t>(b)]; });

        const auto& mapping = mood(moodIndex);
        const auto root = workingRoot();
        std::array<float, moodClasses> heard {};
        // Whether this MOOD moves anything, decided before a single peak is looked at -- not whether this one
        // frame happened to find a note to move. Deciding it per frame was a subtle mistake: a frame that found
        // nothing passed itself through whole, which quietly ignored Sift and let the untouched material back
        // in underneath, so the knob did different things in different frames of the same note.
        auto canMove = flipping > 0.0f;
        if (canMove)
        {
            canMove = false;
            for (const auto step : mapping)
                if (step != 0.0f)
                    canMove = true;
        }
        auto notes = 0;
        std::array<bool, moodPeaks> taken {};

        for (int index = 0; canMove && index < peaks && notes < voices; ++index)
        {
            const auto self = order[static_cast<size_t>(index)];
            if (taken[static_cast<size_t>(self)])
                continue;
            auto fundamental = static_cast<float>(c.inst[static_cast<size_t>(peak[static_cast<size_t>(self)])]) * perHop;
            if (!(fundamental > 20.0f))
                continue;

            // This peak may be somebody's harmonic. If a sub-multiple of it is also sounding, that is the real
            // note, and moving the harmonic on its own would tear the note's timbre in half.
            for (int divisor = 4; divisor >= 2; --divisor)
            {
                const auto below = fundamental / static_cast<float>(divisor);
                if (below < 25.0f)
                    continue;
                for (int p = 0; p < peaks; ++p)
                {
                    const auto frequency = static_cast<float>(c.inst[static_cast<size_t>(peak[static_cast<size_t>(p)])]) * perHop;
                    if (std::abs(frequency - below) < below * .03f
                        && peakLevel[static_cast<size_t>(p)] > peakLevel[static_cast<size_t>(self)] * .08f)
                    {
                        fundamental = below;
                        divisor = 1;   // stop at the lowest viable fundamental
                        break;
                    }
                }
            }

            const auto semitone = 69.0f + 12.0f * std::log2(fundamental / 440.0f);
            const auto pitchClass = ((static_cast<int>(std::lround(semitone)) % moodClasses) + moodClasses) % moodClasses;
            const auto degree = ((pitchClass - root) % moodClasses + moodClasses) % moodClasses;
            const auto offset = mapping[static_cast<size_t>(degree)] * flipping;
            heard[static_cast<size_t>(pitchClass)] += peakLevel[static_cast<size_t>(self)];
            ++notes;

            const auto ratio = std::exp2(offset / 12.0f);

            // Claim this note's partials and send them to their new frequencies. Body decides how much of the
            // stack travels: at 0 only the fundamental sounds and the note comes out hollow and glassy, at 1
            // the whole timbre arrives with it.
            for (int harmonic = 1; harmonic <= moodPartials; ++harmonic)
            {
                const auto want = fundamental * static_cast<float>(harmonic);
                if (want > sampleRate * .45)
                    break;
                auto found = -1;
                for (int p = 0; p < peaks; ++p)
                {
                    if (taken[static_cast<size_t>(p)])
                        continue;
                    const auto frequency = static_cast<float>(c.inst[static_cast<size_t>(peak[static_cast<size_t>(p)])]) * perHop;
                    if (std::abs(frequency - want) < want * .025f + 12.0f)
                    {
                        found = p;
                        break;
                    }
                }
                if (found < 0)
                    continue;
                taken[static_cast<size_t>(found)] = true;
                const auto gain = harmonic == 1 ? 1.0f : bodying;
                const auto at = peak[static_cast<size_t>(found)];
                const auto as = static_cast<size_t>(at);
                // ONE phase accumulator for the whole partial, carried on its peak bin, advancing at the
                // partial's NEW frequency. A per-bin accumulator looks equivalent and is not: the bins across
                // a partial's main lobe each read a slightly different instantaneous frequency, so they drift
                // out of step over a few frames and what was a note becomes a hiss.
                c.acc[as] = wrap(c.acc[as] + ratio * c.inst[as]);

                // Where the partial really is, and where it is going, in fractional bins. The peak's bin
                // NUMBER is not its position: a note sits wherever it likes between two bins, and that is why
                // the instantaneous frequency is what gets scaled here.
                const auto source = static_cast<float>(c.inst[as]) * perHop / perBin;
                const auto landing = source * ratio;
                const auto travel = landing - source;

                // Rebuilding the partial's main lobe where it is going, rather than copying its bins there.
                //
                // This is the part that decides whether the card works at all. The analysis lobe of a
                // Hann-windowed partial has a phase that FLIPS BY PI from one bin to the next -- the window's
                // own linear phase -- so neighbouring bins are nearly opposite in sign. Any attempt to land a
                // lobe between two bins by sharing each bin's complex value across both of them therefore
                // mixes values that are pi apart, and they cancel: measured, the moved note came back at a
                // sixth of its level while sitting at exactly the right frequency. An octave hides the problem
                // (bin centres land on bin centres) and a semitone exposes it.
                //
                // So the lobe is written out instead of copied. Its SHAPE is read off the measured magnitudes,
                // which are smooth and positive and may safely be interpolated, and its PHASE is put back
                // analytically: the accumulator for the partial, plus the window's own pi-per-bin term taken
                // from the partial's new centre. At ratio one this reduces to the measured lobe again, with a
                // constant rotation that nobody can hear.
                const auto firstBin = static_cast<int>(std::ceil(landing - 3.0f));
                const auto lastBin = static_cast<int>(std::floor(landing + 3.0f));
                for (int target = firstBin; target <= lastBin; ++target)
                {
                    if (target < 1 || target >= moodBins)
                        continue;
                    const auto from = static_cast<float>(target) - travel;
                    const auto below = static_cast<int>(std::floor(from));
                    if (below < 0 || below + 1 >= moodBins)
                        continue;
                    const auto part = from - static_cast<float>(below);
                    const auto level = std::lerp(c.mag[static_cast<size_t>(below)],
                                                 c.mag[static_cast<size_t>(below + 1)], part) * gain;
                    if (level <= 0.0f)
                        continue;
                    const auto turn = c.acc[as] - juce::MathConstants<float>::pi
                                                      * (static_cast<float>(target) - landing);
                    c.outRe[static_cast<size_t>(target)] += level * std::cos(turn);
                    c.outIm[static_cast<size_t>(target)] += level * std::sin(turn);
                }

                // The bins the partial has left. Claimed, so they are not also passed through as residual:
                // without this the old note is still sounding under the new one and the chord is a cluster.
                for (int side = -3; side <= 3; ++side)
                {
                    const auto k = at + side;
                    if (k < 1 || k >= moodBins - 1)
                        continue;
                    const auto ks = static_cast<size_t>(k);
                    if (side != 0 && c.mag[ks] > c.mag[as])
                        continue;
                    c.claimed[ks] = 1;
                }
            }
        }

        if (picture)
        {
            auto peakChroma = 1.0e-9f;
            for (const auto value : heard)
                peakChroma = juce::jmax(peakChroma, value);
            for (int p = 0; p < moodClasses; ++p)
            {
                const auto ps = static_cast<size_t>(p);
                const auto level = heard[ps] / peakChroma;
                chroma[ps] += (level - chroma[ps]) * .25f;
                // The running chroma the Auto key reads, over a few seconds rather than one frame.
                history[ps] += (heard[ps] / peakChroma - history[ps]) * .02f;
            }
            if (--detectIn <= 0)
            {
                detectIn = 8;
                detectKey();
            }
        }

        // ---- back to the time domain ---------------------------------------------------------------------
        // Nothing can move: this mood leaves every class where it is, or Flip is at zero. Then the frame goes
        // back untouched and the card is its own input to within the window's own overlap-add.
        const auto tonal = juce::jmin(1.0f, 2.0f * sifting);
        const auto residual = juce::jmin(1.0f, 2.0f * (1.0f - sifting));
        for (int k = 0; k < moodBins; ++k)
        {
            const auto ks = static_cast<size_t>(k);
            auto re = 0.0f, im = 0.0f;
            if (!canMove)
            {
                re = c.mag[ks] * std::cos(c.ph[ks]);
                im = c.mag[ks] * std::sin(c.ph[ks]);
            }
            else
            {
                re = c.outRe[ks] * tonal;
                im = c.outIm[ks] * tonal;
                if (c.claimed[ks] == 0)
                {
                    re += c.mag[ks] * std::cos(c.ph[ks]) * residual;
                    im += c.mag[ks] * std::sin(c.ph[ks]) * residual;
                }
            }
            c.work[2 * ks] = re;
            c.work[2 * ks + 1] = im;
        }
        c.work[1] = 0.0f;
        c.work[static_cast<size_t>(moodWindow) + 1] = 0.0f;
        fft->performRealOnlyInverseTransform(c.work.data());
        for (int i = 0; i < moodWindow; ++i)
            c.out[static_cast<size_t>((start + i) & ringMask)] +=
                c.work[static_cast<size_t>(i)] * hann[static_cast<size_t>(i)] * overlapScale;
    }

    // Which root the material is in, from the running chroma. Both the major and the minor template are tried
    // at all twelve rotations and the best-fitting rotation wins; only its root is used, since the producer
    // chooses the mood themselves.
    void detectKey()
    {
        static constexpr std::array<float, moodClasses> major { 1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1 };
        static constexpr std::array<float, moodClasses> minor { 1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0 };
        auto best = -1.0f;
        auto at = detected;
        auto total = 0.0f;
        for (const auto value : history)
            total += value;
        if (total < 1.0e-4f)
            return;
        for (int rotation = 0; rotation < moodClasses; ++rotation)
            for (const auto* templateOf : { &major, &minor })
            {
                auto score = 0.0f;
                for (int p = 0; p < moodClasses; ++p)
                {
                    const auto degree = ((p - rotation) % moodClasses + moodClasses) % moodClasses;
                    // On a scale degree it counts for it, off one it counts against: a rotation is only right
                    // if what is sounding fits inside it.
                    score += history[static_cast<size_t>(p)]
                           * ((*templateOf)[static_cast<size_t>(degree)] > 0 ? 1.0f : -1.0f);
                }
                // The root and the fifth carry the most weight in deciding a key, so they are counted twice.
                score += history[static_cast<size_t>(rotation)]
                       + history[static_cast<size_t>((rotation + 7) % moodClasses)];
                if (score > best)
                {
                    best = score;
                    at = rotation;
                }
            }
        detected = at;
    }

    double sampleRate = 48000;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> hann;
    std::array<Channel, 2> channels;
    int64_t written = 0, ringMask = 0;
    float overlapScale = 1;
    int moodIndex = 0, keyIndex = 0, voices = 6, detected = 0, detectIn = 0, publishIn = 0;
    std::array<float, moodClasses> chroma {}, history {};

    juce::SmoothedValue<float> flip, grip, body, sift, mix, presentValue;

    std::array<std::atomic<float>, moodClasses> shownChroma {}, shownOffset {};
    std::atomic<int> shownRoot { 0 };
};
}
