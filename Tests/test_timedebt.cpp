// TIME DEBT. The card is a timing promise, so the tests are about the timing first and the sound second.
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "TimeDebt.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <iomanip>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
using Signal = std::vector<float>;
constexpr double rate = 48000;
constexpr double tau = 6.283185307179586;

void check(bool condition, const std::string& message)
{
    if (! condition)
        throw std::runtime_error(message);
}

double rmsOf(const Signal& x, size_t from, size_t count)
{
    auto total = 0.0;
    for (size_t i = from; i < from + count && i < x.size(); ++i)
        total += static_cast<double>(x[i]) * x[i];
    return std::sqrt(total / static_cast<double>(count));
}

double magnitudeAt(const Signal& x, size_t from, size_t count, double hz)
{
    std::complex<double> sum;
    for (size_t i = 0; i < count && from + i < x.size(); ++i)
        sum += static_cast<double>(x[from + i]) * std::polar(1.0, -tau * hz * static_cast<double>(i) / rate);
    return std::abs(sum);
}

// A two-bar phrase with a plain event structure: a plucked tone on the beat, a sustained body in the middle, and
// quiet transitions in between -- so there is something worth borrowing and somewhere to pay it back.
Signal phrase(double seconds, unsigned seed = 3)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> hiss(-1.0f, 1.0f);
    Signal x(static_cast<size_t>(rate * seconds), 0.0f);
    const auto beat = static_cast<size_t>(rate * seconds / 8);
    for (int b = 0; b < 8; ++b)
    {
        const auto at = static_cast<size_t>(b) * beat;
        const auto hertz = 160.0 * std::pow(2.0, (b % 4) / 12.0);
        const auto hold = b == 3 || b == 4 ? beat : beat / 3;   // a long body in the middle of the phrase
        for (size_t i = 0; i < hold && at + i < x.size(); ++i)
        {
            const auto t = static_cast<double>(i) / rate;
            const auto fade = std::min(1.0, i / (rate * .004)) * std::exp(-2.5 * i / static_cast<double>(hold));
            auto v = 0.0;
            for (int h = 1; h <= 6; ++h)
                v += std::sin(tau * hertz * h * t) / h;
            x[at + i] += static_cast<float>(.4 * fade * (v + .04 * hiss(random)));
        }
    }
    return x;
}

Signal throughCard(rack::TimeDebtControls controls, const Signal& x, rack::TimeDebt* keep = nullptr, int block = 240)
{
    auto owned = std::unique_ptr<rack::TimeDebt>(keep == nullptr ? new rack::TimeDebt : nullptr);
    auto& card = keep != nullptr ? *keep : *owned;
    if (keep == nullptr)
        card.prepare(rate, controls);
    card.beginBlock(controls, nullptr);
    Signal y(x.size());
    for (size_t i = 0; i < x.size(); ++i)
    {
        if (block > 0 && i % static_cast<size_t>(block) == 0)
            card.beginBlock(controls, nullptr);
        std::array<float, 2> frame { x[i], x[i] };
        card.process(frame, 2, 1.0f);
        y[i] = frame[0];
    }
    return y;
}

// ---- the timing invariant ------------------------------------------------------------------------------------

