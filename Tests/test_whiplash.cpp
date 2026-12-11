// WHIPLASH -- the speed-up card, measured rather than described.
//
// The claim the card makes is specific: it jumps back into the recent past and replays it faster than real
// time, arriving at live audio having covered more material than the clock did. Every check here is that
// claim in numbers, because "it sounds faster" is exactly the kind of verdict that let its opposite number
// ship doing almost nothing.

#include "../Source/Dsp/Whiplash.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace
{
constexpr double rate = 48000;
using Signal = std::vector<float>;

int failures = 0;

void check(bool condition, const std::string& message)
{
    if (condition)
        return;
    std::cout << "FAIL: " << message << "\n";
    ++failures;
}

// A rising tone. Its frequency says WHERE in the recording a sample came from, so the output's frequency over
// time is a direct readout of where the head was -- which is the only thing this card does.
Signal sweep(double seconds, double from = 200, double to = 2000)
{
    Signal x(static_cast<size_t>(rate * seconds));
    double angle = 0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        const auto t = static_cast<double>(i) / static_cast<double>(x.size());
        angle += 2 * juce::MathConstants<double>::pi * (from + (to - from) * t) / rate;
        x[i] = static_cast<float>(.5 * std::sin(angle));
    }
    return x;
}

struct Run
{
    Signal out;
    float lowestLead = 1e9f, highestRate = 0;
    bool everRushed = false;
};

// A fake transport, because the whole card is locked to one. Without a play head it never starts a program.
struct Transport : juce::AudioPlayHead
{
    double ppq = 0, bpm = 120;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm(bpm);
        info.setIsPlaying(true);
        info.setPpqPosition(ppq);
        info.setTimeSignature(TimeSignature { 4, 4 });
        return info;
    }
};

Run through(rack::WhiplashControls controls, const Signal& x, int block = 256)
{
    rack::Whiplash card;
    card.prepare(rate, controls);
    Transport transport;
    Run result;
    result.out.resize(x.size());
    for (size_t i = 0; i < x.size(); ++i)
    {
        if (i % static_cast<size_t>(block) == 0)
        {
            transport.ppq = static_cast<double>(i) / rate * transport.bpm / 60.0;
            card.beginBlock(controls, &transport, block);
            if (card.isRushing())
            {
                result.everRushed = true;
                result.lowestLead = std::min(result.lowestLead, static_cast<float>(card.leadSamples()));
                result.highestRate = std::max(result.highestRate, card.displayRate());
            }
        }
        std::array<float, 2> frame { x[i], x[i] };
        card.process(frame, 2, 1.0f);
        result.out[i] = frame[0];
    }
    return result;
}

// The dominant frequency of a stretch of signal, by counting rising zero crossings. Crude, and exact enough
// for a clean sine: it is the pitch, which is all these checks ask about.
double pitchOver(const Signal& x, size_t from, size_t count)
{
    const auto end = std::min(x.size(), from + count);
    int crossings = 0;
    for (auto i = from + 1; i < end; ++i)
        if (x[i - 1] <= 0 && x[i] > 0)
            ++crossings;
    const auto seconds = static_cast<double>(end - from) / rate;
    return seconds > 0 ? crossings / seconds : 0;
}

double energy(const Signal& x)
{
    double sum = 0;
    for (auto v : x)
        sum += static_cast<double>(v) * v;
    return std::sqrt(sum / std::max<size_t>(1, x.size()));
}

// ---- the rate program ------------------------------------------------------------------------------------

// WH-01. The shape is a program over the cycle, and the flat one is flat.
void theRateIsAProgram()
{
    rack::WhiplashControls c;
    c.rate = 4;
    c.shape = rack::Whiplash::flat;
    for (const auto at : { 0.0, .25, .5, .99 })
        check(std::abs(rack::Whiplash::rateAt(c, at) - 4.0f) < 1e-4f,
              "a flat program did not hold its rate at " + std::to_string(at));

    c.shape = rack::Whiplash::windUp;
    const auto early = rack::Whiplash::rateAt(c, .05);
    const auto late = rack::Whiplash::rateAt(c, .95);
    std::cout << "  whiplash: winding up runs " << early << "x at the top of the bar and " << late
              << "x at the end of it\n";
    check(early < 1.2f && late > 3.5f, "winding up did not accelerate across the program");

    c.shape = rack::Whiplash::windDown;
    check(rack::Whiplash::rateAt(c, .05) > 3.5f && rack::Whiplash::rateAt(c, .95) < 1.2f,
          "winding down did not slow across the program");

    // Whatever the shape, the rate never leaves its bounds or reverses.
    for (int shape = 0; shape <= 4; ++shape)
    {
        c.shape = shape;
        for (double at = 0; at < 1; at += .01)
        {
            const auto r = rack::Whiplash::rateAt(c, at);
            check(r >= rack::Whiplash::lowestRate - 1e-4f && r <= rack::Whiplash::highestRate + 1e-4f,
                  "the rate left its bounds on shape " + std::to_string(shape) + ": " + std::to_string(r));
        }
    }
}

