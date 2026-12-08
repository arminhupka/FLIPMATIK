// FALSE MEMORY. The card's claim is that every generation is a bounded recipe rendered from immutable originals,
// so the tests are about the recipes first and the sound second -- and the one test that matters most is the one
// proving a render does not depend on how many other generations were auditioned before it.
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "FalseMemory.h"

#include <algorithm>
#include <cmath>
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
    return std::sqrt(total / static_cast<double>(juce::jmax(size_t { 1 }, count)));
}

// The pitch of a window, by the same normalised autocorrelation the card uses, so a measured transfer is
// measured the same way it was asked for.
double pitchOf(const Signal& x, size_t from, size_t count)
{
    const auto window = juce::jmin(count, x.size() - juce::jmin(from, x.size()));
    if (window < 200)
        return 0;
    auto zero = 1.0e-12;
    for (size_t i = 0; i < window; ++i)
        zero += static_cast<double>(x[from + i]) * x[from + i];
    auto best = 0.0;
    auto bestLag = size_t { 0 };
    const auto top = juce::jmin(window / 2, size_t { 700 });
    for (size_t lag = 40; lag <= top; ++lag)
    {
        auto sum = 0.0, energy = 1.0e-12;
        for (size_t i = 0; i + lag < window; ++i)
        {
            const auto a = static_cast<double>(x[from + i]);
            const auto b = static_cast<double>(x[from + i + lag]);
            sum += a * b;
            energy += b * b;
        }
        if (const auto score = sum / std::sqrt(zero * energy); score > best)
        {
            best = score;
            bestLag = lag;
        }
    }
    return bestLag > 0 && best > .25 ? rate / static_cast<double>(bestLag) : 0.0;
}

// A one-bar phrase at 120 bpm with four events that can be told apart by ear and by measurement: a steady tone,
// a tone that bends up a known amount, a noise hit, and a tone with a long quiet tail worth promoting.
Signal phrase(unsigned seed = 5)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> hiss(-1.0f, 1.0f);
    const auto bar = static_cast<size_t>(rate * 2.0);         // 4 beats at 120 bpm
    Signal x(bar, 0.0f);
    const auto place = [&x](size_t at, size_t length, auto shape)
    {
        auto phase = 0.0;
        for (size_t i = 0; i < length && at + i < x.size(); ++i)
        {
            const auto u = static_cast<double>(i) / static_cast<double>(length);
            const auto hz = shape(u);
            phase += tau * hz / rate;
            const auto fade = std::min(1.0, i / (rate * .004)) * std::min(1.0, (length - i) / (rate * .01));
            x[at + i] += static_cast<float>(.4 * fade * (std::sin(phase) + .3 * std::sin(2 * phase)));
        }
    };
    // 0: steady 220 Hz.
    place(static_cast<size_t>(rate * .02), static_cast<size_t>(rate * .34), [](double) { return 220.0; });
    // 1: 330 Hz bending up 400 cents across its life -- the donor contour every transfer test uses.
    place(static_cast<size_t>(rate * .52), static_cast<size_t>(rate * .40),
          [](double u) { return 330.0 * std::exp2(400.0 * u / 1200.0); });
    // 2: a noise hit, which has no F0 at all and must not acquire one.
    {
        const auto at = static_cast<size_t>(rate * 1.02);
        const auto length = static_cast<size_t>(rate * .10);
        for (size_t i = 0; i < length && at + i < x.size(); ++i)
        {
            const auto fade = std::min(1.0, i / (rate * .001))
                            * std::exp(-24.0 * static_cast<double>(i) / static_cast<double>(length));
            x[at + i] += static_cast<float>(.45 * fade * hiss(random));
        }
    }
    // 3: 440 Hz with a long quiet decay, the detail a promotion can pick up.
    {
        const auto at = static_cast<size_t>(rate * 1.40);
        const auto length = static_cast<size_t>(rate * .52);
        auto phase = 0.0;
        for (size_t i = 0; i < length && at + i < x.size(); ++i)
        {
            phase += tau * 440.0 / rate;
            const auto u = static_cast<double>(i) / static_cast<double>(length);
            const auto fade = std::min(1.0, i / (rate * .004)) * (.12 + .88 * std::exp(-5.0 * u));
            x[at + i] += static_cast<float>(.4 * fade * std::sin(phase));
        }
    }
    return x;
}

struct Run
{
    Signal out;
    int sources = 0, generations = 0;
};

Run through(rack::FalseMemoryControls controls, const Signal& x, rack::FalseMemory* keep = nullptr,
            int block = 240, const Signal* rightChannel = nullptr)
{
    auto owned = std::unique_ptr<rack::FalseMemory>(keep == nullptr ? new rack::FalseMemory : nullptr);
    auto& card = keep != nullptr ? *keep : *owned;
    if (keep == nullptr)
    {
        card.setPresent(true, true);
        card.prepare(rate, controls);
    }
    card.beginBlock(controls, nullptr);
    Run result;
    result.out.resize(x.size());
    for (size_t i = 0; i < x.size(); ++i)
    {
        if (block > 0 && i % static_cast<size_t>(block) == 0)
            card.beginBlock(controls, nullptr);
        std::array<float, 2> frame { x[i], rightChannel != nullptr ? (*rightChannel)[i] : x[i] };
        card.process(frame, 2, 1.0f);
        result.out[i] = frame[0];
    }
    result.sources = card.learnedEvents();
    result.generations = card.acceptedGenerations();
    return result;
}

