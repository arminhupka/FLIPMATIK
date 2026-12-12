#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "EventCapture.h"
#include "Effects.h"

#include <algorithm>
#include <array>
#include <cmath>

// MOLTING -- one sound changes identity as it unfolds.
//
// Each detected event is given a bounded transformation GRAPH: two to four stages that it passes through over its
// output lifetime. Stage one keeps enough of the attack to say what the sound was. The middle stage changes its
// duration, its pitch movement and its spectral character together. The last stage sheds it -- into fragments,
// backwards, or into a ringing body that decays.
//
// THE RULE THAT MAKES THIS A TRANSFORMATION AND NOT A LAYER: the stages are rendering STATES of one voice, in
// sequence, crossfaded. At any moment a voice is one thing turning into another, not three effects sounding at
// once. A listener must be able to say "it started as a piano and ended as something else", which is a different
// claim from "a piano with a granular layer over it".
//
// The graph is chosen from the event's own measurements -- how sharp its attack was, how long it lasted, how
// tonal it is, how noisy -- and then LATCHED for that event's whole life. Turning Mutation while a voice is
// sounding changes how far that voice is allowed to depart; it never swaps the voice's graph underneath it.
//
// Everything is bounded by construction: 16 event slots, 8 voices, 32 fragments in total, 8 seconds of capture.
// Fragments do not spawn fragments. The resonators have no path back to their own input, so they decay whatever
// is done to them. Capture, segmentation and analysis are shared with FALSE MEMORY in EventCapture.
namespace rack
{
inline constexpr int moltSlots = 16;        // events whose plans are held
inline constexpr int moltVoices = 8;        // voices rendering at once
inline constexpr int moltFragments = 32;    // fragment subvoices in total, across all voices
inline constexpr int moltStages = 4;        // stages in the longest graph
inline constexpr int moltGrains = 4;        // grains per voice in a stretched stage
inline constexpr int moltModes = 6;         // resonators in the ringing body
inline constexpr int moltTrace = 64;        // points of the screen's timeline
inline constexpr double moltMaxSeconds = 8.0;
inline constexpr float moltMaxTailSeconds = 6.0f;

// What a stage does. These are rendering policies, not effect units.
enum class MoltStageKind
{
    identity,   // the attack, at its own speed and pitch
    bloom,      // the body stretched, pitch-preserving, by grains
    stretch,    // as bloom but longer and narrower in band
    bend,       // a continuous pitch trajectory over a moderate stretch
    ring,       // a bounded modal body excited by the event's own audio
    scatter,    // a finite sequence of fragments, accelerating
    collapse,   // fragments compressing into pulses
    reverse,    // a completed span read backwards
    silent
};

// The four graph families. Which one an event gets is decided from its own descriptors.
enum class MoltFamily
{
    bloomScatter,     // sharp, short, tonal:      pluck grows a body, then breaks apart
    bendCollapse,     // sustained, tonal:         held note curves and compresses into pulses
    ringShed,         // noisy or percussive:      hit acquires a tonal body and a textured ending
    stretchReverse    // breath or noise plus tone: phrase draws out, then releases backwards
};

enum MoltRetrigger { moltRetriggerKeep = 0, moltRetriggerDuck, moltRetriggerReplace };

struct MoltingControls
{
    float mutation = .5f;     // depth of the coordinated time/pitch/texture departure
    float stages = .5f;       // 2 to 4 stages
    float lifetime = .5f;     // output duration and maximum tail
    float scatter = .5f;      // fragment density and dispersion
    float mix = 1.0f;
    int capture = 2;          // see captureNames(); 2 is one bar
    int seed = 1;
    int pitchRange = 1;       // see rangeNames(): how far Bend and Scatter may move
    int family = 0;           // see familyNames(); 0 chooses from the material
    int retrigger = 0;        // see retriggerNames()
    float protect = .5f;      // attack protection: how much identity is always kept
    bool lock = false;        // Lock Recipe: keep the latched plans as new sources arrive
    bool freeze = false;      // Freeze Source: keep the captured audio and analysis
};

struct MoltingPicture
{
    std::array<float, moltTrace> level {};
    std::array<float, moltTrace> stage {};   // 0 to 1: how far through its graph the loudest voice is there
    float position = 0;
    int events = 0;       // events in the bank
    int voices = 0;       // voices sounding now
    int fragments = 0;    // fragments sounding now
    int family = 0;       // the loudest voice's family
    int stageIndex = 0;   // the loudest voice's stage
    int stageCount = 0;
    bool learned = false, locked = false, frozen = false, pending = false;
};

// One stage of a latched plan. Durations are in OUTPUT samples; the traversal rate is how fast the source cursor
// moves per output sample, which is what makes time and pitch independent.
struct MoltStagePlan
{
    MoltStageKind kind = MoltStageKind::silent;
    int outputSamples = 0;
    CaptureSpan source {};      // the region this stage reads
    float traversal = 1;        // source samples per output sample
    float centsFrom = 0, centsTo = 0;
    float toneFrom = 1, toneTo = 1;      // band tilt, 1 is untouched
    float gain = 1;
    bool backwards = false;
};

// An event's whole graph. Latched when the voice starts and never rewritten while it sounds.
struct MoltPlan
{
    int64_t eventId = 0;
    int64_t bank = 0;
    MoltFamily family = MoltFamily::bloomScatter;
    int count = 0;
    std::array<MoltStagePlan, moltStages> stages {};
    int fragments = 0;          // the fragment budget this plan was granted
    float onsetSamples = 0;     // where in the phrase it is triggered
    float totalSamples = 0;
    // True when the event had no pitch of its own and the ringing body's notes came from an explicit root and
    // interval set instead. Reported rather than hidden: a pitch was GENERATED here, not found in the material.
    bool generatedPitch = false;
    bool valid = false;
};

class Molting
{
public:
    static juce::StringArray captureNames() { return { "1 Beat", "2 Beats", "1 Bar", "2 Bars" }; }
    static juce::StringArray rangeNames() { return { "3 st", "7 st", "12 st" }; }
    static juce::StringArray familyNames()
    {
        return { "Listen", "Bloom", "Bend", "Ring", "Stretch" };
    }
    static juce::StringArray retriggerNames() { return { "Keep", "Duck", "Replace" }; }

    void prepare(double rate, MoltingControls controls)
    {
        sampleRate = juce::jmax(8000.0, rate);
        tempo = 120;
        beatsPerBar = 4;
        capture.prepare(sampleRate, moltMaxSeconds);
        for (auto& plan : plans)
            plan = {};
        planCount = 0;
        for (auto& voice : voices)
            voice = {};
        for (auto& piece : fragments)
            piece = {};
        playhead = 0;
        phraseLength = 0;
        voiceScale = 1.0f;
        scalePole = static_cast<float>(1.0 - std::exp(-1.0 / (.040 * sampleRate)));
        ringEnvelopePole = static_cast<float>(1.0 - std::exp(-1.0 / (.020 * sampleRate)));
        trace = {};
        wasLocked = false;
        initialise(mutation, sampleRate, juce::jlimit(0.0f, 1.0f, controls.mutation), .05);
        initialise(lifetime, sampleRate, juce::jlimit(0.0f, 1.0f, controls.lifetime), .05);
        initialise(scatter, sampleRate, juce::jlimit(0.0f, 1.0f, controls.scatter), .05);
        initialise(mix, sampleRate, juce::jlimit(0.0f, 1.0f, controls.mix), .02);
        initialise(ready, sampleRate, present ? 1.0f : 0.0f, .02);
        sleep.prepare(sampleRate);
        setTargets(controls);
    }