// ---- the card --------------------------------------------------------------------------------------------

// WH-02. Mix at zero is the input, sample for sample.
void mixZeroIsTheInput()
{
    rack::WhiplashControls c;
    c.mix = 0;
    const auto x = sweep(2);
    const auto run = through(c, x);
    for (size_t i = 0; i < x.size(); ++i)
        if (std::abs(run.out[i] - x[i]) > 1e-6f)
        {
            check(false, "Mix at zero changed the signal at sample " + std::to_string(i));
            return;
        }
}

// WH-03. The claim itself. The head jumps back, so what comes out is material the input played EARLIER -- and
// because the sweep's pitch says where in the recording a sample is from, the output is measurably lower than
// the input at the same moment. A card that merely passed audio through could not do this.
void itReplaysThePast()
{
    rack::WhiplashControls c;
    c.rate = 4;
    c.reach = .9f;
    c.length = 2;      // one bar
    c.mode = rack::Whiplash::catchUp;
    const auto x = sweep(4, 200, 2000);
    const auto run = through(c, x);
    check(run.everRushed, "the card never started a program");

    // Sample a window just after the second bar's downbeat, where a jump has definitely happened.
    const auto at = static_cast<size_t>(rate * 2.02);
    const auto window = static_cast<size_t>(rate * .08);
    const auto heard = pitchOver(run.out, at, window);
    const auto live = pitchOver(x, at, window);
    std::cout << "  whiplash: just after the downbeat the input is at " << live << " Hz and the card is playing "
              << heard << " Hz -- material from " << (live - heard) / 450.0 << " seconds earlier\n";
    check(heard > 20 && heard < live * .9,
          "the card was not replaying earlier material: " + std::to_string(heard) + " against "
              + std::to_string(live));
}

// WH-04. It catches up. The lead it buys with the jump is spent by rushing, and the head reaches live.
void itCatchesUp()
{
    rack::WhiplashControls c;
    c.rate = 6;
    c.reach = .5f;
    c.length = 2;
    c.mode = rack::Whiplash::catchUp;
    const auto run = through(c, sweep(4));
    check(run.everRushed, "the card never started a program");
    std::cout << "  whiplash: the closest the head came to live was " << run.lowestLead << " samples\n";
    check(run.lowestLead < rate * .05,
          "rushing never brought the head back to live: " + std::to_string(run.lowestLead) + " samples short");
}

// WH-05. A faster rate covers the same ground in less time. This is the control doing its job, stated as the
// thing a producer would notice: the card is back on live audio sooner.
void aFasterRateCatchesUpSooner()
{
    const auto timeToCatch = [](float speed)
    {
        rack::WhiplashControls c;
        c.rate = speed;
        c.reach = 1.0f;
        c.length = 2;
        c.mode = rack::Whiplash::catchUp;
        rack::Whiplash card;
        card.prepare(rate, c);
        Transport transport;
        const auto x = sweep(4);
        auto caught = -1;
        for (size_t i = 0; i < x.size(); ++i)
        {
            if (i % 256 == 0)
            {
                transport.ppq = static_cast<double>(i) / rate * 2.0;
                card.beginBlock(c, &transport, 256);
            }
            std::array<float, 2> frame { x[i], x[i] };
            card.process(frame, 2, 1.0f);
            // The first catch after the second bar's jump, so the measurement is of a full program.
            if (caught < 0 && i > static_cast<size_t>(rate * 2.01) && !card.isRushing())
                caught = static_cast<int>(i);
        }
        return caught;
    };
    const auto slow = timeToCatch(2);
    const auto fast = timeToCatch(8);
    std::cout << "  whiplash: at 2x the rush ends at sample " << slow << " and at 8x at " << fast << "\n";
    check(slow > 0 && fast > 0, "a rush never finished at one of the two rates");
    check(fast < slow, "the faster rate did not get back to live sooner: " + std::to_string(fast)
                           + " against " + std::to_string(slow));
}

