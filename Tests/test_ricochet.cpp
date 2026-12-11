// RICOCHET. The card's claim is that one event's behaviour changed because of a particular other event it met,
// so the tests go after the mechanism: the collision rule, the reciprocity, what is transferred, and what is not.
#include <juce_audio_processors/juce_audio_processors.h>

#include "Ricochet.h"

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
    return std::sqrt(total / static_cast<double>(count));
}

// The fixture the brief asks for: a pitched pluck, a noisy hit and a sustained tone with a bend, in turn, so the
// three kinds of donor are all present and a listener could tell which influenced which.
Signal fixture(int cycles = 6)
{
    std::mt19937 random(13);
    std::uniform_real_distribution<float> hiss(-1.0f, 1.0f);
    Signal x;
    const auto gap = static_cast<size_t>(rate * .10);
    for (int c = 0; c < cycles; ++c)
    {
        // a pluck
        {
            const auto length = static_cast<size_t>(rate * .22);
            for (size_t i = 0; i < length; ++i)
            {
                const auto t = static_cast<double>(i) / rate;
                const auto fade = std::min(1.0, i / (rate * .002)) * std::exp(-7.0 * i / static_cast<double>(length));
                auto v = 0.0;
                for (int h = 1; h <= 7; ++h)
                    v += std::sin(tau * 220.0 * h * t) / h;
                x.push_back(static_cast<float>(.40 * fade * v));
            }
            x.insert(x.end(), gap, 0.0f);
        }
        // a noisy hit
        {
            const auto length = static_cast<size_t>(rate * .09);
            for (size_t i = 0; i < length; ++i)
            {
                const auto fade = std::min(1.0, i / (rate * .001)) * std::exp(-25.0 * i / static_cast<double>(length));
                x.push_back(static_cast<float>(.45 * fade * hiss(random)));
            }
            x.insert(x.end(), gap, 0.0f);
        }
        // a sustained tone that bends up a tone across its life
        {
            const auto length = static_cast<size_t>(rate * .42);
            auto phase = 0.0;
            for (size_t i = 0; i < length; ++i)
            {
                const auto u = static_cast<double>(i) / static_cast<double>(length);
                const auto hertz = 330.0 * std::exp2(2.0 * u / 12.0);
                phase += tau * hertz / rate;
                const auto fade = std::min(1.0, i / (rate * .02)) * std::min(1.0, (length - i) / (rate * .03));
                x.push_back(static_cast<float>(.35 * fade * (std::sin(phase) + .35 * std::sin(2 * phase))));
            }
            x.insert(x.end(), gap, 0.0f);
        }
    }
    return x;
}

struct Run
{
    Signal out;
    int learned = 0, collisions = 0;
};

Run through(rack::RicochetControls controls, const Signal& x, rack::Ricochet* keep = nullptr, int block = 240,
            const Signal* rightChannel = nullptr)
{
    auto owned = std::unique_ptr<rack::Ricochet>(keep == nullptr ? new rack::Ricochet : nullptr);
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
    result.learned = card.learnedEvents();
    result.collisions = card.collisionCount();
    return result;
}

// ---- the collision rule --------------------------------------------------------------------------------------