// A card that has heard the fixture twice: once to fill the bank, once so the identity recipe is in history.
std::unique_ptr<rack::FalseMemory> learned(const Signal& x, rack::FalseMemoryControls controls)
{
    auto card = std::make_unique<rack::FalseMemory>();
    card->setPresent(true, true);
    card->prepare(rate, controls);
    through(controls, x, card.get());
    through(controls, x, card.get());
    return card;
}

// Segmentation is a heuristic, so the bank's indices are not a contract: the fixture's four events come back as
// five or six spans depending on where the detector put the boundaries. A test that hard-codes index 3 is testing
// the detector by accident. These two find a source by what was MEASURED of it, which is what the recipe
// operators themselves do.
int nearestTo(const rack::FalseMemory& card, double hz)
{
    auto best = -1;
    auto closest = 1.0e9;
    for (int i = 0; i < card.learnedEvents(); ++i)
    {
        const auto& source = card.sourceAt(i);
        if (source.tonalConfidence < .35f || source.anchorHz <= 0)
            continue;
        if (const auto apart = std::abs(static_cast<double>(source.anchorHz) - hz); apart < closest)
        {
            closest = apart;
            best = i;
        }
    }
    return best;
}

int leastTonal(const rack::FalseMemory& card)
{
    auto best = -1;
    auto lowest = 1.0e9;
    for (int i = 0; i < card.learnedEvents(); ++i)
        if (const auto sure = static_cast<double>(card.sourceAt(i).tonalConfidence); sure < lowest)
        {
            lowest = sure;
            best = i;
        }
    return best;
}

Signal mono(const std::vector<std::array<float, 2>>& frames)
{
    Signal out(frames.size());
    for (size_t i = 0; i < frames.size(); ++i)
        out[i] = frames[i][0];
    return out;
}

// ---- the bank and the identity recipe ------------------------------------------------------------------------

// FM-01. It has to find the events before anything else is worth testing, and the identity recipe has to be one
// output event per source event, in the places they were heard.
void itLearnsThePhrase()
{
    rack::FalseMemoryControls controls;
    const auto card = learned(phrase(), controls);
    const auto root = card->identity();
    check(card->learnedEvents() >= 3, "FALSE MEMORY found " + std::to_string(card->learnedEvents())
                                          + " events in a phrase with four");
    check(root.valid && root.count == card->learnedEvents(),
          "The identity recipe has " + std::to_string(root.count) + " events for "
              + std::to_string(card->learnedEvents()) + " sources");
    check(root.number == 0 && root.parent == -1, "The identity recipe is not generation zero");
    for (int i = 0; i < root.count; ++i)
    {
        const auto& event = root.events[static_cast<size_t>(i)];
        check(event.active, "An identity event was not active");
        check(event.attackSource == event.bodySource && event.bodySource == event.tailSource,
              "An identity event was assembled from more than one source");
        check(std::abs(event.intervalCents) < .01f && event.pitchInherit < .01f,
              "An identity event already carried a transfer");
    }
    std::cout << "  false memory: " << card->learnedEvents() << " events learned, identity has " << root.count
              << " scheduled\n";
    for (int i = 0; i < card->learnedEvents(); ++i)
    {
        const auto& source = card->sourceAt(i);
        auto lowest = 1.0e9f, highest = -1.0e9f;
        for (const auto cents : source.relativeCents)
        {
            lowest = std::min(lowest, cents);
            highest = std::max(highest, cents);
        }
        std::cout << "    source " << i << ": " << source.full.length << " samples, anchor "
                  << source.anchorHz << " Hz, tonal " << source.tonalConfidence << ", contour "
                  << (highest - lowest) << " cents\n";
    }
}

// FM-02. Mix at zero is the input, sample for sample. Nothing else the card claims matters if this is not true.
void mixZeroIsTheInput()
{
    const auto x = phrase();
    rack::FalseMemoryControls controls;
    controls.mix = 0;
    const auto card = learned(x, controls);
    const auto out = through(controls, x, card.get()).out;
    auto worst = 0.0f;
    for (size_t i = 0; i < x.size(); ++i)
        worst = std::max(worst, std::abs(out[i] - x[i]));
    std::cout << "  false memory: Mix at zero is " << worst << " away from the input\n";
    check(worst < 1.0e-6f, "Mix at zero was not the input: " + std::to_string(worst));
}

// FM-03. Before a bank exists it passes its input through. A card that answers with silence while it listens
// reads as broken, and the brief asks for LEARNING plus aligned dry.
void itPassesThroughUntilItHasLearned()
{
    const auto x = phrase();
    rack::FalseMemoryControls controls;
    rack::FalseMemory card;
    card.setPresent(true, true);
    card.prepare(rate, controls);
    card.beginBlock(controls, nullptr);
    auto worst = 0.0f;
    // The first bar, before the phrase boundary commits a bank.
    const auto until = static_cast<size_t>(rate * 1.9);
    for (size_t i = 0; i < until; ++i)
    {
        std::array<float, 2> frame { x[i], x[i] };
        card.process(frame, 2, 1.0f);
        worst = std::max(worst, std::abs(frame[0] - x[i]));
    }
    std::cout << "  false memory: before it has a bank it is " << worst << " away from its input\n";
    check(worst < 1.0e-6f, "FALSE MEMORY did not pass through before it had learned: " + std::to_string(worst));
}