// TD-01. Every plan the solver will accept lands, stays inside its rate bounds, and never runs ahead of its own
// schedule. This is the card: if it does not hold there is nothing else worth measuring.
void everyPlanLands()
{
    constexpr int length = 48000 * 4;
    const auto perSegment = static_cast<float>(length) / rack::debtSegments;
    std::mt19937 random(11);
    std::uniform_real_distribution<float> weight(0.0f, 1.0f);

    auto worstLanding = 0.0, worstDebt = 0.0, lowestRate = 9.0, highestRate = 0.0;
    auto plans = 0;
    for (int trial = 0; trial < 240; ++trial)
    {
        std::array<float, rack::debtSegments> stretch {}, squeeze {}, flux {};
        for (int i = 0; i < rack::debtSegments; ++i)
        {
            // Every shape the analysis could hand it, including the degenerate ones: all zero, one spike, flat.
            stretch[static_cast<size_t>(i)] = trial % 4 == 0 ? 0.0f
                                            : trial % 4 == 1 ? (i == trial % rack::debtSegments ? 1.0f : 0.0f)
                                            : trial % 4 == 2 ? 1.0f
                                                             : weight(random);
            squeeze[static_cast<size_t>(i)] = trial % 5 == 0 ? 0.0f : weight(random);
            flux[static_cast<size_t>(i)] = weight(random);
        }
        for (const float borrow : { 0.0f, .25f, .5f, .75f, 1.0f })
            for (const float repay : { 0.0f, .5f, 1.0f })
                for (const float landing : { 0.0f, .5f, 1.0f })
                    for (int policy = 0; policy < 3; ++policy)
                        for (int mode = 0; mode < 2; ++mode)
                        {
                            rack::TimeDebtPlan plan;
                            rack::TimeDebt::solve(plan, length, stretch, squeeze, flux, borrow, repay, landing,
                                                  policy, mode, static_cast<uint32_t>(trial + 1));
                            check(plan.valid, "the solver rejected a plan it should have accepted");
                            ++plans;

                            // s(0) = 0 and s(L) = L, to a hair.
                            check(std::abs(plan.source.front()) < .01f,
                                  "a plan did not start at the start of its source: "
                                      + std::to_string(plan.source.front()));
                            const auto landed = std::abs(static_cast<double>(plan.source.back()) - length);
                            worstLanding = std::max(worstLanding, landed);
                            check(landed < 1.0, "a plan did not land: it finished "
                                                    + std::to_string(landed) + " samples from the boundary");

                            auto owed = 0.0;
                            for (int i = 0; i < rack::debtSegments; ++i)
                            {
                                const auto r = plan.rate[static_cast<size_t>(i)];
                                check(std::isfinite(r), "a plan had a rate that was not a number");
                                lowestRate = std::min(lowestRate, static_cast<double>(r));
                                highestRate = std::max(highestRate, static_cast<double>(r));
                                check(r >= rack::TimeDebt::rateMin - 1.0e-3f
                                          && r <= rack::TimeDebt::rateMax + 1.0e-3f,
                                      "a plan broke its rate bounds: " + std::to_string(r));
                                // The source only ever moves forward, so no read runs backwards.
                                check(plan.source[static_cast<size_t>(i + 1)] > plan.source[static_cast<size_t>(i)] - 1.0e-3f,
                                      "a plan's source position went backwards");
                                owed = static_cast<double>(i + 1) * perSegment
                                     - static_cast<double>(plan.source[static_cast<size_t>(i + 1)]);
                                // Ordinary borrow-and-repay mode: never ahead of the schedule.
                                check(owed > -1.0, "a plan ran ahead of its own schedule by "
                                                       + std::to_string(-owed) + " samples");
                                worstDebt = std::max(worstDebt, owed / length);
                            }
                            check(std::abs(owed) < 1.0, "a plan ended owing " + std::to_string(owed) + " samples");
                            check(plan.peakDebt <= rack::TimeDebt::debtCeiling * length + 1.0f,
                                  "a plan borrowed more than the ceiling: " + std::to_string(plan.peakDebt));
                        }
    }
    std::cout << "  time debt: " << plans << " plans, worst landing error " << worstLanding
              << " samples, deepest debt " << worstDebt * 100.0 << "% of the phrase, rates "
              << lowestRate << " to " << highestRate << "\n";
    check(worstDebt > .25, "no plan in the sweep borrowed anything worth hearing: deepest was "
                               + std::to_string(worstDebt));
    check(lowestRate < .9 && highestRate > 1.6,
          "the sweep never produced a real slow-down and catch-up: rates ran "
              + std::to_string(lowestRate) + " to " + std::to_string(highestRate));
}

