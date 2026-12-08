#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Effects.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

// TIME DEBT -- borrow time from a phrase, then make it pay the time back and land on the beat.
//
// The card holds one moment of a phrase longer than it was, which puts the playback behind its own schedule, and
// then runs later moments faster so the phrase arrives exactly on the boundary it started from. Pitch and texture
// are driven by that one number -- how far behind the schedule the playback has fallen -- so the buildup and the
// catch-up are heard as one gesture rather than as three effects that happen to be modulated together.
//
// WHAT IS HONEST ABOUT THE TIMING, stated here because it is the whole card:
//
//   s(t) is the source position at output time t, over one phrase of L samples.
//     s(0) = 0, s(L) = L, r(t) = ds/dt, D(t) = t - s(t), dD/dt = 1 - r(t)
//   r < 1 slows the traversal and grows the debt; r > 1 repays it; D(L) = 0 is the landing.
//
// The plan is solved in closed form rather than searched, which is what makes the landing exact instead of
// approximate. Borrowing happens in the first half of the usable phrase and repayment in the second, with a
// reserved settling tail at r = 1, so the two never overlap and D(t) >= 0 holds by construction. The rate profile
// is r[i] = 1 - m*slow[i] + a*fast[i] on disjoint supports, and since the segments are of equal output length the
// integral condition sum(r[i]) = segments reduces to m*S = a*F with S = sum(slow) and F = sum(fast). So one
// scalar is chosen for the requested debt and the other follows exactly. Rate bounds cap m; nothing is corrected
// afterwards, and there is no endpoint jump anywhere in the renderer.
//
// The smoothing is applied to the SHAPES, before the scalars are solved, not to the finished rates. Smoothing a
// solved rate curve changes its integral and so breaks the landing; smoothing the shapes cannot, because the
// solve happens after.
//
// WHAT IS NOT PROMISED:
//
//   * This is the brief's Previous Phrase policy. The card warps the phrase you have just played, on the next
//     cycle, which is the only version of this idea that a zero-latency insert can honestly support: a live
//     version would have to know that a safe repayment region is coming before it has heard it. Until a first
//     phrase is complete the card is its own input, and the screen says LEARNING.
//   * The renderer is grain based with waveform alignment -- the same family as Taffy, the rack's existing
//     stretch -- so it is transient friendly and pitch locked, and on dense polyphonic material at extreme rates
//     it smears rather than resolving every partial. A phase vocoder would trade that for pre-echo on drums.
//   * Anchored mode protects the segments that contain a strong onset by holding them at r = 1. It does not solve
//     anchor pairs with their own sub-schedules, so an attack is kept near its place rather than nailed to it.
//   * Pitch is independent of the traversal rate: the grains advance at the pitch ratio while they are SPAWNED at
//     the planned rate, so no rate-induced transposition is added to the designed curve.
namespace rack
{
inline constexpr int debtSegments = 48;   // planner segments across one phrase
inline constexpr int debtBands = 6;       // the texture layer's resonant bands
inline constexpr int debtTrace = 64;      // points of the source-position curve, for the screen
inline constexpr int debtGrains = 6;

struct TimeDebtControls
{
    float borrow = .5f;    // 0 to 1; how much time is asked for, as a share of the feasible budget
    float pressure = .5f;  // 0 to 1; how strongly pitch and texture answer the debt
    float repay = .5f;     // 0 to 1; how concentrated the catch-up is inside its region
    float landing = .35f;  // 0 to 1; how much settling time at r = 1 is reserved before the boundary
    float mix = 1;
    int mode = 0;          // 0 Anchored, 1 Fluid
    int capture = 2;       // see captureNames(); 2 is one bar
    int recipe = 0;        // see recipeNames(): which way pitch moves with debt and with repayment
    int policy = 0;        // see policyNames(): Pour, Rush, Steps
    int seed = 1;
    bool lock = false;     // keep the accepted plan and stop replanning
    float texture = .5f;   // 0 to 1; how much of Pressure reaches the texture layer
};

// What the card's screen shows: a fixed-size snapshot the audio thread publishes, never its own memory.
struct TimeDebtPicture
{
    std::array<float, debtTrace> source {};  // s(t)/L against t/L -- the real schedule, not a decorative curve
    std::array<float, debtTrace> debt {};    // D(t)/L
    float repayFrom = 1;    // where the repayment region begins, 0 to 1
    float settleFrom = 1;   // where the reserved settling tail begins, 0 to 1
    float position = 0;     // where playback has reached, 0 to 1
    float cents = 0;        // the pitch offset in play
    float rate = 1;         // the traversal rate in play
    float peakDebt = 0;     // the plan's largest debt, as a share of the phrase
    bool learned = false, locked = false, active = false;
};

// The accepted schedule. Source positions are in samples from the start of the phrase.
struct TimeDebtPlan
{
    std::array<float, debtSegments + 1> source {};
    std::array<float, debtSegments> rate {};
    std::array<float, debtSegments> flux {};   // onset strength per segment, kept for the texture layer
    int length = 0;
    int repayAt = debtSegments, settleAt = debtSegments;
    float peakDebt = 0;
    bool valid = false;
};

class TimeDebt
{
public:
    // APPEND ONLY: a saved session stores the index.
    static juce::StringArray captureNames() { return { "1 Beat", "2 Beats", "1 Bar", "2 Bars" }; }
    static juce::StringArray modeNames() { return { "Anchored", "Fluid" }; }
    static juce::StringArray recipeNames() { return { "Tension", "Collapse", "Whiplash" }; }
    static juce::StringArray policyNames() { return { "Pour", "Rush", "Steps" }; }