    void beginBlock(MoltingControls controls, const juce::AudioPlayHead* playHead)
    {
        sleep.beginBlock(playHead);
        if (playHead != nullptr)
            if (const auto position = playHead->getPosition())
            {
                if (const auto bpm = position->getBpm())
                    tempo = juce::jlimit(20.0, 300.0, *bpm);
                if (const auto signature = position->getTimeSignature())
                    beatsPerBar = juce::jlimit(1, 16, signature->numerator);
            }
        captureChoice = juce::jlimit(0, captureNames().size() - 1, controls.capture);
        seedChoice = juce::jmax(0, controls.seed);
        rangeChoice = juce::jlimit(0, rangeNames().size() - 1, controls.pitchRange);
        familyChoice = juce::jlimit(0, familyNames().size() - 1, controls.family);
        retriggerChoice = juce::jlimit(0, retriggerNames().size() - 1, controls.retrigger);
        protection = juce::jlimit(0.0f, 1.0f, controls.protect);
        locked = controls.lock;
        capture.setFrozen(controls.freeze);
        setTargets(controls);
    }

    void setTargets(MoltingControls controls)
    {
        mutation.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.mutation));
        lifetime.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.lifetime));
        scatter.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.scatter));
        mix.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.mix));
        stageChoice = juce::jlimit(0.0f, 1.0f, controls.stages);
    }

    void setPresent(bool value, bool immediately = false)
    {
        present = value;
        ready.setTargetValue(value ? 1.0f : 0.0f);
        if (immediately)
            ready.setCurrentAndTargetValue(value ? 1.0f : 0.0f);
    }

    int latencySamples() const { return 0; }
    bool hasLearned() const { return capture.bankId() != 0 && planCount > 0; }
    // Anything still sounding has to be rendered to the end even when the card has nothing planned, or the
    // close is not a close at all. This was the last boundary click, and the loudest: on sustained material the
    // new bank often finds no onset at all (an onset is a RISE above the armed level, and a tone that never
    // stops never re-arms), planCount goes to zero, hasLearned() goes false -- and the whole wet layer was cut
    // on one sample. It measured a step of 37x the local slope at -9.8 dB, and it is also why the per-voice
    // and per-fragment ramps below appeared to do nothing: with the render skipped they were never advanced.
    bool stillSounding() const
    {
        for (const auto& voice : voices)
            if (voice.active)
                return true;
        for (const auto& piece : fragments)
            if (piece.active)
                return true;
        return false;
    }
    int learnedEvents() const { return capture.count(); }
    int plannedEvents() const { return planCount; }
    const MoltPlan& planAt(int index) const
    {
        static const MoltPlan none {};
        return index >= 0 && index < planCount ? plans[static_cast<size_t>(index)] : none;
    }
    const CapturedEvent& sourceAt(int index) const { return capture.at(index); }
    int activeVoices() const
    {
        auto count = 0;
        for (const auto& voice : voices)
            if (voice.active)
                ++count;
        return count;
    }
    int activeFragments() const
    {
        auto count = 0;
        for (const auto& piece : fragments)
            if (piece.active)
                ++count;
        return count;
    }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto depth = mutation.getNextValue();
        const auto living = lifetime.getNextValue();
        const auto spread = scatter.getNextValue();
        const auto blend = mix.getNextValue() * juce::jlimit(0.0f, 1.0f, wet);
        const auto gate = ready.getNextValue() * sleep.gate();

        const auto left = samples[0], right = samples[static_cast<size_t>(channelCount > 1 ? 1 : 0)];

        if (capture.write(left, right, phraseSamples()))
            onNewBank(depth, living, spread);

        // Molting's trigger clock runs off its own phrase, not off the input, so once a bank is learned the card
        // goes on starting voices for as long as it is seated -- into a stopped session included. The sleep gate
        // above is what stops that; see TransportSleep for why it takes two tests to cover both ways of working.
        sleep.observe(left, right);
        // Faded out and with nothing to answer: drop what was sounding and put the clock back to the top of the
        // phrase, so the song running again brings the card in at a phrase boundary rather than halfway through
        // a voice it was holding when everything stopped. Safe to do abruptly only because the gate is already
        // down -- the wet layer is fully faded here, so there is nothing left to click.
        if (gate <= 1.0e-4f && sleep.sleeping())
            goQuiet();

        // Mutation at zero is the aligned baseline, exactly. Not "almost the input with a quiet transformed
        // layer under it" -- the same samples. A card whose zero setting is not its input has no honest reference
        // for anything else it does.
        std::array<float, 2> built { left, right };
        if ((hasLearned() || stillSounding()) && depth > 1.0e-4f)
        {
            std::array<float, 2> rendered { 0.0f, 0.0f };
            render(rendered, depth, living, spread);
            for (size_t c = 0; c < 2; ++c)
                built[c] += (rendered[c] - built[c]) * gate;
        }

        for (int c = 0; c < channelCount && c < 2; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            samples[cs] += (built[cs] - samples[cs]) * blend;
        }
    }

    MoltingPicture picture() const
    {
        MoltingPicture out;
        out.level = trace.level;
        out.stage = trace.stage;
        out.position = phraseLength > 0 ? juce::jlimit(0.0f, 1.0f, static_cast<float>(playhead / phraseLength))
                                        : 0.0f;
        out.events = capture.count();
        out.voices = activeVoices();
        out.fragments = activeFragments();
        auto loudest = -1.0f;
        for (const auto& voice : voices)
            if (voice.active && voice.heard > loudest)
            {
                loudest = voice.heard;
                const auto& plan = plans[static_cast<size_t>(juce::jlimit(0, moltSlots - 1, voice.plan))];
                out.family = static_cast<int>(plan.family);
                out.stageIndex = voice.stage;
                out.stageCount = plan.count;
            }
        out.learned = hasLearned();
        out.locked = locked;
        out.frozen = capture.isFrozen();
        out.pending = capture.bankId() != 0 && planCount == 0;
        return out;
    }

