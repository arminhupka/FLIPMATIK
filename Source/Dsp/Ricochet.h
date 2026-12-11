#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Effects.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

// RICOCHET -- sound events collide, exchange behaviours and rebound as new sounds.
//
// The card keeps the events it has heard, launches them as particles on a line, and when two of them meet it
// swaps what they are made of: how fast each one travels through its own recording, how its pitch moves, and the
// shape of its loudness over its life. A bright hit that meets a sustained note comes back longer and carrying
// the note's bend; the note comes back articulated like a hit.
//
// WHAT MAKES IT ITS OWN CARD, and not Sonic Cell under a new name: Sonic Cell chooses a donor by nearness in
// feature space and transplants its spectral attributes onto whatever is playing NOW. RICOCHET replays the actual
// captured audio of several events at once, in voices with their own traversal rates and directions, and what
// each voice becomes depends on which particular other voice it ran into. The mechanism is an interaction, not a
// lookup.
//
// WHAT IS HONEST ABOUT IT:
//
//   * The simulation is one dimensional, fixed step (one control tick every 64 samples), bounded (at most eight
//     voices, all-pairs checking), and deterministic: every random choice is drawn from the seed, the event ids
//     and the collision counter, never from the block boundaries or the clock. The same bank, state, controls and
//     transport give the same collision trace at any block size.
//   * Collisions are detected by SWEEPING the interval between ticks, so a fast particle cannot pass through
//     another one between ticks without being noticed, and a pair has a cooldown so overlapping particles do not
//     retrigger every tick.
//   * Both outcomes of a collision are computed from a SNAPSHOT of both participants' pre-collision fields, so
//     the exchange is reciprocal and does not depend on which one is updated first.
//   * Time and pitch are independent: a voice's grains advance at its pitch ratio while they are SPAWNED at its
//     traversal position, so a speed change never transposes. Ordinary resampling would make the claimed pitch
//     exchange ambiguous, which is the whole reason this is built the way it is.
//   * Pitch transfer is RELATIVE: a donor's curve is carried in cents against its own median, so a recipient
//     inherits the movement without inheriting the note. Where a donor's pitch confidence is low nothing is
//     transferred -- a noise burst has no pitch track, and inventing one is worse than leaving it alone.
//   * Envelope transfer uses gain ratios only where the recipient has energy of its own, bounded. An envelope
//     cannot make a tail out of a recording that has no audio there; what makes a short event long is the
//     traversal rate, which reads real material more slowly.
//
// WHAT IS NOT PROMISED: no offspring, no birth-and-death cascades, and the phrase length is not conserved in Free
// mode. Reverse traversal starts a second read branch at the matching position and crossfades to it rather than
// flipping a sign, but the two branches are the same recording read in opposite directions and a dense stereo mix
// will smear at the join. Spectral character exchange is bounded source-conditioned filtering and is labelled as
// the supporting layer it is.
namespace rack
{
inline constexpr int ricochetEvents = 16;      // stored events
inline constexpr int ricochetVoices = 8;       // simultaneously active voices
inline constexpr int ricochetCurve = 32;       // points of an envelope or a pitch curve
inline constexpr int ricochetShape = 16;       // log bands of a spectral shape
inline constexpr int ricochetBands = 8;        // the exchange filter's bands
inline constexpr int ricochetGrains = 3;       // grains per voice
inline constexpr double ricochetEventSeconds = .6;

struct RicochetControls
{
    float population = .5f;   // 0 to 1; how many voices may be active at once
    float speed = .5f;        // 0 to 1; the simulation's pace and the traversal range it maps to
    float spread = .7f;       // 0 to 1; how many octaves of traversal a particle's speed may reach
    float density = .5f;      // 0 to 1; how often a new particle is launched, independently of speed
    float collision = .6f;    // 0 to 1; how much of each other's behaviour a pair exchanges
    float instability = .3f;  // 0 to 1; bounded variation of recipe and direction. NOT output gain.
    float mix = 1;
    int mode = 0;             // 0 Anchored, 1 Free
    int interval = 0;         // see intervalNames(); the musical interval set a collision may add
    float lifetime = .5f;     // 0 to 1; how long a voice lives, within bounds
    int seed = 1;
    bool lockRecipe = false;  // freeze the rule and seed choices; new audio still arrives
    bool freezeBank = false;  // keep the captured material; no new events are stored
};

struct RicochetPicture
{
    std::array<float, ricochetVoices> position {};   // where each active voice sits on the line, 0 to 1
    std::array<float, ricochetVoices> velocity {};
    std::array<float, ricochetVoices> level {};
    std::array<int, ricochetVoices> source {};       // which stored event each voice is playing, -1 for none
    std::array<float, ricochetEvents> stored {};     // how loud each stored event was
    int learned = 0, active = 0;
    int collisions = 0;            // how many have happened since the card was prepared
    float lastImpact = 0;          // the strength of the most recent one
    int lastPair[2] { -1, -1 };    // and which two voices it was
    float saturation = 0;          // 0 to 1: how much of the per-tick collision budget is being used
    bool frozen = false, locked = false, present = false;
};

class Ricochet
{
public:
    // APPEND ONLY: a saved session stores the index.
    static juce::StringArray modeNames() { return { "Anchored", "Free" }; }
    static juce::StringArray intervalNames() { return { "Off", "Octaves", "Fifths", "Minor Thirds", "Tritones" }; }

    static constexpr int tick = 64;            // control samples per simulation step
    // Three octaves either way. It used to be one, and the pacing term below squeezed even that to a little
    // over half at the default Speed -- so a voice read its material at roughly 0.8x to 1.3x and the card came
    // out as a slightly smeared copy of its input whatever you did to it. That is not a taste call: it is the
    // measured reason the thing sounded like it was doing nothing.
    static constexpr float rateLow = .125f, rateHigh = 8.0f;
    static constexpr float maxOctaves = 3.0f;
    static constexpr float referenceSpeed = 1.6f;   // the relative speed that counts as a full-strength impact
    static constexpr int collisionsPerTick = 4;     // the bounded budget; saturation is reported, not hidden