    static constexpr float rateMin = .25f, rateMax = 4.0f;
    // The share of a phrase that may be owed at the peak. Not a knob: beyond this the catch-up has to be so fast
    // that the grain renderer stops sounding like the source, and a budget that cannot be spent well is not a
    // budget. Borrow asks for a fraction of this.
    static constexpr float debtCeiling = .4f;
    static constexpr double maxPhraseSeconds = 6.0;

    void prepare(double rate, TimeDebtControls controls)
    {
        sampleRate = juce::jmax(8000.0, rate);
        tempo = 120;
        beatsPerBar = 4;

        phraseCapacity = static_cast<int>(maxPhraseSeconds * sampleRate);
        for (auto& buffer : phrase)
            for (auto& channel : buffer)
                channel.assign(static_cast<size_t>(phraseCapacity) + 4, 0.0f);
        writing = 0;
        written = 0;
        playing = -1;
        playedLength = 0;
        learned = false;
        grains = {};
        newest = -1;
        output = 0;
        held = {};
        held.valid = false;
        live = {};
        live.valid = false;

        analysisStep = juce::jmax(1, static_cast<int>(sampleRate * .005));  // 5 ms analysis frames
        sinceAnalysis = 0;
        analysisLow = analysisHigh = 0;
        lowPole = static_cast<float>(1.0 - std::exp(-juce::MathConstants<double>::twoPi * 400.0 / sampleRate));
        highPole = static_cast<float>(1.0 - std::exp(-juce::MathConstants<double>::twoPi * 3000.0 / sampleRate));
        staging = {};
        stagedAt = 0;

        beats = 0;
        phraseIndex = 0;
        lastBeatsPerPhrase = beatsFor(controls.capture);

        for (auto& band : bands)
            band = {};
        tuneBands();
        shaped.fill(0.0f);
        centsNow = 0;
        rateNow = 1;

        initialise(borrow, sampleRate, juce::jlimit(0.0f, 1.0f, controls.borrow), .05);
        initialise(pressure, sampleRate, juce::jlimit(0.0f, 1.0f, controls.pressure), .05);
        initialise(repay, sampleRate, juce::jlimit(0.0f, 1.0f, controls.repay), .05);
        initialise(landing, sampleRate, juce::jlimit(0.0f, 1.0f, controls.landing), .05);
        initialise(texture, sampleRate, juce::jlimit(0.0f, 1.0f, controls.texture), .05);
        initialise(mix, sampleRate, juce::jlimit(0.0f, 1.0f, controls.mix), .02);
        // Zero until a phrase has been learned, so until then the card is its input exactly rather than a
        // factory phrase standing in for one it has not heard. Thirty milliseconds, which is what keeps the
        // moment the first plan lands from being a click.
        initialise(ready, sampleRate, 0.0f, .03);
        ready.setCurrentAndTargetValue(0.0f);
        setTargets(controls);
        publish();
    }