// ---- mutation, locks and validation --------------------------------------------------------------------------

// FM-04. The same parent and seed give the same child, and a different seed gives a different one. Without this
// nothing can be auditioned, because two passes of one setting would not be comparable.
void mutationIsDeterministic()
{
    rack::FalseMemoryControls controls;
    const auto card = learned(phrase(), controls);
    const auto root = card->identity();
    const auto a = card->childOf(root, 11, .5f, .5f, .7f, 0);
    const auto b = card->childOf(root, 11, .5f, .5f, .7f, 0);
    const auto c = card->childOf(root, 29, .5f, .5f, .7f, 0);
    const auto same = [](const rack::MemoryRecipe& p, const rack::MemoryRecipe& q)
    {
        if (p.count != q.count)
            return false;
        for (int i = 0; i < p.count; ++i)
        {
            const auto& u = p.events[static_cast<size_t>(i)];
            const auto& v = q.events[static_cast<size_t>(i)];
            if (u.bodySource != v.bodySource || u.pitchDonor != v.pitchDonor || u.active != v.active
                || std::abs(u.outputFrom - v.outputFrom) > .5f
                || std::abs(u.intervalCents - v.intervalCents) > .01f)
                return false;
        }
        return true;
    };
    check(same(a, b), "The same parent and seed gave two different children");
    check(! same(a, c), "Changing the seed did not change the child");
    std::cout << "  false memory: one seed repeats, another gives a different recipe (" << a.count << " and "
              << c.count << " events)\n";
}

// FM-05. Locked attributes survive mutation AND the repair pass. A lock that can be overridden is not a lock,
// and the brief is explicit: reject the change rather than override the lock.
void locksHold()
{
    rack::FalseMemoryControls controls;
    const auto card = learned(phrase(), controls);
    const auto root = card->identity();
    for (const auto pins : { rack::memoryLockTiming, rack::memoryLockPitch, rack::memoryLockBody,
                             rack::memoryLockPresence })
    {
        // Everything turned up, so mutation has every reason to move what is pinned.
        const auto child = card->childOf(root, 7, 1.0f, 1.0f, 1.0f, pins);
        for (int i = 0; i < juce::jmin(child.count, root.count); ++i)
        {
            const auto& was = root.events[static_cast<size_t>(i)];
            const auto& now = child.events[static_cast<size_t>(i)];
            if (pins & rack::memoryLockTiming)
                check(std::abs(was.outputFrom - now.outputFrom) < .5f,
                      "A timing lock was overridden: " + std::to_string(was.outputFrom) + " became "
                          + std::to_string(now.outputFrom));
            if (pins & rack::memoryLockPitch)
                check(was.pitchDonor == now.pitchDonor
                          && std::abs(was.intervalCents - now.intervalCents) < .01f,
                      "A pitch lock was overridden");
            if (pins & rack::memoryLockBody)
                check(was.bodySource == now.bodySource
                          && std::abs(was.bodyStart - now.bodyStart) < .001f
                          && std::abs(was.reverseAmount - now.reverseAmount) < .001f,
                      "A body lock was overridden");
            if (pins & rack::memoryLockPresence)
                check(was.active == now.active, "A presence lock was overridden");
        }
    }
    std::cout << "  false memory: all four locks held against everything turned up\n";
}