// RC-01. Two particles with known speeds: the outgoing states are the rule, and the rule is an exchange.
void theRuleIsAnExchange()
{
    // Equal masses with no perturbation: an elastic collision swaps the velocities, damped by the restitution.
    const auto out = rack::Ricochet::bounce(1.2f, -.4f, 1.0f, 0.0f, 0u);
    std::cout << "  ricochet: 1.2 and -0.4 become " << out.velocityA << " and " << out.velocityB
              << ", impact " << out.impact << ", exchange " << out.exchange << "\n";
    check(out.velocityA < 0 && out.velocityB > 0, "the pair did not swap directions on a head-on collision");
    check(std::abs(out.velocityA / -.4f - out.velocityB / 1.2f) < .01f,
          "the two outgoing speeds were not damped by the same restitution");
    check(std::abs(out.velocityA) < .4f && std::abs(out.velocityB) < 1.2f,
          "the collision added energy: " + std::to_string(out.velocityA) + " and " + std::to_string(out.velocityB));
    // Impact is the relative speed against the reference, and the exchange follows it.
    check(out.impact > .9f, "a head-on collision at 1.6 of relative speed was not a full impact: "
                                + std::to_string(out.impact));
    const auto gentle = rack::Ricochet::bounce(.2f, .18f, 1.0f, 0.0f, 0u);
    check(gentle.impact < .05f, "two particles at almost the same speed were a hard impact");
    // A designed gentle collision still transfers something, which is a documented floor and not an accident.
    check(gentle.exchange > .1f && gentle.exchange < out.exchange,
          "a gentle collision transferred nothing, or as much as a hard one: " + std::to_string(gentle.exchange));
    // Collision at zero is no exchange at all, whatever the impact.
    check(rack::Ricochet::bounce(1.2f, -.4f, 0.0f, 0.0f, 0u).exchange == 0.0f,
          "Collision at zero still exchanged something");
    // Instability perturbs the outgoing directions and nothing else; it is not a gain.
    const auto wobbled = rack::Ricochet::bounce(1.2f, -.4f, 1.0f, 1.0f, 12345u);
    check(wobbled.velocityA != out.velocityA, "Instability did not perturb the outgoing velocity");
    check(std::abs(wobbled.velocityA - out.velocityA) < .3f, "Instability was not bounded");
    check(wobbled.exchange == out.exchange, "Instability changed how much was exchanged");
}

// RC-02. Speed maps to a bounded traversal rate, and its sign is the direction.
void speedBecomesTraversal()
{
    const auto still = rack::Ricochet::traversalFor(0.0f, .5f);
    const auto forward = rack::Ricochet::traversalFor(1.6f, 1.0f);
    const auto backward = rack::Ricochet::traversalFor(-1.6f, 1.0f);
    std::cout << "  ricochet: traversal is " << still << " at rest, " << forward << " flat out, and " << backward
              << " the other way\n";
    check(std::abs(still - 1.0f) < .01f, "a particle at rest did not traverse at its own speed");
    check(forward > 1.5f, "full speed did not speed the traversal up: " + std::to_string(forward));
    check(backward < .7f, "full speed the other way did not slow the traversal down: " + std::to_string(backward));
    for (float v = -4; v <= 4; v += .1f)
        for (const auto spreading : { 0.0f, .25f, .55f, 1.0f })
        {
            const auto r = rack::Ricochet::traversalFor(v, 1.0f, spreading);
            check(r >= rack::Ricochet::rateLow - 1.0e-4f && r <= rack::Ricochet::rateHigh + 1.0e-4f,
                  "the traversal rate left its bounds at " + std::to_string(v) + ": " + std::to_string(r));
        }
}

// RC-02b. Spread is the range, and the range is the reason the card was inaudible. At nothing every voice reads
// its material at the speed it was recorded at; wide open the same particle speed lands three octaves away. The
// numbers are printed because "does it do more now" is a question with an answer, not a matter of opinion.
void spreadIsTheRange()
{
    for (const auto pacing : { .25f, .5f, 1.0f })
        check(std::abs(rack::Ricochet::traversalFor(1.6f, pacing, 0.0f) - 1.0f) < 1.0e-5f
                  && std::abs(rack::Ricochet::traversalFor(-1.6f, pacing, 0.0f) - 1.0f) < 1.0e-5f,
              "Spread at nothing still moved the traversal rate off the recorded speed");

    // What the card could reach BEFORE this rework, at the setting it ships at: one octave of range, squeezed by
    // the pacing term to a little over half of it.
    const auto wasUp = std::exp2(1.0f * (.4f + .6f * .5f));
    // Read off the shipped control rather than a literal, so moving the default moves what is measured here.
    const auto shipped = rack::RicochetControls {}.spread;
    const auto nowUp = rack::Ricochet::traversalFor(1.6f, .5f, shipped);
    const auto nowDown = rack::Ricochet::traversalFor(-1.6f, .5f, shipped);
    const auto wideUp = rack::Ricochet::traversalFor(1.6f, 1.0f, 1.0f);
    const auto wideDown = rack::Ricochet::traversalFor(-1.6f, 1.0f, 1.0f);
    std::cout << "  ricochet: at the default Speed a full-tilt particle used to reach " << wasUp
              << "x and now reaches " << nowUp << "x (down to " << nowDown << "x); wide open, "
              << wideUp << "x to " << wideDown << "x\n";
    check(nowUp > wasUp * 1.4f,
          "the shipped Spread is no wider than the range that made the card inaudible: " + std::to_string(nowUp));
    check(wideUp > 7.5f && wideDown < .14f,
          "Spread wide open did not reach three octaves either way: " + std::to_string(wideUp) + " and "
              + std::to_string(wideDown));
    // A knob that only widens is a knob you cannot use to get back. Every step up must be a step out.
    auto previous = 1.0f;
    for (float spreading = .1f; spreading <= 1.0f; spreading += .1f)
    {
        const auto reach = rack::Ricochet::traversalFor(1.6f, 1.0f, spreading);
        check(reach > previous, "Spread did not widen the range at " + std::to_string(spreading));
        previous = reach;
    }
}