// TD-02. An analytic fixture: hand the solver a shape it cannot misread and check the map it builds is the one the
// arithmetic says it should be. Borrowing lives in the first half and repayment in the second, by construction, so
// a flat stretch weight and a flat squeeze weight must give a flat slow region and a flat fast region.
void thePlanIsTheArithmetic()
{
    constexpr int length = 48000 * 2;
    const auto perSegment = static_cast<float>(length) / rack::debtSegments;
    std::array<float, rack::debtSegments> flat {}, zero {};
    flat.fill(1.0f);
    rack::TimeDebtPlan plan;
    // Fluid mode and Pour, so nothing is protected and the repayment is the smooth family: the cleanest fixture.
    rack::TimeDebt::solve(plan, length, flat, flat, zero, 1.0f, 0.0f, 0.0f, 0, 1, 1);
    check(plan.valid, "the analytic fixture was rejected");

    auto borrowed = 0.0, repaid = 0.0;
    for (int i = 0; i < rack::debtSegments; ++i)
    {
        const auto r = plan.rate[static_cast<size_t>(i)];
        if (i < plan.repayAt)
        {
            check(r < 1.0f, "the borrow region did not slow down: segment " + std::to_string(i) + " ran at "
                                + std::to_string(r));
            borrowed += (1.0 - r) * perSegment;
        }
        else if (i < plan.settleAt)
        {
            check(r > 1.0f, "the repayment region did not speed up: segment " + std::to_string(i) + " ran at "
                                + std::to_string(r));
            repaid += (r - 1.0) * perSegment;
        }
        else
            check(std::abs(r - 1.0f) < .01f, "the reserved settling tail did not run at one: "
                                                 + std::to_string(r));
    }
    std::cout << "  time debt: the fixture borrowed " << borrowed << " samples and repaid " << repaid
              << ", peak debt " << plan.peakDebt << " at segment " << plan.repayAt << " of "
              << rack::debtSegments << "\n";
    check(std::abs(borrowed - repaid) < 1.0, "what was borrowed was not what was repaid: "
                                                 + std::to_string(borrowed) + " against " + std::to_string(repaid));
    // The deepest debt is exactly where the borrowing stops, which is what "borrow then repay" means.
    check(std::abs(plan.peakDebt - static_cast<float>(borrowed)) < 1.0f,
          "the peak debt was not the whole borrow: " + std::to_string(plan.peakDebt));
}

// TD-03. Borrow at zero is the identity map, so the card at that setting is a plain phrase replay and not a warp
// with the gain turned down.
void borrowZeroIsTheIdentity()
{
    constexpr int length = 48000 * 2;
    std::array<float, rack::debtSegments> flat {}, zero {};
    flat.fill(1.0f);
    rack::TimeDebtPlan plan;
    rack::TimeDebt::solve(plan, length, flat, flat, zero, 0.0f, .5f, .5f, 0, 1, 1);
    auto worst = 0.0f;
    for (int i = 0; i <= rack::debtSegments; ++i)
        worst = std::max(worst, std::abs(plan.source[static_cast<size_t>(i)]
                                         - static_cast<float>(length) * i / rack::debtSegments));
    std::cout << "  time debt: Borrow at zero is " << worst << " samples from a straight line\n";
    check(worst < 1.0f, "Borrow at zero was not the identity map: it strayed " + std::to_string(worst)
                            + " samples");
}

// TD-04. An impossible request is reduced before the plan is committed, deterministically, and never fixed with a
// jump at the end. The hardest case is a phrase with ONE segment it is willing to slow and one it is willing to
// speed up: the rate bounds then cap what can be borrowed, and the solver has to notice before it commits.
void animpossibleRequestIsReduced()
{
    constexpr int length = 48000 * 2;
    const auto perSegment = static_cast<float>(length) / rack::debtSegments;
    std::array<float, rack::debtSegments> stretch {}, squeeze {}, zero {};
    stretch[2] = 1.0f;                                     // only one segment may be slowed
    squeeze[static_cast<size_t>(rack::debtSegments / 2)] = 1.0f;   // and only one may be hurried
    rack::TimeDebtPlan plan;
    rack::TimeDebt::solve(plan, length, stretch, squeeze, zero, 1.0f, 1.0f, 0.0f, 1, 1, 1);
    check(plan.valid, "the solver rejected a phrase with little room rather than reducing the request");
    // What was asked for.
    const auto asked = rack::TimeDebt::debtCeiling * length;
    std::cout << "  time debt: asked for " << asked << " samples of debt in a phrase with almost no room, took "
              << plan.peakDebt << "\n";
    check(plan.peakDebt < asked * .9f, "the solver claimed a debt the phrase had no room for");
    check(plan.peakDebt > 0.0f, "the solver reduced the request to nothing");
    check(std::abs(static_cast<double>(plan.source.back()) - length) < 1.0,
          "the reduced plan did not land: it finished at " + std::to_string(plan.source.back()));
    for (int i = 0; i < rack::debtSegments; ++i)
    {
        check(plan.rate[static_cast<size_t>(i)] >= rack::TimeDebt::rateMin - 1.0e-3f
                  && plan.rate[static_cast<size_t>(i)] <= rack::TimeDebt::rateMax + 1.0e-3f,
              "the reduced plan broke its rate bounds");
        // No endpoint teleportation: the biggest single step in the source position is bounded by rateMax.
        const auto jump = plan.source[static_cast<size_t>(i + 1)] - plan.source[static_cast<size_t>(i)];
        check(jump <= rack::TimeDebt::rateMax * perSegment + 1.0f,
              "the plan teleported: one segment covered " + std::to_string(jump / perSegment) + " times its own length");
    }
    // Deterministic: the same inputs give the same plan.
    rack::TimeDebtPlan again;
    rack::TimeDebt::solve(again, length, stretch, squeeze, zero, 1.0f, 1.0f, 0.0f, 1, 1, 1);
    for (size_t i = 0; i < plan.source.size(); ++i)
        check(plan.source[i] == again.source[i], "the solver was not deterministic");
}

