#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Effects.h"
#include "Granular.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace rack
{
// The detector characters. APPEND ONLY: the host parameter is a choice built from this list and a saved session
// stores the index, so inserting a name would repoint every preset at a different character.
enum class ClutchGrip { vice, glue, snap, breathe, slam };

struct ClutchControls
{
    int grip = 1;              // ClutchGrip
    float thresholdDb = -18;   // -60 to 0
    float ratio = 4;           // 1 to 20
    float attackMs = 10;       // .1 to 200
    float releaseMs = 150;     // 5 to 2000
    float kneeDb = 6;          // 0 to 24
    float makeupDb = 0;        // -12 to 24
    // The four twists. Each is neutral at its default, so the card is an ordinary compressor until one is turned up.
    float lean = 0;            // -1 darker the harder it is squeezed, 0 no tilt, 1 brighter
    float bloom = 0;           // 0 to 1; how far quiet sustain is lifted back up (to +12 dB)
    float split = 0;           // 0 one detector for the whole band, 1 two detectors either side of the crossover
    float crossoverHz = 220;   // 60 to 2000
    float ghost = 0;           // 0 to 1; how much of the reduction from one division ago is applied again
    int ghostDivision = 12;    // see GranularCloud::divisionNames (12 is 1/4)
    float drive = 0;           // 0 to 1; saturation inside the gain stage
    float mix = 1;             // 0 to 1
};

// What the card's screen shows: the last two seconds of gain reduction in dB, newest last, plus the reduction and
// the lift happening right now.
struct ClutchPicture
{
    std::array<float, 96> history {};
    float reductionDb = 0;
    float liftDb = 0;
    bool active = false;
};

// A compressor that does four things an ordinary one does not, all driven by the gain reduction it is already
// computing:
//
//   Lean    the reduction tilts the spectrum, so the sound gets darker (or brighter) exactly in proportion to how
//           hard it is being squeezed. A complementary one-pole split at 700 Hz, so at Lean 0 it reconstructs
//           the input bit for bit.
//   Bloom   a second, slow detector lifts quiet sustain by up to 12 dB while the fast stage still holds the peaks:
//           upward and downward dynamics at once. Gated at -60 dBFS so silence is left alone.
//   Split   the detector, not the audio, splits in two at the crossover, so a kick stops ducking the whole mix.
//           Another complementary one-pole split, and at Split 0 both halves get the same gain, so again the sum
//           is exact.
//   Ghost   the reduction envelope is remembered and applied again one tempo division later, so the squeeze from
//           beat one comes back on beat two. The envelope is kept decimated (one value per 32 samples); a gain
//           envelope has no content anywhere near that fast, and 8 seconds of it costs 48 kB a channel.
//
// Five Grip characters pick the detector's law rather than its times: the Attack and Release knobs stay in charge
// of those.
class Clutch
{
public:
    static juce::StringArray gripNames()
    {
        return { "Vice", "Glue", "Snap", "Breathe", "Slam" };
    }

    static constexpr int historyCount = 96;

    void prepare(double rate, ClutchControls controls)
    {
        sampleRate = rate;
        tempo = 120;
        // One envelope value per `decimation` samples, holding up to eight seconds.
        ghostLength = static_cast<int>(std::ceil(8.0 * rate / decimation)) + 2;
        for (auto& channel : channels)
        {
            channel.ghostRing.assign(static_cast<size_t>(ghostLength), 0.0f);
            channel.clear();
        }
        initialise(threshold, rate, controls.thresholdDb, .02);
        initialise(ratio, rate, controls.ratio, .02);
        initialise(knee, rate, controls.kneeDb, .02);
        initialise(makeup, rate, controls.makeupDb, .02);
        initialise(lean, rate, controls.lean, .02);
        initialise(bloom, rate, controls.bloom, .05);
        initialise(split, rate, controls.split, .05);
        initialise(crossover, rate, toOctave(controls.crossoverHz), .02);
        initialise(ghost, rate, controls.ghost, .05);
        initialise(drive, rate, controls.drive, .02);
        initialise(mix, rate, controls.mix, .02);
        peakDecay = std::exp(-1.0f / coefficientSamples(40.0f));
        meanCoefficient = 1.0f - std::exp(-1.0f / coefficientSamples(25.0f));
        bloomAttack = 1.0f - std::exp(-1.0f / coefficientSamples(80.0f));
        bloomRelease = 1.0f - std::exp(-1.0f / coefficientSamples(400.0f));
        historyCountdown = 0;
        historyWrite = 0;
        historyStep = juce::jmax(1, static_cast<int>(std::lround(rate * 2.0 / historyCount)));
        for (auto& bar : history)
            bar.store(0.0f, std::memory_order_relaxed);
        meter.store(0.0f, std::memory_order_relaxed);
        lift.store(0.0f, std::memory_order_relaxed);
        setTargets(controls);
    }

    void beginBlock(ClutchControls controls, const juce::AudioPlayHead* playHead)
    {
        setTargets(controls);
        if (playHead == nullptr)
            return;
        if (const auto position = playHead->getPosition())
            if (const auto bpm = position->getBpm(); bpm.hasValue() && *bpm > 1.0)
                tempo = *bpm;
    }

    void setTargets(ClutchControls controls)
    {
        grip = juce::jlimit(0, static_cast<int>(gripNames().size()) - 1, controls.grip);
        threshold.setTargetValue(juce::jlimit(-60.0f, 0.0f, controls.thresholdDb));
        ratio.setTargetValue(juce::jlimit(1.0f, 20.0f, controls.ratio));
        knee.setTargetValue(juce::jlimit(0.0f, 24.0f, controls.kneeDb));
        makeup.setTargetValue(juce::jlimit(-12.0f, 24.0f, controls.makeupDb));
        lean.setTargetValue(juce::jlimit(-1.0f, 1.0f, controls.lean));
        bloom.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.bloom));
        split.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.split));
        crossover.setTargetValue(toOctave(controls.crossoverHz));
        ghost.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.ghost));
        drive.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.drive));
        mix.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.mix));
        // The character scales the knob times rather than replacing them.
        attackCoefficient = coefficient(juce::jlimit(.1f, 200.0f, controls.attackMs) * attackScale(grip));
        releaseCoefficient = coefficient(juce::jlimit(5.0f, 2000.0f, controls.releaseMs) * releaseScale(grip));
        holdSamples = grip == static_cast<int>(ClutchGrip::snap) ? static_cast<int>(sampleRate * .02) : 0;
        const auto beats = GranularCloud::divisionBeats(juce::jlimit(0, 25, controls.ghostDivision));
        const auto samples = beats * 60.0 / juce::jmax(20.0, tempo) * sampleRate;
        ghostDelay = juce::jlimit(1, ghostLength - 2, static_cast<int>(std::lround(samples / decimation)));
    }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto thresholdDb = threshold.getNextValue();
        const auto slope = 1.0f - 1.0f / juce::jmax(1.0f, ratio.getNextValue());
        const auto kneeDb = juce::jmax(.01f, knee.getNextValue() * (grip == static_cast<int>(ClutchGrip::slam) ? .1f
                                                                  : grip == static_cast<int>(ClutchGrip::glue) ? 2.0f : 1.0f));
        const auto makeupGain = juce::Decibels::decibelsToGain(makeup.getNextValue());
        const auto tilt = lean.getNextValue();
        const auto lifting = bloom.getNextValue();
        const auto spread = split.getNextValue();
        const auto crossHz = std::min(60.0 * std::exp2(static_cast<double>(crossover.getNextValue())), sampleRate * .45);
        const auto ghosting = ghost.getNextValue();
        const auto driving = drive.getNextValue();
        const auto blend = mix.getNextValue();
        const auto crossCoefficient = onePole(crossHz);
        const auto leanCoefficient = onePole(700.0);
        const auto rms = grip == static_cast<int>(ClutchGrip::glue) || grip == static_cast<int>(ClutchGrip::breathe);
        const auto feedback = grip == static_cast<int>(ClutchGrip::slam);
        const auto opto = grip == static_cast<int>(ClutchGrip::breathe);
        const auto drivenGain = 1.0f + 6.0f * driving;

        auto worst = 0.0f, lifted = 0.0f;
        for (int c = 0; c < juce::jlimit(1, 2, channelCount); ++c)
        {
            const auto index = static_cast<size_t>(c);
            auto& state = channels[index];
            const auto input = samples[index];

            // The detector sees the output instead of the input in Slam, which is what makes it squash harder the
            // more it is already squashing.
            const auto sensed = feedback ? state.lastOutput : input;
            state.low += (input - state.low) * crossCoefficient;
            const auto low = state.low, high = input - state.low;

            const auto linked = reduction(state.linkedDetector, sensed, rms, thresholdDb, slope, kneeDb);
            const auto lowGr = reduction(state.lowDetector, low, rms, thresholdDb, slope, kneeDb);
            const auto highGr = reduction(state.highDetector, high, rms, thresholdDb, slope, kneeDb);

            // One envelope follower per band, each with the same times, so Split 0 gives all three the same value
            // and the two bands get the same gain: the complementary split then sums back to the input exactly.
            const auto lowTarget = spread * lowGr + (1.0f - spread) * linked;
            const auto highTarget = spread * highGr + (1.0f - spread) * linked;
            follow(state.lowEnvelope, state.lowHold, lowTarget, opto);
            follow(state.highEnvelope, state.highHold, highTarget, opto);

            // Bloom: a slow detector that pushes quiet sustain back up, gated so silence stays silent.
            const auto slowDb = level(state.slowDetector, input, true);
            const auto wanted = lifting <= 0.0f || slowDb < -60.0f
                              ? 0.0f
                              : juce::jlimit(0.0f, 12.0f, (thresholdDb - slowDb) * .5f) * lifting;
            state.bloomEnvelope += (wanted - state.bloomEnvelope) * (wanted > state.bloomEnvelope ? bloomAttack : bloomRelease);

            // Ghost: the reduction from one division ago, remembered decimated, applied again now.
            auto lowDb = state.lowEnvelope, highDb = state.highEnvelope;
            if (ghosting > 0.0f && !state.ghostRing.empty())
            {
                const auto read = (state.ghostWrite - ghostDelay + ghostLength) % ghostLength;
                const auto past = state.ghostRing[static_cast<size_t>(read)] * ghosting;
                lowDb = juce::jmax(lowDb, past);
                highDb = juce::jmax(highDb, past);
            }
            if (++state.ghostCountdown >= decimation && !state.ghostRing.empty())
            {
                state.ghostCountdown = 0;
                state.ghostRing[static_cast<size_t>(state.ghostWrite)] = juce::jmax(state.lowEnvelope, state.highEnvelope);
                state.ghostWrite = (state.ghostWrite + 1) % ghostLength;
            }

            const auto riseDb = state.bloomEnvelope;
            const auto lowGain = juce::Decibels::decibelsToGain(riseDb - lowDb);
            const auto highGain = juce::Decibels::decibelsToGain(riseDb - highDb);
            auto out = low * lowGain + high * highGain;

            // Lean: the tilt follows the reduction, so it only ever happens while the card is working.
            if (tilt != 0.0f)
            {
                const auto tiltDb = tilt * juce::jmin(18.0f, juce::jmax(lowDb, highDb)) * .6f;
                state.leanLow += (out - state.leanLow) * leanCoefficient;
                const auto below = state.leanLow, above = out - state.leanLow;
                out = below * juce::Decibels::decibelsToGain(-tiltDb * .5f)
                    + above * juce::Decibels::decibelsToGain(tiltDb * .5f);
            }
            else
                state.leanLow += (out - state.leanLow) * leanCoefficient;

            if (driving > .001f)
                out = std::tanh(out * drivenGain) / drivenGain * (1.0f + driving * .5f);
            // Slam senses here, before the makeup: a detector downstream of the makeup gain would be a loop whose
            // own gain the user sets, and it runs away.
            state.lastOutput = out;
            out *= makeupGain;
            if (!std::isfinite(out))
            {
                // Clears the followers without touching the ghost buffer: `state = {}` would free its memory and
                // the next line would allocate it again, on the audio thread.
                state.clear();
                out = 0;
            }
            samples[index] = std::lerp(input, std::lerp(input, out, blend), wet);
            worst = juce::jmax(worst, juce::jmax(lowDb, highDb));
            lifted = juce::jmax(lifted, riseDb);
        }

        meter.store(worst, std::memory_order_relaxed);
        lift.store(lifted, std::memory_order_relaxed);
        // A ring, so no sample pays for shifting the whole trace; picture() unrolls it oldest first.
        if (--historyCountdown <= 0)
        {
            historyCountdown = historyStep;
            history[static_cast<size_t>(historyWrite)].store(worst, std::memory_order_relaxed);
            historyWrite = (historyWrite + 1) % historyCount;
        }
    }

    ClutchPicture picture() const
    {
        ClutchPicture p;
        const auto oldest = historyWrite;
        for (int i = 0; i < historyCount; ++i)
            p.history[static_cast<size_t>(i)] = history[static_cast<size_t>((oldest + i) % historyCount)]
                                                    .load(std::memory_order_relaxed);
        p.reductionDb = meter.load(std::memory_order_relaxed);
        p.liftDb = lift.load(std::memory_order_relaxed);
        p.active = true;
        return p;
    }

    // The level in dB this card puts out for a steady tone of `inputDb`, leaving out Bloom, Ghost and the makeup:
    // the transfer curve the editor draws.
    static float curveDb(const ClutchControls& c, float inputDb)
    {
        const auto grip = juce::jlimit(0, static_cast<int>(gripNames().size()) - 1, c.grip);
        const auto slope = 1.0f - 1.0f / juce::jmax(1.0f, c.ratio);
        const auto kneeDb = juce::jmax(.01f, juce::jlimit(0.0f, 24.0f, c.kneeDb)
                                             * (grip == static_cast<int>(ClutchGrip::slam) ? .1f
                                              : grip == static_cast<int>(ClutchGrip::glue) ? 2.0f : 1.0f));
        return inputDb - gainReduction(inputDb - juce::jlimit(-60.0f, 0.0f, c.thresholdDb), slope, kneeDb);
    }

