#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Effects.h"
#include "Granular.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

// Riptide. Twenty-four bands, each with its own buffer and its own read speed — slower than real time, faster, or
// negative — so one hit comes apart along the spectrum and snaps back at each band's own next transient.
//
// See docs/superpowers/specs/2026-12-07-riptide-design.md, which says what this is and, more usefully, what it
// deliberately is not: not granular, not a phase vocoder, not a multiband delay and not a pitch shifter.
namespace rack
{
inline constexpr int riptideBands = 24;

// How far apart Spread at full can pull the bands, in octaves of read speed. Spread once ran to two octaves, a
// four-to-one ratio between the fastest band and the slowest, and everything past the first sixth of the knob was
// a smear nobody would use. The whole knob now covers what used to be its first fifteen percent, so the usable
// range has the entire travel and the fine end is reachable: at Spread 100 the fastest band reads 1.23 times real
// time and the slowest 0.81, which is as far apart as the card stays musical.
inline constexpr float spreadOctaves = .3f;

struct RiptideControls
{
    float spread = .5f;   // 0 to 1; how far apart the read speeds are. 0 is every band at speed one.
    float tilt = 0;       // -1 to 1; which end of the spectrum drags and which runs ahead
    float reverse = 0;    // 0 to 1; how many bands run backwards, from the top of the spectrum down
    float spanMs = 60;    // 20 to 120; how far a band may drift before it is pulled back regardless
    int catchMode = 0;    // 0 a band's own transient, then GranularCloud::divisionNames offset by one
    float grip = .25f;    // 0 to 1; a snap at 0, a glide at 1
    float mix = 1;
};

// What the card's screen shows: where each band's read head is, as a share of the span, and which bands have just
// been pulled back.
struct RiptidePicture
{
    std::array<float, riptideBands> offsets {};
    std::array<float, riptideBands> caught {};
    std::array<bool, riptideBands> backwards {};
    bool active = false;
};

class Riptide
{
public:
    // A band's own transient, or a tempo division. One parameter rather than two, so the card's header selector
    // can hold the whole choice. APPEND ONLY.
    static juce::StringArray catchNames()
    {
        juce::StringArray names { "Transient" };
        names.addArray(GranularCloud::divisionNames());
        return names;
    }

    void prepare(double rate, RiptideControls controls)
    {
        sampleRate = rate;
        tempo = 120;
        // Sized from the real sample rate rather than the highest one supported, so a 48 kHz session does not
        // carry a 96 kHz rack's memory. Twenty-four bands over two channels at 120 ms is about 1.6 MB a copy.
        const auto longest = static_cast<int>(std::ceil(.12 * rate)) + 4;
        auto size = 1;
        while (size < longest)
            size <<= 1;
        ringMask = size - 1;
        for (auto& channel : channels)
            for (auto& band : channel.bands)
            {
                band.ring.assign(static_cast<size_t>(size), 0.0f);
                band.low = 0;
                band.offset = 0;
                band.pull = 0;
                band.pullLeft = 0;
                band.fast = band.slow = 0;
                band.since = 0;
            }
        write = 0;
        countdown = 0;
        divisionCountdown = 0;
        buildCrossovers();
        initialise(spread, rate, controls.spread, .04);
        initialise(tilt, rate, controls.tilt, .04);
        initialise(reverse, rate, controls.reverse, .04);
        initialise(span, rate, juce::jlimit(20.0f, 120.0f, controls.spanMs), .05);
        initialise(grip, rate, controls.grip, .04);
        initialise(mix, rate, controls.mix, .02);
        setTargets(controls);
        computeSpeeds(controls.spread, controls.tilt, controls.reverse);
        for (auto& shown : shownOffsets)
            shown.store(0.0f, std::memory_order_relaxed);
        for (auto& shown : shownCaught)
            shown.store(0.0f, std::memory_order_relaxed);
    }

    void beginBlock(RiptideControls controls, const juce::AudioPlayHead* playHead)
    {
        setTargets(controls);
        if (playHead == nullptr)
            return;
        if (const auto position = playHead->getPosition())
            if (const auto bpm = position->getBpm(); bpm.hasValue() && *bpm > 1.0)
                tempo = *bpm;
    }