// TD-05. Anchored mode holds the segments that contain a strong attack at their own pace, and Fluid mode does not.
void anchoredModeProtectsAttacks()
{
    constexpr int length = 48000 * 2;
    std::array<float, rack::debtSegments> flat {}, flux {};
    flat.fill(1.0f);
    flux[4] = 1.0f;                                        // one unmistakable attack, inside the borrow region
    rack::TimeDebtPlan anchored, fluid;
    rack::TimeDebt::solve(anchored, length, flat, flat, flux, 1.0f, .5f, 0.0f, 0, 0, 1);
    rack::TimeDebt::solve(fluid, length, flat, flat, flux, 1.0f, .5f, 0.0f, 0, 1, 1);
    const auto held = anchored.rate[4], moved = fluid.rate[4];
    std::cout << "  time debt: the attack's own segment runs at " << held << " anchored and " << moved
              << " fluid\n";
    check(held > moved + .1f, "Anchored mode did not protect the attack: it ran at " + std::to_string(held)
                                  + " against Fluid's " + std::to_string(moved));
    check(std::abs(static_cast<double>(anchored.source.back()) - length) < 1.0,
          "the anchored plan did not land");
}

// ---- the renderer --------------------------------------------------------------------------------------------

// TD-06. Mix at zero is the input, sample for sample. The card reports no latency, so there is nothing to align
// and nothing to excuse.
void mixZeroIsTheInput()
{
    const auto x = phrase(4.0);
    rack::TimeDebtControls controls;
    controls.mix = 0;
    controls.borrow = 1;
    const auto y = throughCard(controls, x);
    auto worst = 0.0f;
    for (size_t i = 0; i < x.size(); ++i)
        worst = std::max(worst, std::abs(x[i] - y[i]));
    std::cout << "  time debt: Mix at zero is " << worst << " away from the input\n";
    check(worst == 0.0f, "Mix at zero was not the input: it differed by " + std::to_string(worst));
    rack::TimeDebt card;
    card.prepare(rate, controls);
    check(card.latencySamples() == 0, "TIME DEBT reported a latency it does not have");
}

// TD-07. It passes its input through until a phrase is complete, rather than playing silence or a factory loop,
// and it says so.
void itPassesThroughUntilItHasLearned()
{
    const auto x = phrase(1.0);                            // less than one bar at 120 bpm
    rack::TimeDebtControls controls;
    controls.borrow = 1;
    rack::TimeDebt card;
    card.prepare(rate, controls);
    const auto y = throughCard(controls, x, &card);
    check(! card.hasLearned(), "TIME DEBT claimed to have learned a phrase it had not heard");
    auto worst = 0.0f;
    for (size_t i = 0; i < x.size(); ++i)
        worst = std::max(worst, std::abs(x[i] - y[i]));
    std::cout << "  time debt: before it has a phrase it is " << worst << " away from its input\n";
    check(worst < 1.0e-6f, "TIME DEBT did not pass through before it had learned: " + std::to_string(worst));
}