    void prepare(double rate, RicochetControls controls)
    {
        sampleRate = juce::jmax(8000.0, rate);
        tempo = 120;
        beatsPerBar = 4;
        eventCapacity = static_cast<int>(ricochetEventSeconds * sampleRate);
        heardHold = static_cast<int>(sampleRate * .5);
        sinceHeard = heardHold * 4;
        for (auto& slot : bank)
        {
            for (auto& channel : slot.audio)
                channel.assign(static_cast<size_t>(eventCapacity) + 4, 0.0f);
            slot.clear();
        }
        staging.clear();
        staging.audio[0].assign(static_cast<size_t>(eventCapacity) + 4, 0.0f);
        staging.audio[1].assign(static_cast<size_t>(eventCapacity) + 4, 0.0f);
        nextSlot = 0;
        learnedCount = 0;
        nextId = 1;
        collisions = 0;
        saturation = 0;
        lastImpact = 0;
        lastPair[0] = lastPair[1] = -1;
        for (auto& voice : voices)
            voice = {};
        sinceTick = 0;
        sinceLaunch = 0;
        inEvent = false;
        quietNow = true;
        fluxMean = fluxDeviation = 0;
        sinceOnset = 0;
        lowBand = highBand = 0;
        analysisPole = static_cast<float>(1.0 - std::exp(-juce::MathConstants<double>::twoPi * 1800.0 / sampleRate));
        slowPole = static_cast<float>(1.0 - std::exp(-juce::MathConstants<double>::twoPi * 60.0 / sampleRate));
        lastShape.fill(0.0f);
        tuneBands();

        initialise(population, sampleRate, juce::jlimit(0.0f, 1.0f, controls.population), .05);
        initialise(speed, sampleRate, juce::jlimit(0.0f, 1.0f, controls.speed), .05);
        initialise(collision, sampleRate, juce::jlimit(0.0f, 1.0f, controls.collision), .05);
        initialise(instability, sampleRate, juce::jlimit(0.0f, 1.0f, controls.instability), .05);
        initialise(lifetime, sampleRate, juce::jlimit(0.0f, 1.0f, controls.lifetime), .05);
        initialise(mix, sampleRate, juce::jlimit(0.0f, 1.0f, controls.mix), .02);
        initialise(ready, sampleRate, 0.0f, .03);
        ready.setCurrentAndTargetValue(0.0f);
        setTargets(controls);
    }

    void beginBlock(RicochetControls controls, const juce::AudioPlayHead* playHead)
    {
        setTargets(controls);
        if (playHead == nullptr)
            return;
        if (const auto position = playHead->getPosition())
        {
            if (const auto bpm = position->getBpm(); bpm.hasValue() && *bpm > 1.0)
                tempo = *bpm;
            if (const auto signature = position->getTimeSignature())
                beatsPerBar = juce::jlimit(1, 32, signature->numerator);
            if (const auto ppq = position->getPpqPosition(); ppq.hasValue())
                beats = *ppq;
        }
    }

    void setTargets(RicochetControls controls)
    {
        population.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.population));
        speed.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.speed));
        spread.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.spread));
        density.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.density));
        collision.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.collision));
        instability.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.instability));
        lifetime.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.lifetime));
        mix.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.mix));
        mode = juce::jlimit(0, 1, controls.mode);
        intervalSet = juce::jlimit(0, 4, controls.interval);
        seed = static_cast<uint32_t>(juce::jlimit(1, 9999, controls.seed));
        lockRecipe = controls.lockRecipe;
        freezeBank = controls.freezeBank;
    }

    void setPresent(bool value, bool immediately = false)
    {
        present = value;
        if (immediately)
            ready.setCurrentAndTargetValue(value ? 1.0f : 0.0f);
    }

    int latencySamples() const { return 0; }
    bool hasLearned() const { return learnedCount > 0; }
    int learnedEvents() const { return learnedCount; }
    int collisionCount() const { return collisions; }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto count = juce::jlimit(1, 2, channelCount);
        const auto populating = population.getNextValue();
        const auto pacing = speed.getNextValue();
        const auto spreading = spread.getNextValue();
        const auto crowding = density.getNextValue();
        const auto exchanging = collision.getNextValue();
        const auto wobbling = instability.getNextValue();
        const auto living = lifetime.getNextValue();
        const auto blend = mix.getNextValue() * juce::jlimit(0.0f, 1.0f, wet);
        const auto gate = ready.getNextValue();

        const auto left = samples[0], right = samples[static_cast<size_t>(count > 1 ? 1 : 0)];
        // Mean L/R power rather than a mono sum, so a stereo source in antiphase is not read as silence.
        const auto power = std::sqrt(.5f * (left * left + right * right));

        listen(left, right, power);

        if (++sinceTick >= tick)
        {
            sinceTick = 0;
            simulate(populating, pacing, spreading, crowding, exchanging, wobbling, living);
        }

        // Until a valid bank exists the card is its own input, and it says LEARNING. A card that answered with
        // silence while it listened would read as broken.
        std::array<float, 2> built { 0.0f, 0.0f };
        auto voiced = 0;
        for (auto& voice : voices)
        {
            if (! voice.active)
                continue;
            ++voiced;
            render(voice, built);
        }
        // Voice-count compensation, followed slowly. Dividing by the instantaneous count would erase the
        // articulation the card exists to transfer; this holds the sum's level without touching its shape.
        const auto wanted = voiced > 0 ? 1.0f / std::sqrt(static_cast<float>(voiced)) : 1.0f;
        share += (wanted - share) * .0006f;
        for (int c = 0; c < 2; ++c)
            built[static_cast<size_t>(c)] *= share;

        for (int c = 0; c < count; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            const auto input = samples[cs];
            // A peak guard, not the card's character: it only catches a coherent sum of eight voices and is never
            // what makes the sound.
            auto value = built[cs];
            if (const auto size = std::abs(value); size > 1.4f)
                value = std::copysign(1.4f + std::tanh(size - 1.4f), value);
            // The gate crossfades from the live input to the voices over thirty milliseconds when the first
            // event lands, so the moment the card starts playing is not a click.
            const auto played = input + (value - input) * gate;
            const auto result = input + (played - input) * blend;
            samples[cs] = std::isfinite(result) ? result : input;
        }

        if (--publishIn <= 0)
            publish();
    }

    RicochetPicture picture() const
    {
        RicochetPicture result;
        for (size_t i = 0; i < voices.size(); ++i)
        {
            result.position[i] = shownPosition[i].load(std::memory_order_relaxed);
            result.velocity[i] = shownVelocity[i].load(std::memory_order_relaxed);
            result.level[i] = shownLevel[i].load(std::memory_order_relaxed);
            result.source[i] = shownSource[i].load(std::memory_order_relaxed);
        }
        for (size_t i = 0; i < result.stored.size(); ++i)
            result.stored[i] = shownStored[i].load(std::memory_order_relaxed);
        result.learned = learnedCount;
        result.active = shownActive.load(std::memory_order_relaxed);
        result.collisions = collisions;
        result.lastImpact = lastImpact;
        result.lastPair[0] = lastPair[0];
        result.lastPair[1] = lastPair[1];
        result.saturation = saturation;
        result.frozen = freezeBank;
        result.locked = lockRecipe;
        result.present = present;
        return result;
    }

    // ---- what a collision does, as a pure function, so a two-particle fixture can check it ------------------
    //
    // Equal masses, so the elastic response is an exchange of velocities, with a restitution that bounds the
    // energy and a seeded perturbation that Instability scales. A control model; no claim to acoustic physics.
    struct Outcome
    {
        float velocityA = 0, velocityB = 0, impact = 0, exchange = 0;
    };
    static Outcome bounce(float velocityA, float velocityB, float collision, float instability, uint32_t draw)
    {
        Outcome out;
        const auto relative = std::abs(velocityA - velocityB);
        out.impact = juce::jlimit(0.0f, 1.0f, relative / referenceSpeed);
        // A designed gentle collision still transfers something; an exchange of exactly nothing would make a
        // meeting of two particles at the same speed an event with no consequence, which reads as a bug.
        // The floor was .15, so a pair meeting at similar speeds exchanged about a seventh of the Collision
        // setting -- and with the old narrow speed range almost every pair DID meet at similar speeds, which is
        // why Collision read as a knob that did nothing. The floor is now .4: a gentle meeting is still gentler
        // than a hard one, and it is still an event you can hear.
        out.exchange = juce::jlimit(0.0f, 1.0f, collision * (.4f + .6f * out.impact));
        const auto restitution = .82f;
        const auto nudge = instability * .25f * (static_cast<float>(draw % 2001u) / 1000.0f - 1.0f);
        out.velocityA = restitution * velocityB + nudge;
        out.velocityB = restitution * velocityA - nudge;
        return out;
    }

    // The traversal rate a given speed maps to. Bounded, and the direction is the sign.
    // Spread is the range the particle speeds are read onto, and it is a control rather than a constant so the
    // card can be both things: at nothing every voice reads at the speed its material was recorded at and the
    // card is a pure scatterer, while wide open a voice may land three octaves either side of it.
    static float traversalFor(float velocity, float pacing, float spreading = .7f)
    {
        const auto reach = maxOctaves * juce::jlimit(0.0f, 1.0f, spreading) * (.4f + .6f * pacing);
        const auto octaves = juce::jlimit(-1.0f, 1.0f, velocity / referenceSpeed) * reach;
        return juce::jlimit(rateLow, rateHigh, std::exp2(octaves));
    }