// RC-02c. Density launches particles and Speed no longer does. They were one control, which tied how FAST the
// material is read to how OFTEN it is thrown.
void densityIsItsOwnControl()
{
    const auto busyAt = [](float crowding, float pacing)
    {
        rack::RicochetControls controls;
        controls.density = crowding;
        controls.speed = pacing;
        controls.lifetime = .2f;
        rack::Ricochet card;
        card.setPresent(true, true);
        card.prepare(rate, controls);
        const auto x = fixture(10);
        through(controls, x, &card);
        auto seen = 0;
        for (auto level : card.picture().level)
            if (level > 0)
                ++seen;
        return std::make_pair(card.collisionCount(), seen);
    };
    const auto sparse = busyAt(0.0f, .5f);
    const auto packed = busyAt(1.0f, .5f);
    const auto fast = busyAt(0.0f, 1.0f);
    std::cout << "  ricochet: density 0 gave " << sparse.first << " collisions, density 100 gave "
              << packed.first << ", and speed alone gave " << fast.first << "\n";
    check(packed.first > sparse.first * 2,
          "Density did not change how busy the card is: " + std::to_string(sparse.first) + " against "
              + std::to_string(packed.first));
    check(std::abs(fast.first - sparse.first) < std::max(4, sparse.first),
          "Speed is still driving the launch rate: " + std::to_string(sparse.first) + " against "
              + std::to_string(fast.first));
}

// ---- the card -------------------------------------------------------------------------------------------------

// RC-03. Mix at zero is the input, sample for sample, at no reported latency.
void mixZeroIsTheInput()
{
    const auto x = fixture(3);
    rack::RicochetControls controls;
    controls.mix = 0;
    controls.collision = 1;
    const auto run = through(controls, x);
    auto worst = 0.0f;
    for (size_t i = 0; i < x.size(); ++i)
        worst = std::max(worst, std::abs(x[i] - run.out[i]));
    std::cout << "  ricochet: Mix at zero is " << worst << " away from the input\n";
    check(worst == 0.0f, "Mix at zero was not the input: it differed by " + std::to_string(worst));
    rack::Ricochet card;
    card.prepare(rate, controls);
    check(card.latencySamples() == 0, "RICOCHET reported a latency it does not have");
}

// RC-04. It learns events from the fixture, it passes through until it has, and it collides them.
void itLearnsAndCollides()
{
    rack::RicochetControls controls;
    controls.collision = 1;
    controls.population = 1;

    // Before anything is committed it is its own input.
    Signal silence(static_cast<size_t>(rate * .3), 0.0f);
    rack::Ricochet fresh;
    fresh.setPresent(true, true);
    fresh.prepare(rate, controls);
    const auto quiet = through(controls, silence, &fresh);
    check(fresh.learnedEvents() == 0, "RICOCHET learned an event from silence");
    for (const auto value : quiet.out)
        check(value == 0.0f, "RICOCHET made something out of silence: " + std::to_string(value));

    const auto x = fixture(8);
    const auto run = through(controls, x);
    std::cout << "  ricochet: " << run.learned << " events learned and " << run.collisions
              << " collisions from " << x.size() / rate << " seconds\n";
    check(run.learned >= 8, "RICOCHET learned only " + std::to_string(run.learned) + " events from the fixture");
    check(run.collisions >= 4, "RICOCHET's particles never met: " + std::to_string(run.collisions) + " collisions");
    for (const auto value : run.out)
        check(std::isfinite(value) && std::abs(value) < 8.0f,
              "RICOCHET produced " + std::to_string(value));
}