// TD-08. Once it has a phrase it warps it, the warp is bounded, and nothing in it is ever anything but a number.
void itWarpsWhatItLearned()
{
    const auto x = phrase(8.0);
    const auto from = x.size() / 2, count = x.size() / 2 - 1;
    rack::TimeDebtControls quiet, loud;
    quiet.borrow = 0;
    quiet.pressure = 0;
    quiet.texture = 0;
    loud.borrow = 1;
    loud.pressure = 1;
    loud.texture = 1;
    rack::TimeDebt learner;
    learner.prepare(rate, loud);
    const auto warped = throughCard(loud, x, &learner);
    check(learner.hasLearned(), "TIME DEBT did not learn a phrase from eight seconds of music");
    const auto plain = throughCard(quiet, x);

    auto worst = 0.0f;
    auto peak = 0.0f;
    for (size_t i = 0; i < x.size(); ++i)
    {
        check(std::isfinite(warped[i]), "TIME DEBT produced something that was not a number");
        worst = std::max(worst, std::abs(warped[i] - plain[i]));
        peak = std::max(peak, std::abs(warped[i]));
    }
    std::cout << "  time debt: the warp is " << worst << " away from a plain replay, peak " << peak
              << ", level " << rmsOf(warped, from, count) << " against the dry's "
              << rmsOf(x, from, count) << "\n";
    check(worst > .02f, "TIME DEBT at full Borrow sounded the same as a plain replay: " + std::to_string(worst));
    check(peak < 4.0f, "TIME DEBT ran away: it peaked at " + std::to_string(peak));
    // It is a time warp, not a volume change: within 9 dB of the material it was given.
    const auto level = 20.0 * std::log10(std::max(1.0e-9, rmsOf(warped, from, count))
                                         / std::max(1.0e-9, rmsOf(x, from, count)));
    check(std::abs(level) < 9.0, "TIME DEBT changed the level by " + std::to_string(level) + " dB");
}

// TD-09. The pitch coupling is a designed curve, not a side effect of the rate: with Pressure at zero the card
// holds the source's pitch while it is warping time, and with Pressure up it bends and comes back.
void pitchIsCoupledAndIndependent()
{
    // A steady tone, so any pitch move is unmistakable and nothing else in the signal can stand in for one.
    Signal x(static_cast<size_t>(rate * 12), 0.0f);
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = static_cast<float>(.35 * std::sin(tau * 400.0 * static_cast<double>(i) / rate));

    const auto heard = [&](float pressureAmount)
    {
        rack::TimeDebtControls controls;
        controls.borrow = 1;
        controls.pressure = pressureAmount;
        controls.texture = 0;
        controls.recipe = 0;                               // Tension: up with the debt, down on the catch-up
        rack::TimeDebt card;
        card.prepare(rate, controls);
        card.beginBlock(controls, nullptr);
        Signal y(x.size());
        auto farthest = 0.0f;
        for (size_t i = 0; i < x.size(); ++i)
        {
            if (i % 240 == 0)
                card.beginBlock(controls, nullptr);
            std::array<float, 2> frame { x[i], x[i] };
            card.process(frame, 2, 1.0f);
            y[i] = frame[0];
            // The peak over the whole render, not the value at the end: the design takes the pitch back to zero
            // before the boundary, so reading it once at the end reads the landing and nothing else.
            if (i % 64 == 0)
                farthest = std::max(farthest, std::abs(card.picture().cents));
        }
        // The widest the pitch actually went, read off the output either side of 400 Hz.
        const auto from = x.size() * 3 / 4, count = static_cast<size_t>(rate * .25);
        const auto at400 = magnitudeAt(y, from, count, 400.0);
        auto strayed = 0.0;
        for (double cents = -400; cents <= 400; cents += 25)
        {
            if (std::abs(cents) < 60)
                continue;
            if (magnitudeAt(y, from, count, 400.0 * std::exp2(cents / 1200.0)) > at400 * .5)
                strayed = std::max(strayed, std::abs(cents));
        }
        return std::pair { strayed, farthest };
    };

    const auto [flatStray, flatCents] = heard(0.0f);
    const auto [bentStray, bentCents] = heard(1.0f);
    std::cout << "  time debt: Pressure 0 strays " << flatStray << " cents (telemetry " << flatCents
              << "), Pressure 1 strays " << bentStray << " cents (telemetry " << bentCents << ")\n";
    // With Pressure at zero the time warp must not transpose anything: that is what "independent" means, and a
    // renderer that resampled instead of granulating would fail here.
    check(flatCents < 1.0f, "the time warp transposed on its own: " + std::to_string(flatCents) + " cents");
    check(flatStray < 100.0, "the time warp smeared the pitch at Pressure zero by " + std::to_string(flatStray)
                                 + " cents");
    check(bentCents > 40.0f, "Pressure did not bend the pitch: the card's own reading only reached "
                                 + std::to_string(bentCents) + " cents");
    check(bentStray > 60.0, "Pressure did not bend the pitch where it can be heard: the output strayed "
                                + std::to_string(bentStray) + " cents");
}

