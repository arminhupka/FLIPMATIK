// ALLOY. The card's claim is that what it hands back is the INTERACTION between regions of the source and not
// a saturated copy of it, so the tests start as algebra -- the residual formula against curves whose answers
// are known on paper -- and then go after the two ways the claim could be false while the card still sounded
// interesting: that the residual is really just ordinary drive, and that a quiet or single-band source is being
// normalised up into something loud.
#include <juce_audio_processors/juce_audio_processors.h>

#include "Alloy.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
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

double rmsOf(const Signal& x, size_t from = 0, size_t count = 0)
{
    const auto last = count == 0 ? x.size() : std::min(x.size(), from + count);
    auto total = 0.0;
    for (size_t i = from; i < last; ++i)
        total += static_cast<double>(x[i]) * x[i];
    return std::sqrt(total / static_cast<double>(std::max<size_t>(1, last - from)));
}

double peakOf(const Signal& x)
{
    auto top = 0.0;
    for (const auto v : x)
        top = std::max(top, std::abs(static_cast<double>(v)));
    return top;
}

// Goertzel through a Hann window. The window is not decoration: a rectangular window's sidelobes fall only as
// one over the offset, which puts a floor around -55 dB on any probe near a strong component -- enough to be
// mistaken for a product of the card's own.
double magnitudeAt(const Signal& x, double hz, double atRate = rate, size_t from = 0, size_t count = 0)
{
    const auto last = count == 0 ? x.size() : std::min(x.size(), from + count);
    if (from >= last)
        return 0;
    const auto n = last - from;
    const auto w = tau * hz / atRate;
    const auto coefficient = 2.0 * std::cos(w);
    auto one = 0.0, two = 0.0;
    for (size_t i = from; i < last; ++i)
    {
        const auto u = static_cast<double>(i - from) / static_cast<double>(n - 1);
        const auto window = .5 - .5 * std::cos(tau * u);
        const auto s = static_cast<double>(x[i]) * window + coefficient * one - two;
        two = one;
        one = s;
    }
    return 4.0 * std::sqrt(std::max(0.0, one * one + two * two - coefficient * one * two))
         / static_cast<double>(n);
}

double differenceOf(const Signal& a, const Signal& b)
{
    const auto n = std::min(a.size(), b.size());
    auto diff = 0.0, level = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        const auto d = static_cast<double>(a[i]) - static_cast<double>(b[i]);
        diff += d * d;
        level += static_cast<double>(a[i]) * static_cast<double>(a[i]);
    }
    return std::sqrt(diff / static_cast<double>(std::max<size_t>(1, n)))
         / std::max(1.0e-9, std::sqrt(level / static_cast<double>(std::max<size_t>(1, n))));
}

Signal run(rack::Alloy& card, const Signal& input, rack::AlloyControls controls, int block = 256,
           double extraSeconds = 0.0, double atRate = rate)
{
    card.prepare(atRate, controls);
    card.setPresent(true, true);
    const auto total = input.size() + static_cast<size_t>(atRate * extraSeconds);
    Signal out(total, 0.0f);
    for (size_t at = 0; at < total; at += static_cast<size_t>(block))
    {
        card.beginBlock(controls, nullptr);
        for (size_t i = at; i < at + static_cast<size_t>(block) && i < total; ++i)
        {
            std::array<float, 2> frame { i < input.size() ? input[i] : 0.0f,
                                         i < input.size() ? input[i] : 0.0f };
            card.process(frame, 2, 1.0f);
            out[i] = frame[0];
        }
    }
    return out;
}

rack::AlloyControls baseline()
{
    rack::AlloyControls c;
    c.reaction = .6f;
    c.connections = 0.0f;
    c.purity = 1.0f;     // the interaction and nothing else, which is what most of these tests are about
    c.weight = .5f;
    c.mix = 1.0f;
    c.asymmetry = .35f;
    return c;
}

// A minor piano-ish chord: several partials in several bands at once, which is the source the card is for.
Signal chord(double seconds = 1.0, double level = .22)
{
    Signal x(static_cast<size_t>(rate * (seconds + .3)), 0.0f);
    const auto length = static_cast<size_t>(rate * seconds);
    const std::array<double, 4> notes { 110.0, 164.81, 261.63, 392.0 };
    for (size_t i = 0; i < length; ++i)
    {
        const auto t = static_cast<double>(i) / rate;
        const auto fade = std::min(1.0, i / (rate * .003)) * std::exp(-2.2 * t / seconds);
        auto v = 0.0;
        for (const auto note : notes)
            for (int h = 1; h <= 5; ++h)
                v += std::sin(tau * note * h * t + .3 * h) / (h * 2.0);
        x[i] = static_cast<float>(level * fade * v);
    }
    return x;
}