    void setTargets(RiptideControls controls)
    {
        spread.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.spread));
        tilt.setTargetValue(juce::jlimit(-1.0f, 1.0f, controls.tilt));
        reverse.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.reverse));
        span.setTargetValue(juce::jlimit(20.0f, 120.0f, controls.spanMs));
        grip.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.grip));
        mix.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.mix));
        catchMode = juce::jlimit(0, catchNames().size() - 1, controls.catchMode);
    }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto spreading = spread.getNextValue();
        const auto tilting = tilt.getNextValue();
        const auto reversing = reverse.getNextValue();
        const auto spanSamples = juce::jmax(16.0f, span.getNextValue() * .001f * static_cast<float>(sampleRate));
        const auto gripping = grip.getNextValue();
        const auto blend = mix.getNextValue() * juce::jlimit(0.0f, 1.0f, wet);
        const auto count = juce::jlimit(1, 2, channelCount);

        // The speeds are worked out a few hundred times a second rather than per sample: twenty-four exponentials
        // for a shape nobody can hear moving faster than that.
        if (--countdown <= 0)
        {
            countdown = 64;
            computeSpeeds(spreading, tilting, reversing);
        }

        // A division catch pulls every band back together, which is a different sound from each band finding its
        // own moment: the whole spectrum snaps to the grid at once.
        auto divisionCatch = false;
        if (catchMode > 0)
        {
            if (--divisionCountdown <= 0)
            {
                const auto beats = GranularCloud::divisionBeats(catchMode - 1);
                divisionCountdown = juce::jmax(16, static_cast<int>(std::lround(beats * 60.0 / juce::jmax(20.0, tempo) * sampleRate)));
                divisionCatch = true;
            }
        }

        const auto glide = static_cast<int>(gripping * .05f * static_cast<float>(sampleRate));
        write = (write + 1) & ringMask;

        for (int c = 0; c < count; ++c)
        {
            auto& channel = channels[static_cast<size_t>(c)];
            const auto input = samples[static_cast<size_t>(c)];
            // Twenty-three complementary one-pole splits in a cascade. Each band is the low half of what is left,
            // so the twenty-four bands sum back to the input exactly, however the coefficients are set.
            auto remaining = input;
            auto mixed = 0.0f;
            for (int b = 0; b < riptideBands; ++b)
            {
                const auto bs = static_cast<size_t>(b);
                auto& band = channel.bands[bs];
                auto value = remaining;
                if (b < riptideBands - 1)
                {
                    band.low += (remaining - band.low) * coefficients[bs];
                    value = band.low;
                    remaining -= band.low;
                }
                band.ring[static_cast<size_t>(write)] = value;

                // This band's own onset: a fast follower rising over a slow one, with a refractory interval, so a
                // band is pulled back where it is loudest and changing fastest and the seam is masked.
                const auto level = std::abs(value);
                band.fast += (level - band.fast) * fastRate;
                band.slow += (level - band.slow) * slowRate;
                ++band.since;
                const auto transient = catchMode == 0 && band.fast > band.slow * 1.8f + 1.0e-5f
                                    && band.since > refractory;
                if (transient || divisionCatch)
                {
                    band.since = 0;
                    // A band running faster than real time is pulled back to the oldest sample it has and sprints
                    // forward from there; everything else is pulled to the present and falls behind.
                    const auto target = speeds[bs] > 1.0f ? spanSamples : 0.0f;
                    if (glide <= 0)
                    {
                        band.offset = target;
                        band.pull = 0;
                        band.pullLeft = 0;
                    }
                    else
                    {
                        band.pull = (target - band.offset) / static_cast<float>(glide);
                        band.pullLeft = glide;
                    }
                    caught[bs] = 1.0f;
                }

                // The read head drifts by the difference between its speed and real time, which is what makes the
                // band early, late, or running the other way.
                band.offset += 1.0f - speeds[bs];
                if (band.pullLeft > 0)
                {
                    band.offset += band.pull;
                    --band.pullLeft;
                }
                // The safety pull, for a band with no transients in it at all.
                if (band.offset < 0.0f)
                {
                    band.offset = spanSamples;
                    band.pullLeft = 0;
                    caught[bs] = 1.0f;
                }
                else if (band.offset > spanSamples)
                {
                    band.offset = 0.0f;
                    band.pullLeft = 0;
                    caught[bs] = 1.0f;
                }

                const auto whole = static_cast<int>(band.offset);
                const auto fraction = band.offset - static_cast<float>(whole);
                const auto a = band.ring[static_cast<size_t>((write - whole) & ringMask)];
                const auto b2 = band.ring[static_cast<size_t>((write - whole - 1) & ringMask)];
                mixed += a + (b2 - a) * fraction;
                if (c == 0)
                {
                    shownOffsets[bs].store(juce::jlimit(0.0f, 1.0f, band.offset / spanSamples), std::memory_order_relaxed);
                    caught[bs] *= .9995f;
                    shownCaught[bs].store(caught[bs], std::memory_order_relaxed);
                }
            }
            if (! std::isfinite(mixed))
            {
                for (auto& band : channel.bands)
                {
                    std::fill(band.ring.begin(), band.ring.end(), 0.0f);
                    band.low = 0;
                    band.offset = 0;
                    band.pullLeft = 0;
                    band.fast = band.slow = 0;
                }
                mixed = input;
            }
            samples[static_cast<size_t>(c)] = input + (mixed - input) * blend;
        }
        if (count == 1)
            samples[1] = samples[0];
        running.store(true, std::memory_order_relaxed);
    }

    RiptidePicture picture() const
    {
        RiptidePicture result;
        for (size_t b = 0; b < result.offsets.size(); ++b)
        {
            result.offsets[b] = shownOffsets[b].load(std::memory_order_relaxed);
            result.caught[b] = shownCaught[b].load(std::memory_order_relaxed);
            result.backwards[b] = speeds[b] < 0;
        }
        result.active = running.load(std::memory_order_relaxed);
        return result;
    }

    // The speed a band is being read at: one is real time, a quarter is four times slower, and a negative speed
    // is that band running backwards. Exposed so the tests can state what Spread and Tilt actually do.
    float bandSpeed(int band) const { return speeds[static_cast<size_t>(juce::jlimit(0, riptideBands - 1, band))]; }

    // The crossover a band sits above, so the card's screen can label its columns.
    static float bandHertz(int band)
    {
        const auto u = static_cast<float>(juce::jlimit(0, riptideBands - 1, band)) / static_cast<float>(riptideBands - 1);
        return 60.0f * std::pow(12000.0f / 60.0f, u);
    }