    void beginBlock(TimeDebtControls controls, const juce::AudioPlayHead* playHead)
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
            {
                const auto host = *ppq;
                // A seek throws away the phrase being captured but keeps the plan that is playing: that is what
                // the listener is hearing, and losing it on every loop would make the card unusable in a loop.
                if (std::abs(host - beats) > .25)
                {
                    restart();
                    beats = host;
                    phraseIndex = static_cast<int64_t>(std::floor(beats / juce::jmax(1.0e-6, lastBeatsPerPhrase)));
                }
                else
                    beats = host;
            }
        }
    }

    void setTargets(TimeDebtControls controls)
    {
        borrow.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.borrow));
        pressure.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.pressure));
        repay.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.repay));
        landing.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.landing));
        texture.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.texture));
        mix.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.mix));
        mode = juce::jlimit(0, 1, controls.mode);
        recipe = juce::jlimit(0, 2, controls.recipe);
        policy = juce::jlimit(0, 2, controls.policy);
        seed = static_cast<uint32_t>(juce::jlimit(1, 9999, controls.seed));
        locked = controls.lock;
        if (const auto wanted = beatsFor(controls.capture); wanted != lastBeatsPerPhrase)
        {
            // A capture length cannot reinterpret half-measured audio as if it had been taken at the new length.
            lastBeatsPerPhrase = wanted;
            restart();
            phraseIndex = static_cast<int64_t>(std::floor(beats / juce::jmax(1.0e-6, wanted)));
        }
    }

    int latencySamples() const { return 0; }
    bool hasLearned() const { return learned; }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto count = juce::jlimit(1, 2, channelCount);
        const auto borrowing = borrow.getNextValue();
        const auto pressing = pressure.getNextValue();
        const auto repaying = repay.getNextValue();
        const auto landingNow = landing.getNextValue();
        const auto texturing = texture.getNextValue();
        const auto blend = mix.getNextValue() * juce::jlimit(0.0f, 1.0f, wet);

        // ---- capture ------------------------------------------------------------------------------------
        const auto mono = .5f * (samples[0] + samples[static_cast<size_t>(count > 1 ? 1 : 0)]);
        if (written < phraseCapacity)
        {
            for (int c = 0; c < 2; ++c)
                phrase[static_cast<size_t>(writing)][static_cast<size_t>(c)][static_cast<size_t>(written)] =
                    samples[static_cast<size_t>(c < count ? c : 0)];
            stage(mono);
            ++written;
        }

        const auto step = lastBeatsPerPhrase > 0 ? tempo / 60.0 / sampleRate / lastBeatsPerPhrase : 0.0;
        beats += lastBeatsPerPhrase * step;
        const auto wantedIndex = static_cast<int64_t>(std::floor(beats / juce::jmax(1.0e-6, lastBeatsPerPhrase)));
        if (wantedIndex != phraseIndex)
        {
            phraseIndex = wantedIndex;
            commitPhrase(borrowing, repaying, landingNow);
        }

        // ---- playback -----------------------------------------------------------------------------------
        // Until a phrase has been learned -- and across the thirty milliseconds in which the first plan fades in
        // -- what the card plays is its own input. A card that answered with silence while it listened would
        // read as broken, and a card that jumped straight into the warp would click.
        std::array<float, 2> built { samples[0], samples[static_cast<size_t>(count > 1 ? 1 : 0)] };
        const auto gate = ready.getNextValue();
        if (playing >= 0 && held.valid && held.length > 1 && gate > 0.0f)
        {
            if (output >= held.length)
                output = 0;                                   // the phrase loops; the plan lands, so this joins
            const auto t = static_cast<float>(output);
            const auto position = t / static_cast<float>(held.length);
            const auto segment = juce::jlimit(0, debtSegments - 1,
                                              static_cast<int>(position * debtSegments));
            rateNow = held.rate[static_cast<size_t>(segment)];
            const auto readAt = sourceAt(t);
            const auto owed = t - readAt;                     // D(t), in samples

            // ---- the coupling, from one number ----------------------------------------------------------
            // Debt pressure against a fixed reference -- a quarter beat -- rather than against the remaining
            // duration, which vanishes at the end and would make the pressure explode exactly where the card is
            // supposed to be settling.
            const auto reference = juce::jmax(1.0f, static_cast<float>(.25 * 60.0 / juce::jmax(20.0, tempo) * sampleRate));
            const auto p = juce::jlimit(0.0f, 1.0f, owed / reference);
            const auto u = juce::jlimit(0.0f, 1.0f, (rateNow - 1.0f) / (rateMax - 1.0f));
            // Smooth, bounded curves. F is eased so a little debt is not already the whole bend; G is steeper,
            // because the catch-up is short and has to be heard inside it.
            const auto f = p * p * (3.0f - 2.0f * p);
            const auto g = std::sqrt(u);
            auto cents = 0.0f;
            switch (recipe)
            {
                case 1:  cents = -300.0f * f + 500.0f * g; break;   // Collapse: sinks as it hangs, returns on the rush
                case 2:  cents = 120.0f * f - 700.0f * g; break;    // Whiplash: a small bend up, a hard one down
                default: cents = 300.0f * f - 500.0f * g; break;    // Tension: rises with debt, releases downward
            }
            // Pressure scales it, and the reserved settling tail takes it back to zero before the boundary so the
            // pitch lands with the timing instead of being reset on the last sample.
            const auto settle = static_cast<float>(held.settleAt) / static_cast<float>(debtSegments);
            const auto fade = position <= settle
                            ? 1.0f
                            : juce::jlimit(0.0f, 1.0f, 1.0f - (position - settle) / juce::jmax(1.0e-4f, 1.0f - settle));
            const auto wanted = cents * pressing * fade * fade * (3.0f - 2.0f * fade);
            centsNow += (wanted - centsNow) * .0015f;
            const auto ratio = std::exp2(juce::jlimit(-1200.0f, 1200.0f, centsNow) / 1200.0f);

            auto rendered = renderGrains(readAt, ratio);
            // ---- texture, driven by the same p and u ----------------------------------------------------
            if (texturing > 0 && pressing > 0)
                shade(rendered, p, u, texturing * pressing, position);
            for (int c = 0; c < 2; ++c)
            {
                const auto cs = static_cast<size_t>(c);
                built[cs] += (rendered[cs] - built[cs]) * gate;
            }
            ++output;
        }

        for (int c = 0; c < count; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            const auto input = samples[cs];
            const auto result = input + (built[cs] - input) * blend;
            samples[cs] = std::isfinite(result) ? result : input;
        }

        if (--publishIn <= 0)
            publish();
    }

    TimeDebtPicture picture() const
    {
        TimeDebtPicture result;
        for (size_t i = 0; i < result.source.size(); ++i)
        {
            result.source[i] = shownSource[i].load(std::memory_order_relaxed);
            result.debt[i] = shownDebt[i].load(std::memory_order_relaxed);
        }
        result.repayFrom = shownRepayFrom.load(std::memory_order_relaxed);
        result.settleFrom = shownSettleFrom.load(std::memory_order_relaxed);
        result.position = shownPosition.load(std::memory_order_relaxed);
        result.cents = shownCents.load(std::memory_order_relaxed);
        result.rate = shownRate.load(std::memory_order_relaxed);
        result.peakDebt = shownPeak.load(std::memory_order_relaxed);
        result.learned = learned;
        result.locked = locked;
        result.active = true;
        return result;
    }

    // The plan in play, for the tests: the timing invariant is the card, so it is worth asserting directly.
    const TimeDebtPlan& currentPlan() const { return held; }

    // The planner on its own, so an analytic fixture can be put through it without any audio. Public and static
    // because the landing guarantee is a property of this function and nothing else.
    //
    // `stretch` is how willing each segment is to be slowed (tonal, sustained, loud bodies), `squeeze` how
    // willing it is to be compressed (quiet transitions), and `flux` the onset strength, which Anchored mode
    // uses to protect attacks. All three are arbitrary non-negative weights; only their shape matters.
    static void solve(TimeDebtPlan& out, int length, const std::array<float, debtSegments>& stretch,
                      const std::array<float, debtSegments>& squeeze, const std::array<float, debtSegments>& flux,
                      float borrow, float repay, float landing, int policy, int mode, uint32_t seed)
    {
        out = {};
        out.flux = flux;
        out.length = length;
        if (length < debtSegments * 8)
            return;

        const auto settleAt = juce::jlimit(debtSegments / 2 + 1, debtSegments - 1,
                                           debtSegments - juce::jmax(1, static_cast<int>(std::lround(
                                               debtSegments * (.04f + .20f * juce::jlimit(0.0f, 1.0f, landing))))));
        const auto repayAt = juce::jlimit(1, settleAt - 1, settleAt / 2);
        out.settleAt = settleAt;
        out.repayAt = repayAt;

        // Attacks that Anchored mode protects: the strongest few onsets are held at r = 1 so they keep their place
        // in the phrase. A protection window with no smooth edge is a step in the rate, so the neighbours are
        // only half protected.
        std::array<float, debtSegments> freedom {};
        freedom.fill(1.0f);
        if (mode == 0)
        {
            auto strongest = 0.0f;
            for (const auto v : flux)
                strongest = juce::jmax(strongest, v);
            if (strongest > 0)
                for (int i = 0; i < debtSegments; ++i)
                {
                    const auto share = flux[static_cast<size_t>(i)] / strongest;
                    if (share < .5f)
                        continue;
                    const auto bite = juce::jlimit(0.0f, 1.0f, (share - .5f) * 2.0f);
                    freedom[static_cast<size_t>(i)] = juce::jmin(freedom[static_cast<size_t>(i)], 1.0f - bite);
                    if (i > 0)
                        freedom[static_cast<size_t>(i - 1)] = juce::jmin(freedom[static_cast<size_t>(i - 1)], 1.0f - .5f * bite);
                    if (i + 1 < debtSegments)
                        freedom[static_cast<size_t>(i + 1)] = juce::jmin(freedom[static_cast<size_t>(i + 1)], 1.0f - .5f * bite);
                }
        }

        // ---- the two shapes, smoothed BEFORE anything is solved ---------------------------------------
        std::array<float, debtSegments> slow {}, fast {};
        for (int i = 0; i < repayAt; ++i)
            slow[static_cast<size_t>(i)] = juce::jmax(0.0f, stretch[static_cast<size_t>(i)]) * freedom[static_cast<size_t>(i)];

        const auto room = settleAt - repayAt;
        const auto placing = juce::jlimit(0.0f, 1.0f, repay);
        auto best = repayAt;
        auto bestWeight = -1.0f;
        for (int i = repayAt; i < settleAt; ++i)
            if (const auto w = squeeze[static_cast<size_t>(i)]; w > bestWeight)
            {
                bestWeight = w;
                best = i;
            }
        auto state = seed * 2654435761u + 17u;
        for (int i = repayAt; i < settleAt; ++i)
        {
            const auto where = static_cast<float>(i - repayAt) / juce::jmax(1.0f, static_cast<float>(room - 1));
            auto shape = 1.0f;
            if (policy == 1)
            {
                // Rush: one short region. Its placement is seeded among the eligible spots, its width is Repay.
                const auto centre = juce::jlimit(0.0f, 1.0f,
                                                 static_cast<float>(best - repayAt) / juce::jmax(1.0f, static_cast<float>(room - 1))
                                                     + .2f * (static_cast<float>(nextRandom(state) % 1000u) / 1000.0f - .5f));
                const auto width = .40f - .30f * placing;
                const auto d = (where - centre) / juce::jmax(.03f, width);
                shape = std::exp(-d * d);
            }
            else if (policy == 2)
            {
                // Steps: three bounded bursts rather than one slope.
                shape = 0.0f;
                for (int k = 0; k < 3; ++k)
                {
                    const auto centre = (k + .5f) / 3.0f;
                    const auto d = (where - centre) / juce::jmax(.03f, .16f - .10f * placing);
                    shape = juce::jmax(shape, std::exp(-d * d));
                }
            }
            else
            {
                // Pour: a smooth continuous catch-up, leaning later the higher Repay is.
                shape = juce::jlimit(.15f, 1.0f, 1.0f - placing + 2.0f * placing * where);
            }
            fast[static_cast<size_t>(i)] = (juce::jmax(0.0f, squeeze[static_cast<size_t>(i)]) * .65f + .35f)
                                         * shape * freedom[static_cast<size_t>(i)];
        }

        smooth(slow);
        smooth(fast);
        // Smoothing bleeds a shape one segment past its own region -- including into the reserved settling tail,
        // which then ran at 1.19 instead of 1. Masking AFTER the smooth keeps the two regions disjoint and the
        // tail at unity, and it does not put a step back at the inner edge, because what the smooth left there
        // is already tapered. The scalars are solved after this, so the integral is still exact.
        for (int i = repayAt; i < debtSegments; ++i)
            slow[static_cast<size_t>(i)] = 0.0f;
        for (int i = 0; i < repayAt; ++i)
            fast[static_cast<size_t>(i)] = 0.0f;
        for (int i = settleAt; i < debtSegments; ++i)
            fast[static_cast<size_t>(i)] = 0.0f;
        normalise(slow);
        normalise(fast);
        // A floor inside the repayment region, so the capacity can never be zero and a requested borrow can
        // always be repaid somewhere rather than silently reduced to nothing.
        for (int i = repayAt; i < settleAt; ++i)
            fast[static_cast<size_t>(i)] = juce::jmax(fast[static_cast<size_t>(i)], .08f);

        auto S = 0.0f, F = 0.0f, slowPeak = 0.0f, fastPeak = 0.0f;
        for (int i = 0; i < debtSegments; ++i)
        {
            S += slow[static_cast<size_t>(i)];
            F += fast[static_cast<size_t>(i)];
            slowPeak = juce::jmax(slowPeak, slow[static_cast<size_t>(i)]);
            fastPeak = juce::jmax(fastPeak, fast[static_cast<size_t>(i)]);
        }
        if (S <= 0 || F <= 0 || slowPeak <= 0 || fastPeak <= 0)
        {
            // Nothing in this phrase is worth slowing, or there is nowhere to pay it back. The plan is the
            // identity, which is the right answer and not a failure.
            for (int i = 0; i <= debtSegments; ++i)
                out.source[static_cast<size_t>(i)] = static_cast<float>(length) * static_cast<float>(i) / debtSegments;
            out.rate.fill(1.0f);
            out.valid = true;
            return;
        }

        // ---- the closed-form solve ----------------------------------------------------------------------
        // r[i] = 1 - m*slow[i] + a*fast[i] on disjoint supports, and the segments are of equal output length, so
        // sum(r) = segments  <=>  m*S = a*F. One scalar is set by the requested debt; the other follows.
        const auto perSegment = static_cast<float>(length) / debtSegments;
        const auto wantedDebt = juce::jlimit(0.0f, 1.0f, borrow) * debtCeiling * static_cast<float>(length);
        auto m = wantedDebt / juce::jmax(1.0e-6f, S * perSegment);
        // Rate bounds. Borrowing cannot take a segment below rateMin, and the repayment it forces cannot take one
        // above rateMax -- and that second bound is what "never borrow what cannot be repaid" means here, applied
        // before the plan is committed rather than patched afterwards.
        m = juce::jmin(m, (1.0f - rateMin) / slowPeak);
        m = juce::jmin(m, (rateMax - 1.0f) * F / juce::jmax(1.0e-6f, S * fastPeak));
        m = juce::jmax(0.0f, m);
        const auto a = m * S / F;

        out.source[0] = 0;
        auto owed = 0.0f;
        for (int i = 0; i < debtSegments; ++i)
        {
            const auto r = juce::jlimit(rateMin, rateMax,
                                        1.0f - m * slow[static_cast<size_t>(i)] + a * fast[static_cast<size_t>(i)]);
            out.rate[static_cast<size_t>(i)] = r;
            out.source[static_cast<size_t>(i + 1)] = out.source[static_cast<size_t>(i)] + r * perSegment;
            owed = static_cast<float>(i + 1) * perSegment - out.source[static_cast<size_t>(i + 1)];
            out.peakDebt = juce::jmax(out.peakDebt, owed);
        }
        // The endpoint is exact by construction; this only removes the float rounding of forty-eight additions,
        // and it is a uniform rescale of the whole curve rather than a jump at the end. The rates are recomputed
        // from the rescaled curve so the two can never disagree.
        if (const auto reached = out.source[debtSegments]; reached > 0)
        {
            const auto correction = static_cast<float>(length) / reached;
            for (auto& value : out.source)
                value *= correction;
            for (int i = 0; i < debtSegments; ++i)
                out.rate[static_cast<size_t>(i)] = (out.source[static_cast<size_t>(i + 1)]
                                                    - out.source[static_cast<size_t>(i)]) / perSegment;
        }
        out.peakDebt = 0;
        for (int i = 1; i <= debtSegments; ++i)
            out.peakDebt = juce::jmax(out.peakDebt, static_cast<float>(i) * perSegment
                                                        - out.source[static_cast<size_t>(i)]);
        out.valid = true;
    }

    // Where the source is at output sample `t` inside the phrase, by linear interpolation of the plan's own
    // boundaries. Monotone because the rates are positive, so a read never runs backwards.
    float sourceAt(float t) const
    {
        if (! held.valid || held.length <= 0)
            return t;
        const auto u = juce::jlimit(0.0f, static_cast<float>(debtSegments),
                                    t / static_cast<float>(held.length) * debtSegments);
        const auto i = juce::jlimit(0, debtSegments - 1, static_cast<int>(u));
        const auto frac = u - static_cast<float>(i);
        return held.source[static_cast<size_t>(i)]
             + (held.source[static_cast<size_t>(i + 1)] - held.source[static_cast<size_t>(i)]) * frac;
    }