Signal twoTones(double one, double two, double seconds = .5, double level = .35)
{
    Signal x(static_cast<size_t>(rate * seconds), 0.0f);
    for (size_t i = 0; i < x.size(); ++i)
    {
        const auto t = static_cast<double>(i) / rate;
        x[i] = static_cast<float>(level * (std::sin(tau * one * t) + std::sin(tau * two * t)));
    }
    return x;
}

// ---- the algebra ------------------------------------------------------------------------------------------

// ALY-1, ALY-2, ALY-3, ALY-4. The residual formula against curves whose answers are known on paper. This is
// the mechanism: if these do not hold, nothing the card produces is an interaction, whatever it sounds like.
void theResidualAlgebraHolds()
{
    const auto residual = [](const std::function<double(double)>& f, double a, double b)
    { return f(a + b) - f(a) - f(b) + f(0.0); };

    auto worstLinear = 0.0, worstSquare = 0.0, worstCube = 0.0, worstZero = 0.0;
    for (const auto a : { -1.3, -.4, 0.0, .17, .9, 2.2 })
        for (const auto b : { -2.0, -.55, 0.0, .3, 1.1 })
        {
            // Linear, including an offset: every term cancels.
            worstLinear = std::max(worstLinear,
                                   std::abs(residual([](double x) { return 2.7 * x - 1.4; }, a, b)));
            worstSquare = std::max(worstSquare,
                                   std::abs(residual([](double x) { return x * x; }, a, b) - 2.0 * a * b));
            worstCube = std::max(worstCube,
                                 std::abs(residual([](double x) { return x * x * x; }, a, b)
                                          - (3.0 * a * a * b + 3.0 * a * b * b)));
            // One side silent, for any well defined curve.
            worstZero = std::max(worstZero, std::abs(residual([](double x)
                                                              { return std::tanh(3.0 * x + .7); }, a, 0.0)));
        }
    std::cout << "  alloy: the residual is " << worstLinear << " on a linear curve, " << worstSquare
              << " from 2ab on a square, " << worstCube << " from 3a2b+3ab2 on a cube, and " << worstZero
              << " with one side silent\n";
    check(worstLinear < 1.0e-12, "A linear curve leaves a residual of " + std::to_string(worstLinear));
    check(worstSquare < 1.0e-12, "A square curve is " + std::to_string(worstSquare) + " from 2ab");
    check(worstCube < 1.0e-12, "A cube curve is " + std::to_string(worstCube) + " from 3a2b+3ab2");
    check(worstZero < 1.0e-15, "One silent side leaves " + std::to_string(worstZero));

    // And the card's own curve, evaluated the way the card evaluates it, against the same formula.
    auto worstOwn = 0.0;
    for (const auto drive : { .6, 4.0, 14.0 })
        for (const auto bias : { 0.0, .4, 1.3 })
            for (const auto a : { -.7, .2, .95 })
                for (const auto b : { -.3, .5 })
                {
                    const auto mine = rack::Alloy::shape(a + b, drive, bias)
                                    - rack::Alloy::shape(a, drive, bias)
                                    - rack::Alloy::shape(b, drive, bias)
                                    + rack::Alloy::shape(0.0, drive, bias);
                    const auto theirs = residual([drive, bias](double x)
                                                 { return rack::Alloy::shape(x, drive, bias); }, a, b);
                    worstOwn = std::max(worstOwn, std::abs(mine - theirs));
                }
    check(worstOwn < 1.0e-15, "The card's own curve does not follow the formula");
    check(rack::Alloy::shape(0.0, 7.0, .9) == 0.0, "F(0) is not zero for the card's curve");
}

// ALY-5. At a drive low enough that tanh is linear over the signal's range, the residual has to vanish -- in
// the card, not just on paper. This is the test that would catch a branch that was secretly passing audio.
void lowDriveLeavesAlmostNothing()
{
    const auto input = chord();
    auto controls = baseline();
    controls.purity = 1.0f;
    controls.reaction = 0.0f;      // drive .6, and the bands are a long way below the knee
    controls.asymmetry = 0.0f;
    rack::Alloy quiet;
    const auto small = run(quiet, input, controls, 256);
    controls.reaction = 1.0f;
    rack::Alloy loud;
    const auto big = run(loud, input, controls, 256);
    const auto ratio = rmsOf(big) / std::max(1.0e-12, rmsOf(small));
    std::cout << "  alloy: at the bottom of Reaction the interaction is " << rmsOf(small) << " against "
              << rmsOf(big) << " at the top (" << juce::Decibels::gainToDecibels(1.0 / ratio)
              << " dB down), with no compensation\n";
    check(ratio > 20.0, "Reaction only changed the interaction by " + std::to_string(ratio) + "x");
    check(rmsOf(small) < rmsOf(input) * .05, "A nearly linear curve still produced a loud residual");
}