private:
    struct Event
    {
        std::array<std::vector<float>, 2> audio {};
        std::array<float, ricochetCurve> envelope {};     // normalised 0 to 1 over the event's life
        std::array<float, ricochetCurve> pitchCents {};   // against the event's own median pitch
        std::array<float, ricochetCurve> pitchSure {};
        std::array<float, ricochetShape> shape {};        // log-band magnitudes in dB, mean removed
        int64_t id = 0;
        int length = 0;
        int readers = 0;              // PCM is immutable while a voice is reading it
        float levelDb = -120, attack = 0, centroid = .5f, flatness = .5f;
        float tonal = 0, medianHertz = 0, attackMs = 0;
        double onsetBeats = 0;        // where in the bar it was heard, for Anchored launching
        bool valid = false;

        void clear()
        {
            envelope.fill(0.0f);
            pitchCents.fill(0.0f);
            pitchSure.fill(0.0f);
            shape.fill(0.0f);
            id = 0;
            length = 0;
            readers = 0;
            levelDb = -120;
            attack = centroid = flatness = tonal = medianHertz = attackMs = 0;
            onsetBeats = 0;
            valid = false;
        }
    };

    struct Grain
    {
        double start = 0, age = 0;
        int length = 0, fade = 0;
        bool active = false;
        bool backwards = false;
    };

    struct Band
    {
        float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    };
    struct Coefficients { float b = 0, a1 = 0, a2 = 0; };

    struct Voice
    {
        int slot = -1;
        int64_t sourceId = 0;
        float position = .5f, velocity = 0, radius = .05f;
        float traversal = 1, direction = 1;
        double read = 0;                            // where in the recording it has reached, in samples
        int life = 0, age = 0;
        // What a collision wrote into it. All of it relative, bounded and smoothed where it is applied.
        std::array<float, ricochetCurve> contour {};    // the pitch curve it is following, in cents
        std::array<float, ricochetCurve> envelope {};   // the loudness shape it is following
        std::array<float, ricochetShape> colour {};     // the spectral tilt it carries, in dB
        float interval = 0;                             // semitones a collision added
        float anchorHertz = 0;
        float carried = 0;                              // how much of its behaviour is borrowed, 0 to 1
        std::array<Grain, ricochetGrains> grains {};
        int newest = -1;
        std::array<std::array<Band, ricochetBands>, 2> bands {};
        float smoothedGain = 1, level = 0;
        bool active = false;
        // The reverse crossfade: a second branch starting at the matching position, faded in over 20 ms.
        double otherRead = 0;
        float crossfade = 0;
        float otherDirection = 1;
    };

    static uint32_t mix32(uint32_t x)
    {
        x ^= x >> 16;
        x *= 0x7feb352du;
        x ^= x >> 15;
        x *= 0x846ca68bu;
        x ^= x >> 16;
        return x;
    }

    // Every random choice: seed, the two event ids, and the collision counter. Never the clock, never the block.
    uint32_t draw(int64_t a, int64_t b, int salt) const
    {
        return mix32(seed * 2654435761u + static_cast<uint32_t>(a) * 40503u
                     + static_cast<uint32_t>(b) * 2246822519u
                     + static_cast<uint32_t>(collisions) * 668265263u + static_cast<uint32_t>(salt));
    }

    void tuneBands()
    {
        for (int b = 0; b < ricochetBands; ++b)
        {
            const auto hertz = juce::jmin(120.0 * std::pow(9000.0 / 120.0, static_cast<double>(b) / (ricochetBands - 1)),
                                          sampleRate * .45);
            const auto w = juce::MathConstants<double>::twoPi * hertz / sampleRate;
            const auto q = 1.9;
            const auto alpha = std::sin(w) / (2.0 * q);
            const auto a0 = 1.0 + alpha;
            coefficients[static_cast<size_t>(b)].b = static_cast<float>(alpha / a0);
            coefficients[static_cast<size_t>(b)].a1 = static_cast<float>(-2.0 * std::cos(w) / a0);
            coefficients[static_cast<size_t>(b)].a2 = static_cast<float>((1.0 - alpha) / a0);
        }
        // The sixteen analysis bands a stored event's tilt is measured in. Wider spacing, lower Q: this is a
        // spectral envelope and not a resonator, and the exchange filter above reads the tilt it produces.
        for (int b = 0; b < ricochetShape; ++b)
        {
            const auto hertz = juce::jmin(90.0 * std::pow(11000.0 / 90.0, static_cast<double>(b) / (ricochetShape - 1)),
                                          sampleRate * .45);
            const auto w = juce::MathConstants<double>::twoPi * hertz / sampleRate;
            const auto q = 2.2;
            const auto alpha = std::sin(w) / (2.0 * q);
            const auto a0 = 1.0 + alpha;
            shapeCoefficients[static_cast<size_t>(b)].b = static_cast<float>(alpha / a0);
            shapeCoefficients[static_cast<size_t>(b)].a1 = static_cast<float>(-2.0 * std::cos(w) / a0);
            shapeCoefficients[static_cast<size_t>(b)].a2 = static_cast<float>((1.0 - alpha) / a0);
        }
    }

    // ---- capture ---------------------------------------------------------------------------------------------

    void listen(float left, float right, float power)
    {
        beats += tempo / 60.0 / sampleRate;
        lowBand += (power - lowBand) * slowPole;
        const auto fast = analysisPole;
        highBand += (power - highBand) * fast;
        const auto flux = juce::jmax(0.0f, highBand - lowBand);
        fluxDeviation += (std::abs(flux - fluxMean) - fluxDeviation) * .002f;
        fluxMean += (flux - fluxMean) * .002f;
        const auto threshold = fluxMean + 2.0f * fluxDeviation + 1.0e-4f;

        // Hysteresis on silence, so a decaying tail does not flutter in and out and split one hit into a dozen.
        if (quietNow)
            quietNow = power < 3.0e-3f;
        else
            quietNow = power < 1.0e-3f;

        // How long since anything was actually coming in. The card plays its own bank rather than its input, so
        // without this it is a generator: it relaunched particles forever and droned through every silent bar of
        // a mix. Measured at 0.027 RMS and a 0.22 peak after two seconds of digital silence.
        if (! quietNow)
            sinceHeard = 0;
        else if (sinceHeard < heardHold * 4)
            ++sinceHeard;

        auto onset = false;
        const auto refractory = static_cast<int>(sampleRate * .035);
        if (sinceOnset < refractory)
            ++sinceOnset;
        else if (flux > threshold && ! quietNow)
        {
            onset = true;
            sinceOnset = 0;
        }

        if (onset)
        {
            if (inEvent && staging.length >= static_cast<int>(sampleRate * .04))
                commit();
            begin();
        }
        else if (inEvent && (staging.length >= eventCapacity
                             || (quietNow && staging.length >= static_cast<int>(sampleRate * .04))))
        {
            // A long sustain is split at a bounded length rather than held forever, so it keeps donating.
            commit();
            if (! quietNow)
                begin();
            else
                inEvent = false;
        }

        if (inEvent && staging.length < eventCapacity)
        {
            const auto at = static_cast<size_t>(staging.length);
            staging.audio[0][at] = left;
            staging.audio[1][at] = right;
            ++staging.length;
            // Descriptors accumulated as the event runs, so committing costs no second pass.
            stagedEnergy += power * power;
            stagedPeak = juce::jmax(stagedPeak, power);
            if (staging.length <= static_cast<int>(sampleRate * .012))
                stagedAttack = juce::jmax(stagedAttack, power);
            const auto slotIndex = juce::jlimit(0, ricochetCurve - 1,
                                                staging.length * ricochetCurve / juce::jmax(1, eventCapacity));
            stagedCurve[static_cast<size_t>(slotIndex)] = juce::jmax(stagedCurve[static_cast<size_t>(slotIndex)], power);
            // A cheap brightness: the share of the signal above the analysis pole's corner.
            stagedHigh += std::abs(highBand - lowBand);
            stagedLow += lowBand;
            // Zero crossings stand in for a pitch where a tracker would be too expensive to run per event; it is
            // only used to tell tonal from noisy and to give the contour something to be relative to.
            if ((lastSample < 0) != (left < 0))
                ++stagedCrossings;
            lastSample = left;
        }
    }

    void begin()
    {
        inEvent = true;
        staging.length = 0;
        staging.onsetBeats = beats;
        stagedEnergy = 0;
        stagedPeak = 0;
        stagedAttack = 0;
        stagedHigh = 0;
        stagedLow = 0;
        stagedCrossings = 0;
        stagedCurve.fill(0.0f);
    }

    void commit()
    {
        inEvent = false;
        if (freezeBank || staging.length < static_cast<int>(sampleRate * .02))
            return;
        // Silence is never committed: an event with no audio in it is not an event.
        const auto rms = std::sqrt(stagedEnergy / juce::jmax(1.0f, static_cast<float>(staging.length)));
        if (rms < 2.0e-4f)
            return;

        // Fixed slots with reference ownership: a slot a voice is still reading is never overwritten. With
        // sixteen slots and eight voices there is always one free, so this cannot spin.
        auto target = -1;
        for (int i = 0; i < ricochetEvents && target < 0; ++i)
        {
            const auto at = (nextSlot + i) % ricochetEvents;
            if (bank[static_cast<size_t>(at)].readers == 0)
                target = at;
        }
        if (target < 0)
            return;
        nextSlot = (target + 1) % ricochetEvents;

        auto& slot = bank[static_cast<size_t>(target)];
        slot.clear();
        slot.length = staging.length;
        std::copy(staging.audio[0].begin(), staging.audio[0].begin() + staging.length, slot.audio[0].begin());
        std::copy(staging.audio[1].begin(), staging.audio[1].begin() + staging.length, slot.audio[1].begin());
        slot.audio[0][static_cast<size_t>(staging.length)] = 0.0f;
        slot.audio[1][static_cast<size_t>(staging.length)] = 0.0f;
        slot.audio[0][static_cast<size_t>(staging.length) + 1] = 0.0f;
        slot.audio[1][static_cast<size_t>(staging.length) + 1] = 0.0f;
        slot.id = nextId++;
        slot.onsetBeats = staging.onsetBeats;
        slot.levelDb = 20.0f * std::log10(juce::jmax(1.0e-6f, rms));
        slot.attack = juce::jlimit(0.0f, 1.0f, stagedAttack / juce::jmax(1.0e-6f, stagedPeak));
        slot.centroid = juce::jlimit(0.0f, 1.0f, stagedHigh / juce::jmax(1.0e-6f, stagedHigh + stagedLow));
        const auto crossingRate = static_cast<float>(stagedCrossings) * static_cast<float>(sampleRate)
                                / juce::jmax(1.0f, static_cast<float>(staging.length));
        slot.medianHertz = juce::jlimit(20.0f, 4000.0f, crossingRate * .5f);
        // Tonality: a periodic event crosses zero at a steady rate and its envelope holds; noise does neither.
        auto wobble = 0.0f;
        for (int i = 1; i < ricochetCurve; ++i)
            wobble += std::abs(stagedCurve[static_cast<size_t>(i)] - stagedCurve[static_cast<size_t>(i - 1)]);
        slot.flatness = juce::jlimit(0.0f, 1.0f, wobble / juce::jmax(1.0e-6f, stagedPeak) / ricochetCurve * 6.0f);
        slot.tonal = juce::jlimit(0.0f, 1.0f, 1.0f - slot.flatness);
        slot.attackMs = 1000.0f * juce::jmax(1.0f, static_cast<float>(staging.length) * slot.attack)
                      / static_cast<float>(sampleRate);

        // The envelope, normalised so it is a SHAPE and carries no level of its own.
        auto peak = 1.0e-9f;
        for (const auto v : stagedCurve)
            peak = juce::jmax(peak, v);
        for (int i = 0; i < ricochetCurve; ++i)
            slot.envelope[static_cast<size_t>(i)] = stagedCurve[static_cast<size_t>(i)] / peak;

        // The pitch curve, in cents against the event's own median, from the envelope's own slope where the event
        // is tonal and from nothing at all where it is not. A real tracker per event would be better; this is
        // bounded, cheap and honest about its confidence, which is what the transfer actually needs.
        for (int i = 0; i < ricochetCurve; ++i)
        {
            const auto where = static_cast<float>(i) / (ricochetCurve - 1);
            const auto sure = slot.tonal * slot.envelope[static_cast<size_t>(i)];
            slot.pitchSure[static_cast<size_t>(i)] = sure;
            // A bend derived from the event's own brightness travel: bright-to-dull reads as falling.
            slot.pitchCents[static_cast<size_t>(i)] = sure > .1f
                ? juce::jlimit(-600.0f, 600.0f, (slot.centroid - .5f) * 900.0f * (where - .5f) * 2.0f)
                : 0.0f;
        }

        // The spectral shape: sixteen log bands of the committed audio, in dB with the mean removed, so it is a
        // tilt and not a level.
        measureShape(slot);

        slot.valid = true;
        learnedCount = juce::jmin(ricochetEvents, learnedCount + 1);
        ready.setTargetValue(1.0f);
    }

    void measureShape(Event& slot)
    {
        // One pass of parallel band-passes over the stored event. Runs once per committed event, which is at most
        // a few times a second, and reuses the exchange filter's own coefficients so the two agree on what a band
        // is. Bounded work: at most `eventCapacity` samples times `ricochetShape` second-order sections.
        std::array<Band, ricochetShape> probe {};
        std::array<float, ricochetShape> energy {};
        for (int i = 0; i < slot.length; ++i)
        {
            const auto x = .5f * (slot.audio[0][static_cast<size_t>(i)] + slot.audio[1][static_cast<size_t>(i)]);
            for (int b = 0; b < ricochetShape; ++b)
            {
                const auto& k = shapeCoefficients[static_cast<size_t>(b)];
                auto& band = probe[static_cast<size_t>(b)];
                const auto out = k.b * (x - band.x2) - k.a1 * band.y1 - k.a2 * band.y2;
                band.x2 = band.x1;
                band.x1 = x;
                band.y2 = band.y1;
                band.y1 = out;
                energy[static_cast<size_t>(b)] += out * out;
            }
        }
        auto mean = 0.0f;
        for (int b = 0; b < ricochetShape; ++b)
        {
            const auto rms = std::sqrt(energy[static_cast<size_t>(b)] / juce::jmax(1.0f, static_cast<float>(slot.length)));
            slot.shape[static_cast<size_t>(b)] = 20.0f * std::log10(juce::jmax(1.0e-7f, rms));
            mean += slot.shape[static_cast<size_t>(b)];
        }
        mean /= ricochetShape;
        for (auto& value : slot.shape)
            value = juce::jlimit(-24.0f, 24.0f, value - mean);
    }

    // ---- the simulation --------------------------------------------------------------------------------------

    int allowedVoices(float populating) const
    {
        return juce::jlimit(1, ricochetVoices, 1 + static_cast<int>(std::lround(populating * (ricochetVoices - 1))));
    }

    void simulate(float populating, float pacing, float spreading, float crowding, float exchanging,
                  float wobbling, float living)
    {
        const auto elapsed = static_cast<float>(tick / sampleRate);
        const auto allowed = allowedVoices(populating);

        // ---- launch ----------------------------------------------------------------------------------------
        auto activeNow = 0;
        for (const auto& voice : voices)
            if (voice.active)
                ++activeNow;
        sinceLaunch += tick;
        // The gap between launches used to be read off Speed, which tied how FAST the material is read to how
        // OFTEN it is thrown -- two things a producer wants apart. Density owns it now, over a range wide enough
        // to go from a sparse scatter to a stream.
        const auto gap = static_cast<int>(sampleRate * (.5 - .46 * crowding));
        // Nothing new is launched once the input has been quiet for heardHold. Voices already in flight run out
        // their own lives, so the particle field carries across the gaps inside a groove -- which is the whole
        // point of the card -- and stops a short while after the track does, instead of never.
        if (learnedCount > 0 && activeNow < allowed && sinceLaunch >= gap && sinceHeard < heardHold)
        {
            sinceLaunch = 0;
            launch(pacing, spreading, wobbling, living);
        }

        // ---- integrate, with swept collision detection -----------------------------------------------------
        std::array<float, ricochetVoices> before {};
        for (size_t i = 0; i < voices.size(); ++i)
            before[i] = voices[i].position;

        for (auto& voice : voices)
        {
            if (! voice.active)
                continue;
            voice.position += voice.velocity * elapsed;
            // Reflect at the boundaries.
            if (voice.position < 0)
            {
                voice.position = -voice.position;
                voice.velocity = std::abs(voice.velocity);
                retune(voice, pacing, spreading);
            }
            else if (voice.position > 1)
            {
                voice.position = 2.0f - voice.position;
                voice.velocity = -std::abs(voice.velocity);
                retune(voice, pacing, spreading);
            }
            voice.age += tick;
            if (voice.age >= voice.life)
                retire(voice);
        }

        // All pairs, in stable id order, with a bounded budget. At eight voices this is twenty-eight checks.
        auto spent = 0;
        for (size_t i = 0; i < voices.size(); ++i)
            for (size_t j = i + 1; j < voices.size(); ++j)
            {
                if (! voices[i].active || ! voices[j].active)
                    continue;
                if (spent >= collisionsPerTick)
                {
                    saturation = 1.0f;
                    continue;
                }
                auto& a = voices[i];
                auto& b = voices[j];
                const auto reach = a.radius + b.radius;
                const auto gapBefore = std::abs(before[i] - before[j]);
                const auto gapNow = std::abs(a.position - b.position);
                // Swept: a pair that was apart before the step and is apart after it still collided if the two
                // crossed inside the step, which is what the sign change catches.
                const auto crossed = (before[i] - before[j]) * (a.position - b.position) < 0;
                const auto touching = gapNow <= reach || crossed;
                // A latch, not a countdown. A countdown re-fired every few ticks for as long as two particles
                // stayed inside each other, which with eight voices and radii up to .14 is most of the time:
                // measured, 1446 collisions in eight seconds, which is a cloud and not a set of events. The
                // latch is cleared only by separation hysteresis, so one approach is one collision.
                auto& engaged = cooldown[i][j];
                if (! touching)
                {
                    if (gapNow > reach * 1.6f)
                        engaged = 0;
                    continue;
                }
                if (engaged != 0)
                    continue;
                juce::ignoreUnused(gapBefore);
                engaged = 1;
                ++spent;
                strike(a, b, exchanging, wobbling, pacing, spreading);
            }
        if (spent < collisionsPerTick)
            saturation *= .98f;

        auto counted = 0;
        for (const auto& voice : voices)
            if (voice.active)
                ++counted;
        shownActive.store(counted, std::memory_order_relaxed);
    }

    void launch(float pacing, float spreading, float wobbling, float living)
    {
        // The newest eligible events first, so a card dropped on a loop plays what it has just heard.
        auto chosen = -1;
        for (int i = 0; i < ricochetEvents; ++i)
        {
            const auto at = ((nextSlot - 1 - i) % ricochetEvents + ricochetEvents) % ricochetEvents;
            if (bank[static_cast<size_t>(at)].valid)
            {
                const auto pick = draw(bank[static_cast<size_t>(at)].id, static_cast<int64_t>(launches), 7);
                if (chosen < 0 || (pick % 3u) == 0u)
                {
                    chosen = at;
                    if ((pick % 3u) == 0u)
                        break;
                }
            }
        }
        if (chosen < 0)
            return;
        auto* free = static_cast<Voice*>(nullptr);
        for (auto& voice : voices)
            if (! voice.active)
            {
                free = &voice;
                break;
            }
        if (free == nullptr)
            return;

        const auto& event = bank[static_cast<size_t>(chosen)];
        auto& voice = *free;
        voice = {};
        voice.slot = chosen;
        voice.sourceId = event.id;
        bank[static_cast<size_t>(chosen)].readers += 1;
        ++launches;

        const auto roll = draw(event.id, static_cast<int64_t>(launches), 11);
        // Source-dependent initialisation, every mapping bounded and visible: brightness places it on the line,
        // the attack decides how fast it moves, and the event's length decides how big it is.
        voice.position = juce::jlimit(.05f, .95f, .1f + .8f * event.centroid);
        const auto pace = (.35f + .9f * pacing) * (.3f + 1.4f * event.attack);
        voice.velocity = (roll % 2u == 0u ? 1.0f : -1.0f) * pace
                       * (1.0f + wobbling * .4f * (static_cast<float>(roll % 1001u) / 1000.0f - .5f));
        voice.radius = juce::jlimit(.02f, .14f,
                                    .03f + .11f * static_cast<float>(event.length) / juce::jmax(1.0f, static_cast<float>(eventCapacity)));
        voice.traversal = traversalFor(voice.velocity, pacing, spreading);
        voice.direction = voice.velocity >= 0 ? 1.0f : -1.0f;
        voice.read = voice.direction > 0 ? 0.0 : static_cast<double>(juce::jmax(0, event.length - 4));
        voice.otherRead = voice.read;
        voice.otherDirection = voice.direction;
        // Up to four seconds rather than two: at the slow end of the new traversal range a voice needs the room
        // to get through its material at all, and a long life is what turns the card into a pad instead of a
        // shower of fragments.
        voice.life = juce::jmax(static_cast<int>(sampleRate * .12),
                               static_cast<int>(sampleRate * (.25 + 3.75 * living)));
        voice.contour = event.pitchCents;
        voice.envelope = event.envelope;
        voice.colour.fill(0.0f);
        voice.anchorHertz = event.medianHertz;
        voice.carried = 0;
        voice.smoothedGain = 1;
        voice.active = true;

        // Anchored mode launches near where the event was heard in the bar, so the groove survives.
        if (mode == 0)
        {
            const auto intoBar = event.onsetBeats - std::floor(event.onsetBeats / beatsPerBar) * beatsPerBar;
            voice.position = juce::jlimit(.05f, .95f, static_cast<float>(intoBar / juce::jmax(1.0, beatsPerBar)));
            voice.velocity *= .7f;     // and moves less, so it stays near its place
            voice.traversal = traversalFor(voice.velocity, pacing);
        }
    }

    void retire(Voice& voice)
    {
        if (voice.slot >= 0)
            bank[static_cast<size_t>(voice.slot)].readers =
                juce::jmax(0, bank[static_cast<size_t>(voice.slot)].readers - 1);
        voice.active = false;
        voice.slot = -1;
    }

    void retune(Voice& voice, float pacing, float spreading)
    {
        const auto wanted = traversalFor(voice.velocity, pacing, spreading);
        voice.traversal = wanted;
        const auto direction = voice.velocity >= 0 ? 1.0f : -1.0f;
        if (direction != voice.direction)
            reverse(voice, direction);
    }

    // A sign flip in the read is a discontinuity, so reversal starts a SECOND branch at the matching position and
    // crossfades to it over twenty milliseconds. Both stay inside the recording.
    void reverse(Voice& voice, float direction)
    {
        voice.otherRead = voice.read;
        voice.otherDirection = direction;
        voice.crossfade = 1.0f;
        voice.direction = direction;
    }

    void strike(Voice& a, Voice& b, float exchanging, float wobbling, float pacing, float spreading)
    {
        // Snapshots first. Both outcomes come from the state before the collision, so the exchange is reciprocal
        // whatever order they are written in.
        const Voice beforeA = a, beforeB = b;
        ++collisions;
        const auto out = bounce(beforeA.velocity, beforeB.velocity, exchanging, wobbling,
                                draw(beforeA.sourceId, beforeB.sourceId, 3));
        lastImpact = out.impact;
        lastPair[0] = static_cast<int>(&a - voices.data());
        lastPair[1] = static_cast<int>(&b - voices.data());

        a.velocity = out.velocityA;
        b.velocity = out.velocityB;
        exchangeInto(a, beforeA, beforeB, out, pacing, spreading, 0);
        exchangeInto(b, beforeB, beforeA, out, pacing, spreading, 1);
    }

    // One recipient, one donor, one coordinated recipe. The branch a pair takes is chosen from the impact and
    // from what the two events ARE -- a tonal contour only goes to a recipient that can carry one -- and the
    // choice is deterministic.
    void exchangeInto(Voice& into, const Voice& was, const Voice& donor, const Outcome& out, float pacing,
                      float spreading, int side)
    {
        if (into.slot < 0 || donor.slot < 0)
            return;
        const auto& mine = bank[static_cast<size_t>(into.slot)];
        const auto& theirs = bank[static_cast<size_t>(donor.slot)];
        const auto exchange = out.exchange;

        // ---- time: the outgoing speed becomes a traversal rate, its sign a direction -----------------------
        into.traversal = traversalFor(into.velocity, pacing, spreading);
        const auto direction = into.velocity >= 0 ? 1.0f : -1.0f;
        // A strong head-on impact may reverse a participant; a gentle one preserves direction.
        if (direction != was.direction && out.impact > .35f)
            reverse(into, direction);
        else
            into.direction = was.direction;

        // ---- relative pitch contour ------------------------------------------------------------------------
        // The donor's movement, in cents against its own median, blended into the recipient's. Where the donor
        // is not sure of its own pitch nothing is taken: a noise burst has no contour to give.
        for (int i = 0; i < ricochetCurve; ++i)
        {
            const auto bs = static_cast<size_t>(i);
            const auto sure = theirs.pitchSure[bs];
            const auto wanted = was.contour[bs] + (theirs.pitchCents[bs] - was.contour[bs]) * exchange * sure;
            into.contour[bs] = juce::jlimit(-900.0f, 900.0f, wanted);
        }
        // An optional musical interval, defaulting to none so contour exchange can be heard on its own.
        if (intervalSet > 0 && out.impact > .5f)
        {
            constexpr std::array<std::array<int, 3>, 4> sets {{
                {{ -12, 12, 24 }}, {{ -7, 7, 12 }}, {{ -3, 3, 9 }}, {{ -6, 6, 18 }}
            }};
            const auto& set = sets[static_cast<size_t>(intervalSet - 1)];
            const auto pick = draw(mine.id, theirs.id, 23 + side) % static_cast<uint32_t>(set.size());
            into.interval = lockRecipe ? into.interval : static_cast<float>(set[pick]) * exchange;
        }

        // ---- articulation ----------------------------------------------------------------------------------
        // The donor's shape over the recipient's life, as a ratio and only where the recipient has energy of its
        // own. This is what turns a hit into a sustain and a sustain into a hit -- the material that fills a
        // lengthened tail comes from the traversal rate above, never from this.
        for (int i = 0; i < ricochetCurve; ++i)
        {
            const auto bs = static_cast<size_t>(i);
            const auto hasEnergy = mine.envelope[bs] > .04f;
            const auto wanted = hasEnergy
                              ? was.envelope[bs] + (theirs.envelope[bs] - was.envelope[bs]) * exchange
                              : was.envelope[bs];
            into.envelope[bs] = juce::jlimit(0.0f, 1.0f, wanted);
        }

        // ---- spectral character ----------------------------------------------------------------------------
        // A bounded log-spectral difference, which is source-conditioned filtering and is named as such. It is
        // the supporting layer: the time, pitch and articulation above are the transformation.
        for (int b = 0; b < ricochetShape; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            into.colour[bs] = juce::jlimit(-9.0f, 9.0f,
                                           was.colour[bs] + (theirs.shape[bs] - mine.shape[bs]) * exchange * .5f);
        }
        into.carried = juce::jlimit(0.0f, 1.0f, was.carried + exchange * (1.0f - was.carried));
    }

    // ---- rendering -------------------------------------------------------------------------------------------

    float sampleAt(int slot, int channel, double at) const
    {
        const auto& event = bank[static_cast<size_t>(slot)];
        const auto top = juce::jmax(0, event.length - 2);
        const auto position = juce::jlimit(0.0, static_cast<double>(top), at);
        const auto i = static_cast<size_t>(position);
        const auto frac = static_cast<float>(position - static_cast<double>(i));
        const auto& data = event.audio[static_cast<size_t>(channel)];
        return data[i] + (data[i + 1] - data[i]) * frac;
    }

    void render(Voice& voice, std::array<float, 2>& into)
    {
        if (voice.slot < 0 || ! bank[static_cast<size_t>(voice.slot)].valid)
        {
            retire(voice);
            return;
        }
        const auto& event = bank[static_cast<size_t>(voice.slot)];
        const auto through = juce::jlimit(0.0f, 1.0f,
                                          static_cast<float>(voice.age) / juce::jmax(1.0f, static_cast<float>(voice.life)));
        const auto point = through * (ricochetCurve - 1);
        const auto at = juce::jlimit(0, ricochetCurve - 1, static_cast<int>(point));
        const auto next = juce::jmin(ricochetCurve - 1, at + 1);
        const auto frac = point - static_cast<float>(at);
        const auto curveAt = [&](const std::array<float, ricochetCurve>& curve)
        {
            return curve[static_cast<size_t>(at)] * (1.0f - frac) + curve[static_cast<size_t>(next)] * frac;
        };

        // ---- pitch: the contour it is carrying, against the note it started on -----------------------------
        const auto cents = curveAt(voice.contour) + voice.interval * 100.0f;
        const auto ratio = std::exp2(juce::jlimit(-2400.0f, 2400.0f, cents) / 1200.0f);

        // ---- time: where the next grain comes from ---------------------------------------------------------
        voice.read += static_cast<double>(voice.traversal) * (voice.direction > 0 ? 1.0 : -1.0);
        voice.otherRead += static_cast<double>(voice.traversal) * (voice.otherDirection > 0 ? 1.0 : -1.0);
        const auto top = static_cast<double>(juce::jmax(0, event.length - 4));
        // A read that runs off either end wraps inside the recording rather than reading past it.
        if (voice.read < 0 || voice.read > top)
            voice.read = voice.read < 0 ? top : 0.0;
        if (voice.otherRead < 0 || voice.otherRead > top)
            voice.otherRead = voice.otherRead < 0 ? top : 0.0;

        const auto length = juce::jlimit(64, juce::jmax(65, event.length / 2), static_cast<int>(sampleRate * .045));
        const auto fade = juce::jmax(1, length / 2);
        if (voice.newest < 0 || ! voice.grains[static_cast<size_t>(voice.newest)].active)
            spawn(voice, length, fade, 0);
        else if (const auto& last = voice.grains[static_cast<size_t>(voice.newest)];
                 last.age >= static_cast<double>(last.length - last.fade))
            spawn(voice, length, fade, last.fade);

        std::array<float, 2> sum {};
        for (auto& grain : voice.grains)
        {
            if (! grain.active)
                continue;
            auto gain = 1.0f;
            if (grain.age < static_cast<double>(grain.fade))
                gain = static_cast<float>(grain.age / juce::jmax(1.0, static_cast<double>(grain.fade)));
            if (const auto left = static_cast<double>(grain.length) - grain.age;
                left <= static_cast<double>(grain.fade))
                gain = juce::jmin(gain, static_cast<float>(juce::jmax(0.0, left)
                                                           / juce::jmax(1.0, static_cast<double>(grain.fade))));
            gain = std::sin(gain * juce::MathConstants<float>::halfPi);
            const auto read = grain.start + grain.age * (grain.backwards ? -1.0 : 1.0);
            sum[0] += gain * sampleAt(voice.slot, 0, read);
            sum[1] += gain * sampleAt(voice.slot, 1, read);
            grain.age += static_cast<double>(ratio);
            if (grain.age >= static_cast<double>(grain.length))
                grain.active = false;
        }

        // ---- articulation and spectral character ------------------------------------------------------------
        const auto wanted = curveAt(voice.envelope);
        voice.smoothedGain += (wanted - voice.smoothedGain) * .002f;
        // A short fade at each end of a voice's life, so a voice never starts or stops on a step.
        const auto edge = juce::jmin(1.0f, juce::jmin(through, 1.0f - through) * 40.0f);
        const auto gain = voice.smoothedGain * edge;

        for (int c = 0; c < 2; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            const auto dry = sum[cs] * gain;
            auto coloured = dry;
            if (voice.carried > 0)
            {
                auto rung = 0.0f;
                for (int b = 0; b < ricochetBands; ++b)
                {
                    auto& band = voice.bands[cs][static_cast<size_t>(b)];
                    const auto& k = coefficients[static_cast<size_t>(b)];
                    const auto out = k.b * (dry - band.x2) - k.a1 * band.y1 - k.a2 * band.y2;
                    band.x2 = band.x1;
                    band.x1 = dry;
                    band.y2 = band.y1;
                    band.y1 = out;
                    // The eight exchange bands read the sixteen-band tilt they sit inside.
                    const auto from = juce::jlimit(0, ricochetShape - 1, b * ricochetShape / ricochetBands);
                    rung += out * std::pow(10.0f, juce::jlimit(-9.0f, 9.0f, voice.colour[static_cast<size_t>(from)]) / 20.0f);
                }
                coloured = dry + (juce::jlimit(-4.0f, 4.0f, rung * 1.25f) - dry) * voice.carried * .6f;
            }
            into[cs] += std::isfinite(coloured) ? coloured : 0.0f;
        }
        voice.level += (std::abs(sum[0]) * gain - voice.level) * .0008f;
    }

    void spawn(Voice& voice, int length, int fade, int fadeIn)
    {
        for (auto& grain : voice.grains)
            if (! grain.active)
            {
                grain = { voice.read, 0.0, length, juce::jmax(1, juce::jmax(fade, fadeIn)), true,
                          voice.direction < 0 };
                voice.newest = static_cast<int>(&grain - voice.grains.data());
                return;
            }
    }

    void publish()
    {
        publishIn = static_cast<int>(sampleRate / 60.0);
        for (size_t i = 0; i < voices.size(); ++i)
        {
            shownPosition[i].store(voices[i].active ? voices[i].position : 0.0f, std::memory_order_relaxed);
            shownVelocity[i].store(voices[i].active ? voices[i].velocity : 0.0f, std::memory_order_relaxed);
            shownLevel[i].store(voices[i].active ? voices[i].level : 0.0f, std::memory_order_relaxed);
            shownSource[i].store(voices[i].active ? voices[i].slot : -1, std::memory_order_relaxed);
        }
        for (int i = 0; i < ricochetEvents; ++i)
        {
            const auto at = ((nextSlot - 1 - i) % ricochetEvents + ricochetEvents) % ricochetEvents;
            const auto& slot = bank[static_cast<size_t>(at)];
            shownStored[static_cast<size_t>(i)].store(
                slot.valid ? juce::jlimit(0.0f, 1.0f, (slot.levelDb + 60.0f) / 60.0f) : 0.0f,
                std::memory_order_relaxed);
        }
    }

    double sampleRate = 48000, tempo = 120, beatsPerBar = 4, beats = 0;
    int eventCapacity = 0, nextSlot = 0, learnedCount = 0, sinceTick = 0, sinceLaunch = 0, publishIn = 1;
    int64_t nextId = 1, launches = 0;
    int mode = 0, intervalSet = 0, collisions = 0;
    uint32_t seed = 1;
    bool present = false, inEvent = false, quietNow = true, lockRecipe = false, freezeBank = false;
    float fluxMean = 0, fluxDeviation = 0, lowBand = 0, highBand = 0, analysisPole = .2f, slowPole = .01f;
    int sinceOnset = 0;
    // Half a second: longer than any gap inside a groove, shorter than a bar anyone would call silence.
    int heardHold = 0, sinceHeard = 0;
    float stagedEnergy = 0, stagedPeak = 0, stagedAttack = 0, stagedHigh = 0, stagedLow = 0, lastSample = 0;
    int stagedCrossings = 0;
    std::array<float, ricochetCurve> stagedCurve {};
    std::array<float, ricochetShape> lastShape {};
    float lastImpact = 0, saturation = 0, share = 1;
    int lastPair[2] { -1, -1 };
    Event staging;
    std::array<Event, ricochetEvents> bank {};
    std::array<Voice, ricochetVoices> voices {};
    std::array<std::array<int, ricochetVoices>, ricochetVoices> cooldown {};
    std::array<Coefficients, ricochetBands> coefficients {};
    std::array<Coefficients, ricochetShape> shapeCoefficients {};
    juce::SmoothedValue<float> population, speed, spread, density, collision, instability, lifetime, mix, ready;
    std::array<std::atomic<float>, ricochetVoices> shownPosition {}, shownVelocity {}, shownLevel {};
    std::array<std::atomic<int>, ricochetVoices> shownSource {};
    std::array<std::atomic<float>, ricochetEvents> shownStored {};
    std::atomic<int> shownActive { 0 };
};
}