private:
    struct Band
    {
        std::vector<float> ring;
        float low = 0, offset = 0, pull = 0, fast = 0, slow = 0;
        int pullLeft = 0, since = 0;
    };

    struct Channel
    {
        std::array<Band, riptideBands> bands {};
    };

    void buildCrossovers()
    {
        for (int b = 0; b < riptideBands - 1; ++b)
        {
            const auto hz = std::min(static_cast<double>(bandHertz(b)), sampleRate * .45);
            coefficients[static_cast<size_t>(b)] =
                1.0f - std::exp(-2.0f * juce::MathConstants<float>::pi * static_cast<float>(hz / sampleRate));
        }
        coefficients[riptideBands - 1] = 1.0f;
        fastRate = 1.0f - std::exp(-1.0f / static_cast<float>(sampleRate * .002));
        slowRate = 1.0f - std::exp(-1.0f / static_cast<float>(sampleRate * .08));
        refractory = static_cast<int>(sampleRate * .03);
    }

    // At Spread 0 every exponent is zero, so every speed is exactly one and every read head sits on the write
    // head: the card's output is its input, bit for bit. That is what makes it safe to leave in a chain.
    void computeSpeeds(float spreading, float tilting, float reversing)
    {
        for (int b = 0; b < riptideBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            const auto u = static_cast<float>(b) / static_cast<float>(riptideBands - 1);
            const auto across = 2.0f * u - 1.0f;
            // Tilt slides the shape from "the middle runs ahead and the edges drag" through to one end or the
            // other running ahead, so the sound can come apart from its centre or from one of its ends.
            const auto middle = 1.0f - 2.0f * std::abs(across);
            const auto shape = across * tilting + middle * (1.0f - std::abs(tilting));
            auto speed = std::exp2(spreading * spreadOctaves * shape);
            if (reversing > 0 && u >= 1.0f - reversing)
                speed = -speed;
            speeds[bs] = speed;
        }
    }

    std::array<Channel, 2> channels {};
    std::array<float, riptideBands> coefficients {}, speeds {}, caught {};
    double sampleRate = 48000, tempo = 120;
    int write = 0, ringMask = 0, countdown = 0, divisionCountdown = 0, catchMode = 0, refractory = 1440;
    float fastRate = .01f, slowRate = .0002f;
    juce::SmoothedValue<float> spread, tilt, reverse, span, grip, mix;
    std::array<std::atomic<float>, riptideBands> shownOffsets {}, shownCaught {};
    std::atomic<bool> running { false };
};
}