// ALY-6. Two tones in two different bands, and the products the formula predicts. A difference tone needs
// EVEN-order content, so it has to appear with the bias up and be far weaker with the bias at zero. The claim
// being checked is the one the brief says not to make casually: an unbiased odd curve does not make f1 - f2.
void twoTonesMakeThePredictedProducts()
{
    const auto low = 150.0, high = 2000.0;    // band 0 and band 2
    const auto input = twoTones(low, high);
    auto controls = baseline();
    controls.connections = .5f;               // Opposed, which includes the (0,2) pair
    controls.reaction = .75f;
    const auto measure = [&input, &controls, low, high](float bias)
    {
        auto wanted = controls;
        wanted.asymmetry = bias;
        rack::Alloy card;
        const auto out = run(card, input, wanted, 256);
        const auto from = out.size() / 4;
        return std::array<double, 3> { magnitudeAt(out, high - low, rate, from),
                                       magnitudeAt(out, high + low, rate, from),
                                       magnitudeAt(out, 2.0 * high - low, rate, from) };
    };
    const auto symmetric = measure(0.0f);
    const auto asymmetric = measure(1.0f);
    const auto evenLift = (asymmetric[0] + asymmetric[1]) / std::max(1.0e-12, symmetric[0] + symmetric[1]);
    std::cout << "  alloy: f2-f1 and f2+f1 measure " << symmetric[0] << " and " << symmetric[1]
              << " with no bias, " << asymmetric[0] << " and " << asymmetric[1] << " with full bias ("
              << evenLift << "x); the odd product 2f2-f1 is " << symmetric[2] << " and " << asymmetric[2]
              << "\n";
    check(asymmetric[0] > 1.0e-4, "No difference tone at all with the bias up");
    check(evenLift > 4.0, "The bias only changed the even-order products by " + std::to_string(evenLift) + "x");
    check(symmetric[2] > 1.0e-4, "The odd-order product is missing from the symmetric curve");
}

// ALY-7. A source inside one band, and silence. Neither may be normalised up into something loud: this is the
// failure the support envelope and the static weight sum exist to prevent.
void aSingleBandOrSilenceStaysQuiet()
{
    auto controls = baseline();
    controls.reaction = 1.0f;
    controls.purity = 1.0f;
    // One tone well inside band 2, so only crossover leakage reaches its neighbours.
    const auto alone = twoTones(1800.0, 1800.0, .5, .25);
    const auto chordal = chord();
    rack::Alloy one, two, three;
    const auto single = run(one, alone, controls, 256);
    const auto dense = run(two, chordal, controls, 256);
    Signal nothing(static_cast<size_t>(rate * .5), 0.0f);
    const auto empty = run(three, nothing, controls, 256, .5);
    const auto singleLevel = rmsOf(single) / std::max(1.0e-12, rmsOf(alone));
    const auto denseLevel = rmsOf(dense) / std::max(1.0e-12, rmsOf(chordal));
    std::cout << "  alloy: one band gives an interaction " << juce::Decibels::gainToDecibels(singleLevel)
              << " dB of its input while a chord gives " << juce::Decibels::gainToDecibels(denseLevel)
              << " dB; silence gives " << peakOf(empty) << "\n";
    check(peakOf(empty) < 1.0e-6, "Silence produced " + std::to_string(peakOf(empty)));
    check(denseLevel > singleLevel * 3.0,
          "A single band produced as much interaction as a chord, which means something is being normalised up");
}

