#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "EventCapture.h"
#include "Effects.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

// FALSE MEMORY -- a phrase is remembered differently every time.
//
// The card captures a phrase, splits it into approximate events, and builds successive alternate versions by
// changing the relationships BETWEEN those events. An event can keep its attack where it was and inherit another
// event's pitch movement, its body, or its ending. A quiet tail can be promoted into a foreground note. A body
// can be forgotten while its attack and tail remain.
//
// THE CENTRAL RULE, and the reason this is not a feedback effect: the captured PCM and the analysis taken from it
// are IMMUTABLE. A generation is a recipe -- a flattened list of output events, each naming which source supplied
// its attack, body, tail, pitch contour and envelope -- and every generation is rendered from the originals. A
// child generation inherits some decisions from its parent and mutates others, but it is never a re-render of the
// parent's audio. Nothing here pitch-shifts a pitch-shifted thing. Generation 12 is exactly as clean as
// generation 1, and auditioning twenty candidates costs the chosen one nothing.
//
// THREE LAYERS, kept apart on purpose:
//
//   1. The source bank: the phrase's audio and one descriptor set per event. Written once at capture, read-only
//      afterwards for the life of the bank.
//   2. The recipe: a bounded, flattened array of output events. No references to other recipes, so rendering
//      never walks an ancestry chain.
//   3. Playback: cursors, grain phases and envelopes. These never write back into (1) or (2), which is the bug
//      that would turn the card into a degradation machine.
//
// WHAT IS HONEST ABOUT IT:
//
//   * Mutation is deterministic. Every choice is drawn from a counter-based hash of the bank fingerprint, the
//     seed, the parent generation and the operation index -- never from the block size, the block count or the
//     clock. The same parent and seed give the same child at any buffer size.
//   * Candidate search is BOUNDED: at most `memoryAttempts` tries, and if none validates the parent is kept. It
//     cannot spin.
//   * Locks are honoured by rejection, not by override. If a mutation would move a locked attribute the mutation
//     is dropped; the repair pass cannot quietly undo a lock either.
//   * Time and pitch are independent. A voice's grains advance at its pitch ratio while being SPAWNED at its
//     traversal position, so stretching a body does not transpose it, and the pitch asked for is the pitch
//     applied. The required shift is computed as (target contour) minus (the source's OWN contour at the cursor),
//     so transferring a donor's bend onto a source that already bends does not double the movement.
//   * Pitch transfer is relative and confidence-gated. A donor's curve is carried in cents against its own
//     median; where either side's pitch confidence is low, the contour transfer is skipped and only a bounded
//     explicit interval is applied. A noise burst has no F0, and inventing one is worse than leaving it alone.
//   * Promoting a quiet detail requires signal support above a floor measured against the event's own peak, and
//     its gain is capped. A short tail is made long by reading it more slowly through the grain renderer, never
//     by amplifying noise.
//
// WHAT IS NOT PROMISED: this is not stem separation and not transcription. Attack, body and tail boundaries are
// estimates from energy and flux, an "event" may be several instruments at once, and on dense mixed material the
// decomposition will be wrong in ways that are audible. The card does not understand the music. It rearranges
// relationships between spans it has measured, and whether the result is useful is a judgement it cannot make.
namespace rack
{
inline constexpr int memoryEvents = captureEvents;   // source events capture.held() in a bank
inline constexpr int memorySlots = 48;         // scheduled output events in one recipe
inline constexpr int memoryVoices = 10;        // simultaneously rendering voices
inline constexpr int memoryCurve = captureCurve;
inline constexpr int memoryBands = captureBands;
inline constexpr int memoryGenerations = 16;   // accepted recipes kept for recall
inline constexpr int memoryGrains = 4;         // grains per voice
inline constexpr int memoryAttempts = 8;       // candidate tries before keeping the parent
inline constexpr int memoryTrace = 64;         // points of the screen's timeline
inline constexpr double memoryMaxSeconds = 8.0;
inline constexpr float memoryMaxReuse = 4;     // times one source may supply a body in one recipe
inline constexpr float memoryMinRatio = .25f;  // slowest traversal of a source span
inline constexpr float memoryMaxRatio = 4.0f;  // fastest
inline constexpr float memoryMaxCents = captureMaxCents;
// How far a generation's deliberate interval may move, which is NOT the same thing as how far a measured
// contour may be reported (memoryMaxCents). An octave-up transposition is an ordinary musical request; the
// analysis range has no business capping it.
inline constexpr float memoryMaxInterval = 2400;
inline constexpr double memoryShortGrain = .010;   // seconds, at Texture 0
inline constexpr double memoryLongGrain = .160;    // seconds, at Texture 1


// Which attributes of an output event a lock pins. A locked attribute is never moved by mutation or by repair.
enum MemoryLock
{
    memoryLockNone = 0,
    memoryLockTiming = 1 << 0,
    memoryLockPitch = 1 << 1,
    memoryLockBody = 1 << 2,
    memoryLockPresence = 1 << 3
};

struct FalseMemoryControls
{
    float forget = .3f;      // 0 to 1; omission, body loss and detail promotion, within the activity floor
    float rearrange = .4f;   // 0 to 1; how far timing may be displaced
    float inherit = .6f;     // 0 to 1; strength of pitch, envelope and body attribute transfer
    float mix = 1;
    int capture = 2;         // see captureNames(); 2 is one bar
    int seed = 1;
    int generation = 0;      // which accepted generation to play; browsing only, never generative
    bool generate = false;   // rising edge: mutate the selected generation into a new child
    bool fresh = false;      // rising edge: a new generation from the identity recipe instead of the selection
    bool lock = false;       // lock the selected generation: no mutation at all until cleared
    bool freeze = false;     // keep the captured bank; stop listening for a new phrase
    int lockMask = 0;        // MemoryLock bits applied to every event of a candidate
    // The five below were added after the first audition, where every generation came back sounding like the
    // same granular smear whatever the source or the settings. Three of them are recipe-time (they decide what
    // a new generation asks for) and two are render-time (they change how the generation already selected is
    // played, so a knob move is audible without regenerating).
    float texture = .5f;     // 0 to 1: grain length, 10 ms of shards to 160 ms of smear
    float tone = .5f;        // 0 to 1: tilt on the wet, .5 is flat
    float reverseUse = .35f; // 0 to 1: how much reversal a generation may use, independent of Inherit
    int pitchRange = 2;      // see rangeNames(): how far an interval may move
    int intervalSet = 0;     // see intervalNames(): which intervals it may use
    // How much of the phrase's own silence survives. The recipe places every event where its attack belongs
    // and plays it for as long as it lasted, so the gaps between the source's events are reproduced too -- and
    // a forgotten event leaves a hole where it was. At 1 that is exactly what happens, which is what the card
    // did before this control existed. Below 1 each event is held on towards the next attack, so at 0 nothing
    // in the phrase is empty. Render-time: it changes the generation already playing.
    float space = 1.0f;      // 0 to 1: 0 leaves no silence, 1 keeps all of it
};

struct FalseMemoryPicture
{
    // The output timeline: how loud the recipe is across the phrase, and which parts came from somewhere else.
    std::array<float, memoryTrace> level {};
    std::array<float, memoryTrace> changed {};   // 0 to 1: how much of what is heard here was reattributed
    float position = 0;        // where playback has reached, 0 to 1
    int generation = 0;        // the selected generation's number
    int accepted = 0;          // how many generations exist
    int events = 0;            // scheduled events in the selected recipe
    int sources = 0;           // events in the bank
    int voices = 0;            // rendering right now
    int rejected = 0;          // candidates that failed validation since the card was prepared
    bool learned = false, locked = false, frozen = false, pending = false;
};

// The captured phrase's spans and events are the shared ones: FALSE MEMORY and MOLTING measure the same things.
using MemorySpan = CaptureSpan;
using MemorySourceEvent = CapturedEvent;

// Which span a recipe reads for an event. A promoted detail reads the TAIL -- the quiet region it was promoted
// from -- and an ordinary event reads the body. Both are spans of the same immutable PCM; promoting creates a new
// instance referencing the original, never a copy of it.
inline const MemorySpan& promotedSpan(const MemorySourceEvent& event, bool promoted)
{
    return promoted ? event.tail : event.body;
}

// One output event. Everything the renderer needs, with no reference to another recipe.
struct RememberedEvent
{
    int attackSource = -1, bodySource = -1, tailSource = -1;
    int pitchDonor = -1, envelopeDonor = -1;
    float outputFrom = 0;          // samples from the start of the phrase
    float outputLength = 0;        // samples
    float bodyStart = 0, bodyEnd = 1;   // normalised inside the body source's own body span
    float intervalCents = 0;
    float pitchInherit = 0;        // 0 to 1
    float envelopeInherit = 0;     // 0 to 1
    float reverseAmount = 0;       // 0 to 1; how much of the body is read backwards
    float prominenceDb = 0;
    bool promoted = false;         // built from a quiet span rather than from an attack
    bool active = false;
    int lockMask = 0;
    // How much of what is heard was reattributed, for the screen and for the provenance readout. Derived, not
    // an input: mutation sets it so the UI never has to re-derive what a recipe means.
    float changed = 0;
};

struct MemoryRecipe
{
    std::array<RememberedEvent, memorySlots> events {};
    int count = 0;
    int number = 0;        // generation number: history, not a quality or intensity score
    int parent = -1;
    int seed = 1;
    int64_t bank = 0;      // which bank it was built against; a recipe never plays against another one
    float phrase = 0;      // the output phrase length in samples
    bool valid = false;
};

class FalseMemory
{
public:
    static juce::StringArray captureNames() { return { "1 Beat", "2 Beats", "1 Bar", "2 Bars" }; }
    static juce::StringArray rangeNames() { return { "2 st", "7 st", "12 st", "24 st" }; }
    static juce::StringArray intervalNames() { return { "Chromatic", "Octaves", "Fifths", "Triad" }; }