// FM-06. Every constraint the renderer depends on, over a wide sweep of settings and seeds. A recipe that leaves
// this loop is one the renderer can read without walking off a buffer or opening eleven voices.
void everyRecipeIsFeasible()
{
    rack::FalseMemoryControls controls;
    const auto card = learned(phrase(), controls);
    const auto root = card->identity();
    const auto sources = card->learnedEvents();
    auto checked = 0, promotions = 0, forgotten = 0, reattributed = 0;
    auto deepestOverlap = 0;
    for (int seed = 1; seed <= 24; ++seed)
        for (const auto forget : { 0.0f, .35f, .7f, 1.0f })
            for (const auto rearrange : { 0.0f, .5f, 1.0f })
                for (const auto inherit : { 0.0f, .5f, 1.0f })
                {
                    // A chain of five generations, so later ones are mutations of mutations.
                    auto parent = root;
                    for (int depth = 0; depth < 5; ++depth)
                    {
                        const auto child = card->childOf(parent, seed + depth, forget, rearrange, inherit, 0);
                        ++checked;
                        check(child.valid, "A candidate came back invalid");
                        check(child.count > 0 && child.count <= rack::memorySlots,
                              "A recipe had " + std::to_string(child.count) + " events");
                        check(child.bank == root.bank, "A recipe changed banks under us");
                        auto active = 0, overlap = 0;
                        std::array<int, rack::memoryEvents> reuse {};
                        for (int i = 0; i < child.count; ++i)
                        {
                            const auto& event = child.events[static_cast<size_t>(i)];
                            if (! event.active)
                                continue;
                            ++active;
                            for (const auto which : { event.attackSource, event.bodySource, event.tailSource,
                                                      event.pitchDonor, event.envelopeDonor })
                                check(which >= 0 && which < sources,
                                      "A recipe named source " + std::to_string(which) + " of "
                                          + std::to_string(sources));
                            check(event.bodyEnd > event.bodyStart && event.bodyStart >= 0 && event.bodyEnd <= 1,
                                  "A body window was outside its span");
                            check(event.outputFrom >= 0 && event.outputFrom < child.phrase,
                                  "An event was scheduled outside the phrase");
                            check(event.outputLength > 0 && event.outputLength <= child.phrase * 1.5f,
                                  "An event's length was out of bounds");
                            check(std::abs(event.intervalCents) <= rack::memoryMaxCents,
                                  "A pitch excursion was beyond the bound: "
                                      + std::to_string(event.intervalCents));
                            check(event.prominenceDb <= 12.0f,
                                  "A prominence was beyond the cap: " + std::to_string(event.prominenceDb));
                            ++reuse[static_cast<size_t>(event.bodySource)];
                            promotions += event.promoted ? 1 : 0;
                            reattributed += event.bodySource != event.attackSource ? 1 : 0;
                            auto at = 0;
                            for (int j = 0; j < child.count; ++j)
                            {
                                const auto& other = child.events[static_cast<size_t>(j)];
                                if (other.active && other.outputFrom <= event.outputFrom
                                    && event.outputFrom < other.outputFrom + other.outputLength)
                                    ++at;
                            }
                            overlap = juce::jmax(overlap, at);
                        }
                        for (const auto count : reuse)
                            check(static_cast<float>(count) <= rack::memoryMaxReuse,
                                  "One source supplied " + std::to_string(count) + " bodies");
                        check(overlap <= rack::memoryVoices,
                              "A recipe needed " + std::to_string(overlap) + " simultaneous voices");
                        deepestOverlap = juce::jmax(deepestOverlap, overlap);
                        // The activity floor: Forget may thin the phrase, never empty it.
                        check(active >= 1, "A recipe had nothing active in it");
                        forgotten += child.count - active;
                        parent = child;
                    }
                }
    std::cout << "  false memory: " << checked << " recipes all feasible, deepest overlap " << deepestOverlap
              << " voices, " << promotions << " promotions, " << forgotten << " forgotten, " << reattributed
              << " reattributed bodies\n";
    check(promotions > 0, "No candidate ever promoted a detail");
    check(forgotten > 0, "No candidate ever forgot anything");
    check(reattributed > 0, "No candidate ever gave an event somebody else's body");
}

// FM-07. Forget at full does not empty the phrase. A card that generates silence looks broken rather than bold,
// and the brief asks for an explicit activity budget.
void forgettingKeepsAnActivityFloor()
{
    rack::FalseMemoryControls controls;
    const auto card = learned(phrase(), controls);
    const auto root = card->identity();
    auto thinnest = root.count;
    for (int seed = 1; seed <= 40; ++seed)
    {
        auto parent = root;
        for (int depth = 0; depth < 6; ++depth)
        {
            parent = card->childOf(parent, seed + depth * 13, 1.0f, .2f, .2f, 0);
            auto active = 0;
            for (int i = 0; i < parent.count; ++i)
                active += parent.events[static_cast<size_t>(i)].active ? 1 : 0;
            thinnest = juce::jmin(thinnest, active);
        }
    }
    std::cout << "  false memory: six generations of Forget at full leave at least " << thinnest
              << " events of " << root.count << "\n";
    check(thinnest >= 1, "Forget emptied the phrase");
}

// FM-08. An impossible lock set terminates. Pinning everything leaves mutation nothing it may legally do, and
// the card has to come back with the parent after a bounded number of attempts rather than searching for ever.
void animpossibleRequestKeepsTheParent()
{
    rack::FalseMemoryControls controls;
    const auto card = learned(phrase(), controls);
    const auto root = card->identity();
    const auto pins = rack::memoryLockTiming | rack::memoryLockPitch | rack::memoryLockBody
                    | rack::memoryLockPresence;
    const auto child = card->childOf(root, 3, 1.0f, 1.0f, 1.0f, pins);
    for (int i = 0; i < juce::jmin(child.count, root.count); ++i)
    {
        const auto& was = root.events[static_cast<size_t>(i)];
        const auto& now = child.events[static_cast<size_t>(i)];
        check(was.bodySource == now.bodySource && was.active == now.active
                  && std::abs(was.outputFrom - now.outputFrom) < .5f,
              "Everything was locked and the recipe still moved");
    }
    std::cout << "  false memory: everything locked gives back the parent, " << child.count << " events\n";
}

// ---- the mandatory audible demonstrations --------------------------------------------------------------------

// FM-09. Rearrangement only: the timing changes and the material does not. The brief asks for this and for its
// opposite separately, because a card that only ever does both at once cannot be reasoned about.
void rearrangementMovesOnlyTiming()
{
    rack::FalseMemoryControls controls;
    const auto card = learned(phrase(), controls);
    const auto root = card->identity();
    const auto moved = card->childOf(root, 5, 0.0f, 1.0f, 0.0f, 0);
    auto shifted = 0;
    for (int i = 0; i < juce::jmin(moved.count, root.count); ++i)
    {
        const auto& was = root.events[static_cast<size_t>(i)];
        const auto& now = moved.events[static_cast<size_t>(i)];
        check(was.bodySource == now.bodySource && was.tailSource == now.tailSource
                  && was.pitchDonor == now.pitchDonor
                  && std::abs(was.intervalCents - now.intervalCents) < .01f
                  && std::abs(was.bodyStart - now.bodyStart) < .001f,
              "Rearranging on its own changed what an event was made of");
        if (std::abs(was.outputFrom - now.outputFrom) > 1.0f)
            ++shifted;
    }
    std::cout << "  false memory: rearrangement alone moved " << shifted << " of " << root.count
              << " events and changed no material\n";
    check(shifted > 0, "Rearranging at full moved nothing");
}