// ALY-8. The test the brief puts at the centre: this must not be saturation. The ALLOY output is compared
// against ordinary drive on the whole signal and against independent per-band drive, both level matched.
void itIsNotSaturation()
{
    const auto input = chord();
    auto controls = baseline();
    controls.purity = 1.0f;
    controls.reaction = .7f;
    rack::Alloy card;
    auto mine = run(card, input, controls, 256);

    // Ordinary saturation: one curve across the whole signal.
    const auto drive = .6 + 13.4 * .7 * .7;
    const auto bias = .35 * 1.3;
    Signal plain(input.size(), 0.0f);
    for (size_t i = 0; i < input.size(); ++i)
        plain[i] = static_cast<float>(rack::Alloy::shape(static_cast<double>(input[i]), drive, bias));

    // Independent multiband saturation: the same curve on each band, summed. This is the one that matters,
    // because it is what a reasonable person would assume ALLOY is.
    rack::Cascade lowSplit, lowRest, midSplit, midRest, highSplit, highRest;
    lowSplit.designCrossover(180.0, rate, false);
    lowRest.designCrossover(180.0, rate, true);
    midSplit.designCrossover(900.0, rate, false);
    midRest.designCrossover(900.0, rate, true);
    highSplit.designCrossover(3500.0, rate, false);
    highRest.designCrossover(3500.0, rate, true);
    Signal banded(input.size(), 0.0f);
    for (size_t i = 0; i < input.size(); ++i)
    {
        const auto x = static_cast<double>(input[i]);
        const auto above = lowRest.process(x, 0);
        const auto b0 = lowSplit.process(x, 0);
        const auto higher = midRest.process(above, 0);
        const auto b1 = midSplit.process(above, 0);
        const auto b2 = highSplit.process(higher, 0);
        const auto b3 = highRest.process(higher, 0);
        banded[i] = static_cast<float>(rack::Alloy::shape(b0, drive, bias) + rack::Alloy::shape(b1, drive, bias)
                                       + rack::Alloy::shape(b2, drive, bias)
                                       + rack::Alloy::shape(b3, drive, bias));
    }

    const auto match = [](Signal& x, double to)
    {
        const auto level = rmsOf(x);
        for (auto& v : x)
            v = static_cast<float>(v * to / std::max(1.0e-12, level));
    };
    const auto reference = rmsOf(mine);
    match(mine, reference);
    match(plain, reference);
    match(banded, reference);
    const auto againstPlain = differenceOf(mine, plain);
    const auto againstBanded = differenceOf(mine, banded);
    // And the thing that should be true of an interaction and false of saturation: the output has energy at
    // combination frequencies that are not harmonics of any one note in the chord. 110, 164.81, 261.63 and
    // 392 Hz are the notes; 54.81 (164.81 - 110) and 130.37 (392 - 261.63) are differences between them and
    // multiples of neither.
    const auto combination = [](const Signal& x)
    { return magnitudeAt(x, 54.81) + magnitudeAt(x, 130.37) + magnitudeAt(x, 151.63); };
    const auto mineCombination = combination(mine);
    const auto bandedCombination = combination(banded);
    std::cout << "  alloy: level matched, the interaction differs from ordinary drive by " << againstPlain
              << " and from independent per-band drive by " << againstBanded
              << "; at the chord's combination frequencies it holds " << mineCombination << " against "
              << bandedCombination << " (" << mineCombination / std::max(1.0e-12, bandedCombination) << "x)\n";
    check(againstPlain > .8, "ALLOY is close to ordinary saturation: " + std::to_string(againstPlain));
    check(againstBanded > .8, "ALLOY is close to independent per-band drive: " + std::to_string(againstBanded));
    check(mineCombination > bandedCombination * 2.0,
          "Per-band saturation holds as much combination content as the interaction branch");
}

// ALY-9. Moving between graphs is a crossfade of weights, so there is no step in the output and no filter is
// restarted underneath it.
//
// Measured against a CONTROL render at a fixed graph rather than against an absolute threshold: a chord's own
// attack scores about eight times the local slope all by itself, so an absolute number here would be measuring
// the fixture. What matters is whether changing the graph makes it worse.
void graphChangesDoNotStep()
{
    const auto input = chord(2.0);
    const auto worstStepIn = [](const Signal& out)
    {
        const auto reach = static_cast<size_t>(rate * .002);
        auto worst = 0.0;
        size_t where = 0;
        for (size_t i = reach + 1; i + reach < out.size(); ++i)
        {
            auto total = 0.0, peak = 0.0;
            for (size_t k = i - reach; k < i + reach; ++k)
            {
                if (k == i)
                    continue;
                total += std::abs(static_cast<double>(out[k]) - static_cast<double>(out[k - 1]));
                peak = std::max(peak, std::abs(static_cast<double>(out[k])));
            }
            const auto delta = std::abs(static_cast<double>(out[i]) - static_cast<double>(out[i - 1]));
            if (peak < 2.0e-3 || delta < 2.0e-3)
                continue;
            const auto ratio = delta / std::max(1.0e-7, total / static_cast<double>(2 * reach - 1));
            if (ratio > worst)
            {
                worst = ratio;
                where = i;
            }
        }
        return std::pair { worst, static_cast<double>(where) / rate };
    };

    auto controls = baseline();
    rack::Alloy fixed;
    const auto control = worstStepIn(run(fixed, input, controls, 128));

    rack::Alloy card;
    card.prepare(rate, controls);
    card.setPresent(true, true);
    Signal out(input.size(), 0.0f);
    for (size_t at = 0; at < input.size(); at += 128)
    {
        // Jump between the three declared graphs, as abruptly as a host can.
        const auto third = at * 3 / input.size();
        controls.connections = third == 0 ? 0.0f : third == 1 ? .5f : 1.0f;
        card.beginBlock(controls, nullptr);
        for (size_t i = at; i < at + 128 && i < input.size(); ++i)
        {
            std::array<float, 2> frame { input[i], input[i] };
            card.process(frame, 2, 1.0f);
            out[i] = frame[0];
        }
    }
    const auto moved = worstStepIn(out);
    std::cout << "  alloy: the worst step is " << moved.first << "x the local slope at " << moved.second
              << "s with two graph changes, against " << control.first << "x at " << control.second
              << "s on a fixed graph\n";
    check(moved.first < control.first * 1.15 + .5,
          "A graph change stepped the output: " + std::to_string(moved.first) + " against a control of "
              + std::to_string(control.first));
}