    void prepare(double rate, FalseMemoryControls controls)
    {
        sampleRate = juce::jmax(8000.0, rate);
        tempo = 120;
        beatsPerBar = 4;
        capture.prepare(sampleRate, memoryMaxSeconds);
        history.fill({});
        acceptedCount = 0;
        selected = 0;
        rejectedCount = 0;
        nextNumber = 0;
        nextId = 1;
        live = {};
        wasGenerate = wasFresh = false;
        initialise(forget, sampleRate, juce::jlimit(0.0f, 1.0f, controls.forget), .05);
        initialise(rearrange, sampleRate, juce::jlimit(0.0f, 1.0f, controls.rearrange), .05);
        initialise(inherit, sampleRate, juce::jlimit(0.0f, 1.0f, controls.inherit), .05);
        initialise(mix, sampleRate, juce::jlimit(0.0f, 1.0f, controls.mix), .02);
        initialise(texture, sampleRate, juce::jlimit(0.0f, 1.0f, controls.texture), .05);
        initialise(tone, sampleRate, juce::jlimit(0.0f, 1.0f, controls.tone), .05);
        initialise(space, sampleRate, juce::jlimit(0.0f, 1.0f, controls.space), .05);
        textureNow = juce::jlimit(0.0f, 1.0f, controls.texture);
        toneNow = juce::jlimit(0.0f, 1.0f, controls.tone);
        spaceNow = juce::jlimit(0.0f, 1.0f, controls.space);
        initialise(ready, sampleRate, present ? 1.0f : 0.0f, .02);
        initialise(awake, sampleRate, 0.0f, .12);
        inputPeak = 0;
        quietSamples = 0;
        setTargets(controls);
    }

    void beginBlock(FalseMemoryControls controls, const juce::AudioPlayHead* playHead)
    {
        // Whether the host's transport is running, so a card that generates its own material stops when the
        // song stops. Hosts that report no position at all (and plug-ins driven live, with no transport to
        // speak of) fall through to the silence test in process(), which needs no host at all.
        hostKnowsTransport = false;
        if (playHead != nullptr)
            if (const auto position = playHead->getPosition())
            {
                if (const auto bpm = position->getBpm())
                    tempo = juce::jlimit(20.0, 400.0, *bpm);
                if (const auto signature = position->getTimeSignature())
                    beatsPerBar = juce::jmax(1, signature->numerator);
                hostKnowsTransport = true;
                hostPlaying = position->getIsPlaying();
            }
        setTargets(controls);

        // Generate and Fresh are actions, not states: only the rising edge does anything. A host writing the
        // same value every block, or automation holding the button down, must not produce a new generation per
        // block -- that is how a browsing control turns into a destructive one.
        const auto wantGenerate = controls.generate && ! wasGenerate;
        const auto wantFresh = controls.fresh && ! wasFresh;
        wasGenerate = controls.generate;
        wasFresh = controls.fresh;
        if (! controls.lock && capture.bankId() != 0 && (wantGenerate || wantFresh))
            produce(wantFresh, controls);

        // Browsing. Clamped to what exists; it never creates anything.
        if (acceptedCount > 0)
            selected = juce::jlimit(0, acceptedCount - 1, controls.generation);
    }