private:
    struct Grain
    {
        double start = 0, age = 0;
        int length = 0, fadeIn = 0, fadeOut = 0;
        bool active = false;
    };
    struct Band
    {
        float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        void clear() { x1 = x2 = y1 = y2 = 0; }
    };
    struct Coefficients { float b = 0, a1 = 0, a2 = 0; };

    static uint32_t nextRandom(uint32_t& state)
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }

    static void smooth(std::array<float, debtSegments>& values)
    {
        auto copy = values;
        for (int i = 0; i < debtSegments; ++i)
        {
            const auto before = copy[static_cast<size_t>(juce::jmax(0, i - 1))];
            const auto after = copy[static_cast<size_t>(juce::jmin(debtSegments - 1, i + 1))];
            values[static_cast<size_t>(i)] = .5f * copy[static_cast<size_t>(i)] + .25f * (before + after);
        }
    }

    static void normalise(std::array<float, debtSegments>& values)
    {
        auto peak = 0.0f;
        for (const auto v : values)
            peak = juce::jmax(peak, v);
        if (peak <= 0)
            return;
        for (auto& v : values)
            v /= peak;
    }

    double beatsFor(int capture) const
    {
        switch (juce::jlimit(0, 3, capture))
        {
            case 0:  return 1.0;
            case 1:  return 2.0;
            case 3:  return 2.0 * beatsPerBar;
            default: return beatsPerBar;
        }
    }

    void restart()
    {
        written = 0;
        staging = {};
        stagedAt = 0;
        analysisLow = analysisHigh = 0;
        sinceAnalysis = 0;
    }

    // One analysis frame every five milliseconds, folded into the segment it lands in. Two one-poles stand in for
    // a spectrum: the card needs to know how loud a moment is, how bright it is, and how suddenly it changed, and
    // that is enough for all three without an FFT in the capture path.
    void stage(float mono)
    {
        analysisLow += (std::abs(mono) - analysisLow) * lowPole;
        analysisHigh += (std::abs(mono) - analysisHigh) * highPole;
        if (++sinceAnalysis < analysisStep)
            return;
        sinceAnalysis = 0;
        const auto length = juce::jmax(1, written);
        const auto segment = juce::jlimit(0, debtSegments - 1,
                                          static_cast<int>(static_cast<double>(written) * debtSegments / juce::jmax(1, plannedLength())));
        auto& slot = staging[static_cast<size_t>(segment)];
        slot.frames += 1;
        slot.energy += analysisLow;
        // Flux: how much louder this frame is than the smoothed level, which is an onset and nothing else.
        slot.flux += juce::jmax(0.0f, analysisHigh - analysisLow);
        // Steadiness: a body holds its level, a transition does not.
        slot.wobble += std::abs(analysisHigh - lastHigh);
        lastHigh = analysisHigh;
        juce::ignoreUnused(length);
    }

    int plannedLength() const
    {
        const auto wanted = static_cast<int>(std::lround(lastBeatsPerPhrase * 60.0 / juce::jmax(20.0, tempo) * sampleRate));
        return juce::jlimit(debtSegments * 8, phraseCapacity, wanted);
    }

    void commitPhrase(float borrowing, float repaying, float landingNow)
    {
        const auto length = juce::jmin(written, phraseCapacity);
        if (length >= debtSegments * 8)
        {
            // Weights from the staged analysis. A segment is worth SLOWING where it is loud and steady -- a vowel,
            // a body, a held note -- and worth COMPRESSING where it is quiet and unsteady, which is a transition.
            std::array<float, debtSegments> stretch {}, squeeze {}, flux {};
            auto loudest = 0.0f;
            for (const auto& slot : staging)
                loudest = juce::jmax(loudest, slot.frames > 0 ? slot.energy / static_cast<float>(slot.frames) : 0.0f);
            for (int i = 0; i < debtSegments; ++i)
            {
                const auto& slot = staging[static_cast<size_t>(i)];
                const auto frames = juce::jmax(1.0f, static_cast<float>(slot.frames));
                const auto loud = loudest > 0 ? juce::jlimit(0.0f, 1.0f, (slot.energy / frames) / loudest) : 0.0f;
                const auto steady = 1.0f / (1.0f + 12.0f * slot.wobble / frames / juce::jmax(1.0e-6f, loudest));
                stretch[static_cast<size_t>(i)] = loud * steady;
                squeeze[static_cast<size_t>(i)] = juce::jlimit(0.0f, 1.0f, 1.0f - loud) * .75f + .25f;
                flux[static_cast<size_t>(i)] = slot.flux / frames;
            }

            if (! locked || ! held.valid)
            {
                solve(live, length, stretch, squeeze, flux, borrowing, repaying, landingNow, policy, mode, seed);
                if (live.valid)
                {
                    held = live;
                    playing = writing;
                    playedLength = length;
                    learned = true;
                    ready.setTargetValue(1.0f);
                }
            }
            else
            {
                // Locked: the schedule stays, but it plays the phrase that just arrived. A locked plan whose
                // length no longer matches is rescaled rather than thrown away, so a tempo nudge does not
                // silently unlock the card.
                const auto was = juce::jmax(1, held.length);
                if (length != was)
                {
                    const auto scale = static_cast<float>(length) / static_cast<float>(was);
                    for (auto& value : held.source)
                        value *= scale;
                    held.peakDebt *= scale;
                    held.length = length;
                }
                playing = writing;
                playedLength = length;
            }
        }

        writing = 1 - writing;
        restart();
        output = 0;
        grains = {};
        newest = -1;
    }

    float sample(int buffer, int channel, double at) const
    {
        if (buffer < 0)
            return 0.0f;
        const auto& data = phrase[static_cast<size_t>(buffer)][static_cast<size_t>(channel)];
        const auto top = juce::jmax(0, playedLength - 2);
        // Guarded padding: a fractional read never dereferences past the phrase, and the two samples past the end
        // are the zeros the buffer was given room for.
        const auto position = juce::jlimit(0.0, static_cast<double>(top), at);
        const auto i = static_cast<size_t>(position);
        const auto frac = static_cast<float>(position - static_cast<double>(i));
        return data[i] + (data[i + 1] - data[i]) * frac;
    }

    float monoAt(int buffer, double at) const { return sample(buffer, 0, at) + sample(buffer, 1, at); }

    int grainLength() const { return juce::jmax(64, static_cast<int>(sampleRate * .055)); }

    // Waveform alignment, the same idea Taffy uses: start the next grain where its recent past best matches what
    // the outgoing grain is playing, so consecutive grains join in phase instead of beating against each other.
    double align(double target, const Grain& outgoing, int fade) const
    {
        const auto continuation = outgoing.start + outgoing.age;
        const auto range = juce::jmax(8.0, grainLength() * .35);
        const auto low = juce::jmax(0.0, target - range);
        const auto high = juce::jmin(static_cast<double>(juce::jmax(0, playedLength - 4)), target + range);
        if (high <= low)
            return juce::jlimit(0.0, static_cast<double>(juce::jmax(0, playedLength - 4)), target);
        const auto window = juce::jlimit(32, 512, fade);
        const auto pointStep = juce::jmax(1, window / 32);
        const auto candidateStep = juce::jmax(1.0, (high - low) / 48.0);
        auto best = target;
        auto bestScore = -2.0f;
        for (auto s = low; s <= high; s += candidateStep)
        {
            float cross = 0, energyA = 0, energyB = 0;
            for (int k = 1; k <= window; k += pointStep)
            {
                const auto a = monoAt(playing, continuation - k);
                const auto b = monoAt(playing, s - k);
                cross += a * b;
                energyA += a * a;
                energyB += b * b;
            }
            if (const auto score = cross / std::sqrt(energyA * energyB + 1.0e-12f); score > bestScore)
            {
                bestScore = score;
                best = s;
            }
        }
        return best;
    }

    void spawn(double at, int fadeIn)
    {
        const auto length = grainLength();
        const auto fadeOut = juce::jlimit(1, length / 2, length / 2);
        auto start = at;
        if (newest >= 0 && grains[static_cast<size_t>(newest)].active)
            start = align(at, grains[static_cast<size_t>(newest)], fadeOut);
        for (size_t i = 0; i < grains.size(); ++i)
            if (! grains[i].active)
            {
                grains[i] = { start, 0.0, juce::jmax(length, fadeIn + fadeOut + 1), fadeIn, fadeOut, true };
                newest = static_cast<int>(i);
                return;
            }
    }

    // The grains advance at the PITCH ratio and are spawned at the planned read position, which is what keeps the
    // two independent: a rate change moves where the next grain comes from, never how fast a grain is read.
    std::array<float, 2> renderGrains(float readAt, float ratio)
    {
        if (newest < 0 || ! grains[static_cast<size_t>(newest)].active)
            spawn(readAt, 0);
        else if (const auto& last = grains[static_cast<size_t>(newest)];
                 last.age >= static_cast<double>(last.length - last.fadeOut))
            spawn(readAt, last.fadeOut);

        std::array<float, 2> sum {};
        for (auto& grain : grains)
        {
            if (! grain.active)
                continue;
            auto gain = 1.0f;
            if (grain.age < static_cast<double>(grain.fadeIn))
                gain = static_cast<float>(grain.age / juce::jmax(1.0, static_cast<double>(grain.fadeIn)));
            if (const auto left = static_cast<double>(grain.length) - grain.age;
                left <= static_cast<double>(grain.fadeOut))
                gain = juce::jmin(gain, static_cast<float>(juce::jmax(0.0, left)
                                                           / juce::jmax(1.0, static_cast<double>(grain.fadeOut))));
            gain = std::sin(gain * juce::MathConstants<float>::halfPi);   // equal power, so the overlap holds level
            const auto at = grain.start + grain.age;
            sum[0] += gain * sample(playing, 0, at);
            sum[1] += gain * sample(playing, 1, at);
            grain.age += ratio;
            if (grain.age >= static_cast<double>(grain.length))
                grain.active = false;
        }
        return sum;
    }

    void tuneBands()
    {
        for (int b = 0; b < debtBands; ++b)
        {
            const auto hertz = juce::jmin(160.0 * std::pow(6500.0 / 160.0, static_cast<double>(b) / (debtBands - 1)),
                                          sampleRate * .45);
            const auto w = juce::MathConstants<double>::twoPi * hertz / sampleRate;
            const auto q = 2.6;
            const auto alpha = std::sin(w) / (2.0 * q);
            const auto a0 = 1.0 + alpha;
            coefficients[static_cast<size_t>(b)].b = static_cast<float>(alpha / a0);
            coefficients[static_cast<size_t>(b)].a1 = static_cast<float>(-2.0 * std::cos(w) / a0);
            coefficients[static_cast<size_t>(b)].a2 = static_cast<float>((1.0 - alpha) / a0);
        }
    }

    // The texture layer. Six resonant bands, their emphasis derived from the phrase's own shape, concentrated as
    // the debt grows and released as it is repaid. Bounded gains, no infinite Q, and it is a support layer: the
    // time and pitch gesture is the card, and this is what makes the hang sound like a hang.
    void shade(std::array<float, 2>& frame, float p, float u, float depth, float position)
    {
        const auto segment = juce::jlimit(0, debtSegments - 1, static_cast<int>(position * debtSegments));
        const auto onset = held.flux[static_cast<size_t>(segment)];
        auto strongest = 1.0e-6f;
        for (const auto v : held.flux)
            strongest = juce::jmax(strongest, v);
        // Where the emphasis sits: a bright, transient moment pushes it up the bank, a dull sustained one down,
        // so the concentration follows the source rather than a fixed curve.
        const auto centre = juce::jlimit(0.0f, 1.0f, .25f + .6f * onset / strongest);
        // Buildup concentrates; repayment releases, and lets the attacks back through.
        const auto concentration = juce::jlimit(0.0f, 1.0f, p * (1.0f - .8f * u));
        for (int c = 0; c < 2; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            const auto input = frame[cs];
            auto rung = 0.0f;
            for (int b = 0; b < debtBands; ++b)
                for (int lane = 0; lane < 1; ++lane)
                {
                    auto& band = bands[cs][static_cast<size_t>(b)];
                    const auto& k = coefficients[static_cast<size_t>(b)];
                    const auto out = k.b * (input - band.x2) - k.a1 * band.y1 - k.a2 * band.y2;
                    band.x2 = band.x1;
                    band.x1 = input;
                    band.y2 = band.y1;
                    band.y1 = out;
                    const auto where = static_cast<float>(b) / (debtBands - 1);
                    const auto d = (where - centre) / .34f;
                    rung += out * std::exp(-d * d);
                    juce::ignoreUnused(lane);
                }
            // Held to the level it was given, so the layer is a colour and never a volume change: six bands at
            // this Q keep a predictable share of a broadband input, which the constant below is measured against
            // and the clamp bounds for everything else.
            const auto coloured = juce::jlimit(-4.0f, 4.0f, rung * 1.35f);
            frame[cs] = input + (coloured - input) * depth * concentration;
        }
    }

    void publish()
    {
        publishIn = static_cast<int>(sampleRate / 60.0);
        const auto length = juce::jmax(1.0f, static_cast<float>(held.length));
        for (size_t i = 0; i < shownSource.size(); ++i)
        {
            const auto where = static_cast<float>(i) / static_cast<float>(debtTrace - 1);
            const auto t = where * length;
            const auto s = held.valid ? sourceAt(t) : t;
            shownSource[i].store(s / length, std::memory_order_relaxed);
            shownDebt[i].store((t - s) / length, std::memory_order_relaxed);
        }
        shownRepayFrom.store(static_cast<float>(held.repayAt) / debtSegments, std::memory_order_relaxed);
        shownSettleFrom.store(static_cast<float>(held.settleAt) / debtSegments, std::memory_order_relaxed);
        shownPosition.store(held.length > 0 ? static_cast<float>(output) / static_cast<float>(held.length) : 0.0f,
                            std::memory_order_relaxed);
        shownCents.store(centsNow, std::memory_order_relaxed);
        shownRate.store(rateNow, std::memory_order_relaxed);
        shownPeak.store(held.length > 0 ? held.peakDebt / static_cast<float>(held.length) : 0.0f,
                        std::memory_order_relaxed);
    }

    struct Staged
    {
        int frames = 0;
        float energy = 0, flux = 0, wobble = 0;
    };

    double sampleRate = 48000, tempo = 120, beatsPerBar = 4, beats = 0, lastBeatsPerPhrase = 4;
    int64_t phraseIndex = 0;
    int phraseCapacity = 0, writing = 0, written = 0, playing = -1, playedLength = 0, output = 0;
    int analysisStep = 240, sinceAnalysis = 0, publishIn = 1;
    int mode = 0, recipe = 0, policy = 0;
    uint32_t seed = 1;
    bool learned = false, locked = false;
    float analysisLow = 0, analysisHigh = 0, lastHigh = 0, lowPole = .1f, highPole = .5f;
    float centsNow = 0, rateNow = 1;
    // Two phrase buffers, written and read alternately, so a completed phrase becomes the source without a
    // kilobyte being copied on the audio thread.
    std::array<std::array<std::vector<float>, 2>, 2> phrase {};
    std::array<Staged, debtSegments> staging {};
    int stagedAt = 0;
    TimeDebtPlan held {}, live {};
    std::array<Grain, debtGrains> grains {};
    int newest = -1;
    std::array<std::array<Band, debtBands>, 2> bands {};
    std::array<Coefficients, debtBands> coefficients {};
    std::array<float, debtBands> shaped {};
    juce::SmoothedValue<float> borrow, pressure, repay, landing, texture, mix, ready;
    std::array<std::atomic<float>, debtTrace> shownSource {}, shownDebt {};
    std::atomic<float> shownRepayFrom { 1.0f }, shownSettleFrom { 1.0f }, shownPosition { 0.0f };
    std::atomic<float> shownCents { 0.0f }, shownRate { 1.0f }, shownPeak { 0.0f };
};
}