// TD-10. The plan does not depend on how the host happens to cut its blocks.
void blockSizeDoesNotChangeThePlan()
{
    const auto x = phrase(8.0);
    rack::TimeDebtControls controls;
    controls.borrow = .8f;
    std::array<float, rack::debtSegments + 1> first {};
    for (const int block : { 16, 240, 1024 })
    {
        rack::TimeDebt card;
        card.prepare(rate, controls);
        throughCard(controls, x, &card, block);
        const auto& plan = card.currentPlan();
        check(plan.valid, "no plan after eight seconds at block " + std::to_string(block));
        if (block == 16)
            first = plan.source;
        else
            for (size_t i = 0; i < first.size(); ++i)
                check(std::abs(first[i] - plan.source[i]) < 1.0f,
                      "the plan changed with the block size: " + std::to_string(first[i]) + " against "
                          + std::to_string(plan.source[i]) + " at block " + std::to_string(block));
    }
    std::cout << "  time debt: the plan is the same at 16, 240 and 1024 samples a block\n";
}

// TD-11. Nothing the card can be asked to do leaves anything but a finite, bounded number behind.
void itSurvivesEverything()
{
    std::mt19937 random(5);
    std::uniform_real_distribution<float> spread(-1.0f, 1.0f);
    Signal x(static_cast<size_t>(rate * 6));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = i % 9000 < 40 ? 4.0f * spread(random) : .2f * spread(random);   // clipping hits and a noise bed

    for (int policy = 0; policy < 3; ++policy)
        for (int recipe = 0; recipe < 3; ++recipe)
            for (int mode = 0; mode < 2; ++mode)
            {
                rack::TimeDebtControls controls;
                controls.borrow = 1;
                controls.pressure = 1;
                controls.repay = 1;
                controls.landing = 0;
                controls.texture = 1;
                controls.policy = policy;
                controls.recipe = recipe;
                controls.mode = mode;
                const auto y = throughCard(controls, x);
                for (const auto value : y)
                    check(std::isfinite(value) && std::abs(value) < 32.0f,
                          "TIME DEBT produced " + std::to_string(value) + " at policy " + std::to_string(policy)
                              + ", recipe " + std::to_string(recipe) + ", mode " + std::to_string(mode));
            }
    std::cout << "  time debt: eighteen combinations of policy, recipe and mode on clipping material, all finite\n";
}

// TD-12. Lock keeps the schedule it was given. It is not Freeze: new audio still comes in, and the plan it is
// played through is the one that was accepted.
void lockKeepsThePlan()
{
    const auto x = phrase(8.0);
    rack::TimeDebtControls controls;
    controls.borrow = .9f;
    rack::TimeDebt card;
    card.prepare(rate, controls);
    throughCard(controls, x, &card);
    const auto accepted = card.currentPlan().source;
    controls.lock = true;
    controls.borrow = 0;        // which would ordinarily flatten the map completely
    throughCard(controls, x, &card);
    auto worst = 0.0f;
    for (size_t i = 0; i < accepted.size(); ++i)
        worst = std::max(worst, std::abs(accepted[i] - card.currentPlan().source[i]));
    std::cout << "  time debt: a locked plan moved " << worst << " samples when Borrow was turned down\n";
    check(worst < 2.0f, "Lock did not keep the plan: it moved " + std::to_string(worst) + " samples");
    check(card.currentPlan().peakDebt > 0.0f, "the locked plan lost its debt");
}