    void setTargets(FalseMemoryControls controls)
    {
        forget.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.forget));
        rearrange.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.rearrange));
        inherit.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.inherit));
        mix.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.mix));
        texture.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.texture));
        tone.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.tone));
        space.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.space));
        ready.setTargetValue(present ? 1.0f : 0.0f);
        captureChoice = juce::jlimit(0, captureNames().size() - 1, controls.capture);
        seedChoice = juce::jlimit(1, 64, controls.seed);
        frozen = controls.freeze;
        lockedGeneration = controls.lock;
        lockBits = controls.lockMask;
        rangeChoice = juce::jlimit(0, rangeNames().size() - 1, controls.pitchRange);
        intervalChoice = juce::jlimit(0, intervalNames().size() - 1, controls.intervalSet);
        reverseUse = juce::jlimit(0.0f, 1.0f, controls.reverseUse);
    }

    void setPresent(bool value, bool immediately = false)
    {
        present = value;
        if (immediately)
            ready.setCurrentAndTargetValue(value ? 1.0f : 0.0f);
    }

    int latencySamples() const { return 0; }
    bool hasLearned() const { return capture.bankId() != 0 && acceptedCount > 0; }
    int learnedEvents() const { return capture.count(); }
    int acceptedGenerations() const { return acceptedCount; }
    int rejectedCandidates() const { return rejectedCount; }
    const MemoryRecipe& recipeAt(int index) const
    {
        static const MemoryRecipe none {};
        return index >= 0 && index < acceptedCount ? history[static_cast<size_t>(index)] : none;
    }
    const MemoryRecipe& currentRecipe() const { return recipeAt(selected); }

    // Builds a child of `parent` with the given seed and controls, without touching the card's history. The
    // offline harness and the tests use this; `produce` is the same call with the result accepted.
    MemoryRecipe childOf(const MemoryRecipe& parent, int seed, float forgetting, float rearranging,
                         float inheriting, int locks) const
    {
        for (int attempt = 0; attempt < memoryAttempts; ++attempt)
        {
            auto candidate = parent;
            candidate.seed = seed;
            candidate.parent = parent.number;
            mutateInto(candidate, parent, seed, attempt, forgetting, rearranging, inheriting, locks);
            if (validate(candidate, parent, locks))
                return candidate;
        }
        return parent;
    }

    MemoryRecipe identity() const { return buildIdentity(); }

    // Read-only access to the bank, for the screen, the harness and the provenance readout.
    const MemorySourceEvent& sourceAt(int index) const
    {
        static const MemorySourceEvent none {};
        return index >= 0 && index < capture.count() ? capture.at(index) : none;
    }

    // Renders a recipe offline from the immutable bank, with its own playback state. This is the harness the
    // brief asks for, and it is also the proof of the central rule: rendering a recipe gives the same samples
    // however many other generations were auditioned in between, because nothing a render does is written back
    // into the bank or the recipe.
    std::vector<std::array<float, 2>> renderOffline(const MemoryRecipe& recipe, int samples) const
    {
        std::vector<std::array<float, 2>> out(static_cast<size_t>(juce::jmax(0, samples)),
                                              std::array<float, 2> { 0.0f, 0.0f });
        Playback state;
        for (auto& frame : out)
            renderInto(recipe, state, frame);
        return out;
    }

    // Accepts a recipe built outside the card, for the harness and for exact recall of a saved generation. It is
    // validated against the live bank first: a recipe naming sources that no longer exist is refused rather than
    // silently re-pointed at different audio.
    bool adopt(const MemoryRecipe& recipe)
    {
        if (! validate(recipe, recipe, 0))
            return false;
        accept(recipe);
        return true;
    }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto forgetting = forget.getNextValue();
        const auto rearranging = rearrange.getNextValue();
        const auto inheriting = inherit.getNextValue();
        const auto blend = mix.getNextValue() * juce::jlimit(0.0f, 1.0f, wet);
        const auto gate = ready.getNextValue() * awake.getNextValue();
        textureNow = texture.getNextValue();
        toneNow = tone.getNextValue();
        spaceNow = space.getNextValue();
        juce::ignoreUnused(forgetting, rearranging, inheriting);

        const auto left = samples[0], right = samples[static_cast<size_t>(channelCount > 1 ? 1 : 0)];

        if (capture.write(left, right, phraseSamples()))
            onNewBank();

        // Does the card have anything to answer? A recipe plays forever once it exists -- that is what makes the
        // card a card -- so without this it was still playing a remembered bar into a stopped session, which
        // reads as a stuck plug-in rather than as a memory.
        //
        // Two tests, because neither alone covers both ways of working. The host's transport is the fast one: a
        // stop fades the card out in about a tenth of a second, which is as quick as the rest of the rack. Hosts
        // that report nothing, and live playing with the transport parked, fall back on the input itself going
        // quiet -- a peak follower rather than the instantaneous level (the power of a sine passes through zero
        // twice a cycle, which would declare silence in the middle of a note), and then a hold of half a second
        // before sleeping, so a rest inside a phrase does not cut the card off. That hold is also why Space 0 is
        // still free to fill the gaps it is there to fill.
        const auto power = std::sqrt(.5f * (left * left + right * right));
        inputPeak = power > inputPeak ? power : inputPeak + (power - inputPeak) * peakRelease();
        const auto hold = static_cast<int>(sampleRate * .5);
        // Clamped as well as counted: a session left open overnight would otherwise run the counter past what an
        // int holds, and a wrap to a negative number would wake the card up in front of nothing.
        quietSamples = inputPeak >= inputFloor ? 0 : juce::jmin(quietSamples + 1, hold + 1);
        const auto stopped = hostKnowsTransport && ! hostPlaying;
        awake.setTargetValue(! stopped && quietSamples < hold ? 1.0f : 0.0f);
        // Asleep and silent: the phrase goes back to its start, so when the song runs again the card comes in at
        // the top of the bar rather than halfway through a note it was holding when everything stopped.
        if (gate <= 1.0e-4f && (stopped || quietSamples >= hold))
            live = {};

        // Until a bank and a recipe exist the card is its own input and the screen says LEARNING. Answering with
        // silence while it listens reads as a broken card.
        std::array<float, 2> built { left, right };
        if (hasLearned())
        {
            std::array<float, 2> rendered { 0.0f, 0.0f };
            renderInto(currentRecipe(), live, rendered);
            for (size_t c = 0; c < 2; ++c)
                built[c] += (rendered[c] - built[c]) * gate;
        }

        for (int c = 0; c < channelCount && c < 2; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            samples[cs] += (built[cs] - samples[cs]) * blend;
        }
    }

    FalseMemoryPicture picture() const
    {
        FalseMemoryPicture out;
        const auto& recipe = currentRecipe();
        if (recipe.valid && recipe.phrase > 0)
        {
            for (int i = 0; i < recipe.count; ++i)
            {
                const auto& event = recipe.events[static_cast<size_t>(i)];
                if (! event.active)
                    continue;
                const auto from = juce::jlimit(0, memoryTrace - 1,
                                               static_cast<int>(event.outputFrom / recipe.phrase * memoryTrace));
                const auto to = juce::jlimit(from, memoryTrace - 1,
                                             static_cast<int>((event.outputFrom + event.outputLength)
                                                              / recipe.phrase * memoryTrace));
                const auto loud = juce::Decibels::decibelsToGain(event.prominenceDb);
                for (int t = from; t <= to; ++t)
                {
                    auto& slot = out.level[static_cast<size_t>(t)];
                    slot = juce::jmax(slot, juce::jmin(1.0f, loud));
                    auto& mark = out.changed[static_cast<size_t>(t)];
                    mark = juce::jmax(mark, event.changed);
                }
            }
            out.position = juce::jlimit(0.0f, 1.0f, static_cast<float>(live.playhead) / recipe.phrase);
        }
        out.generation = recipe.number;
        out.accepted = acceptedCount;
        out.events = recipe.count;
        out.sources = capture.count();
        for (const auto& voice : live.voices)
            out.voices += voice.active ? 1 : 0;
        out.rejected = rejectedCount;
        out.learned = hasLearned();
        out.locked = lockedGeneration;
        out.frozen = frozen;
        out.pending = capture.bankId() != 0 && acceptedCount == 0;
        return out;
    }