// RC-05. Collision at zero is the baseline: the voices still play, but nothing exchanges, so the result differs
// from a full-collision render by a lot.
void collisionZeroIsTheBaseline()
{
    const auto x = fixture(8);
    const auto from = x.size() / 2, count = x.size() / 2 - 1;
    rack::RicochetControls baseline, exchanging;
    baseline.collision = 0;
    baseline.population = 1;
    exchanging.collision = 1;
    exchanging.population = 1;
    const auto plain = through(baseline, x);
    const auto swapped = through(exchanging, x);
    check(plain.collisions > 0, "the baseline had no collisions to not exchange at");

    auto apart = 0.0;
    for (size_t i = from; i < from + count; ++i)
        apart = std::max(apart, static_cast<double>(std::abs(plain.out[i] - swapped.out[i])));
    const auto plainLevel = rmsOf(plain.out, from, count), swappedLevel = rmsOf(swapped.out, from, count);
    std::cout << "  ricochet: the exchange is " << apart << " away from the baseline, levels " << plainLevel
              << " against " << swappedLevel << "\n";
    check(apart > .02, "Collision at full strength sounded the same as Collision at zero: "
                           + std::to_string(apart));
    // And it is a transformation, not a level change: within 9 dB of the baseline.
    const auto moved = 20.0 * std::log10(std::max(1.0e-9, swappedLevel) / std::max(1.0e-9, plainLevel));
    check(std::abs(moved) < 9.0, "the exchange moved the level by " + std::to_string(moved) + " dB");
}

// RC-06. The exchange is reciprocal and uses pre-collision state, so it cannot depend on which participant the
// implementation happens to update first. Written against the rule directly: feeding the pair in either order
// must give each one the other's outcome.
void theExchangeUsesPreCollisionState()
{
    const auto forwards = rack::Ricochet::bounce(1.1f, -.5f, .8f, 0.0f, 99u);
    const auto backwards = rack::Ricochet::bounce(-.5f, 1.1f, .8f, 0.0f, 99u);
    std::cout << "  ricochet: either order gives (" << forwards.velocityA << ", " << forwards.velocityB
              << ") and (" << backwards.velocityB << ", " << backwards.velocityA << ")\n";
    check(std::abs(forwards.velocityA - backwards.velocityB) < 1.0e-6f
              && std::abs(forwards.velocityB - backwards.velocityA) < 1.0e-6f,
          "the collision rule depended on the order its participants were given in");
    check(forwards.impact == backwards.impact && forwards.exchange == backwards.exchange,
          "the impact depended on the order its participants were given in");
}

// RC-07. The same bank, state and controls give the same render at any block size: the simulation's clock is the
// card's own and not the host's.
void blockSizeDoesNotChangeTheRender()
{
    const auto x = fixture(6);
    rack::RicochetControls controls;
    controls.collision = 1;
    controls.population = 1;
    Signal first;
    auto firstCollisions = 0;
    for (const int block : { 16, 240, 1024 })
    {
        const auto run = through(controls, x, nullptr, block);
        if (block == 16)
        {
            first = run.out;
            firstCollisions = run.collisions;
            continue;
        }
        check(run.collisions == firstCollisions,
              "the collision trace changed with the block size: " + std::to_string(firstCollisions)
                  + " against " + std::to_string(run.collisions) + " at block " + std::to_string(block));
        auto worst = 0.0f;
        for (size_t i = 0; i < first.size(); ++i)
            worst = std::max(worst, std::abs(first[i] - run.out[i]));
        check(worst < 1.0e-4f, "the render changed with the block size by " + std::to_string(worst)
                                   + " at block " + std::to_string(block));
    }
    std::cout << "  ricochet: " << firstCollisions
              << " collisions and the same samples at 16, 240 and 1024 a block\n";
}