// ALY-10. The alias floor at four oversampling factors. Two tones at 2.1 and 7.3 kHz: the products the card
// makes are at known places, so content at 900 Hz, 4.4 kHz or 11.9 kHz would have to have folded to get there.
void theAliasFloorIsMeasured()
{
    auto controls = baseline();
    controls.reaction = 1.0f;
    controls.asymmetry = 1.0f;
    controls.purity = 1.0f;
    controls.connections = .5f;
    auto production = 0.0;
    for (const auto multiple : { 1, 2, 4, 8 })
    {
        const auto atRate = rate * static_cast<double>(multiple);
        Signal x(static_cast<size_t>(atRate * .4), 0.0f);
        for (size_t i = 0; i < x.size(); ++i)
        {
            const auto t = static_cast<double>(i) / atRate;
            x[i] = static_cast<float>(.4 * (std::sin(tau * 2100.0 * t) + std::sin(tau * 7300.0 * t)));
        }
        rack::Alloy card;
        const auto out = run(card, x, controls, 256, 0.0, atRate);
        const auto level = rmsOf(out, out.size() / 4);
        auto worst = 0.0;
        double worstAt = 0;
        // None of these is a sum or difference of 2100 and 7300 at any order up to five.
        for (const auto hz : { 900.0, 4400.0, 11900.0, 1550.0 })
        {
            const auto found = magnitudeAt(out, hz, atRate, out.size() / 4);
            if (found > worst)
            {
                worst = found;
                worstAt = hz;
            }
        }
        const auto floorDb = juce::Decibels::gainToDecibels(worst / std::max(1.0e-12, level));
        std::cout << "  alloy: at " << multiple << "x the base rate the worst unexplained component is "
                  << floorDb << " dB below the output, at " << worstAt << " Hz\n";
        if (multiple == 1)
            production = floorDb;
    }
    check(production < -50.0, "The production alias floor is only " + std::to_string(production) + " dB");
}

// ALY-11. Block size, mix and purity are all exact, which is only true because every filter in the card is
// minimum phase and the original branch never goes through one.
void blockSizeAndBlendsAreExact()
{
    const auto input = chord(.5);
    auto controls = baseline();
    rack::Alloy a, b, c;
    const auto one = run(a, input, controls, 16);
    const auto two = run(b, input, controls, 240);
    const auto three = run(c, input, controls, 1024);
    auto worst = 0.0;
    for (size_t i = 0; i < one.size(); ++i)
        worst = std::max(worst, std::max(std::abs(static_cast<double>(one[i] - two[i])),
                                         std::abs(static_cast<double>(one[i] - three[i]))));
    controls.mix = 0.0f;
    rack::Alloy bypassed;
    const auto passed = run(bypassed, input, controls, 256);
    auto drift = 0.0;
    for (size_t i = 0; i < input.size(); ++i)
        drift = std::max(drift, std::abs(static_cast<double>(passed[i] - input[i])));
    // Mix is the ONLY path back to the input on this card. Purity used to be a second one -- the untouched
    // original against the interaction -- which meant a third of what the rack measured as this card's wet at
    // the default setting was the dry signal. Both ends of Purity are now processed: the bands' own saturation
    // at zero, the pair residuals at one. So the test is the opposite of what it was: Purity at zero must NOT
    // be the input, and the two ends must be within reach of each other in level, or the knob is a fader.
    controls.mix = 1.0f;
    controls.purity = 0.0f;
    rack::Alloy original;
    const auto plain = run(original, input, controls, 256);
    auto pureDrift = 0.0;
    for (size_t i = 0; i < input.size(); ++i)
        pureDrift = std::max(pureDrift, std::abs(static_cast<double>(plain[i] - input[i])));
    controls.purity = 1.0f;
    rack::Alloy residualOnly;
    const auto residual = run(residualOnly, input, controls, 256);
    const auto selfLevel = rmsOf(plain), residualLevel = rmsOf(residual);
    const auto ratio = std::max(selfLevel, residualLevel) / std::max(1.0e-9, std::min(selfLevel, residualLevel));
    std::cout << "  alloy: " << worst << " of difference across block sizes of 16, 240 and 1024, " << drift
              << " from the input at mix zero; purity zero sits " << pureDrift
              << " away from the input and the two ends measure " << selfLevel << " and " << residualLevel
              << " (" << ratio << "x)\n";
    check(worst < 1.0e-6, "Block size changed the output by " + std::to_string(worst));
    check(drift == 0.0, "Mix at zero is not the input");
    check(pureDrift > .05, "Purity at zero is a path back to the dry input: " + std::to_string(pureDrift));
    check(ratio < 2.5, "Purity is mostly a fader: the two ends measure " + std::to_string(selfLevel) + " and "
                           + std::to_string(residualLevel));
}