// WH-06. Tape raises the pitch and the grain engines do not. Two different things people mean by speeding
// something up, and the card should be able to do both.
void tapeRaisesThePitchAndGrainsDoNot()
{
    const auto pitchOf = [](int engine)
    {
        rack::WhiplashControls c;
        c.rate = 4;
        c.reach = .9f;
        c.length = 2;
        c.engine = engine;
        c.mode = rack::Whiplash::loop;
        // A steady tone, so any change in pitch is the card's doing and not the sweep's.
        const auto x = sweep(3, 440, 440);
        const auto run = through(c, x);
        return pitchOver(run.out, static_cast<size_t>(rate * 2.05), static_cast<size_t>(rate * .2));
    };
    const auto grainy = pitchOf(rack::Whiplash::smooth);
    const auto taped = pitchOf(rack::Whiplash::tape);
    std::cout << "  whiplash: a 440 Hz tone comes back at " << grainy << " Hz through the grains and " << taped
              << " Hz through tape\n";
    check(std::abs(grainy - 440.0) < 40.0,
          "the grain engine moved the pitch of a steady tone: " + std::to_string(grainy));
    check(taped > 440.0 * 3.0,
          "tape did not raise the pitch with the rate: " + std::to_string(taped));
}

// WH-07. The modes differ in what happens once the head reaches live, and they differ audibly.
void theModesDiffer()
{
    // How much of the run the card spends rushing, not how many times it starts: in loop it never stops, so
    // counting starts would say "one" about the busiest setting the card has.
    const auto rushesIn = [](int mode)
    {
        rack::WhiplashControls c;
        c.rate = 8;
        c.reach = .8f;
        c.length = 1;     // half a bar, so several programs fit in the run
        c.mode = mode;
        rack::Whiplash card;
        card.prepare(rate, c);
        Transport transport;
        const auto x = sweep(4);
        size_t busy = 0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            if (i % 256 == 0)
            {
                transport.ppq = static_cast<double>(i) / rate * 2.0;
                card.beginBlock(c, &transport, 256);
            }
            std::array<float, 2> frame { x[i], x[i] };
            card.process(frame, 2, 1.0f);
            // Only the second half counts. At the start of a run there is no recorded past to jump into, so
            // the card correctly stays on live until it has some -- which would otherwise read as a mode that
            // does not rush.
            if (i >= x.size() / 2 && card.isRushing())
                ++busy;
        }
        return static_cast<double>(busy) / static_cast<double>(x.size() / 2);
    };
    const auto once = rushesIn(rack::Whiplash::catchUp);
    const auto rolling = rushesIn(rack::Whiplash::loop);
    const auto accelerating = rushesIn(rack::Whiplash::chase);
    std::cout << "  whiplash: catch rushes for " << once * 100 << "% of the run, loop for " << rolling * 100
              << "% and chase for " << accelerating * 100 << "%\n";
    check(once > .05, "catch never rushed at all");
    // Catch hands back live audio once it has caught up, which is the whole difference between it and loop.
    check(once < .95, "catch never returned to live: " + std::to_string(once));
    check(rolling > .95, "loop did not keep rushing: " + std::to_string(rolling));
    check(accelerating > once, "chase did not rush more than catch: " + std::to_string(accelerating)
                                   + " against " + std::to_string(once));
}