private:
    // One value per 32 samples is far finer than a gain envelope moves, and makes eight seconds of history cheap.
    static constexpr int decimation = 32;

    static float toOctave(float hertz) { return std::log2(juce::jlimit(60.0f, 20000.0f, hertz) / 60.0f); }

    static float attackScale(int grip)
    {
        switch (static_cast<ClutchGrip>(grip))
        {
            case ClutchGrip::snap: return .25f;
            case ClutchGrip::slam: return .15f;
            case ClutchGrip::glue: return 1.6f;
            default: return 1.0f;
        }
    }

    static float releaseScale(int grip)
    {
        switch (static_cast<ClutchGrip>(grip))
        {
            case ClutchGrip::glue: return 2.5f;
            case ClutchGrip::snap: return .6f;
            default: return 1.0f;
        }
    }

    // The dB over the threshold turned into dB of reduction, with a quadratic soft knee around the corner.
    static float gainReduction(float over, float slope, float kneeDb)
    {
        if (over <= -kneeDb * .5f)
            return 0.0f;
        if (over >= kneeDb * .5f)
            return over * slope;
        const auto x = over + kneeDb * .5f;
        return slope * x * x / (2.0f * kneeDb);
    }

    struct Detector { float peak = 0, mean = 0; };

    float coefficient(float milliseconds) const
    {
        return 1.0f - std::exp(-1.0f / coefficientSamples(milliseconds));
    }

    float onePole(double hertz) const
    {
        const auto x = std::exp(-2.0 * juce::MathConstants<double>::pi * std::min(hertz, sampleRate * .45) / sampleRate);
        return static_cast<float>(1.0 - x);
    }

    // The detected level in dB. The peak follower decays over 40 ms so a sparse waveform does not chatter; the mean
    // square follower, over 25 ms, is the RMS characters' smoother view of the same thing.
    float level(Detector& d, float x, bool rms) const
    {
        const auto magnitude = std::abs(x);
        d.peak = juce::jmax(magnitude, d.peak * peakDecay);
        d.mean += (magnitude * magnitude - d.mean) * meanCoefficient;
        const auto value = rms ? std::sqrt(juce::jmax(0.0f, d.mean)) : d.peak;
        return 20.0f * std::log10(value + 1e-9f);
    }

    float reduction(Detector& d, float x, bool rms, float thresholdDb, float slope, float kneeDb) const
    {
        return gainReduction(level(d, x, rms) - thresholdDb, slope, kneeDb);
    }

    float coefficientSamples(float milliseconds) const
    {
        return static_cast<float>(juce::jmax(1.0, static_cast<double>(milliseconds) * .001 * sampleRate));
    }

    // Opto characters release more slowly the more they are holding down, which is what makes them breathe.
    void follow(float& envelope, int& hold, float target, bool opto) const
    {
        if (target > envelope)
        {
            envelope += (target - envelope) * attackCoefficient;
            hold = holdSamples;
        }
        else if (hold > 0)
            --hold;
        else
        {
            const auto release = opto ? releaseCoefficient / (1.0f + envelope / 6.0f) : releaseCoefficient;
            envelope += (target - envelope) * release;
        }
    }

    struct Channel
    {
        Detector linkedDetector, lowDetector, highDetector, slowDetector;
        std::vector<float> ghostRing;
        float low = 0, leanLow = 0, lowEnvelope = 0, highEnvelope = 0, bloomEnvelope = 0, lastOutput = 0;
        int lowHold = 0, highHold = 0, ghostWrite = 0, ghostCountdown = 0;

        void clear()
        {
            linkedDetector = lowDetector = highDetector = slowDetector = {};
            std::fill(ghostRing.begin(), ghostRing.end(), 0.0f);
            low = leanLow = lowEnvelope = highEnvelope = bloomEnvelope = lastOutput = 0;
            lowHold = highHold = ghostWrite = ghostCountdown = 0;
        }
    };

    double sampleRate = 48000, tempo = 120;
    int grip = 1, holdSamples = 0, ghostDelay = 1, ghostLength = 2;
    int historyStep = 1000, historyCountdown = 0, historyWrite = 0;
    float attackCoefficient = .01f, releaseCoefficient = .001f;
    float peakDecay = .9995f, meanCoefficient = .0008f, bloomAttack = .0002f, bloomRelease = .00004f;
    juce::SmoothedValue<float> threshold, ratio, knee, makeup, lean, bloom, split, crossover, ghost, drive, mix;
    std::array<Channel, 2> channels {};
    std::array<std::atomic<float>, historyCount> history {};
    std::atomic<float> meter { 0.0f }, lift { 0.0f };
};
}