// FM-10. Inheritance only: the timing stays put and the identity changes. The other half of FM-09.
void inheritanceChangesOnlyIdentity()
{
    rack::FalseMemoryControls controls;
    const auto card = learned(phrase(), controls);
    const auto root = card->identity();
    const auto changed = card->childOf(root, 9, 0.0f, 0.0f, 1.0f, 0);
    auto reattributed = 0;
    for (int i = 0; i < juce::jmin(changed.count, root.count); ++i)
    {
        const auto& was = root.events[static_cast<size_t>(i)];
        const auto& now = changed.events[static_cast<size_t>(i)];
        check(std::abs(was.outputFrom - now.outputFrom) < .5f,
              "Inheriting on its own moved an event in time");
        if (was.bodySource != now.bodySource || now.pitchInherit > .01f)
            ++reattributed;
    }
    std::cout << "  false memory: inheritance alone reattributed " << reattributed << " of " << root.count
              << " events and moved nothing\n";
    check(reattributed > 0, "Inheriting at full reattributed nothing");
}

// FM-11. Body substitution, in audio: an event keeps its scheduled position and what is heard afterwards is the
// OTHER source's body. Measured as pitch, because the fixture's events are at known different pitches.
void theBodyIsSubstituted()
{
    const auto x = phrase();
    rack::FalseMemoryControls controls;
    const auto card = learned(x, controls);
    auto root = card->identity();
    check(root.count >= 4, "The fixture did not give four events to work with");

    const auto low = nearestTo(*card, 220.0);
    const auto high = nearestTo(*card, 440.0);
    check(low >= 0 && high >= 0 && low != high,
          "The fixture did not give a 220 Hz and a 440 Hz source to swap between");

    // One event only, so what is measured is that event: its attack is the 220 and its body is the 440. What
    // should be heard after the attack is the 440.
    auto recipe = root;
    recipe.count = 1;
    auto& only = recipe.events[0];
    only = {};
    only.attackSource = low;
    only.bodySource = high;
    only.tailSource = high;
    only.pitchDonor = high;
    only.envelopeDonor = high;
    only.outputFrom = 0;
    only.outputLength = static_cast<float>(rate) * .4f;
    only.bodyStart = 0;
    only.bodyEnd = 1;
    only.active = true;

    auto own = root;
    own.count = 1;
    own.events[0] = only;
    own.events[0].bodySource = own.events[0].tailSource = low;
    own.events[0].pitchDonor = own.events[0].envelopeDonor = low;

    const auto borrowed = mono(card->renderOffline(recipe, static_cast<int>(rate * .5)));
    const auto original = mono(card->renderOffline(own, static_cast<int>(rate * .5)));
    const auto from = static_cast<size_t>(rate * .12), count = static_cast<size_t>(rate * .2);
    const auto heardBorrowed = pitchOf(borrowed, from, count);
    const auto heardOriginal = pitchOf(original, from, count);
    std::cout << "  false memory: the same slot plays " << heardOriginal << " Hz from its own body and "
              << heardBorrowed << " Hz from another event's\n";
    const auto wantedLow = static_cast<double>(card->sourceAt(low).anchorHz);
    const auto wantedHigh = static_cast<double>(card->sourceAt(high).anchorHz);
    check(std::abs(1200.0 * std::log2(heardOriginal / wantedLow)) < 120,
          "An event playing its own body was not at its own pitch: " + std::to_string(heardOriginal)
              + " against " + std::to_string(wantedLow));
    check(std::abs(1200.0 * std::log2(heardBorrowed / wantedHigh)) < 120,
          "An event given another's body did not play at that source's pitch: " + std::to_string(heardBorrowed)
              + " against " + std::to_string(wantedHigh));
}