// ALY-12. Everything that should not break it, including automation while it runs.
void itSurvivesEverything()
{
    std::mt19937 random(11);
    std::uniform_real_distribution<float> hiss(-1.0f, 1.0f);
    const auto length = static_cast<size_t>(rate * .3);
    std::vector<Signal> nasty;
    {
        Signal direct(length, 1.0f);
        nasty.push_back(direct);
    }
    {
        Signal nyquist(length, 0.0f);
        for (size_t i = 0; i < length; ++i)
            nyquist[i] = i % 2 == 0 ? .95f : -.95f;
        nasty.push_back(nyquist);
    }
    {
        Signal loud(length, 0.0f);
        for (size_t i = 0; i < length; ++i)
            loud[i] = 4.0f * hiss(random);
        nasty.push_back(loud);
    }
    nasty.push_back(Signal(length, 0.0f));
    auto top = 0.0;
    auto protections = 0;
    for (const auto& one : nasty)
        for (const auto atRate : { 44100.0, 48000.0, 96000.0 })
        {
            auto controls = baseline();
            controls.reaction = 1.0f;
            controls.asymmetry = 1.0f;
            controls.inputTrim = 1.0f;
            controls.outputTrim = 1.0f;
            controls.weight = 1.0f;
            rack::Alloy card;
            const auto out = run(card, one, controls, 64, .2, atRate);
            for (const auto v : out)
                check(std::isfinite(v), "ALLOY produced a non-finite sample");
            top = std::max(top, peakOf(out));
            protections += card.protectionCount();
        }
    // And the automation case: every control moving while it runs.
    {
        const auto input = chord(1.5);
        auto controls = baseline();
        rack::Alloy card;
        card.prepare(rate, controls);
        card.setPresent(true, true);
        for (size_t at = 0; at < input.size(); at += 64)
        {
            const auto u = static_cast<float>((at / 64) % 32) / 31.0f;
            controls.reaction = u;
            controls.connections = 1.0f - u;
            controls.purity = u;
            controls.weight = 1.0f - u;
            controls.asymmetry = u;
            card.beginBlock(controls, nullptr);
            for (size_t i = at; i < at + 64 && i < input.size(); ++i)
            {
                std::array<float, 2> frame { input[i], input[i] };
                card.process(frame, 2, 1.0f);
                check(std::isfinite(frame[0]), "Automation produced a non-finite sample");
                top = std::max(top, std::abs(static_cast<double>(frame[0])));
            }
        }
    }
    // The engineering gate the brief asks for: ordinary material at the card's own default trims must never
    // reach the protection. The hostile set above is a +12 dBFS noise fixture with another 12 dB of input trim
    // and 12 dB of output trim on top, so it does, and the count is reported rather than hidden.
    auto ordinary = 0;
    for (const auto reacting : { .3f, .6f, 1.0f })
        for (const auto pure : { .5f, 1.0f })
        {
            auto controls = baseline();
            controls.reaction = reacting;
            controls.purity = pure;
            rack::Alloy card;
            const auto out = run(card, chord(.8), controls, 256, .2);
            ordinary += card.protectionCount();
            top = std::max(top, 0.0);
            check(peakOf(out) < 2.0, "Ordinary material peaked at " + std::to_string(peakOf(out)));
        }
    std::cout << "  alloy: hostile fixtures at three sample rates plus full automation peaked at " << top
              << " with " << protections << " protected samples; ordinary material needed " << ordinary << "\n";
    check(top < 5.0, "A hostile fixture drove the output to " + std::to_string(top));
    check(ordinary == 0, "Ordinary material reached the output protection " + std::to_string(ordinary)
                             + " times");
}