// TD-14. The brief's A/B requirement: the same source and the same seed give back the same warp, and a
// different seed gives a different one that still lands. Without this the card cannot be auditioned at all --
// two passes of the same settings would not be comparable.
void theSeedIsReproducible()
{
    const auto x = phrase(8.0);
    rack::TimeDebtControls controls;
    controls.borrow = .8f;
    controls.pressure = .6f;
    controls.policy = 1;
    const auto planFor = [&x](rack::TimeDebtControls c)
    {
        rack::TimeDebt card;
        card.prepare(rate, c);
        throughCard(c, x, &card);
        return card.currentPlan();
    };
    const auto first = planFor(controls);
    const auto again = planFor(controls);
    auto drift = 0.0f;
    for (size_t i = 0; i < first.source.size(); ++i)
        drift = std::max(drift, std::abs(first.source[i] - again.source[i]));
    check(drift < .01f, "The same seed gave a different plan: " + std::to_string(drift) + " samples apart");

    controls.seed = 29;
    const auto other = planFor(controls);
    auto apart = 0.0f;
    for (size_t i = 0; i < first.source.size(); ++i)
        apart = std::max(apart, std::abs(first.source[i] - other.source[i]));
    std::cout << "  time debt: the same seed repeats to " << drift << " samples, a new seed moves the plan "
              << apart << " samples\n";
    check(apart > 1.0f, "Changing the seed did not change the warp: " + std::to_string(apart) + " samples");
    // And the new one is still a promise kept, not just a different shape.
    const auto landing = std::abs(other.source[other.source.size() - 1]
                                  - static_cast<float>(other.length));
    check(landing < 4.0f, "A reseeded plan missed its boundary by " + std::to_string(landing) + " samples");
}

// TD-15. The loop seam. A phrase played round and round has to hand over without a click, because the card's
// whole claim is that it lands where it started. The last sample of one pass and the first of the next are
// compared against the largest step inside the pass: a seam that stands out above the material is a click.
void theLoopSeamIsClean()
{
    const auto x = phrase(4.0);
    rack::TimeDebtControls controls;
    controls.borrow = .9f;
    controls.pressure = .7f;
    controls.capture = 1;       // two beats, so four seconds holds several whole phrases
    rack::TimeDebt card;
    card.prepare(rate, controls);
    throughCard(controls, x, &card);
    check(card.hasLearned(), "TIME DEBT did not learn a phrase to loop");

    // Six more passes of the same material, which is what a looped bar actually sends it.
    Signal held;
    for (int pass = 0; pass < 6; ++pass)
    {
        const auto out = throughCard(controls, x, &card);
        held.insert(held.end(), out.begin(), out.end());
    }
    // The largest step anywhere inside the run, and the largest at a pass boundary.
    auto inside = 0.0f, seam = 0.0f;
    const auto span = x.size();
    for (size_t i = 1; i < held.size(); ++i)
    {
        const auto step = std::abs(held[i] - held[i - 1]);
        check(std::isfinite(step), "TIME DEBT produced something that was not a number across a loop seam");
        if (i % span == 0)
            seam = std::max(seam, step);
        else
            inside = std::max(inside, step);
    }
    std::cout << "  time debt: six loop seams step at most " << seam << ", against " << inside
              << " inside the passes\n";
    check(seam <= inside + 1.0e-4f, "A loop seam clicked: " + std::to_string(seam)
                                        + " against " + std::to_string(inside) + " inside the pass");
}

void theCardsParametersExist()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    for (const auto* id : { "timedebt_active", "timedebt_borrow", "timedebt_pressure", "timedebt_repay",
                            "timedebt_landing", "timedebt_mix", "timedebt_mode", "timedebt_capture",
                            "timedebt_recipe", "timedebt_policy", "timedebt_seed", "timedebt_lock",
                            "timedebt_texture", "timedebt_tap", "timedebt_feed", "timedebt_dry_dot",
                            "timedebt_wet_dot" })
    {
        auto found = false;
        for (auto* item : owner->getParameters())
            if (const auto* with = dynamic_cast<juce::AudioProcessorParameterWithID*>(item);
                with != nullptr && with->paramID == id)
                found = true;
        check(found, std::string("TIME DEBT is missing the parameter ") + id);
    }
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juce;
    try
    {
        everyPlanLands();
        thePlanIsTheArithmetic();
        borrowZeroIsTheIdentity();
        animpossibleRequestIsReduced();
        anchoredModeProtectsAttacks();
        mixZeroIsTheInput();
        itPassesThroughUntilItHasLearned();
        itWarpsWhatItLearned();
        pitchIsCoupledAndIndependent();
        blockSizeDoesNotChangeThePlan();
        itSurvivesEverything();
        lockKeepsThePlan();
        theSeedIsReproducible();
        theLoopSeamIsClean();
        theCardsParametersExist();
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
    std::cout << "time debt tests OK\n";
    return 0;
}