// FM-12. Pitch contour transfer, in audio, and the thing that is easy to get wrong: the donor's bend must REPLACE
// the recipient's movement, not be added on top of it. The fixture's donor rises 400 cents; a recipient that is
// steady must rise about that much, and a recipient that already rises must not rise twice as much.
void theContourTransfers()
{
    const auto x = phrase();
    rack::FalseMemoryControls controls;
    const auto card = learned(x, controls);
    const auto root = card->identity();

    const auto sweep = [&card, &root](int body, int donor, float strength)
    {
        auto recipe = root;
        recipe.count = 1;
        auto& only = recipe.events[0];
        only = {};
        only.attackSource = only.bodySource = only.tailSource = body;
        only.envelopeDonor = body;
        only.pitchDonor = donor;
        only.pitchInherit = strength;
        only.outputFrom = 0;
        only.outputLength = static_cast<float>(rate) * .5f;
        only.bodyEnd = 1;
        only.active = true;
        const auto out = mono(card->renderOffline(recipe, static_cast<int>(rate * .6)));
        const auto early = pitchOf(out, static_cast<size_t>(rate * .06), static_cast<size_t>(rate * .10));
        const auto late = pitchOf(out, static_cast<size_t>(rate * .34), static_cast<size_t>(rate * .10));
        return early > 20 && late > 20 ? 1200.0 * std::log2(late / early) : 0.0;
    };

    // The steady 220 Hz event, and whichever source holds the most pitch movement -- the riser, found by
    // measuring its own curve rather than by trusting a bank index.
    const auto flat = nearestTo(*card, 220.0);
    check(flat >= 0, "The fixture did not give a steady tonal source");
    auto riser = -1;
    auto widest = 0.0f;
    for (int i = 0; i < card->learnedEvents(); ++i)
    {
        const auto& source = card->sourceAt(i);
        if (source.tonalConfidence < .35f)
            continue;
        auto lowest = 1.0e9f, highest = -1.0e9f;
        for (const auto cents : source.relativeCents)
        {
            lowest = std::min(lowest, cents);
            highest = std::max(highest, cents);
        }
        if (const auto span = highest - lowest; span > widest)
        {
            widest = span;
            riser = i;
        }
    }
    check(riser >= 0 && riser != flat, "The fixture did not give a source with pitch movement in it");
    std::cout << "  false memory: source " << riser << " holds the widest contour, " << widest << " cents\n";

    const auto steady = sweep(flat, flat, 0.0f);
    const auto given = sweep(flat, riser, 1.0f);
    // And the riser given its OWN contour at full strength: it must not double.
    const auto itsOwn = sweep(riser, riser, 1.0f);
    const auto doubled = sweep(riser, riser, 0.0f);
    std::cout << "  false memory: a steady event moves " << steady << " cents, given the riser's contour "
              << given << "; the riser itself moves " << itsOwn << " with transfer and " << doubled
              << " without\n";
    check(std::abs(steady) < 90, "A steady event drifted on its own: " + std::to_string(steady) + " cents");
    check(given > 180, "The donor's rise did not transfer: " + std::to_string(given) + " cents");
    // The key check: inheriting your own contour is a no-op, which is only true if the required shift is taken
    // against the source's actual pitch rather than added to it.
    check(std::abs(itsOwn - doubled) < 120,
          "Inheriting its own contour changed the riser, so the transfer is doubling the movement: "
              + std::to_string(itsOwn) + " against " + std::to_string(doubled));
}

// FM-13. The noise hit has no F0, so no contour may be transferred onto or off it. Inventing a pitch track for a
// noise burst is worse than leaving it alone, and the brief says so.
void noiseGetsNoContour()
{
    rack::FalseMemoryControls controls;
    const auto card = learned(phrase(), controls);
    const auto root = card->identity();
    const auto noise = leastTonal(*card);
    check(noise >= 0 && card->sourceAt(noise).tonalConfidence < .35f,
          "The fixture did not give an untuned source to protect");
    auto transfersOntoNoise = 0;
    for (int seed = 1; seed <= 40; ++seed)
    {
        const auto child = card->childOf(root, seed, 0.0f, 0.0f, 1.0f, 0);
        for (int i = 0; i < child.count; ++i)
        {
            const auto& event = child.events[static_cast<size_t>(i)];
            if (! event.active || event.pitchInherit <= .01f)
                continue;
            // Neither end of a contour transfer may be the noise burst, found by its own confidence.
            if (event.bodySource == noise || event.pitchDonor == noise)
                ++transfersOntoNoise;
        }
    }
    std::cout << "  false memory: " << transfersOntoNoise << " contour transfers involved the noise hit\n";
    check(transfersOntoNoise == 0, "A pitch contour was transferred to or from material with no pitch");
}

// FM-14. THE central rule. Rendering an accepted recipe must not depend on how many other generations were
// auditioned first. If this fails the card is a degradation machine and nothing else about it matters.
void thereIsNoCumulativeDegradation()
{
    const auto x = phrase();
    rack::FalseMemoryControls controls;
    const auto card = learned(x, controls);
    const auto root = card->identity();
    const auto chosen = card->childOf(root, 17, .4f, .6f, .8f, 0);
    const auto samples = static_cast<int>(rate * .9);
    const auto before = mono(card->renderOffline(chosen, samples));

    // Audition twenty other generations, including deep chains of mutations of mutations.
    auto parent = root;
    for (int n = 0; n < 20; ++n)
    {
        parent = card->childOf(parent, 31 + n, .6f, .8f, .9f, 0);
        const auto scratch = card->renderOffline(parent, samples);
        check(! scratch.empty(), "An auditioned generation rendered nothing");
    }

    const auto after = mono(card->renderOffline(chosen, samples));
    auto worst = 0.0f;
    for (size_t i = 0; i < before.size(); ++i)
    {
        check(std::isfinite(after[i]), "A render after twenty auditions produced something that was not a number");
        worst = std::max(worst, std::abs(before[i] - after[i]));
    }
    const auto level = rmsOf(before, 0, before.size());
    std::cout << "  false memory: after twenty auditions the chosen generation is " << worst
              << " different, at a level of " << level << "\n";
    check(level > 1.0e-4, "The chosen generation rendered near silence, so the comparison proves nothing");
    check(worst < 1.0e-6f, "Auditioning other generations changed the chosen one: " + std::to_string(worst));
}