// RC-08. A stereo source in antiphase is a sound, not silence. Summing to mono would cancel it and the card would
// learn nothing from a perfectly ordinary wide synth.
void antiphaseIsNotSilence()
{
    const auto x = fixture(6);
    Signal flipped(x.size());
    for (size_t i = 0; i < x.size(); ++i)
        flipped[i] = -x[i];
    rack::RicochetControls controls;
    controls.collision = 1;
    const auto run = through(controls, x, nullptr, 240, &flipped);
    std::cout << "  ricochet: an antiphase stereo fixture gives " << run.learned << " events\n";
    check(run.learned >= 8, "an antiphase stereo source was read as silence: only "
                                + std::to_string(run.learned) + " events");
}

// RC-09. Nothing bounded is unbounded. Every control at its extreme, on material that clips, stays finite, and
// the voice count never exceeds what Population allows.
void itSurvivesEverything()
{
    std::mt19937 random(29);
    std::uniform_real_distribution<float> spread(-1.0f, 1.0f);
    Signal x(static_cast<size_t>(rate * 8));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = i % 6000 < 60 ? 5.0f * spread(random) : .15f * spread(random);

    for (int mode = 0; mode < 2; ++mode)
        for (int interval = 0; interval < 5; ++interval)
        {
            rack::RicochetControls controls;
            controls.population = 1;
            controls.speed = 1;
            controls.collision = 1;
            controls.instability = 1;
            controls.lifetime = 1;
            controls.mode = mode;
            controls.interval = interval;
            rack::Ricochet card;
            card.setPresent(true, true);
            card.prepare(rate, controls);
            card.beginBlock(controls, nullptr);
            auto busiest = 0;
            for (size_t i = 0; i < x.size(); ++i)
            {
                if (i % 240 == 0)
                    card.beginBlock(controls, nullptr);
                std::array<float, 2> frame { x[i], x[i] };
                card.process(frame, 2, 1.0f);
                check(std::isfinite(frame[0]) && std::abs(frame[0]) < 16.0f,
                      "RICOCHET produced " + std::to_string(frame[0]) + " at mode " + std::to_string(mode)
                          + ", interval " + std::to_string(interval));
                if (i % 1024 == 0)
                    busiest = std::max(busiest, card.picture().active);
            }
            check(busiest <= rack::ricochetVoices, "RICOCHET ran " + std::to_string(busiest) + " voices");
        }
    std::cout << "  ricochet: ten combinations of mode and interval set on clipping material, all bounded\n";
}

// RC-10. Population bounds how many voices may sound at once, and it is not a volume control.
void populationBoundsTheVoices()
{
    const auto x = fixture(8);
    const auto busiest = [&](float populating)
    {
        rack::RicochetControls controls;
        controls.population = populating;
        controls.collision = 1;
        controls.lifetime = 1;
        rack::Ricochet card;
        card.setPresent(true, true);
        card.prepare(rate, controls);
        card.beginBlock(controls, nullptr);
        auto most = 0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            if (i % 240 == 0)
                card.beginBlock(controls, nullptr);
            std::array<float, 2> frame { x[i], x[i] };
            card.process(frame, 2, 1.0f);
            if (i % 512 == 0)
                most = std::max(most, card.picture().active);
        }
        return most;
    };
    const auto few = busiest(0.0f), many = busiest(1.0f);
    std::cout << "  ricochet: Population 0 runs at most " << few << " voices, Population 1 runs " << many << "\n";
    check(few == 1, "Population at zero did not hold the card to one voice: " + std::to_string(few));
    check(many > few + 1, "Population did not open the card up: " + std::to_string(many) + " against "
                              + std::to_string(few));
    check(many <= rack::ricochetVoices, "Population let more voices run than the card has");
}