private:
    // ---- the shapes a voice is made of ----------------------------------------------------------------------

    struct Grain
    {
        bool running = false;
        double cursor = 0, step = 1;
        int age = 0, life = 1;
    };

    struct Mode
    {
        float b0 = 0, c1 = 0, c2 = 0, z1 = 0, z2 = 0;
        bool live = false;
    };

    struct Slot
    {
        MoltStageKind kind = MoltStageKind::silent;
        std::array<Grain, moltGrains> grains {};
        std::array<Mode, moltModes> modes {};
        double cursor = 0;
        int sinceGrain = 0, nextFragment = 0, lastGrain = 0;
        bool hasReference = false;
        float anchorHz = 0;
        // The source's OWN pitch contour, copied at prime. A period has to be the period of the material under
        // the read head, and on anything that glides that is not the event's median: locking a glide to one
        // number leaves the same slip the lock exists to remove. Copied, not pointed at, because the event it
        // came from is overwritten when a new bank commits while this slot is still sounding.
        std::array<float, captureCurve> contour {};
        float contourFrom = 0, contourSpan = 1;
        float ringEnvelope = 0, ringGain = 1, ringTarget = 1;
        std::array<float, 2> tilt { 0.0f, 0.0f };
    };

    struct Voice
    {
        bool active = false, releasing = false, incomingReady = false;
        // Every voice fades in and fades out. Measured on sustained material, a voice used to begin at full
        // gain on whatever level its span started at -- a step 20 to 101 times the slope of the audio around
        // it at every single event onset -- and end with active = false wherever its last stage ran out, which
        // on a tail that had not decayed gave steps of up to 318000 times the local slope. Those are the
        // clicks: not one bad path, three places that all started or stopped instantly.
        float envelope = 0;
        bool closing = false;
        // Replace: the plan this slot takes up once the voice it is stealing from has finished fading. The
        // policy says it "fades the oldest out", but the code set releasing on the slot and then wiped it with
        // voice = {} in the next statement, so every steal was a hard cut of audio that was still sounding.
        int pendingPlan = -1;
        // The stage a closing voice goes on rendering. A voice can be asked to close when the plan it points at
        // is about to be replaced (a new bank) or has already ended, so it cannot read its stage out of the plan
        // array any more. Copied every sample while the voice is open: 48 bytes a voice, no allocation, and it
        // removes the dependency entirely rather than hoping the plan outlives the fade.
        MoltStagePlan farewell {};
        // And the stage it was fading INTO, with the blend it had reached. A voice asked to close in the middle
        // of a stage crossfade used to have its blend forced back to zero, so the output jumped by half the
        // difference between two stages in one sample: measured as a -15 dB step at every phrase boundary.
        // Frozen here instead, so the crossfade holds still while the envelope takes it down.
        MoltStagePlan farewellNext {};
        float heldBlend = 0;
        bool heldCrossfade = false;
        // A voice whose BANK has gone, as opposed to one whose plan has simply finished. It may not read the
        // capture buffer any more: the audio under its read head has just been replaced, and carrying on gave a
        // -9.8 dB step at the boundary where a loud phrase was followed by a silent one. It fades out the last
        // value it produced instead. Three milliseconds of ramp on one held sample is a little dull; a step of
        // a third of full scale is a click.
        bool orphaned = false;
        std::array<float, 2> heldValue {};
        float closeEnvelope = 1;
        int plan = 0, played = 0, stage = 0, stagePlayed = 0, incomingPlayed = 0;
        int fragmentsLeft = 0;
        int64_t eventId = 0;
        float duck = 1, duckTarget = 1, heard = 0;
        Slot now {}, incoming {};
    };

    struct Fragment
    {
        bool active = false;
        double cursor = 0, step = 1, low = 0, high = 1;
        int age = 0, life = 1;
        float gain = 1;
        // Same problem as a voice, and the one that turned out to be left at the phrase boundary: a fragment's
        // sine-squared window is continuous, so cutting it was never the issue -- reading on was. Across a
        // commit the audio under its cursor is replaced, and the window does nothing about a jump in the
        // CONTENT. Wiping them instead stepped the envelope. Either way it measured -9.8 dB at a boundary where
        // a loud phrase was followed by a silent one. An orphaned fragment ramps its last value down.
        bool orphaned = false;
        std::array<float, 2> heldValue {};
        float fade = 1;
    };

    struct Trace
    {
        std::array<float, moltTrace> level {};
        std::array<float, moltTrace> stage {};
    };

    // ---- determinism -----------------------------------------------------------------------------------------

    // Everything random about a plan is drawn from the event's own id, the seed and which decision it is. The
    // same event at the same seed gives the same graph, in any order, at any block size.
    static uint32_t draw(int64_t event, int seed, int operation, int index)
    {
        auto x = static_cast<uint64_t>(event) * 0x9e3779b97f4a7c15ull;
        x ^= static_cast<uint64_t>(seed) * 0xbf58476d1ce4e5b9ull;
        x ^= static_cast<uint64_t>(operation) * 0x94d049bb133111ebull;
        x ^= static_cast<uint64_t>(index) * 0xd6e8feb86659fd93ull;
        x ^= x >> 33;
        x *= 0xff51afd7ed558ccdull;
        x ^= x >> 33;
        return static_cast<uint32_t>(x >> 32);
    }
    static float unit(uint32_t value) { return static_cast<float>(value & 0xffffffu) / 16777215.0f; }

    // The transition curve the whole card uses. Flat at both ends, so a stage never starts or stops moving
    // abruptly, and every trajectory in a plan is driven by the SAME q -- which is what makes the time, pitch and
    // texture changes read as one change of identity rather than three unrelated modulations.
    static float q(float u)
    {
        const auto x = juce::jlimit(0.0f, 1.0f, u);
        return x * x * (3.0f - 2.0f * x);
    }

    int phraseSamples() const
    {
        const auto beats = captureChoice == 0 ? 1.0 : captureChoice == 1 ? 2.0
                         : captureChoice == 2 ? beatsPerBar : 2.0 * beatsPerBar;
        return juce::jlimit(static_cast<int>(sampleRate * .25), static_cast<int>(moltMaxSeconds * sampleRate),
                            static_cast<int>(beats * 60.0 / tempo * sampleRate));
    }

    // ---- planning --------------------------------------------------------------------------------------------

    void goQuiet()
    {
        for (auto& voice : voices)
            voice = {};
        for (auto& piece : fragments)
            piece = {};
        position = 0;
        playhead = 0;
        // The polyphony scale is smoothed, so it has to be put back with them: left where eight voices had
        // driven it, the first voice of the next phrase would come in at an eighth of its level and climb.
        voiceScale = 1.0f;
    }

    void onNewBank(float depth, float living, float spread)
    {
        phraseLength = static_cast<float>(capture.held());
        // Lock Recipe keeps the plans that are already latched. The new bank's audio is what they now read, so a
        // plan is only kept when the bank still has an event in that slot: a plan pointing at a span that no
        // longer exists would read someone else's audio.
        if (locked && planCount > 0)
        {
            for (int i = 0; i < planCount; ++i)
                plans[static_cast<size_t>(i)].bank = capture.bankId();
            planCount = juce::jmin(planCount, capture.count());
            return;
        }
        planCount = 0;
        for (int i = 0; i < capture.count() && planCount < moltSlots; ++i)
            if (auto plan = planFor(capture.at(i), depth, living, spread); plan.valid)
                plans[static_cast<size_t>(planCount++)] = plan;
        // A live voice is asked to close, not wiped. Zeroing them here put a step at every phrase boundary --
        // measured at exactly 2.0 s on a one-bar capture, then 2.52 s, then 3.02 s, one per phrase for as long
        // as the card ran. A closing voice renders from its own copy of its stage, so replacing the plans
        // underneath it is safe.
        for (auto& voice : voices)
            if (voice.active)
            {
                voice.closing = true;
                voice.orphaned = true;
                voice.closeEnvelope = juce::jmax(1.0e-4f, voice.envelope);
            }
        // The trigger clock has to come back with the bank. onNewBank set playhead, but render drives itself
        // from `position` and writes playhead from it at the end of every sample, so the reset was discarded:
        // the clock went on counting against a phrase length that had just changed, and when the new phrase was
        // shorter every plan whose onset sat past its end triggered on the same sample.
        position = 0;
        // Fragments are orphaned the same way: their window is continuous but the audio under the cursor is
        // not, and that content jump was the last click left at a boundary.
        for (auto& piece : fragments)
            if (piece.active)
                piece.orphaned = true;
        playhead = 0;
    }

    // Which family an event belongs to, from what was measured of it. This is a heuristic over four buckets: it
    // is not instrument recognition and it does not pretend to be. An event that fits nothing clearly gets the
    // conservative choice, and the decision is reported in the picture so it can be checked against the ear.
    MoltFamily familyFor(const CapturedEvent& event) const
    {
        if (familyChoice > 0)
            return static_cast<MoltFamily>(juce::jlimit(0, 3, familyChoice - 1));
        const auto seconds = static_cast<float>(event.full.length) / static_cast<float>(sampleRate);
        const auto tonal = event.tonalConfidence > .5f && event.anchorHz > 0;
        const auto sharp = event.onsetStrength > 2.5f;
        const auto shortish = seconds < .25f;
        if (! tonal)
            return MoltFamily::ringShed;
        if (shortish && sharp)
            return MoltFamily::bloomScatter;
        if (seconds > .3f)
            return MoltFamily::bendCollapse;
        return MoltFamily::stretchReverse;
    }

    MoltPlan planFor(const CapturedEvent& event, float depth, float living, float spread) const
    {
        MoltPlan plan;
        if (! event.valid || event.full.length < static_cast<int>(sampleRate * .012))
            return plan;

        plan.eventId = event.id;
        plan.bank = capture.bankId();
        plan.family = familyFor(event);
        plan.onsetSamples = event.onsetSamples;
        plan.generatedPitch = ! (event.tonalConfidence > .35f && event.anchorHz > 0);

        // How long the transformed event lives. Mutation decides how far from the source's own duration it is
        // allowed to go; Lifetime scales that within the tail bound. The bound is absolute: nothing may ring on
        // past it whatever the knobs say.
        const auto growth = 1.2f + 2.8f * depth * (.35f + .65f * living);
        const auto wanted = static_cast<float>(event.full.length) * growth;
        plan.totalSamples = juce::jmin(wanted, moltMaxTailSeconds * static_cast<float>(sampleRate));

        plan.count = juce::jlimit(2, moltStages, 2 + static_cast<int>(std::lround(stageChoice * 2.0f)));

        // Identity: enough of the attack to say what the sound was. Attack protection sets how much is kept, and
        // high Mutation shortens it -- but never to nothing, because then there is no identity to depart FROM.
        const auto attackSamples = juce::jmax(event.attack.length, static_cast<int>(sampleRate * .01));
        const auto identity = juce::jlimit(
            static_cast<int>(sampleRate * .008), static_cast<int>(sampleRate * .06),
            static_cast<int>(static_cast<float>(attackSamples) * (.5f + 1.0f * protection) * (1.0f - .5f * depth)));

        const auto maxCents = rangeChoice == 0 ? 300.0f : rangeChoice == 1 ? 700.0f : 1200.0f;
        const auto downward = unit(draw(event.id, seedChoice, 1, 0)) < .5f;
        const auto sign = downward ? -1.0f : 1.0f;

        auto& first = plan.stages[0];
        first.kind = MoltStageKind::identity;
        first.outputSamples = identity;
        first.source = { event.full.from, juce::jmax(1, identity) };
        first.traversal = 1;
        first.gain = 1;

        // What is left is divided between the body stages and the ending. The ending always gets a real share:
        // an event that spends 95% of its life in the body and then stops has not shed anything.
        const auto rest = juce::jmax(static_cast<int>(sampleRate * .05),
                                     static_cast<int>(plan.totalSamples) - identity);
        const auto body = event.body.empty() ? event.full : event.body;
        const auto tail = event.tail.empty() ? event.full : event.tail;

        if (plan.count == 2)
        {
            plan.stages[1] = bodyStage(event, plan.family, body, rest, depth, sign, maxCents, 0);
        }
        else if (plan.count == 3)
        {
            plan.stages[1] = bodyStage(event, plan.family, body, static_cast<int>(rest * .6f), depth, sign,
                                       maxCents, 0);
            plan.stages[2] = endingStage(event, plan.family, body, tail, rest - static_cast<int>(rest * .6f),
                                         depth, spread, maxCents);
        }
        else
        {
            plan.stages[1] = bodyStage(event, plan.family, body, static_cast<int>(rest * .40f), depth, sign,
                                       maxCents, 0);
            plan.stages[2] = bodyStage(event, plan.family, body, static_cast<int>(rest * .25f), depth, -sign,
                                       maxCents, 1);
            plan.stages[3] = endingStage(event, plan.family, body, tail, rest - static_cast<int>(rest * .65f),
                                         depth, spread, maxCents);
        }

        // A finite fragment sequence, decided here and never exceeded at render time.
        plan.fragments = 3 + static_cast<int>(std::lround(spread * 13.0f));

        plan.totalSamples = 0;
        for (int i = 0; i < plan.count; ++i)
        {
            plan.stages[static_cast<size_t>(i)].outputSamples =
                juce::jmax(static_cast<int>(sampleRate * .006), plan.stages[static_cast<size_t>(i)].outputSamples);
            plan.totalSamples += static_cast<float>(plan.stages[static_cast<size_t>(i)].outputSamples);
        }
        plan.valid = plan.count >= 2 && plan.totalSamples > 0;
        return plan;
    }

    MoltStagePlan bodyStage(const CapturedEvent& event, MoltFamily family, CaptureSpan body, int samples,
                            float depth, float sign, float maxCents, int which) const
    {
        MoltStagePlan stage;
        stage.outputSamples = juce::jmax(1, samples);
        stage.source = body;
        // Traversal is the whole point of the stage: the source is crossed in however long the OUTPUT lasts, so
        // the stretch is a time change and the pitch below is a separate one. A grain engine renders it, so the
        // two do not have to agree.
        stage.traversal = juce::jlimit(.08f, 2.0f, static_cast<float>(body.length)
                                                      / static_cast<float>(juce::jmax(1, stage.outputSamples)));
        switch (family)
        {
            case MoltFamily::bloomScatter:
                stage.kind = which == 0 ? MoltStageKind::bloom : MoltStageKind::bend;
                stage.centsFrom = 0;
                stage.centsTo = sign * maxCents * .5f * depth;
                stage.toneFrom = 1;
                stage.toneTo = 1.0f + .8f * depth;
                break;
            case MoltFamily::bendCollapse:
                stage.kind = MoltStageKind::bend;
                stage.centsFrom = 0;
                stage.centsTo = sign * maxCents * depth;
                stage.toneFrom = 1;
                stage.toneTo = 1.0f - .5f * depth;
                break;
            case MoltFamily::ringShed:
                stage.kind = which == 0 ? MoltStageKind::ring : MoltStageKind::bloom;
                stage.centsFrom = 0;
                stage.centsTo = sign * maxCents * .25f * depth;
                stage.toneFrom = 1;
                stage.toneTo = 1.0f + .4f * depth;
                break;
            case MoltFamily::stretchReverse:
            default:
                stage.kind = MoltStageKind::stretch;
                stage.centsFrom = 0;
                stage.centsTo = sign * maxCents * .75f * depth;
                stage.toneFrom = 1;
                stage.toneTo = 1.0f - .6f * depth;
                break;
        }
        juce::ignoreUnused(event);
        stage.gain = 1;
        return stage;
    }

    MoltStagePlan endingStage(const CapturedEvent& event, MoltFamily family, CaptureSpan body, CaptureSpan tail,
                              int samples, float depth, float spread, float maxCents) const
    {
        MoltStagePlan stage;
        stage.outputSamples = juce::jmax(1, samples);
        switch (family)
        {
            case MoltFamily::bloomScatter:
                stage.kind = MoltStageKind::scatter;
                stage.source = body;
                stage.centsFrom = 0;
                stage.centsTo = 700.0f * depth;      // the accelerating rise the brief asks for
                break;
            case MoltFamily::bendCollapse:
                stage.kind = MoltStageKind::collapse;
                stage.source = body;
                stage.centsFrom = 0;
                stage.centsTo = -maxCents * .5f * depth;
                break;
            case MoltFamily::ringShed:
                stage.kind = MoltStageKind::scatter;
                stage.source = tail;
                stage.centsFrom = 0;
                stage.centsTo = maxCents * .4f * depth;
                break;
            case MoltFamily::stretchReverse:
            default:
                stage.kind = MoltStageKind::reverse;
                stage.source = tail;
                stage.backwards = true;
                stage.centsFrom = 0;
                stage.centsTo = -maxCents * .3f * depth;
                break;
        }
        stage.traversal = stage.kind == MoltStageKind::reverse
            ? juce::jlimit(.1f, 1.5f, static_cast<float>(stage.source.length)
                                          / static_cast<float>(juce::jmax(1, stage.outputSamples)))
            : 1.0f;
        stage.toneFrom = 1;
        stage.toneTo = 1.0f + .5f * depth * spread;
        stage.gain = 1;
        juce::ignoreUnused(event);
        return stage;
    }

    // ---- rendering -------------------------------------------------------------------------------------------

    void render(std::array<float, 2>& out, float depth, float living, float spread)
    {
        // The playhead is an integer sample counter over the captured phrase, so a voice is triggered on exactly
        // one sample however the host divides its blocks. Stage clocks below are output sample counts for the
        // same reason: nothing here can be moved by a change of buffer size.
        const auto phrase = juce::jmax(1, static_cast<int>(phraseLength));
        for (int i = 0; i < planCount; ++i)
        {
            const auto& plan = plans[static_cast<size_t>(i)];
            if (plan.valid && position == juce::jlimit(0, phrase - 1, static_cast<int>(plan.onsetSamples)))
                startVoice(i, living);
        }

        std::array<float, 2> sum { 0.0f, 0.0f };
        auto sounding = 0;
        for (auto& voice : voices)
            if (voice.active)
            {
                ++sounding;
                advanceVoice(voice, sum, depth, spread, living);
            }
        for (auto& piece : fragments)
            if (piece.active)
            {
                ++sounding;
                advanceFragment(piece, sum);
            }

        // Polyphony has to be paid for. Eight voices each rendering at roughly the level of the source sum to
        // eight times the source, and the first version simply clamped that -- which means the card's loudest
        // passages were its safety limiter, and a test asserting "quieter than the clamp" asserted nothing.
        // Scaling by 1/sqrt(voices) keeps a single voice at full level and overlapping ones from piling up, and
        // the scale is smoothed so voices starting and ending do not step the level of the ones already
        // sounding. Fragments count towards it too: they were inside the sum but outside the count at first,
        // and thirty-two of them on loud material drove the output into its own safety bound.
        const auto wanted = 1.0f / std::sqrt(static_cast<float>(juce::jmax(1, sounding)));
        voiceScale += (wanted - voiceScale) * scalePole;
        for (size_t c = 0; c < 2; ++c)
        {
            // A soft bound, linear where it matters: slope 1 through zero, so ordinary material passes through
            // untouched and only genuinely pathological input ever reaches the knee.
            const auto scaled = sum[c] * voiceScale;
            out[c] = 2.0f * std::tanh(.5f * scaled);
        }

        const auto bin = static_cast<size_t>(
            juce::jlimit(0, moltTrace - 1, position * moltTrace / juce::jmax(1, phrase)));
        const auto heard = std::abs(out[0]) + std::abs(out[1]);
        trace.level[bin] = juce::jmax(trace.level[bin] * .999f, juce::jmin(1.0f, heard * .5f));
        auto deepest = 0.0f;
        for (const auto& voice : voices)
            if (voice.active)
            {
                const auto& plan = plans[static_cast<size_t>(juce::jlimit(0, moltSlots - 1, voice.plan))];
                deepest = juce::jmax(deepest, static_cast<float>(voice.stage + 1)
                                                  / static_cast<float>(juce::jmax(1, plan.count)));
            }
        trace.stage[bin] = deepest;

        if (++position >= phrase)
        {
            position = 0;
            for (auto& point : trace.level)
                point *= .6f;
        }
        playhead = static_cast<double>(position);
    }

    void startVoice(int plan, float living)
    {
        auto free = -1;
        auto oldest = -1, mostPlayed = -1;
        for (int i = 0; i < moltVoices; ++i)
        {
            if (! voices[static_cast<size_t>(i)].active)
            {
                free = i;
                break;
            }
            if (voices[static_cast<size_t>(i)].played > mostPlayed)
            {
                mostPlayed = voices[static_cast<size_t>(i)].played;
                oldest = i;
            }
        }
        // The retrigger policy, applied deterministically. Keep lets the old tails finish and declines the new
        // voice; Duck starts it and leans on what is already sounding; Replace fades the oldest out. In no case
        // is an active voice's source span taken away from underneath it.
        if (free < 0)
        {
            if (retriggerChoice == moltRetriggerKeep)
                return;
            if (retriggerChoice == moltRetriggerDuck)
            {
                for (auto& voice : voices)
                    if (voice.active)
                        voice.duckTarget = .45f;
                return;
            }
            // Hand the slot its replacement and let the voice in it fade first. 5 ms later the slot picks the
            // new plan up by itself, so the steal costs a fade instead of a click.
            auto& stolen = voices[static_cast<size_t>(juce::jmax(0, oldest))];
            stolen.releasing = true;
            stolen.closing = true;
            stolen.pendingPlan = plan;
            return;
        }

        auto& voice = voices[static_cast<size_t>(free)];
        const auto wasReleasing = voice.releasing;
        voice = {};
        voice.active = true;
        voice.plan = plan;
        voice.fragmentsLeft = plans[static_cast<size_t>(plan)].fragments;
        voice.eventId = plans[static_cast<size_t>(plan)].eventId;
        voice.duck = wasReleasing ? 0.0f : 1.0f;
        voice.duckTarget = 1.0f;
        prime(voice.now, plans[static_cast<size_t>(plan)].stages[0], plans[static_cast<size_t>(plan)], living);
    }

    // Puts a slot at the start of a stage. Phases and resonator states are set here, once, and are never reset
    // part-way through a stage: a transition keeps the old slot alive until its crossfade has finished.
    void prime(Slot& slot, const MoltStagePlan& stage, const MoltPlan& plan, float living)
    {
        slot = {};
        slot.kind = stage.kind;
        slot.cursor = stage.backwards ? static_cast<double>(stage.source.to() - 1)
                                      : static_cast<double>(stage.source.from);
        slot.sinceGrain = 0;
        slot.nextFragment = 0;
        const auto& measured = sourceOf(plan);
        slot.anchorHz = measured.tonalConfidence > .35f ? measured.anchorHz : 0.0f;
        slot.contour = measured.relativeCents;
        slot.contourFrom = static_cast<float>(measured.full.from);
        slot.contourSpan = static_cast<float>(juce::jmax(1, measured.full.length));
        slot.ringTarget = juce::jmax(1.0e-4f, measured.peak);
        if (stage.kind != MoltStageKind::ring)
            return;

        // The ringing body. Where the event has a pitch of its own the modes are its harmonics; where it has
        // none, they come from an explicit root and interval set, and the plan says so (generatedPitch) rather
        // than implying a pitch was found in noise.
        const auto& event = measured;
        const auto tonal = event.tonalConfidence > .35f && event.anchorHz > 0;
        constexpr std::array<float, moltModes> intervals { 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f };
        const auto decaySeconds = .25f + 1.75f * living;
        const auto r = static_cast<float>(std::exp(-1.0 / (decaySeconds * sampleRate)));
        for (int m = 0; m < moltModes; ++m)
        {
            const auto hz = tonal ? event.anchorHz * static_cast<float>(m + 1)
                                  : 110.0f * intervals[static_cast<size_t>(m)];
            auto& mode = slot.modes[static_cast<size_t>(m)];
            if (hz <= 20.0f || hz >= static_cast<float>(sampleRate) * .45f)
            {
                mode = {};
                continue;
            }
            const auto w = 2.0 * juce::MathConstants<double>::pi * hz / sampleRate;
            mode.c1 = 2.0f * r * static_cast<float>(std::cos(w));
            mode.c2 = -r * r;
            // A two-pole resonator with its poles strictly inside the unit circle and NO path from its output
            // back to its input. It cannot self-oscillate and it decays on its own whatever is done to the
            // controls -- which is the difference between a resonant body and a feedback loop.
            // Unit-energy normalisation, sqrt(1 - r^2), not (1 - r). The difference is not cosmetic: with
            // (1 - r) the ringing body came out at 5e-5 RMS against a body stage's 0.03 -- about 55 dB down,
            // which is to say inaudible, and the decay control changed its LEVEL instead of its length. A
            // resonator excited by a short burst only picks up energy across its own bandwidth, and that
            // bandwidth is what (1 - r) is; dividing it out leaves a level that depends on the material rather
            // than on how long it has been asked to ring.
            mode.b0 = std::sqrt(juce::jmax(1.0e-9f, 1.0f - r * r)) / static_cast<float>(m + 1);
            mode.live = true;
        }
    }

    const CapturedEvent& sourceOf(const MoltPlan& plan) const
    {
        for (int i = 0; i < capture.count(); ++i)
            if (capture.at(i).id == plan.eventId)
                return capture.at(i);
        return capture.at(0);
    }

    void advanceVoice(Voice& voice, std::array<float, 2>& out, float depth, float spread, float living)
    {
        const auto& plan = plans[static_cast<size_t>(juce::jlimit(0, moltSlots - 1, voice.plan))];
        if (! voice.closing && (! plan.valid || voice.stage >= plan.count))
            voice.closing = true;
        if (voice.orphaned)
        {
            // Nothing is read and nothing advances: the held value is ramped down by the envelope below.
            voice.envelope = juce::jmax(0.0f, voice.envelope
                                                 - 1.0f / juce::jmax(1.0f, static_cast<float>(sampleRate * .003)));
            for (size_t c = 0; c < 2; ++c)
                out[c] += voice.heldValue[c] * (voice.envelope / juce::jmax(1.0e-4f, voice.closeEnvelope));
            ++voice.played;
            if (voice.envelope <= 0.0f)
                voice.active = false;
            return;
        }
        if (! voice.closing)
            voice.farewell = plan.stages[static_cast<size_t>(voice.stage)];
        const auto& stage = voice.farewell;
        const auto u = voice.closing
            ? 1.0f
            : static_cast<float>(voice.stagePlayed) / static_cast<float>(juce::jmax(1, stage.outputSamples));

        std::array<float, 2> now { 0.0f, 0.0f };
        renderSlot(voice.now, stage, u, voice, now, spread);

        // The crossfade into the next stage. Both states are rendered for its duration -- the old one is not
        // stopped and restarted -- and the incoming one advances its OWN clock, so when the switch happens it
        // carries on from where the fade left it rather than jumping back to the stage's start.
        std::array<float, 2> next { 0.0f, 0.0f };
        auto blend = 0.0f;
        const auto fadeLength = juce::jlimit(1, juce::jmax(1, stage.outputSamples / 3),
                                             static_cast<int>(sampleRate * .025));
        if (voice.closing)
        {
            // Hold the crossfade exactly where it was. Both slots go on sounding at the blend they had reached.
            if (voice.heldCrossfade)
            {
                const auto nu = static_cast<float>(voice.incomingPlayed)
                              / static_cast<float>(juce::jmax(1, voice.farewellNext.outputSamples));
                renderSlot(voice.incoming, voice.farewellNext, nu, voice, next, spread);
                blend = voice.heldBlend;
            }
        }
        else if (voice.stage + 1 < plan.count && voice.stagePlayed >= stage.outputSamples - fadeLength)
        {
            const auto& coming = plan.stages[static_cast<size_t>(voice.stage + 1)];
            if (! voice.incomingReady)
            {
                prime(voice.incoming, coming, plan, living);
                voice.incomingPlayed = 0;
                voice.incomingReady = true;
            }
            const auto nu = static_cast<float>(voice.incomingPlayed)
                          / static_cast<float>(juce::jmax(1, coming.outputSamples));
            renderSlot(voice.incoming, coming, nu, voice, next, spread);
            ++voice.incomingPlayed;
            blend = q(static_cast<float>(voice.stagePlayed - (stage.outputSamples - fadeLength))
                      / static_cast<float>(fadeLength));
            voice.farewellNext = coming;
            voice.heldBlend = blend;
            voice.heldCrossfade = true;
        }
        else
            voice.heldCrossfade = false;

        voice.duck += (voice.duckTarget - voice.duck) * .0005f;
        if (voice.releasing)
            voice.duckTarget = 0;
        // 1.5 ms in, 5 ms out. The in-ramp is short on purpose: an identity stage is meant to be the attack of
        // the source, and a long fade would soften the transient the card exists to keep.
        const auto inStep = 1.0f / juce::jmax(1.0f, static_cast<float>(sampleRate * .0015));
        const auto outStep = 1.0f / juce::jmax(1.0f, static_cast<float>(sampleRate * .005));
        voice.envelope = voice.closing ? juce::jmax(0.0f, voice.envelope - outStep)
                                       : juce::jmin(1.0f, voice.envelope + inStep);
        const auto gain = voice.duck * stage.gain * voice.envelope;
        for (size_t c = 0; c < 2; ++c)
        {
            const auto value = voice.orphaned
                ? voice.heldValue[c] * (voice.envelope / juce::jmax(1.0e-4f, voice.closeEnvelope))
                : (now[c] * (1.0f - blend) + next[c] * blend) * gain;
            out[c] += value;
            if (! voice.orphaned)
                voice.heldValue[c] = value;
            voice.heard = juce::jmax(voice.heard * .9999f, std::abs(value));
        }
        juce::ignoreUnused(depth);

        ++voice.played;
        if (voice.closing)
        {
            // Nothing advances while a voice is closing: it holds the stage it was on and fades that out.
            if (voice.envelope <= 0.0f)
            {
                const auto waiting = voice.pendingPlan;
                voice.active = false;
                // A slot stolen under Replace starts its replacement here, now that the fade has finished.
                if (waiting >= 0 && waiting < planCount && plans[static_cast<size_t>(waiting)].valid)
                {
                    voice = {};
                    voice.active = true;
                    voice.plan = waiting;
                    voice.fragmentsLeft = plans[static_cast<size_t>(waiting)].fragments;
                    voice.eventId = plans[static_cast<size_t>(waiting)].eventId;
                    voice.duck = 0.0f;
                    voice.duckTarget = 1.0f;
                    prime(voice.now, plans[static_cast<size_t>(waiting)].stages[0],
                          plans[static_cast<size_t>(waiting)], living);
                }
            }
            return;
        }
        if (++voice.stagePlayed >= stage.outputSamples)
        {
            if (voice.incomingReady)
            {
                voice.now = voice.incoming;
                voice.stagePlayed = voice.incomingPlayed;
                voice.incomingReady = false;
            }
            else
            {
                voice.stagePlayed = 0;
                if (voice.stage + 1 < plan.count)
                    prime(voice.now, plan.stages[static_cast<size_t>(voice.stage + 1)], plan, living);
            }
            ++voice.stage;
            if (voice.stage >= plan.count)
                voice.closing = true;
        }
        if (voice.releasing && voice.duck < 1.0e-4f)
            voice.closing = true;
        if (voice.played > static_cast<int>(moltMaxTailSeconds * sampleRate))
            voice.closing = true;     // the absolute tail bound, whatever a plan says -- faded, not cut
    }

    int grainLife(const Slot& slot, const MoltStagePlan& stage, double step) const
    {
        // Two periods of the material is the floor: below that there is no pitch left in a grain and it reads
        // as a click. The written floor used to be jmax(12 ms, jmax(periods, 40 ms)), which is 40 ms for
        // anything above 68 Hz -- the two other terms never decided anything.
        const auto periods = slot.anchorHz > 20.0f
            ? 2.0 * sampleRate / static_cast<double>(slot.anchorHz) : sampleRate * .012;
        // And a ceiling, which was missing: a grain may not be longer than the material it has to read. At a
        // step of 1 a 40 ms grain over a 12 ms span spends two thirds of its window clamped to the span's last
        // sample, so the window shapes silence-at-the-edge instead of audio -- the same defect measured in
        // False Memory, where a 160 ms grain over a 120 ms span came out 19 dB down.
        const auto reach = static_cast<double>(juce::jmax(1, stage.source.length)) / juce::jmax(.05, std::abs(step));
        return static_cast<int>(juce::jmax(sampleRate * .004, juce::jmin(juce::jmax(periods, sampleRate * .040),
                                                                        reach)));
    }

    // Where a grain begins reading. For tonal material the start is snapped so that the new grain is in phase
    // with the grain it is about to overlap -- which means snapping to a whole number of periods from where that
    // grain has ALREADY REACHED, not from the start of the span.
    //
    // Both halves of that sentence were learned by measuring. Spawning at the raw traversal position makes
    // overlapping grains interfere at an arbitrary, drifting phase: a 220 Hz tone asked only to change duration
    // came out 73 cents sharp. Snapping to the span start instead aligns successive grain STARTS with each
    // other, which is not the thing that matters: by the time the next grain begins, the running one has read
    // on by a whole hop, so the two were still a half-period apart and nearly cancelling. The zero crossings
    // showed it exactly -- intervals of 219, 223, 298, 221 samples repeating, one slip per grain hop, averaging
    // a period of 240 samples where the material's own is 218. That is 200 Hz from a 220 Hz source, which is
    // what a narrow DFT of the output measured.
    //
    // Referencing the running grain's current position locks the two together and the slip disappears.
    // The material's own frequency at a position in the phrase, from the contour measured at capture. On a
    // steady event this is the anchor; on a glide it is not, and the difference is what was left of the slip:
    // a stage with a pitch trajectory over a gliding source measured 11.3 cents off its own material while the
    // same stage with a flat trajectory measured 3.
    float localHz(const Slot& slot, double at) const
    {
        if (slot.anchorHz <= 20.0f)
            return 0.0f;
        const auto u = juce::jlimit(0.0f, 1.0f, static_cast<float>((at - static_cast<double>(slot.contourFrom))
                                                                   / static_cast<double>(slot.contourSpan)));
        const auto cents = juce::jlimit(-captureMaxCents, captureMaxCents, curveValue(slot.contour, u));
        return slot.anchorHz * std::pow(2.0f, cents / 1200.0f);
    }

    double grainStart(const Slot& slot, const MoltStagePlan& stage) const
    {
        if (slot.anchorHz <= 20.0f)
            return slot.cursor;
        const auto& running = slot.grains[static_cast<size_t>(slot.lastGrain)];
        const auto reference = slot.hasReference && running.running
            ? running.cursor                                   // where the grain we are about to overlap is now
            : static_cast<double>(stage.source.from);
        const auto hz = localHz(slot, reference);
        if (hz <= 20.0f)
            return slot.cursor;
        const auto period = sampleRate / static_cast<double>(hz);
        return reference + std::round((slot.cursor - reference) / period) * period;
    }

    void renderSlot(Slot& slot, const MoltStagePlan& stage, float u, Voice& voice, std::array<float, 2>& out,
                    float spread)
    {
        // One q drives all three: where the stage is in its life sets its pitch offset, its traversal and its
        // texture together. This is the difference between a transformation and three LFOs.
        const auto shaped = q(u);
        const auto cents = stage.centsFrom + (stage.centsTo - stage.centsFrom) * shaped;
        const auto ratio = std::pow(2.0f, juce::jlimit(-24.0f, 24.0f, cents / 1200.0f));
        const auto tone = juce::jlimit(.1f, 3.0f, stage.toneFrom + (stage.toneTo - stage.toneFrom) * shaped);
        const auto lowest = static_cast<double>(stage.source.from);
        const auto highest = static_cast<double>(juce::jmax(stage.source.from + 1, stage.source.to() - 2));

        switch (slot.kind)
        {
            case MoltStageKind::identity:
            {
                // The attack, at its own speed and its own pitch. Nothing is done to it.
                const auto at = juce::jlimit(lowest, highest, slot.cursor);
                out[0] = capture.read(0, at);
                out[1] = capture.read(1, at);
                slot.cursor += stage.traversal;
                break;
            }
            case MoltStageKind::bloom:
            case MoltStageKind::stretch:
            case MoltStageKind::bend:
            case MoltStageKind::reverse:
            {
                // Grains advance at the PITCH ratio while they are spawned at the traversal position. That split
                // is the whole reason time and pitch are independent here: the cursor crossing the source slowly
                // is the stretch, and the step inside each grain is the shift.
                const auto life = grainLife(slot, stage, static_cast<double>(ratio));
                if (slot.sinceGrain <= 0)
                {
                    for (auto& grain : slot.grains)
                        if (! grain.running)
                        {
                            grain.running = true;
                            grain.age = 0;
                            grain.life = life;
                            grain.cursor = juce::jlimit(lowest, highest, grainStart(slot, stage));
                            grain.step = stage.backwards ? -static_cast<double>(ratio)
                                                         : static_cast<double>(ratio);
                            slot.lastGrain = static_cast<int>(&grain - slot.grains.data());
                            slot.hasReference = true;
                            break;
                        }
                    slot.sinceGrain = juce::jmax(1, life / 2);
                }
                --slot.sinceGrain;

                std::array<float, 2> sum { 0.0f, 0.0f };
                auto weight = 0.0f;
                for (auto& grain : slot.grains)
                {
                    if (! grain.running)
                        continue;
                    const auto phase = static_cast<float>(grain.age) / static_cast<float>(juce::jmax(1, grain.life));
                    const auto window = std::sin(juce::MathConstants<float>::pi * phase);
                    const auto gain = window * window;
                    const auto at = juce::jlimit(lowest, highest, grain.cursor);
                    sum[0] += capture.read(0, at) * gain;
                    sum[1] += capture.read(1, at) * gain;
                    weight += gain;
                    grain.cursor += grain.step;
                    if (++grain.age >= grain.life)
                        grain.running = false;
                }
                // The floor is .9, not .5. Overlapping sin-squared windows sum to 1 in steady state, so this
                // division only ever guards the stage's first and last grains -- and a floor of .5 let those
                // be boosted by up to 2x, which on hot material was one of two compounding gains that drove the
                // card into its safety bound.
                if (weight > 1.0e-6f)
                    for (size_t c = 0; c < 2; ++c)
                        sum[c] /= juce::jmax(.9f, weight);
                out = sum;
                slot.cursor += stage.backwards ? -static_cast<double>(stage.traversal)
                                               : static_cast<double>(stage.traversal);
                slot.cursor = juce::jlimit(lowest, highest, slot.cursor);
                break;
            }
            case MoltStageKind::ring:
            {
                // A bounded modal body, excited by the event's own audio while the cursor is still inside the
                // span and left to ring afterwards. There is no path from the sum back to the excitation, so it
                // decays on its own.
                // Excited by the event's ATTACK and then left to ring, rather than driven for the whole stage.
                // A resonator's gain at its own resonance is sqrt((1+r)/(1-r)), which for a one-second decay is
                // about 440: driving it for 120 ms with a tone at that frequency -- exactly what a bass note
                // does -- built up to hundreds of times the input and pinned the card against its safety bound.
                // Limiting the excitation to the attack is also the musically right reading of "a hit acquires a
                // tonal body": the hit starts it, it is not a filter sitting on the whole note.
                const auto exciteTo = juce::jmin(highest, lowest + sampleRate * .06);
                const auto inside = slot.cursor < exciteTo;
                const auto at = juce::jlimit(lowest, highest, slot.cursor);
                const auto x = inside ? .5f * (capture.read(0, at) + capture.read(1, at)) : 0.0f;
                auto sum = 0.0f;
                for (auto& mode : slot.modes)
                {
                    if (! mode.live)
                        continue;
                    const auto y = mode.b0 * x + mode.c1 * mode.z1 + mode.c2 * mode.z2;
                    mode.z2 = mode.z1;
                    mode.z1 = y;
                    sum += y;
                }
                // And bounded by the level of the event that excited it. A smoothed, attenuate-only gain was
                // tried first and was not enough: it lags, so a resonance that climbs fast still overshoots
                // before the gain catches it, and the card sat against its safety bound. This is strict -- the
                // ring can never exceed the peak of the sound it came from -- while staying linear well below
                // that, so a quiet hit still gives a quiet ring.
                const auto ceiling = juce::jmax(1.0e-4f, slot.ringTarget);
                out[0] = out[1] = ceiling * std::tanh(sum / ceiling) * ringMakeup;
                slot.cursor += stage.traversal;
                break;
            }
            case MoltStageKind::scatter:
            case MoltStageKind::collapse:
            {
                // A finite sequence of fragments, accelerating as the stage runs out. The slot itself is silent:
                // the fragments carry the sound, they are drawn from a pool bounded across the whole card, and a
                // fragment never schedules another one.
                const auto tight = slot.kind == MoltStageKind::collapse;
                if (slot.nextFragment <= 0 && voice.fragmentsLeft > 0)
                {
                    const auto index = voice.fragmentsLeft;
                    const auto grainSeconds = juce::jmap(shaped, .060f, .015f);
                    const auto hopSeconds = tight ? juce::jmap(shaped, .060f, .012f)
                                                  : juce::jmap(shaped, .080f, .020f);
                    const auto floorLife = slot.anchorHz > 20.0f
                        ? 2.0 * sampleRate / static_cast<double>(slot.anchorHz) : 0.0;
                    const auto life = static_cast<int>(juce::jmax(
                        sampleRate * .006, juce::jmax(floorLife, static_cast<double>(grainSeconds) * sampleRate)));
                    const auto room = juce::jmax(0, stage.source.length - life - 2);
                    const auto jitter = unit(draw(voice.eventId, seedChoice, 7, index));
                    const auto backwards = unit(draw(voice.eventId, seedChoice, 8, index)) < spread * shaped;
                    const auto from = static_cast<double>(stage.source.from)
                                    + static_cast<double>(room) * static_cast<double>(jitter);
                    for (auto& piece : fragments)
                        if (! piece.active)
                        {
                            piece.active = true;
                            piece.age = 0;
                            piece.life = life;
                            piece.low = lowest;
                            piece.high = highest;
                            piece.gain = .9f;
                            piece.step = backwards ? -static_cast<double>(ratio) : static_cast<double>(ratio);
                            piece.cursor = backwards ? juce::jmin(highest, from + life) : from;
                            --voice.fragmentsLeft;
                            break;
                        }
                    slot.nextFragment = juce::jmax(1, static_cast<int>(hopSeconds * sampleRate));
                }
                --slot.nextFragment;
                out[0] = out[1] = 0.0f;
                break;
            }
            case MoltStageKind::silent:
            default:
                out[0] = out[1] = 0.0f;
                break;
        }

        // The texture change, as a tilt around a fixed corner. At tone == 1 this returns the input exactly, so a
        // stage that is not meant to change the spectrum does not quietly colour it.
        // Level-compensated, so changing the texture does not change the loudness. Brightening a broadband
        // signal by 1.8x raises its peak by nearly as much, and that gain was multiplying with the grain
        // normalisation above; dividing by sqrt(tone) keeps the broadband level roughly where it was and leaves
        // the tilt doing only what it is for.
        const auto compensate = 1.0f / std::sqrt(juce::jmax(.25f, tone));
        for (size_t c = 0; c < 2; ++c)
        {
            slot.tilt[c] += (out[c] - slot.tilt[c]) * tiltPole;
            out[c] = (slot.tilt[c] + (out[c] - slot.tilt[c]) * tone) * compensate;
        }
    }

    void advanceFragment(Fragment& piece, std::array<float, 2>& out)
    {
        if (piece.orphaned)
        {
            piece.fade = juce::jmax(0.0f, piece.fade
                                              - 1.0f / juce::jmax(1.0f, static_cast<float>(sampleRate * .003)));
            for (size_t c = 0; c < 2; ++c)
                out[c] += piece.heldValue[c] * piece.fade;
            if (piece.fade <= 0.0f)
                piece.active = false;
            return;
        }
        const auto phase = static_cast<float>(piece.age) / static_cast<float>(juce::jmax(1, piece.life));
        const auto window = std::sin(juce::MathConstants<float>::pi * phase);
        const auto gain = window * window * piece.gain;
        const auto at = juce::jlimit(piece.low, piece.high, piece.cursor);
        for (size_t c = 0; c < 2; ++c)
        {
            piece.heldValue[c] = capture.read(c, at) * gain;
            out[c] += piece.heldValue[c];
        }
        piece.cursor += piece.step;
        if (++piece.age >= piece.life)
            piece.active = false;
    }

    // ---- state -----------------------------------------------------------------------------------------------

    double sampleRate = 48000, tempo = 120;
    int beatsPerBar = 4;
    EventCapture capture;

    std::array<MoltPlan, moltSlots> plans {};
    int planCount = 0;
    std::array<Voice, moltVoices> voices {};
    std::array<Fragment, moltFragments> fragments {};

    double playhead = 0;
    int position = 0;
    float phraseLength = 0;
    Trace trace {};

    juce::SmoothedValue<float> mutation, lifetime, scatter, mix, ready;
    TransportSleep sleep;
    float stageChoice = .5f, protection = .5f;
    int captureChoice = 2, seedChoice = 1, rangeChoice = 1, familyChoice = 0, retriggerChoice = 0;
    bool present = false, locked = false, wasLocked = false;

    float tiltPole = .12f, ringMakeup = 1.0f;
    float voiceScale = 1.0f, scalePole = .0004f;         // about 40 ms
    float ringEnvelopePole = .0008f;                     // about 20 ms
};
}   // namespace rack