// FM-15. Returning to an earlier generation reproduces it exactly, which is the other half of FM-14 and the
// reason the history is a list of recipes rather than a list of renders.
void anEarlierGenerationComesBack()
{
    const auto x = phrase();
    rack::FalseMemoryControls controls;
    const auto card = learned(x, controls);
    const auto root = card->identity();
    std::array<rack::MemoryRecipe, 6> chain {};
    chain[0] = root;
    for (size_t n = 1; n < chain.size(); ++n)
        chain[n] = card->childOf(chain[n - 1], 41 + static_cast<int>(n), .4f, .5f, .7f, 0);

    const auto samples = static_cast<int>(rate * .7);
    const auto second = mono(card->renderOffline(chain[2], samples));
    // Walk forward then come back.
    for (size_t n = 3; n < chain.size(); ++n)
        card->renderOffline(chain[n], samples);
    const auto again = mono(card->renderOffline(chain[2], samples));
    auto worst = 0.0f;
    for (size_t i = 0; i < second.size(); ++i)
        worst = std::max(worst, std::abs(second[i] - again[i]));
    std::cout << "  false memory: generation 2 came back " << worst << " away from itself\n";
    check(worst < 1.0e-6f, "Returning to an earlier generation gave a different render: "
                               + std::to_string(worst));
}

// FM-16. Block size must not change the recipe or the render. The generation choices are hashed from the recipe's
// own identity, not from how the host happened to carve the audio up.
void blockSizeChangesNothing()
{
    const auto x = phrase();
    rack::FalseMemoryControls controls;
    controls.forget = .4f;
    controls.rearrange = .6f;
    controls.inherit = .8f;
    std::vector<Signal> runs;
    std::vector<int> counts;
    for (const auto block : { 16, 240, 1024 })
    {
        auto card = std::make_unique<rack::FalseMemory>();
        card->setPresent(true, true);
        card->prepare(rate, controls);
        through(controls, x, card.get(), block);
        through(controls, x, card.get(), block);
        const auto child = card->childOf(card->identity(), 23, controls.forget, controls.rearrange,
                                         controls.inherit, 0);
        counts.push_back(child.count);
        runs.push_back(mono(card->renderOffline(child, static_cast<int>(rate * .6))));
    }
    auto worst = 0.0f;
    for (size_t i = 0; i < runs[0].size(); ++i)
        for (size_t r = 1; r < runs.size(); ++r)
            worst = std::max(worst, std::abs(runs[0][i] - runs[r][i]));
    std::cout << "  false memory: " << counts[0] << ", " << counts[1] << " and " << counts[2]
              << " events and " << worst << " difference at 16, 240 and 1024 samples a block\n";
    check(counts[0] == counts[1] && counts[1] == counts[2], "Block size changed how many events a recipe had");
    check(worst < 1.0e-5f, "Block size changed the render: " + std::to_string(worst));
}

// FM-17. Promoting a quiet detail must not be a gain stage. The promoted span is read slowly through the grain
// renderer; what comes out has to stay bounded and must not lift a noise floor into a note.
void promotionDoesNotRunAway()
{
    const auto x = phrase();
    rack::FalseMemoryControls controls;
    const auto card = learned(x, controls);
    const auto root = card->identity();
    auto loudest = 0.0f;
    auto promotions = 0;
    for (int seed = 1; seed <= 30; ++seed)
    {
        const auto child = card->childOf(root, seed, 1.0f, .3f, .5f, 0);
        for (int i = 0; i < child.count; ++i)
            promotions += child.events[static_cast<size_t>(i)].promoted ? 1 : 0;
        const auto out = mono(card->renderOffline(child, static_cast<int>(rate * .8)));
        for (const auto sample : out)
        {
            check(std::isfinite(sample), "A promoted detail produced something that was not a number");
            loudest = std::max(loudest, std::abs(sample));
        }
    }
    std::cout << "  false memory: " << promotions << " promotions across thirty seeds, loudest sample "
              << loudest << "\n";
    check(promotions > 0, "Forget at full never promoted a detail");
    check(loudest < 2.0f, "A promoted detail ran away: " + std::to_string(loudest));

    // And silence is not promotable: a bank built from near-silence must not produce a loud note.
    Signal quiet(static_cast<size_t>(rate * 2.0), 0.0f);
    std::mt19937 random(3);
    std::uniform_real_distribution<float> hiss(-1.0f, 1.0f);
    for (auto& sample : quiet)
        sample = 2.0e-4f * hiss(random);
    rack::FalseMemory empty;
    empty.setPresent(true, true);
    empty.prepare(rate, controls);
    const auto tail = through(controls, quiet, &empty);
    auto peak = 0.0f;
    for (const auto sample : tail.out)
        peak = std::max(peak, std::abs(sample));
    std::cout << "  false memory: a near-silent phrase gives " << empty.learnedEvents()
              << " events and a peak of " << peak << "\n";
    check(peak < .02f, "A near-silent phrase was amplified into something: " + std::to_string(peak));
}

// FM-18. Antiphase stereo must not read as silence: the analysis uses mean channel power, not an L+R sum.
void antiphaseIsNotSilence()
{
    const auto x = phrase();
    Signal flipped(x.size());
    for (size_t i = 0; i < x.size(); ++i)
        flipped[i] = -x[i];
    rack::FalseMemoryControls controls;
    rack::FalseMemory card;
    card.setPresent(true, true);
    card.prepare(rate, controls);
    through(controls, x, &card, 240, &flipped);
    through(controls, x, &card, 240, &flipped);
    std::cout << "  false memory: an antiphase stereo fixture gives " << card.learnedEvents() << " events\n";
    check(card.learnedEvents() >= 3, "An antiphase fixture read as silence: "
                                         + std::to_string(card.learnedEvents()) + " events");
}