// RC-12. The reverse branch. Instability lets a collision send a voice backwards through its own recording,
// and a read head that turns round is the classic place for a click. The brief asks that the read stay valid
// and the turn not be abrupt, so the test runs the card with reversal wide open and compares the largest step
// it produces against the largest step with reversal shut off. A crossfade that is working does not add one.
void reversalDoesNotClick()
{
    const auto x = fixture(8);
    rack::RicochetControls still, turning;
    still.collision = 1;
    still.instability = 0;          // no reversal, no recipe variation
    still.population = 1;
    turning = still;
    turning.instability = 1;        // reversal as likely as the design allows

    const auto largestStep = [](const Signal& out)
    {
        auto worst = 0.0f;
        for (size_t i = 1; i < out.size(); ++i)
        {
            check(std::isfinite(out[i]), "RICOCHET produced something that was not a number");
            worst = std::max(worst, std::abs(out[i] - out[i - 1]));
        }
        return worst;
    };
    const auto flat = through(still, x);
    const auto reversed = through(turning, x);
    const auto quiet = largestStep(flat.out), loud = largestStep(reversed.out);
    std::cout << "  ricochet: reversal steps at most " << loud << ", against " << quiet
              << " with it off (" << reversed.collisions << " collisions)\n";
    check(reversed.collisions > 0, "RICOCHET never collided, so reversal was never exercised");
    // Reversal may change the sound; it may not introduce a discontinuity the forward branch does not have.
    check(loud <= quiet * 1.6f + .02f, "A reversed voice clicked: step " + std::to_string(loud)
                                           + " against " + std::to_string(quiet) + " with reversal off");
}

// RC-13. The brief's "no huge gain applied to silence". The card compensates for how many voices are sounding,
// and a compensator that does not know the difference between a quiet passage and no passage at all will lift
// the noise floor of the gaps. Silence in, silence out -- whatever the collision and population settings are.
void silenceStaysSilent()
{
    const auto x = fixture(6);
    rack::RicochetControls controls;
    controls.collision = 1;
    controls.population = 1;
    controls.instability = .8f;
    rack::Ricochet card;
    card.setPresent(true, true);
    card.prepare(rate, controls);
    through(controls, x, &card);
    check(card.learnedEvents() > 0, "RICOCHET learned nothing, so there was no bank to run dry");

    // Now feed it nothing at all, with a full bank behind it. The voices that are still alive may ring out;
    // after a second of silence the card must have gone quiet too, not found a floor to amplify.
    const Signal nothing(static_cast<size_t>(rate * 3), 0.0f);
    const auto tail = through(controls, nothing, &card);
    const auto late = static_cast<size_t>(rate * 2);
    const auto level = rmsOf(tail.out, late, tail.out.size() - late);
    auto peak = 0.0f;
    for (size_t i = late; i < tail.out.size(); ++i)
    {
        check(std::isfinite(tail.out[i]), "RICOCHET produced something that was not a number on silence");
        peak = std::max(peak, std::abs(tail.out[i]));
    }
    std::cout << "  ricochet: after two seconds of silence the level is " << level << ", peak " << peak << "\n";
    check(level < 1.0e-3, "RICOCHET amplified silence: " + std::to_string(level) + " RMS");
    check(peak < .02f, "RICOCHET found something in silence to peak at: " + std::to_string(peak));
}

void theCardsParametersExist()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    for (const auto* id : { "ricochet_active", "ricochet_population", "ricochet_speed", "ricochet_collision",
                            "ricochet_instability", "ricochet_mix", "ricochet_mode", "ricochet_interval",
                            "ricochet_lifetime", "ricochet_seed", "ricochet_lock", "ricochet_freeze",
                            "ricochet_tap", "ricochet_feed", "ricochet_dry_dot", "ricochet_wet_dot" })
    {
        auto found = false;
        for (auto* item : owner->getParameters())
            if (const auto* with = dynamic_cast<juce::AudioProcessorParameterWithID*>(item);
                with != nullptr && with->paramID == id)
                found = true;
        check(found, std::string("RICOCHET is missing the parameter ") + id);
    }
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juce;
    try
    {
        theRuleIsAnExchange();
        speedBecomesTraversal();
        spreadIsTheRange();
        densityIsItsOwnControl();
        mixZeroIsTheInput();
        itLearnsAndCollides();
        collisionZeroIsTheBaseline();
        theExchangeUsesPreCollisionState();
        blockSizeDoesNotChangeTheRender();
        antiphaseIsNotSilence();
        itSurvivesEverything();
        populationBoundsTheVoices();
        reversalDoesNotClick();
        silenceStaysSilent();
        theCardsParametersExist();
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
    std::cout << "ricochet tests OK\n";
    return 0;
}