// WH-10. Land ends the rush where it is told to, and Start moves where the rush begins. These are the two bars
// on the screen, and the card marks its program out with them the way Taffy marks out its stretch.
void theBarsMarkTheRun()
{
    // How much of the second half of a run the card spends rushing, for a given pair of bars. Loop mode, so the
    // only thing that stops a rush is the Land deadline.
    const auto rushesWith = [](float start, float land)
    {
        rack::WhiplashControls c;
        c.rate = 8;
        c.reach = .8f;
        c.length = 1;
        c.mode = rack::Whiplash::loop;
        c.start = start;
        c.land = land;
        rack::Whiplash card;
        card.prepare(rate, c);
        Transport transport;
        const auto x = sweep(4);
        size_t busy = 0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            if (i % 256 == 0)
            {
                transport.ppq = static_cast<double>(i) / rate * 2.0;
                card.beginBlock(c, &transport, 256);
            }
            std::array<float, 2> frame { x[i], x[i] };
            card.process(frame, 2, 1.0f);
            if (i >= x.size() / 2 && card.isRushing())
                ++busy;
        }
        return static_cast<double>(busy) / static_cast<double>(x.size() / 2);
    };

    // The whole bar: loop never stops rushing, which is what WH-07 already measures.
    const auto whole = rushesWith(0.f, 1.f);
    // Land at a quarter: the rush has to be over by then, so most of the program is live audio.
    const auto quarter = rushesWith(0.f, .25f);
    std::cout << "  whiplash: the whole bar rushes for " << whole * 100 << "% of the run, and landing at a "
                 "quarter for " << quarter * 100 << "%\n";
    check(whole > .95, "the whole bar did not keep rushing: " + std::to_string(whole));
    check(quarter < .6, "landing at a quarter did not end the rush early: " + std::to_string(quarter));
    check(quarter > .02, "landing at a quarter stopped the card rushing at all: " + std::to_string(quarter));

    // Start moves WHERE in the bar the rush happens, not how much of it there is -- in catch up the rush takes
    // as long as it takes whenever it begins. So the measurement is which half of the program it falls in.
    const auto rushesLateIn = [](float start)
    {
        rack::WhiplashControls c;
        c.rate = 4;
        c.reach = .5f;
        c.length = 2;
        c.mode = rack::Whiplash::catchUp;
        c.start = start;
        c.land = 1.f;
        rack::Whiplash card;
        card.prepare(rate, c);
        Transport transport;
        const auto x = sweep(4);
        size_t early = 0, late = 0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            if (i % 256 == 0)
            {
                transport.ppq = static_cast<double>(i) / rate * 2.0;
                card.beginBlock(c, &transport, 256);
            }
            std::array<float, 2> frame { x[i], x[i] };
            card.process(frame, 2, 1.0f);
            if (i >= x.size() / 2 && card.isRushing())
                (card.displayPhase() < .5f ? early : late) += 1;
        }
        const auto total = early + late;
        return total == 0 ? 0.0 : static_cast<double>(late) / static_cast<double>(total);
    };
    const auto fromTheTop = rushesLateIn(0.f);
    const auto fromHalfway = rushesLateIn(.5f);
    std::cout << "  whiplash: starting at the top, " << fromTheTop * 100 << "% of the rushing falls in the second "
                 "half of the bar; starting halfway, " << fromHalfway * 100 << "%\n";
    check(fromTheTop < .4, "starting at the top rushed mostly in the second half: " + std::to_string(fromTheTop));
    check(fromHalfway > .6, "starting halfway did not move the rush into the second half: "
                                + std::to_string(fromHalfway));
}

// WH-08. Silence in, silence out -- no self-oscillation, no grain noise, nothing invented out of an empty
// buffer. This is also what catches a card reading the zeroes behind a freshly started transport.
void silenceStaysSilent()
{
    rack::WhiplashControls c;
    c.rate = 8;
    c.mode = rack::Whiplash::loop;
    const Signal nothing(static_cast<size_t>(rate * 3), 0.0f);
    const auto run = through(c, nothing);
    check(energy(run.out) < 1e-7, "the card invented signal out of silence: " + std::to_string(energy(run.out)));
}

// WH-09. It does not blow up, whatever is thrown at it, at any block size.
void itSurvivesEverything()
{
    const auto x = sweep(2);
    for (const auto block : { 1, 7, 64, 512 })
        for (const auto mode : { 0, 1, 2 })
            for (const auto engine : { 0, 1, 2 })
                for (const auto shape : { 0, 2, 4 })
                {
                    rack::WhiplashControls c;
                    c.mode = mode;
                    c.engine = engine;
                    c.shape = shape;
                    c.rate = 8;
                    c.reach = 1.0f;
                    c.length = 0;
                    const auto run = through(c, x, block);
                    for (auto v : run.out)
                        if (!std::isfinite(v) || std::abs(v) > 8)
                        {
                            check(false, "the card produced " + std::to_string(v) + " at block "
                                             + std::to_string(block) + ", mode " + std::to_string(mode)
                                             + ", engine " + std::to_string(engine));
                            return;
                        }
                }
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juce;
    theRateIsAProgram();
    mixZeroIsTheInput();
    itReplaysThePast();
    itCatchesUp();
    aFasterRateCatchesUpSooner();
    tapeRaisesThePitchAndGrainsDoNot();
    theModesDiffer();
    theBarsMarkTheRun();
    silenceStaysSilent();
    itSurvivesEverything();
    if (failures == 0)
        std::cout << "Whiplash jumps back, rushes forward and lands on live.\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