// FM-19. Everything at once on material that is already clipping, plus automation of every control, has to stay
// finite and bounded. Nothing here is a quality claim; it is the floor.
void itSurvivesEverything()
{
    Signal x(static_cast<size_t>(rate * 4.0));
    std::mt19937 random(11);
    std::uniform_real_distribution<float> hiss(-1.0f, 1.0f);
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = juce::jlimit(-1.0f, 1.0f, 2.4f * hiss(random));

    for (const auto capture : { 0, 1, 2, 3 })
        for (const auto locks : { 0, rack::memoryLockTiming | rack::memoryLockBody })
        {
            rack::FalseMemoryControls controls;
            controls.capture = capture;
            controls.lockMask = locks;
            controls.forget = 1;
            controls.rearrange = 1;
            controls.inherit = 1;
            rack::FalseMemory card;
            card.setPresent(true, true);
            card.prepare(rate, controls);
            auto peak = 0.0f;
            for (size_t i = 0; i < x.size(); ++i)
            {
                if (i % 128 == 0)
                {
                    // Automation on every control at once, including the two action buttons.
                    controls.generate = (i / 128) % 3 == 0;
                    controls.fresh = (i / 128) % 7 == 0;
                    controls.generation = static_cast<int>((i / 512) % rack::memoryGenerations);
                    controls.seed = 1 + static_cast<int>((i / 1024) % 64);
                    card.beginBlock(controls, nullptr);
                }
                std::array<float, 2> frame { x[i], -x[i] };
                card.process(frame, 2, 1.0f);
                for (const auto sample : frame)
                {
                    check(std::isfinite(sample), "FALSE MEMORY produced something that was not a number");
                    peak = std::max(peak, std::abs(sample));
                }
            }
            check(peak < 6.0f, "FALSE MEMORY ran away: peak " + std::to_string(peak));
        }
    std::cout << "  false memory: eight combinations of capture and locks on clipping material, all bounded\n";
}

// FM-20. Generate is an action, not a state. A host writing the same value every block, or automation holding the
// button down, must not produce a generation per block -- the brief is explicit that browsing and generating are
// different things.
void generateIsAnEdgeNotALevel()
{
    const auto x = phrase();
    rack::FalseMemoryControls controls;
    auto card = learned(x, controls);
    const auto before = card->acceptedGenerations();
    controls.generate = true;
    for (int block = 0; block < 60; ++block)
        card->beginBlock(controls, nullptr);
    const auto holding = card->acceptedGenerations();
    // Release and press again: exactly one more.
    controls.generate = false;
    card->beginBlock(controls, nullptr);
    controls.generate = true;
    card->beginBlock(controls, nullptr);
    const auto after = card->acceptedGenerations();
    std::cout << "  false memory: " << before << " generations, " << holding << " after sixty blocks holding, "
              << after << " after releasing and pressing again\n";
    check(holding <= before + 1, "Holding Generate down produced " + std::to_string(holding - before)
                                     + " generations");
    check(after > holding || holding >= rack::memoryGenerations,
          "Releasing and pressing Generate again produced nothing");

    // And Lock stops it entirely.
    controls.lock = true;
    const auto locked = card->acceptedGenerations();
    for (int block = 0; block < 20; ++block)
    {
        controls.generate = block % 2 == 0;
        card->beginBlock(controls, nullptr);
    }
    check(card->acceptedGenerations() == locked, "Lock Generation did not stop new generations");
}

void theCardsParametersExist()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    for (const auto* id : { "falsememory_active", "falsememory_forget", "falsememory_rearrange",
                            "falsememory_inherit", "falsememory_mix", "falsememory_capture",
                            "falsememory_seed", "falsememory_generation", "falsememory_generate",
                            "falsememory_fresh", "falsememory_lock", "falsememory_freeze",
                            "falsememory_hold_timing", "falsememory_hold_pitch", "falsememory_hold_body",
                            "falsememory_tap", "falsememory_feed", "falsememory_dry_dot",
                            "falsememory_wet_dot" })
    {
        auto found = false;
        for (auto* item : owner->getParameters())
            if (const auto* with = dynamic_cast<juce::AudioProcessorParameterWithID*>(item);
                with != nullptr && with->paramID == id)
                found = true;
        check(found, std::string("FALSE MEMORY is missing the parameter ") + id);
    }
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juce;
    try
    {
        itLearnsThePhrase();
        mixZeroIsTheInput();
        itPassesThroughUntilItHasLearned();
        mutationIsDeterministic();
        locksHold();
        everyRecipeIsFeasible();
        forgettingKeepsAnActivityFloor();
        animpossibleRequestKeepsTheParent();
        rearrangementMovesOnlyTiming();
        inheritanceChangesOnlyIdentity();
        theBodyIsSubstituted();
        theContourTransfers();
        noiseGetsNoContour();
        thereIsNoCumulativeDegradation();
        anEarlierGenerationComesBack();
        blockSizeChangesNothing();
        promotionDoesNotRunAway();
        antiphaseIsNotSilence();
        itSurvivesEverything();
        generateIsAnEdgeNotALevel();
        theCardsParametersExist();
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
    std::cout << "false memory tests OK\n";
    return 0;
}