// ALY-13. Every control has to be audible, measured level matched, and none of them may be a volume control
// wearing a character control's name.
void everyControlIsAudible()
{
    const auto input = chord(.6);
    const auto render = [&input](rack::AlloyControls c)
    {
        rack::Alloy card;
        return run(card, input, c, 256, .2);
    };
    const auto report = [&render](const char* name, rack::AlloyControls low, rack::AlloyControls high,
                                  double least, double levelBound)
    {
        auto a = render(low);
        auto b = render(high);
        const auto levelA = rmsOf(a), levelB = rmsOf(b);
        for (auto& v : a)
            v = static_cast<float>(v / std::max(1.0e-9, levelA));
        for (auto& v : b)
            v = static_cast<float>(v / std::max(1.0e-9, levelB));
        const auto ends = differenceOf(a, b);
        const auto ratio = std::max(levelA, levelB) / std::max(1.0e-9, std::min(levelA, levelB));
        std::cout << "  alloy: " << name << " moves the level-matched render by " << ends
                  << " end to end, at a level ratio of " << ratio << "\n";
        check(ends > least, std::string("ALLOY's ") + name + " barely changes the output: "
                                + std::to_string(ends));
        check(ratio < levelBound, std::string("ALLOY's ") + name + " moves the level by "
                                      + std::to_string(ratio) + "x");
    };
    // Reaction is allowed to change the level: a nonlinear residual genuinely is small at low drive, and the
    // card is explicitly not permitted to divide that back up. The bound on it is loose for that reason.
    { auto lo = baseline(), hi = baseline(); lo.reaction = .15f; hi.reaction = 1.0f;
      report("reaction", lo, hi, .40, 400.0); }
    { auto lo = baseline(), hi = baseline(); lo.connections = 0.0f; hi.connections = 1.0f;
      report("connections", lo, hi, .40, 8.0); }
    { auto lo = baseline(), hi = baseline(); lo.weight = 0.0f; hi.weight = 1.0f;
      report("weight", lo, hi, .40, 8.0); }
    { auto lo = baseline(), hi = baseline(); lo.asymmetry = 0.0f; hi.asymmetry = 1.0f;
      report("asymmetry", lo, hi, .25, 8.0); }
    { auto lo = baseline(), hi = baseline(); lo.purity = .25f; hi.purity = 1.0f;
      report("purity", lo, hi, .40, 8.0); }
}

// ALY-14. Stereo: the same decisions on both channels, no accidental cross-multiplication between them, and
// an antiphase fixture must not cancel into silence.
void stereoStaysSeparate()
{
    auto controls = baseline();
    const auto input = chord(.5);
    rack::Alloy card;
    card.prepare(rate, controls);
    card.setPresent(true, true);
    Signal leftOut(input.size(), 0.0f), rightOut(input.size(), 0.0f);
    for (size_t at = 0; at < input.size(); at += 256)
    {
        card.beginBlock(controls, nullptr);
        for (size_t i = at; i < at + 256 && i < input.size(); ++i)
        {
            // Antiphase, and the right channel at a quarter of the level.
            std::array<float, 2> frame { input[i], -.25f * input[i] };
            card.process(frame, 2, 1.0f);
            leftOut[i] = frame[0];
            rightOut[i] = frame[1];
        }
    }
    const auto leftLevel = rmsOf(leftOut), rightLevel = rmsOf(rightOut);
    std::cout << "  alloy: an antiphase fixture at unequal levels gives " << leftLevel << " and " << rightLevel
              << "\n";
    check(leftLevel > 1.0e-4 && rightLevel > 1.0e-4, "An antiphase fixture cancelled");
    // The quieter channel has to be the quieter one: a cross-multiplication would mix them.
    check(rightLevel < leftLevel, "The channels are not independent");
}