private:
    // ---- small deterministic helpers -------------------------------------------------------------------------

    // A counter-based hash. Every random choice in this card goes through here, keyed by things that are part of
    // the recipe's identity, so a child is reproducible from its parent, seed and operation index alone.
    static uint32_t draw(int64_t bank, int seed, int parent, int attempt, int operation, int slot)
    {
        auto x = static_cast<uint64_t>(bank) * 0x9e3779b97f4a7c15ull;
        x ^= static_cast<uint64_t>(static_cast<uint32_t>(seed)) * 0xbf58476d1ce4e5b9ull;
        x ^= static_cast<uint64_t>(static_cast<uint32_t>(parent + 1)) * 0x94d049bb133111ebull;
        x ^= static_cast<uint64_t>(static_cast<uint32_t>(attempt + 1)) * 0xd6e8feb86659fd93ull;
        x ^= static_cast<uint64_t>(static_cast<uint32_t>(operation + 1)) * 0xa24baed4963ee407ull;
        x ^= static_cast<uint64_t>(static_cast<uint32_t>(slot + 1)) * 0x9fb21c651e98df25ull;
        x ^= x >> 33;
        x *= 0xff51afd7ed558ccdull;
        x ^= x >> 33;
        return static_cast<uint32_t>(x >> 32);
    }
    static float unit(uint32_t value) { return static_cast<float>(value & 0xffffffu) / 16777215.0f; }

    // Which interval a generation transposes an event by, in cents. The family is a musical choice and the
    // range caps it; NEITHER is scaled by Inherit. Scaling the interval by a knob is what kept every
    // generation inside a whole tone of the original: the measured range across 64 seeds at full Inherit was
    // -200 to +200 cents and took five distinct values, so nothing the card made was ever transposed far
    // enough to read as a different note. Inherit now decides only WHETHER an event is transposed.
    float intervalFor(int family, int range, uint32_t roll) const
    {
        static constexpr std::array<int, 4> reach { 2, 7, 12, 24 };
        static constexpr std::array<std::array<int, 12>, 4> families {{
            { -12, -7, -5, -3, -2, -1, 1, 2, 3, 5, 7, 12 },        // Chromatic: any step
            { -24, -12, -24, -12, -12, 12, 12, 24, 12, 24, -12, 12 },  // Octaves only
            { -19, -12, -7, -5, -7, 5, 7, 12, 7, 19, -12, 12 },    // Fifths and fourths, with octaves
            { -12, -9, -8, -5, -4, -3, 3, 4, 5, 8, 9, 12 }         // Triad degrees
        }};
        const auto limit = reach[static_cast<size_t>(juce::jlimit(0, 3, range))];
        // Bounded: twelve candidates, no allocation, no search that can grow with the material.
        std::array<int, 12> usable {};
        auto count = 0;
        for (const auto step : families[static_cast<size_t>(juce::jlimit(0, 3, family))])
            if (std::abs(step) <= limit)
                usable[static_cast<size_t>(count++)] = step;
        if (count == 0)
            return 0;
        return 100.0f * static_cast<float>(usable[roll % static_cast<uint32_t>(count)]);
    }

    static float curveAt(const std::array<float, memoryCurve>& curve, float u)
    {
        const auto x = juce::jlimit(0.0f, 1.0f, u) * static_cast<float>(memoryCurve - 1);
        const auto i = static_cast<size_t>(x);
        const auto j = juce::jmin(static_cast<size_t>(memoryCurve - 1), i + 1);
        const auto f = x - static_cast<float>(i);
        return curve[i] * (1.0f - f) + curve[j] * f;
    }

    float read(size_t channel, double at) const
    {
        return capture.read(channel, at);
    }

    // ---- capture ---------------------------------------------------------------------------------------------

    // Capture, segmentation and analysis all live in EventCapture, which MOLTING shares. What belongs to THIS
    // card is only what happens when a new bank appears: the old recipes named sources that no longer exist, so
    // they go with it.
    void onNewBank()
    {
        phraseLength = static_cast<float>(capture.held());
        history.fill({});
        acceptedCount = 0;
        selected = 0;
        nextNumber = 0;
        auto root = buildIdentity();
        if (root.valid)
            accept(root);
        live = {};
    }

    int phraseSamples() const
    {
        const auto beats = captureChoice == 0 ? 1.0 : captureChoice == 1 ? 2.0
                         : captureChoice == 2 ? beatsPerBar : 2.0 * beatsPerBar;
        return juce::jlimit(static_cast<int>(sampleRate * .25), static_cast<int>(memoryMaxSeconds * sampleRate),
                            static_cast<int>(beats * 60.0 / tempo * sampleRate));
    }

    // ---- recipes ---------------------------------------------------------------------------------------------

    // R0: every event where and as it was. This is the baseline the brief requires -- not a decorative identity,
    // but the recipe whose render is the phrase again.
    MemoryRecipe buildIdentity() const
    {
        MemoryRecipe out;
        out.bank = capture.bankId();
        out.seed = seedChoice;
        out.phrase = phraseLength;
        out.number = 0;
        out.parent = -1;
        for (int i = 0; i < capture.count() && out.count < memorySlots; ++i)
        {
            const auto& source = capture.at(i);
            auto& event = out.events[static_cast<size_t>(out.count++)];
            event = {};
            event.attackSource = event.bodySource = event.tailSource = i;
            event.pitchDonor = event.envelopeDonor = i;
            event.outputFrom = source.onsetSamples;
            event.outputLength = static_cast<float>(source.full.length);
            event.bodyStart = 0;
            event.bodyEnd = 1;
            event.active = true;
        }
        out.valid = out.count > 0;
        return out;
    }

    // The mutation pass. Each operator is bounded, each choice is drawn from the counter hash, and each one
    // refuses to touch an attribute the lock mask pins.
    void mutateInto(MemoryRecipe& candidate, const MemoryRecipe& parent, int seed, int attempt,
                    float forgetting, float rearranging, float inheriting, int locks) const
    {
        const auto budget = juce::jlimit(1, candidate.count,
                                         1 + static_cast<int>((forgetting + rearranging + inheriting)
                                                              * static_cast<float>(candidate.count) * .35f));
        auto touched = 0;
        // The activity floor: Forget may not empty the phrase. A deliberately sparse recipe is a preset, not an
        // accident, and a card that generates silence looks broken rather than daring.
        const auto floorCount = juce::jmax(2, parent.count / 4);

        for (int slot = 0; slot < candidate.count && touched < budget; ++slot)
        {
            auto& event = candidate.events[static_cast<size_t>(slot)];
            const auto pins = event.lockMask | locks;

            // ---- 6.1 Displace ----------------------------------------------------------------------------
            if (! (pins & memoryLockTiming) && rearranging > .01f)
            {
                const auto roll = unit(draw(candidate.bank, seed, parent.number, attempt, 1, slot));
                if (roll < rearranging)
                {
                    // Towards a grid slot, with the original microtiming surviving as a residual.
                    const auto beat = 60.0f / static_cast<float>(tempo) * static_cast<float>(sampleRate);
                    const auto division = beat * .5f;
                    const auto grid = std::round(event.outputFrom / division) * division;
                    const auto offset = (unit(draw(candidate.bank, seed, parent.number, attempt, 2, slot)) - .5f)
                                      * division * rearranging;
                    const auto wanted = grid + offset;
                    event.outputFrom += (wanted - event.outputFrom) * rearranging;
                    event.outputFrom = juce::jlimit(0.0f, juce::jmax(0.0f, candidate.phrase - 1), event.outputFrom);
                    event.changed = juce::jmax(event.changed, rearranging * .5f);
                    ++touched;
                }
            }

            // ---- 6.2 Misattribute pitch ------------------------------------------------------------------
            if (! (pins & memoryLockPitch) && inheriting > .01f)
            {
                const auto roll = unit(draw(candidate.bank, seed, parent.number, attempt, 3, slot));
                if (roll < inheriting && capture.count() > 1)
                {
                    const auto donor = pick(candidate, seed, parent.number, attempt, 4, slot, event.bodySource);
                    const auto& from = capture.at(donor);
                    const auto& onto = capture.at(juce::jmax(0, event.bodySource));
                    // Contour transfer needs BOTH sides to have a pitch worth talking about. Where they do not,
                    // a bounded explicit interval is the honest substitute -- not a fabricated F0 track.
                    if (from.tonalConfidence > .35f && onto.tonalConfidence > .35f)
                    {
                        event.pitchDonor = donor;
                        event.pitchInherit = inheriting;
                    }
                    else
                    {
                        event.pitchDonor = event.bodySource;
                        event.pitchInherit = 0;
                    }
                    // Inherit decides whether this event moves; the family and the range decide where to.
                    const auto moves = unit(draw(candidate.bank, seed, parent.number, attempt, 5, slot))
                                     < inheriting * .8f;
                    event.intervalCents = moves
                        ? juce::jlimit(-memoryMaxInterval, memoryMaxInterval,
                                       intervalFor(intervalChoice, rangeChoice,
                                                   draw(candidate.bank, seed, parent.number, attempt, 30, slot)))
                        : 0.0f;
                    event.changed = juce::jmax(event.changed, inheriting);
                    ++touched;
                }
            }

            // ---- 6.3 Replace the body / 6.7 Fuse ---------------------------------------------------------
            if (! (pins & memoryLockBody) && inheriting > .01f)
            {
                const auto roll = unit(draw(candidate.bank, seed, parent.number, attempt, 6, slot));
                if (roll < inheriting * .8f && capture.count() > 1)
                {
                    const auto donor = pick(candidate, seed, parent.number, attempt, 7, slot, event.bodySource);
                    event.bodySource = donor;
                    event.envelopeDonor = donor;
                    event.envelopeInherit = inheriting;
                    // Fuse: at the top of the range the ending comes from a third source as well, so the event
                    // is an assembled sound rather than one source wearing another's body.
                    if (inheriting > .6f
                        && unit(draw(candidate.bank, seed, parent.number, attempt, 8, slot)) < (inheriting - .6f) * 2.5f)
                        event.tailSource = pick(candidate, seed, parent.number, attempt, 9, slot, donor);
                    const auto window = unit(draw(candidate.bank, seed, parent.number, attempt, 10, slot));
                    event.bodyStart = juce::jlimit(0.0f, .6f, window * .6f);
                    event.bodyEnd = juce::jlimit(event.bodyStart + .2f, 1.0f, event.bodyStart + .4f + window * .6f);
                    event.changed = juce::jmax(event.changed, inheriting);
                    ++touched;
                }
            }

            // ---- 6.4 Reverse a body or tail --------------------------------------------------------------
            // Reversal has its own control. It used to ride on Inherit, which also governs body substitution
            // and contour transfer, so "less reversed, more transposed" was not a request the card could take
            // -- and at Inherit above .5 every reversed event was reversed whole, which is the repetitive
            // backwards character the first audition heard on everything.
            if (! (pins & memoryLockBody) && reverseUse > .01f)
            {
                const auto roll = unit(draw(candidate.bank, seed, parent.number, attempt, 11, slot));
                // An AMOUNT, not a switch: how much of the event's ending is read backwards. The attack keeps
                // its scheduled position, which is the whole point of reversing an ending rather than an event.
                const auto depth = unit(draw(candidate.bank, seed, parent.number, attempt, 31, slot));
                event.reverseAmount = roll < reverseUse * .7f
                    ? juce::jlimit(.12f, 1.0f, reverseUse * (.35f + .65f * depth)) : 0.0f;
                if (event.reverseAmount > 0)
                {
                    event.changed = juce::jmax(event.changed, inheriting * .7f);
                    ++touched;
                }
            }

            // ---- 6.5 Forget ------------------------------------------------------------------------------
            if (! (pins & memoryLockPresence) && forgetting > .01f)
            {
                const auto roll = unit(draw(candidate.bank, seed, parent.number, attempt, 12, slot));
                if (roll < forgetting * .5f && activeCount(candidate) > floorCount)
                {
                    // Forgetting the body but keeping the attack is the interesting half of this operator; a
                    // whole event is only dropped at the top of the range.
                    if (roll < forgetting * .18f)
                        event.active = false;
                    else
                    {
                        event.bodyStart = .0f;
                        event.bodyEnd = juce::jlimit(.08f, 1.0f, .18f);
                        event.outputLength = juce::jmax(static_cast<float>(sampleRate) * .04f,
                                                        event.outputLength * (1.0f - .7f * forgetting));
                    }
                    event.changed = juce::jmax(event.changed, forgetting);
                    ++touched;
                }
            }
        }

        // ---- 6.6 Promote a detail ------------------------------------------------------------------------
        // A quiet tail becomes a foreground note: a NEW instance referencing the same immutable span, made long
        // by reading it slowly rather than by gain. It needs real signal there, measured against its own event's
        // peak, so noise-floor uncertainty cannot be promoted into a note.
        // A presence lock pins which events exist, so promotion -- which ADDS one -- is part of what it pins.
        // Without this the lock capture.held() every existing slot and the recipe still grew, which is the same thing as
        // not holding at all.
        if (forgetting > .25f && candidate.count < memorySlots && capture.count() > 0
            && ! (locks & memoryLockPresence))
        {
            const auto wanted = 1 + static_cast<int>((forgetting - .25f) * 4.0f);
            for (int n = 0; n < wanted && candidate.count < memorySlots; ++n)
            {
                const auto which = static_cast<int>(unit(draw(candidate.bank, seed, parent.number, attempt,
                                                              13 + n, 0)) * static_cast<float>(capture.count()))
                                 % juce::jmax(1, capture.count());
                const auto& source = capture.at(which);
                if (! source.valid)
                    continue;
                // Support: the mean of the tail's own level curve, against the event's peak.
                auto support = 0.0f;
                for (int k = memoryCurve * 2 / 3; k < memoryCurve; ++k)
                    support += source.relativeLevel[static_cast<size_t>(k)];
                support /= static_cast<float>(memoryCurve - memoryCurve * 2 / 3);
                if (support < .06f)
                    continue;      // nothing there but decay and noise
                auto& promoted = candidate.events[static_cast<size_t>(candidate.count++)];
                promoted = {};
                promoted.attackSource = promoted.bodySource = promoted.tailSource = which;
                promoted.pitchDonor = promoted.envelopeDonor = which;
                promoted.bodyStart = .72f;
                promoted.bodyEnd = 1.0f;
                const auto at = unit(draw(candidate.bank, seed, parent.number, attempt, 20 + n, 0));
                promoted.outputFrom = at * juce::jmax(1.0f, candidate.phrase - 1);
                // Long, but through the renderer: the span is read slowly, within the traversal bounds.
                promoted.outputLength = juce::jmin(candidate.phrase * .5f,
                                                   static_cast<float>(source.tail.length) * (1.5f + 2.0f * forgetting));
                // Capped, and never enough to make noise into a note on its own.
                promoted.prominenceDb = juce::jmin(9.0f, 3.0f + 9.0f * support);
                promoted.promoted = true;
                promoted.active = true;
                promoted.changed = 1.0f;
            }
        }

        candidate.number = nextNumber;
        candidate.valid = activeCount(candidate) > 0;
    }

    // Picks a source other than `avoid`, respecting the per-recipe reuse cap so one popular donor cannot take
    // over the whole phrase. The cap is an explicit constraint, not an undocumented bias in the random draw.
    int pick(const MemoryRecipe& recipe, int seed, int parent, int attempt, int operation, int slot,
             int avoid) const
    {
        if (capture.count() <= 1)
            return juce::jmax(0, avoid);
        std::array<int, memoryEvents> used {};
        for (int i = 0; i < recipe.count; ++i)
            if (const auto body = recipe.events[static_cast<size_t>(i)].bodySource;
                body >= 0 && body < memoryEvents)
                ++used[static_cast<size_t>(body)];
        const auto start = static_cast<int>(unit(draw(recipe.bank, seed, parent, attempt, operation, slot))
                                            * static_cast<float>(capture.count()));
        for (int n = 0; n < capture.count(); ++n)
        {
            const auto which = (start + n) % capture.count();
            if (which == avoid)
                continue;
            if (static_cast<float>(used[static_cast<size_t>(which)]) >= memoryMaxReuse)
                continue;
            return which;
        }
        return juce::jmax(0, avoid);
    }

    static int activeCount(const MemoryRecipe& recipe)
    {
        auto count = 0;
        for (int i = 0; i < recipe.count; ++i)
            count += recipe.events[static_cast<size_t>(i)].active ? 1 : 0;
        return count;
    }

    // Feasibility, not musical quality. Everything here is a technical constraint the renderer depends on, plus
    // the locks, which are checked against the parent so repair cannot quietly undo one.
    bool validate(const MemoryRecipe& candidate, const MemoryRecipe& parent, int locks) const
    {
        if (! candidate.valid || candidate.count <= 0 || candidate.count > memorySlots)
            return false;
        if (candidate.bank != capture.bankId() || candidate.phrase <= 0)
            return false;
        if (activeCount(candidate) < juce::jmax(1, parent.count / 5))
            return false;
        if ((locks & memoryLockPresence) && candidate.count != parent.count)
            return false;

        std::array<int, memoryEvents> bodies {};
        for (int i = 0; i < candidate.count; ++i)
        {
            const auto& event = candidate.events[static_cast<size_t>(i)];
            if (! event.active)
                continue;
            for (const auto which : { event.attackSource, event.bodySource, event.tailSource,
                                      event.pitchDonor, event.envelopeDonor })
                if (which < 0 || which >= capture.count() || ! capture.at(which).valid)
                    return false;
            const auto& body = capture.at(event.bodySource);
            if (body.body.empty() || body.body.to() > capture.held())
                return false;
            if (event.bodyEnd <= event.bodyStart || event.bodyStart < 0 || event.bodyEnd > 1)
                return false;
            if (event.outputFrom < 0 || event.outputFrom >= candidate.phrase)
                return false;
            if (event.outputLength <= 0 || event.outputLength > candidate.phrase * 1.5f)
                return false;
            if (std::abs(event.intervalCents) > memoryMaxInterval)
                return false;
            if (event.prominenceDb > 12.0f)
                return false;
            // The traversal the renderer would need, against its declared bounds.
            const auto span = static_cast<float>(body.body.length) * (event.bodyEnd - event.bodyStart);
            const auto ratio = span / juce::jmax(1.0f, event.outputLength);
            if (ratio < memoryMinRatio * .5f || ratio > memoryMaxRatio * 1.5f)
                return false;
            ++bodies[static_cast<size_t>(event.bodySource)];
        }
        for (const auto count : bodies)
            if (static_cast<float>(count) > memoryMaxReuse)
                return false;
        if (peakOverlap(candidate) > memoryVoices)
            return false;

        // Locks. A pinned attribute has to be identical to the parent's, slot for slot.
        for (int i = 0; i < juce::jmin(candidate.count, parent.count); ++i)
        {
            const auto& was = parent.events[static_cast<size_t>(i)];
            const auto& now = candidate.events[static_cast<size_t>(i)];
            const auto pins = was.lockMask | locks;
            if ((pins & memoryLockTiming) && std::abs(was.outputFrom - now.outputFrom) > .5f)
                return false;
            if ((pins & memoryLockPitch)
                && (std::abs(was.intervalCents - now.intervalCents) > .01f
                    || was.pitchDonor != now.pitchDonor
                    || std::abs(was.pitchInherit - now.pitchInherit) > .001f))
                return false;
            if ((pins & memoryLockBody)
                && (was.bodySource != now.bodySource || was.tailSource != now.tailSource
                    || std::abs(was.bodyStart - now.bodyStart) > .001f
                    || std::abs(was.bodyEnd - now.bodyEnd) > .001f
                    || std::abs(was.reverseAmount - now.reverseAmount) > .001f))
                return false;
            if ((pins & memoryLockPresence) && was.active != now.active)
                return false;
        }
        return true;
    }

    static int peakOverlap(const MemoryRecipe& recipe)
    {
        auto worst = 0;
        for (int i = 0; i < recipe.count; ++i)
        {
            const auto& a = recipe.events[static_cast<size_t>(i)];
            if (! a.active)
                continue;
            auto at = 0;
            for (int j = 0; j < recipe.count; ++j)
            {
                const auto& b = recipe.events[static_cast<size_t>(j)];
                if (! b.active)
                    continue;
                if (b.outputFrom <= a.outputFrom && a.outputFrom < b.outputFrom + b.outputLength)
                    ++at;
            }
            worst = juce::jmax(worst, at);
        }
        return worst;
    }

    void produce(bool fromIdentity, const FalseMemoryControls& controls)
    {
        if (acceptedCount == 0)
            return;
        const auto& parent = fromIdentity ? history[0] : history[static_cast<size_t>(selected)];
        const auto child = childOf(parent, seedChoice + nextNumber, controls.forget, controls.rearrange,
                                   controls.inherit, lockBits);
        if (child.number == parent.number && child.count == parent.count)
        {
            ++rejectedCount;
            return;
        }
        accept(child);
    }

    // The history is a bounded ring that never discards the selection or generation zero: those are the two a
    // producer can be in the middle of using.
    void accept(MemoryRecipe recipe)
    {
        recipe.number = nextNumber++;
        if (acceptedCount < memoryGenerations)
        {
            history[static_cast<size_t>(acceptedCount)] = recipe;
            selected = acceptedCount;
            ++acceptedCount;
            return;
        }
        // Full: overwrite the oldest that is neither the identity nor the selection.
        auto victim = 1;
        for (int i = 1; i < acceptedCount; ++i)
            if (i != selected && history[static_cast<size_t>(i)].number < history[static_cast<size_t>(victim)].number)
                victim = i;
        if (victim == selected)
            victim = (selected + 1) % acceptedCount;
        history[static_cast<size_t>(victim)] = recipe;
        selected = victim;
    }

    // ---- rendering -------------------------------------------------------------------------------------------

    struct Grain
    {
        double cursor = 0;      // position in the bank, in samples
        double step = 1;        // pitch ratio: how fast the grain itself advances
        int age = 0, life = 0;
        bool running = false;
        float gain = 0;
    };

    struct Voice
    {
        int slot = -1;
        bool active = false;
        double played = 0;       // output samples rendered so far
        double length = 0;
        double traversal = 1;    // source samples per output sample
        double sourceFrom = 0, sourceLength = 0;
        double reverseFrom = 0;
        float reverse = 0;
        float prominence = 1;
        int pitchDonor = -1, envelopeDonor = -1, bodySource = -1;
        float pitchInherit = 0, envelopeInherit = 0, intervalCents = 0;
        std::array<Grain, memoryGrains> grains {};
        int sinceSpawn = 0;
        int lastGrain = 0;        // which grain was spawned most recently: the phase reference for the next
        bool hasReference = false;
        bool wasBackwards = false;
    };

    // The playback layer, kept apart from the recipe and the bank. Both the live path and the offline harness
    // own one of these; neither can write back into the other two layers, which is the whole point of the split.
    struct Playback
    {
        std::array<Voice, memoryVoices> voices {};
        double playhead = 0;
        float share = 1;
        std::array<float, 2> tilt {};   // the one-pole the Tone control tilts against
    };

    void renderInto(const MemoryRecipe& recipe, Playback& state, std::array<float, 2>& out) const
    {
        if (! recipe.valid || recipe.phrase <= 0)
            return;

        // Start any event whose output position has arrived, and decide there and then how long it is to hold.
        for (int i = 0; i < recipe.count; ++i)
        {
            const auto& event = recipe.events[static_cast<size_t>(i)];
            if (! event.active)
                continue;
            const auto at = static_cast<double>(event.outputFrom);
            if (state.playhead < at || state.playhead >= at + 1.0)
                continue;
            // Space interpolates between the remembered length and the whole room up to the next attack. The
            // attack itself never moves, which is the card's premise: this fills the silence after an event,
            // it does not re-time the phrase.
            const auto remembered = static_cast<double>(event.outputLength);
            const auto filled = juce::jmax(remembered, roomFor(recipe, i));
            const auto wanted = filled + (remembered - filled) * static_cast<double>(spaceNow);
            start(event, i, state.voices, wanted);
        }

        // Re-articulate a slot whose fill window is still open but which has stopped sounding. A voice cannot
        // simply be made longer without limit -- the traversal is clamped at memoryMinRatio, so past about four
        // times its own span a voice spends the difference reading nothing -- so a long gap is covered by
        // playing the event again rather than by stretching it into silence. At Space 1 no window is ever
        // longer than the event itself and this loop does nothing.
        auto voiced = 0;
        for (auto& voice : state.voices)
        {
            if (! voice.active)
                continue;
            ++voiced;
            std::array<float, 2> frame { 0.0f, 0.0f };
            advance(voice, frame);
            for (size_t c = 0; c < 2; ++c)
                out[c] += frame[c];
        }

        // Voice-count compensation: incoherent sources add in power, so the share goes as 1/sqrt(n). Slow, so it
        // is a level policy and not a compressor, and it never normalises an individual event's articulation.
        const auto wanted = voiced > 0 ? 1.0f / std::sqrt(static_cast<float>(voiced)) : 1.0f;
        state.share += (wanted - state.share) * .0006f;

        // Tone: a tilt around a 700 Hz split. It only ever CUTS -- brightening attenuates the low side and
        // darkening the high side -- so the knob can never make the card louder than its own render. The first
        // version scaled the high side and then compensated the whole output, which turned Tone at zero into a
        // 1.8x level boost: a colour control that is really a gain control is the oldest way to make a knob
        // feel like it is working.
        const auto brighter = juce::jlimit(0.0f, 1.0f, (toneNow - .5f) * 2.0f);
        const auto darker = juce::jlimit(0.0f, 1.0f, (.5f - toneNow) * 2.0f);
        const auto lowGain = 1.0f - .88f * brighter;
        const auto highGain = 1.0f - .88f * darker;
        const auto pole = static_cast<float>(1.0 - std::exp(-6.283185307179586 * 700.0 / sampleRate));
        for (size_t c = 0; c < 2; ++c)
        {
            out[c] *= state.share;
            state.tilt[c] += (out[c] - state.tilt[c]) * pole;
            out[c] = state.tilt[c] * lowGain + (out[c] - state.tilt[c]) * highGain;
            // A guard, not the character. If this is what makes the card sound controlled, the card is wrong.
            const auto magnitude = std::abs(out[c]);
            if (magnitude > 1.4f)
                out[c] *= 1.4f / magnitude;
        }

        if (++state.playhead >= static_cast<double>(recipe.phrase))
        {
            state.playhead = 0;
            // Events still sounding at the seam are left to finish: truncating them is the click the brief warns
            // about, and a bounded tail is the documented policy.
        }
    }

    // The room an event has before the next attack lands: what Space is given to fill. Measured from this
    // event's own start, so an event already longer than its room keeps its length and overlaps as it did.
    double roomFor(const MemoryRecipe& recipe, int slot) const
    {
        const auto from = static_cast<double>(recipe.events[static_cast<size_t>(slot)].outputFrom);
        auto next = static_cast<double>(recipe.phrase);
        for (int i = 0; i < recipe.count; ++i)
        {
            if (i == slot)
                continue;
            const auto& other = recipe.events[static_cast<size_t>(i)];
            if (! other.active)
                continue;
            // An event with almost no material of its own does not hold a gap open. The fixture that found
            // this has a noise tick whose detected body is 13 ms: asked to cover the 380 ms until the next
            // attack it looped that tick thirty times, which measured 25 dB below everything around it --
            // audibly still a hole. Space steps over such an event and lets the last event with real material
            // carry through underneath it. The tick itself still plays, at its own attack, untouched.
            if (materialOf(other) < sampleRate * .06
                && static_cast<double>(other.outputLength) < sampleRate * .06)
                continue;
            const auto at = static_cast<double>(other.outputFrom);
            if (at > from && at < next)
                next = at;
        }
        return juce::jmax(0.0, next - from);
    }

    // How much recorded material an event actually has to play, in samples: the span the renderer will read.
    double materialOf(const RememberedEvent& event) const
    {
        const auto which = juce::jlimit(0, juce::jmax(0, capture.count() - 1), event.bodySource);
        const auto span = promotedSpan(capture.at(which), event.promoted);
        return juce::jmax(0.0, static_cast<double>(span.length)
                                   * static_cast<double>(event.bodyEnd - event.bodyStart));
    }

    void start(const RememberedEvent& event, int slot, std::array<Voice, memoryVoices>& pool,
               double wantLength = 0.0) const
    {
        auto* chosen = static_cast<Voice*>(nullptr);
        for (auto& voice : pool)
            if (! voice.active)
            {
                chosen = &voice;
                break;
            }
        if (chosen == nullptr)
        {
            // Deterministic stealing: the voice with the least of its life left.
            auto* oldest = &pool[0];
            for (auto& voice : pool)
                if (voice.length - voice.played < oldest->length - oldest->played)
                    oldest = &voice;
            chosen = oldest;
        }
        const auto body = juce::jlimit(0, juce::jmax(0, capture.count() - 1), event.bodySource);
        const auto& source = capture.at(body);
        const auto span = promotedSpan(source, event.promoted);
        const auto from = static_cast<double>(span.from) + static_cast<double>(span.length) * event.bodyStart;
        const auto length = juce::jmax(1.0, static_cast<double>(span.length) * (event.bodyEnd - event.bodyStart));

        *chosen = {};
        chosen->slot = slot;
        chosen->active = true;
        // Spawn the first grain on the voice's first sample. The counter used to start at zero and the spawn
        // test is `++sinceSpawn >= life / 2`, so every event began with half a grain of nothing: 22 ms at the
        // default Texture and 80 ms at the top of it. On a card whose premise is that an event keeps its attack
        // where it was, that is the attack arriving late -- and the longer the Texture, the later.
        chosen->sinceSpawn = 1 << 24;
        // The length asked for. It may be far longer than the material -- that is what Space does -- and the
        // read position wraps inside the span to cover it (see advance). What it may not be is unbounded: a
        // phrase and a half is the same ceiling the recipe validity check puts on an event.
        const auto asked = wantLength > 0.0 ? wantLength : static_cast<double>(event.outputLength);
        chosen->length = juce::jlimit(1.0, static_cast<double>(sampleRate) * 60.0, asked);
        chosen->sourceFrom = from;
        chosen->sourceLength = length;
        // Independent time: the traversal is source samples per output sample, clamped to the declared bounds.
        chosen->traversal = juce::jlimit(static_cast<double>(memoryMinRatio), static_cast<double>(memoryMaxRatio),
                                         length / chosen->length);
        chosen->reverse = juce::jlimit(0.0f, 1.0f, event.reverseAmount);
        chosen->reverseFrom = from + length;
        chosen->prominence = juce::Decibels::decibelsToGain(juce::jlimit(-24.0f, 12.0f, event.prominenceDb));
        chosen->bodySource = body;
        chosen->pitchDonor = juce::jlimit(0, juce::jmax(0, capture.count() - 1), event.pitchDonor);
        chosen->envelopeDonor = juce::jlimit(0, juce::jmax(0, capture.count() - 1), event.envelopeDonor);
        chosen->pitchInherit = juce::jlimit(0.0f, 1.0f, event.pitchInherit);
        chosen->envelopeInherit = juce::jlimit(0.0f, 1.0f, event.envelopeInherit);
        chosen->intervalCents = juce::jlimit(-memoryMaxInterval, memoryMaxInterval, event.intervalCents);
        chosen->sinceSpawn = 1 << 20;
    }

    // Where a new grain should start so it is in phase with the grain it is about to overlap. Without this,
    // two grains of a periodic source land at an arbitrary relative phase and comb-filter each other: a steady
    // 220 Hz tone stretched 2x came back with 35 % of its energy at 220 (90 % unstretched), and at 4x with
    // 0.03 % and a measured pitch of 230.8 Hz. That smear was the same on every source and every setting,
    // which is why every generation sounded like the same effect rather than like the sample.
    // The reference is the RUNNING grain's current cursor, not the span start: the grain already playing has
    // read on by a whole hop, so snapping to the span start leaves the two a half period apart.
    double grainStart(const Voice& voice, double plain, float hz, int life) const
    {
        if (hz <= 20.0f || ! voice.hasReference)
            return plain;
        const auto period = sampleRate / static_cast<double>(hz);
        // A grain shorter than two periods cannot hold a period, and snapping it would move it further than it
        // is long. Below that the plain position is the honest answer.
        if (period * 2.0 > static_cast<double>(life))
            return plain;
        const auto& running = voice.grains[static_cast<size_t>(voice.lastGrain)];
        if (! running.running)
            return plain;
        return running.cursor + std::round((plain - running.cursor) / period) * period;
    }

    void advance(Voice& voice, std::array<float, 2>& out) const
    {
        const auto u = static_cast<float>(juce::jlimit(0.0, 1.0, voice.played / voice.length));

        // The pitch asked for, in cents against the body source's own anchor.
        const auto& body = capture.at(voice.bodySource);
        const auto& donor = capture.at(voice.pitchDonor);
        const auto own = curveAt(body.relativeCents, u);
        const auto theirs = curveAt(donor.relativeCents, u);
        const auto trust = juce::jmin(curveAt(body.pitchSure, u), curveAt(donor.pitchSure, u));
        const auto target = own + (theirs - own) * voice.pitchInherit * trust + voice.intervalCents;
        // What the source is ACTUALLY doing at the cursor. Subtracting it is what stops a donor's bend being
        // added on top of a bend the source already has.
        const auto actual = own;
        const auto ratio = std::pow(2.0f, juce::jlimit(-24.0f, 24.0f, (target - actual) / 1200.0f));

        // The envelope: a bounded ratio against the recipient's own level, applied only where the recipient has
        // energy. An envelope cannot invent a tail where the recording has none.
        const auto mine = juce::jmax(.02f, curveAt(body.relativeLevel, u));
        const auto theirLevel = curveAt(capture.at(voice.envelopeDonor).relativeLevel, u);
        const auto envelope = 1.0f + (juce::jlimit(.25f, 4.0f, theirLevel / mine) - 1.0f) * voice.envelopeInherit;

        // Grain spawning: at the TRAVERSAL position, while each grain advances at the PITCH ratio. That split is
        // what makes time and pitch independent here. Texture sets the grain length, which is the card's main
        // timbral control: 10 ms reads as brittle shards, 160 ms as a smooth smear, and the old fixed 45 ms
        // (Texture around .5) is in between. It was fixed before, so every event on every source carried the
        // same signature.
        const auto asked = static_cast<int>(sampleRate * memoryShortGrain
                                            * std::pow(memoryLongGrain / memoryShortGrain,
                                                       static_cast<double>(juce::jlimit(0.0f, 1.0f, textureNow))));
        // A grain may not be longer than the material it is reading. Without this cap a 160 ms grain on a 120 ms
        // span spends most of its window past the end of its own span -- reading whatever the bank holds next,
        // or silence. Measured on a 120 ms hit stretched five times: the long-grain render came back 19 dB below
        // the short-grain one (RMS .0029 against .0259), which is a grain reading nothing, not a texture.
        const auto reach = static_cast<int>(voice.sourceLength / juce::jmax(.05, std::abs(static_cast<double>(ratio))));
        const auto life = juce::jlimit(static_cast<int>(sampleRate * .002), juce::jmax(1, asked), juce::jmax(1, reach));
        const auto interval = juce::jmax(1, life / 2);

        // Reversal is an amount: the event reads forward until its turn point and then plays the rest of its
        // span backwards from the span's end, finishing where the forward part stopped. At 1 the whole event is
        // backwards; at 0 none of it is. The renderer used to test `reverse > .5`, so a decaying source gave an
        // early/late level ratio of 8.43 at amounts 0, .25 and .5 and 0.118 at .75 and 1 -- two behaviours
        // where the recipe was asking for a continuum.
        const auto total = voice.length * voice.traversal;
        const auto turn = 1.0f - juce::jlimit(0.0f, 1.0f, voice.reverse);
        const auto turnAt = static_cast<double>(turn) * total;
        const auto walked = voice.played * voice.traversal;
        const auto backwards = u >= turn && voice.reverse > .001f;
        if (backwards != voice.wasBackwards)
        {
            // The turn is a deliberate articulation, not a continuation: the phase reference from before it
            // would snap new grains onto material the event has already left.
            voice.hasReference = false;
            voice.wasBackwards = backwards;
        }
        if (++voice.sinceSpawn >= interval)
        {
            voice.sinceSpawn = 0;
            for (size_t g = 0; g < voice.grains.size(); ++g)
            {
                auto& grain = voice.grains[g];
                if (grain.running)
                    continue;
                // The read position, wrapped inside the voice's own span. A voice asked to last longer than
                // its material -- which is exactly what Space does when it fills a gap -- reads the span again
                // rather than running off its end. At Space 1 no voice outlasts its material and the wrap
                // never fires. The seam is covered the same way every other grain boundary is: the next grain
                // is phase-aligned to the source's local period by grainStart, so a wrap sounds like a loop
                // point, not like a click.
                const auto reading = backwards ? voice.sourceFrom + total - (walked - turnAt)
                                               : voice.sourceFrom + walked;
                const auto span = juce::jmax(1.0, voice.sourceLength);
                const auto offset = reading - voice.sourceFrom;
                const auto plain = voice.sourceFrom + (offset - std::floor(offset / span) * span);
                // The period to lock to is the source's LOCAL period at the read position, not the event's
                // single anchor: a source that glides 400 cents across its life is a quarter off its anchor at
                // the ends, and locking to the wrong period injects the phase error it was meant to remove.
                // Measured: locking to the anchor cost 6 cents of a transferred 180-cent contour.
                const auto localHz = body.anchorHz * std::pow(2.0f, own / 1200.0f);
                grain.cursor = grainStart(voice, plain, localHz, life);
                grain.step = backwards ? -static_cast<double>(ratio) : static_cast<double>(ratio);
                grain.age = 0;
                grain.life = life;
                grain.running = true;
                grain.gain = 1.0f;
                voice.lastGrain = static_cast<int>(g);
                voice.hasReference = true;
                break;
            }
        }

        auto sum = std::array<float, 2> { 0.0f, 0.0f };
        auto weight = 0.0f;
        for (auto& grain : voice.grains)
        {
            if (! grain.running)
                continue;
            const auto phase = static_cast<float>(grain.age) / static_cast<float>(juce::jmax(1, grain.life));
            // Equal-power window, so overlapping grains of the same material sum to a flat level rather than a
            // scalloped one.
            const auto window = std::sin(juce::MathConstants<float>::pi * phase);
            const auto gain = window * window;
            const auto at = juce::jlimit(0.0, static_cast<double>(juce::jmax(1, capture.held()) - 2), grain.cursor);
            sum[0] += read(0, at) * gain;
            sum[1] += read(1, at) * gain;
            weight += gain;
            grain.cursor += grain.step;
            if (++grain.age >= grain.life)
                grain.running = false;
        }
        if (weight > 1.0e-6f)
            for (size_t c = 0; c < 2; ++c)
                sum[c] /= juce::jmax(.5f, weight);

        // The output envelope: a short fade in and out so a scheduled event never clicks at either end.
        const auto edge = juce::jmin(.08f, static_cast<float>(sampleRate * .004 / juce::jmax(1.0, voice.length)));
        const auto fade = juce::jmin(juce::jmin(1.0f, u / juce::jmax(1.0e-4f, edge)),
                                     juce::jmin(1.0f, (1.0f - u) / juce::jmax(1.0e-4f, edge)));
        for (size_t c = 0; c < 2; ++c)
            out[c] = sum[c] * voice.prominence * envelope * fade;

        if (++voice.played >= voice.length)
            voice.active = false;
    }

    // ---- state -----------------------------------------------------------------------------------------------

    double sampleRate = 48000, tempo = 120;
    int beatsPerBar = 4;
    EventCapture capture;

    int64_t nextId = 1;
    float phraseLength = 0;

    std::array<MemoryRecipe, memoryGenerations> history {};
    int acceptedCount = 0, selected = 0, nextNumber = 0, rejectedCount = 0;

    Playback live {};

    juce::SmoothedValue<float> forget, rearrange, inherit, mix, ready, texture, tone, space;
    // The sleep gate: how much of the generated phrase is heard. It is a ramp rather than a switch so that
    // stopping the song fades the card out instead of cutting it off mid-grain.
    juce::SmoothedValue<float> awake;
    float inputPeak = 0;
    int quietSamples = 0;
    bool hostKnowsTransport = false, hostPlaying = true;
    // Below this the input counts as nothing: -80 dBFS, under any noise floor a session actually has.
    static constexpr float inputFloor = 1.0e-4f;

    // The follower's release, as a one-pole coefficient: about 30 ms, so a note's decay is followed rather than
    // chased, and the drop to silence is seen within a quarter of a second.
    float peakRelease() const { return static_cast<float>(1.0 - std::exp(-1.0 / (sampleRate * .03))); }
    // The render-time pair, held as plain values because the renderer is const and the offline harness has to
    // see exactly what the live path is using.
    float textureNow = .5f, toneNow = .5f, spaceNow = 1.0f;
    int captureChoice = 2, seedChoice = 1, lockBits = 0;
    int rangeChoice = 2, intervalChoice = 0;
    float reverseUse = .35f;
    bool present = false, frozen = false, lockedGeneration = false;
    bool wasGenerate = false, wasFresh = false;
};
}