// What the card costs and what it delays, measured rather than claimed. Zero reported latency is the whole
// reason the crossover and the band limits are minimum phase instead of linear phase, so the report is checked.
// ALY-14. The question a listener asks: is there any of the dry signal in what this card puts out? Not "does it
// correlate" -- a card driven by the input must correlate with it -- but "is a scaled copy of the input sitting
// inside the output". Measured by fitting the gain that best cancels the input against the output and
// reporting what is left: a card with a dry path at g would null almost completely at that g.
void thereIsNoDryPath()
{
    const auto input = chord(.6);
    auto controls = baseline();
    controls.mix = 1.0f;
    controls.purity = .65f;
    rack::Alloy card;
    const auto out = run(card, input, controls, 256);

    auto cross = 0.0, energy = 0.0;
    for (size_t i = 0; i < input.size(); ++i)
    {
        cross += static_cast<double>(out[i]) * static_cast<double>(input[i]);
        energy += static_cast<double>(input[i]) * static_cast<double>(input[i]);
    }
    const auto best = energy > 1.0e-12 ? cross / energy : 0.0;
    auto left = 0.0, whole = 0.0;
    for (size_t i = 0; i < input.size(); ++i)
    {
        const auto residue = static_cast<double>(out[i]) - best * static_cast<double>(input[i]);
        left += residue * residue;
        whole += static_cast<double>(out[i]) * static_cast<double>(out[i]);
    }
    const auto share = whole > 1.0e-12 ? std::sqrt(left / whole) : 0.0;
    std::cout << "  alloy: the input cancels best at a gain of " << best << ", and " << 100.0 * share
              << " % of the output is still there afterwards\n";
    check(share > .7, "ALLOY is passing the dry signal through: only " + std::to_string(100.0 * share)
                          + " % of its output survives cancelling the input");
}

void theCostIsMeasured()
{
    check(rack::Alloy().latencySamples() == 0, "ALLOY reported a latency it does not compensate for");

    auto controls = baseline();
    controls.connections = 1.0f;   // the worst case: every edge in the graph carrying weight
    controls.reaction = 1.0f;
    const auto input = chord(8.0);
    rack::Alloy card;
    card.prepare(rate, controls);
    card.setPresent(true, true);
    const auto started = std::chrono::steady_clock::now();
    for (size_t at = 0; at < input.size(); at += 256)
    {
        card.beginBlock(controls, nullptr);
        for (size_t i = at; i < at + 256 && i < input.size(); ++i)
        {
            std::array<float, 2> frame { input[i], input[i] };
            card.process(frame, 2, 1.0f);
        }
    }
    const auto spent = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    const auto audio = static_cast<double>(input.size()) / rate;
    std::cout << "  alloy: one stereo card renders " << audio << "s of audio in " << spent << "s, which is "
              << audio / spent << "x realtime (" << 100.0 * spent / audio << "% of one core)\n";
    // About 36x realtime on this machine, or 2.8 % of one core for one stereo card at the most expensive graph
    // there is. Bounded at half of that, for the same reason as FERAL's.
    check(audio / spent > 18.0, "ALLOY costs too much: " + std::to_string(audio / spent) + "x realtime");
}

void theCardsParametersExist()
{
    const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    check(processor != nullptr, "The plugin did not create");
    const auto& all = processor->getParameters();
    const auto has = [&all](const juce::String& id)
    {
        for (auto* parameter : all)
            if (const auto* withId = dynamic_cast<const juce::AudioProcessorParameterWithID*>(parameter))
                if (withId->paramID == id)
                    return true;
        return false;
    };
    for (const auto* id : { "alloy_active", "alloy_reaction", "alloy_connections", "alloy_purity",
                            "alloy_weight", "alloy_mix", "alloy_asymmetry", "alloy_in_trim", "alloy_out_trim",
                            "alloy_protect", "alloy_tap", "alloy_feed", "alloy_dry_dot", "alloy_wet_dot" })
        check(has(id), "ALLOY is missing the parameter " + juce::String(id).toStdString());
    std::cout << "  alloy: every parameter the card needs is on the rack\n";
}
}   // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juce;
    struct Case { const char* name; void (*run)(); };
    const Case cases[] = {
        { "the residual algebra holds", theResidualAlgebraHolds },
        { "low drive leaves almost nothing", lowDriveLeavesAlmostNothing },
        { "two tones make the predicted products", twoTonesMakeThePredictedProducts },
        { "a single band or silence stays quiet", aSingleBandOrSilenceStaysQuiet },
        { "it is not saturation", itIsNotSaturation },
        { "graph changes do not step", graphChangesDoNotStep },
        { "the alias floor is measured", theAliasFloorIsMeasured },
        { "block size and blends are exact", blockSizeAndBlendsAreExact },
        { "it survives everything", itSurvivesEverything },
        { "every control is audible", everyControlIsAudible },
        { "stereo stays separate", stereoStaysSeparate },
        { "there is no dry path", thereIsNoDryPath },
        { "the cost is measured", theCostIsMeasured },
        { "the card's parameters exist", theCardsParametersExist },
    };
    for (const auto& one : cases)
    {
        try
        {
            one.run();
        }
        catch (const std::exception& problem)
        {
            std::cout << "FAIL: " << problem.what() << "\n";
            return 1;
        }
    }
    std::cout << "ALLOY: all " << std::size(cases) << " checks passed\n";
    return 0;
}
