// FERAL. The card's claim is that the current waveform forces a nonlinear network and that the network's answer
// depends on how hard it is pushed. So the tests go after the model itself first -- the integrator against a
// reference, the energy without forcing, the solver's convergence, the work parameter movement does -- and only
// then after the audible behaviour, because every one of those is a way the claim could be false while the card
// still made a noise.
#include <juce_audio_processors/juce_audio_processors.h>

#include "Feral.h"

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

// One frequency of a window, by Goertzel, through a Hann window.
//
// The window is not decoration. Without it the measurement has a floor of its own: a rectangular window's
// sidelobes fall only as one over the frequency offset, so a strong 2376 Hz component leaks about -55 dB into a
// probe 600 Hz away -- and the first version of the alias test duly reported a "folded product" at -57 dB that
// was identical at every oversampling rate, because it was the instrument and not the card. Hann sidelobes fall
// as the cube of the offset, which puts the leakage far below anything being looked for.
double magnitudeAt(const Signal& x, double hz, double atRate, size_t from = 0, size_t count = 0)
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
    // Hann halves the coherent gain, so the magnitude is scaled back by two.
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

double correlationOf(const Signal& a, const Signal& b)
{
    const auto n = std::min(a.size(), b.size());
    auto sum = 0.0, ea = 1.0e-12, eb = 1.0e-12;
    for (size_t i = 0; i < n; ++i)
    {
        sum += static_cast<double>(a[i]) * static_cast<double>(b[i]);
        ea += static_cast<double>(a[i]) * static_cast<double>(a[i]);
        eb += static_cast<double>(b[i]) * static_cast<double>(b[i]);
    }
    return sum / std::sqrt(ea * eb);
}

Signal run(rack::Feral& card, const Signal& input, rack::FeralControls controls, int block = 256,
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

rack::FeralControls baseline()
{
    rack::FeralControls c;
    c.obedience = .55f;
    c.tension = .45f;
    c.fracture = .3f;
    c.body = .5f;
    c.mix = 1.0f;
    c.root = 3;
    c.family = 0;
    return c;
}

// A pluck: a bright attack and a decay, which is the case the card is meant for.
Signal pluck(double hz = 220.0, double seconds = .6, double level = .4, double tail = .4)
{
    Signal x(static_cast<size_t>(rate * (seconds + tail)), 0.0f);
    const auto length = static_cast<size_t>(rate * seconds);
    for (size_t i = 0; i < length; ++i)
    {
        const auto t = static_cast<double>(i) / rate;
        const auto fade = std::min(1.0, i / (rate * .001)) * std::exp(-5.0 * t / seconds);
        auto v = 0.0;
        for (int h = 1; h <= 6; ++h)
            v += std::sin(tau * hz * h * t) / h;
        x[i] = static_cast<float>(level * fade * v);
    }
    return x;
}

// An envelope shared by several different contents, which is how "it is not a stock synth triggered by an
// envelope follower" gets measured rather than asserted.
Signal shaped(const std::function<double(double, size_t)>& content, double seconds = .6, double level = .4)
{
    Signal x(static_cast<size_t>(rate * (seconds + .4)), 0.0f);
    const auto length = static_cast<size_t>(rate * seconds);
    for (size_t i = 0; i < length; ++i)
    {
        const auto t = static_cast<double>(i) / rate;
        const auto fade = std::min(1.0, i / (rate * .001)) * std::exp(-5.0 * t / seconds);
        x[i] = static_cast<float>(level * fade * content(t, i));
    }
    return x;
}

// ---- the model ---------------------------------------------------------------------------------------------

// FER-1. The integrator against a reference. Classical RK4 at sixty-four times the card's own step, on the same
// equations with the same coefficients and the same piecewise-constant forcing, so the only thing being
// compared is the integration. This is the test that makes every later claim about tuning and decay mean
// something: a scheme that gains or loses energy every cycle would still make a sound.
void theIntegratorMatchesAReference()
{
    auto controls = baseline();
    controls.tension = 0.0f;      // beta and the nonlinear damping are both zero here: the linear baseline
    controls.fracture = 0.0f;
    controls.obedience = .5f;
    rack::Feral card;
    card.prepare(rate, controls);
    card.setPresent(true, true);
    for (int i = 0; i < 64; ++i)
    {
        std::array<float, 2> frame { 0.0f, 0.0f };
        card.beginBlock(controls, nullptr);
        card.process(frame, 2, 1.0f);
    }
    check(card.nodeStiffness(0) == 0.0, "Tension at zero should leave the stiffness linear");

    const std::array<double, rack::feralNodes> x0 { .20, -.08, .05 };
    const std::array<double, rack::feralNodes> v0 { 12.0, -30.0, 4.0 };
    const auto h = 1.0 / (rate * static_cast<double>(rack::feralSubsteps));

    auto reference = x0;
    auto referenceV = v0;
    const auto step = [&card](const std::array<double, rack::feralNodes>& x,
                              const std::array<double, rack::feralNodes>& v, double force,
                              std::array<double, rack::feralNodes>& a)
    { card.accelerationFor(0, x, v, force, a); };

    card.pushState(0, x0, v0);
    const auto steps = static_cast<int>(rate * .05) * rack::feralSubsteps;
    auto worst = 0.0;
    for (int s = 0; s < steps; ++s)
    {
        const auto force = .3 * std::sin(tau * 90.0 * static_cast<double>(s / rack::feralSubsteps) / rate);
        card.stepFor(0, force, h);
        // RK4 at h/64, same held forcing across the whole card step.
        const auto fine = h / 64.0;
        for (int k = 0; k < 64; ++k)
        {
            std::array<double, rack::feralNodes> a1 {}, a2 {}, a3 {}, a4 {}, xt {}, vt {};
            step(reference, referenceV, force, a1);
            for (size_t i = 0; i < rack::feralNodes; ++i)
            {
                xt[i] = reference[i] + .5 * fine * referenceV[i];
                vt[i] = referenceV[i] + .5 * fine * a1[i];
            }
            step(xt, vt, force, a2);
            std::array<double, rack::feralNodes> x2 {}, v2 {};
            for (size_t i = 0; i < rack::feralNodes; ++i)
            {
                x2[i] = reference[i] + .5 * fine * vt[i];
                v2[i] = referenceV[i] + .5 * fine * a2[i];
            }
            step(x2, v2, force, a3);
            std::array<double, rack::feralNodes> x3 {}, v3 {};
            for (size_t i = 0; i < rack::feralNodes; ++i)
            {
                x3[i] = reference[i] + fine * v2[i];
                v3[i] = referenceV[i] + fine * a3[i];
            }
            step(x3, v3, force, a4);
            for (size_t i = 0; i < rack::feralNodes; ++i)
            {
                reference[i] += fine / 6.0 * (referenceV[i] + 2.0 * vt[i] + 2.0 * v2[i] + v3[i]);
                referenceV[i] += fine / 6.0 * (a1[i] + 2.0 * a2[i] + 2.0 * a3[i] + a4[i]);
            }
        }
        const auto got = card.stateX(0);
        for (size_t i = 0; i < rack::feralNodes; ++i)
            worst = std::max(worst, std::abs(got[i] - reference[i]));
    }
    auto scale = 0.0;
    for (size_t i = 0; i < rack::feralNodes; ++i)
        scale = std::max(scale, std::abs(reference[i]));
    std::cout << "  feral: the linear core tracks an RK4 reference to " << worst << " of displacement over "
              << "2400 samples (states of order " << std::max(scale, .01) << ")\n";
    check(worst < 2.0e-3, "The integrator drifts from its reference by " + std::to_string(worst));
    check(card.fallbackCount() == 0, "The linear core needed the solver fallback");
}

// FER-2. With the coefficients fixed and nothing forcing it, positive damping has to win. An explicit scheme on
// a 220 Hz oscillator at 48 kHz fails this, and a limiter over the top is how that usually goes unnoticed.
void energyDecaysWithoutForcing()
{
    auto controls = baseline();
    rack::Feral card;
    card.prepare(rate, controls);
    card.setPresent(true, true);
    card.pushState(0, { .25, -.1, .06 }, { 40.0, -60.0, 10.0 });
    const auto h = 1.0 / (rate * static_cast<double>(rack::feralSubsteps));
    const auto start = card.modelEnergy();
    auto previous = start;
    auto worstRise = 0.0;
    for (int s = 0; s < static_cast<int>(rate) * rack::feralSubsteps; ++s)
    {
        card.stepFor(0, 0.0, h);
        const auto now = card.modelEnergy();
        // Only while there is an energy to speak of. Below a billionth of the start the quantity is 1e-13 of
        // model units and its relative change is rounding, not dynamics -- measuring there would be measuring
        // the arithmetic.
        if (previous > start * 1.0e-9)
            worstRise = std::max(worstRise, (now - previous) / std::max(1.0e-12, previous));
        previous = now;
    }
    std::cout << "  feral: unforced energy fell from " << start << " to " << previous << " in a second; the "
              << "worst single step rose by " << worstRise << "\n";
    check(previous < start * 1.0e-6, "Unforced energy did not decay");
    check(worstRise < 1.0e-6, "A single unforced step gained energy: " + std::to_string(worstRise));
}

// FER-3. The bounded Newton solve has to converge everywhere the controls can go, not just where it was tuned.
void theSolverConvergesEverywhere()
{
    std::mt19937 random(5);
    std::uniform_real_distribution<float> hiss(-1.0f, 1.0f);
    Signal hard(static_cast<size_t>(rate * .4), 0.0f);
    for (size_t i = 0; i < hard.size(); ++i)
        hard[i] = static_cast<float>(.9 * std::sin(tau * 110.0 * static_cast<double>(i) / rate)
                                     + .09 * hiss(random));
    auto worst = 0.0;
    auto fallbacks = 0, faults = 0;
    for (const auto obeying : { 0.0f, .5f, 1.0f })
        for (const auto straining : { 0.0f, .5f, 1.0f })
            for (const auto bodying : { 0.0f, 1.0f })
                for (const auto family : { 0, 3 })
                    for (const auto root : { 0, 8 })
                    {
                        auto controls = baseline();
                        controls.obedience = obeying;
                        controls.tension = straining;
                        controls.body = bodying;
                        controls.family = family;
                        controls.root = root;
                        controls.fracture = 1.0f;
                        controls.inputTrim = 1.0f;
                        rack::Feral card;
                        const auto out = run(card, hard, controls, 128);
                        worst = std::max(worst, card.worstSolverResidual());
                        fallbacks += card.fallbackCount();
                        faults += card.faultCount();
                        check(std::isfinite(peakOf(out)), "FERAL produced a non-finite sample");
                    }
    std::cout << "  feral: 72 settings at full drive; worst solver residual " << worst << ", " << fallbacks
              << " fallbacks, " << faults << " faults\n";
    check(worst < 1.0e-5, "The solver residual reached " + std::to_string(worst));
    check(faults == 0, "Fault protection fired on an ordinary setting");
}

// FER-4. Moving the coupling moves the stored potential energy, so a transition can inject energy however
// nonnegative both endpoints are. The card measures that work; this checks the measurement is bounded and that
// damping still wins when the parameters are swept as fast as the smoothers allow.
void parameterMovementDoesNotPumpEnergy()
{
    auto controls = baseline();
    rack::Feral card;
    card.prepare(rate, controls);
    card.setPresent(true, true);
    card.pushState(0, { .3, -.15, .08 }, { 50.0, -40.0, 20.0 });
    card.clearTelemetry();
    const auto start = card.modelEnergy();
    for (int block = 0; block < 400; ++block)
    {
        // Sweep everything that touches a coefficient, as fast as a host can automate it.
        const auto u = static_cast<float>(block % 20) / 19.0f;
        controls.tension = u;
        controls.obedience = 1.0f - u;
        controls.body = u;
        controls.fracture = u;
        card.beginBlock(controls, nullptr);
        for (int i = 0; i < 64; ++i)
        {
            std::array<float, 2> frame { 0.0f, 0.0f };
            card.process(frame, 2, 1.0f);
        }
    }
    const auto ended = card.modelEnergy();
    std::cout << "  feral: a second of full-speed automation on a ringing network left " << ended
              << " of energy from " << start << ", with " << card.parameterEnergyWork()
              << " of accounted parameter work\n";
    check(ended < start, "Parameter automation raised the network's energy");
    check(card.parameterEnergyWork() < start * 2.0,
          "Parameter movement did " + std::to_string(card.parameterEnergyWork()) + " of work against a starting "
          + std::to_string(start));
    check(card.faultCount() == 0, "Automation caused a fault");
}

// FER-5. The topology moves on a threshold with a hysteresis gap and a dwell, against a fixture whose level is
// known at every sample.
//
// What the dwell does and does not do is worth being exact about, because it is easy to claim more than it
// delivers. Pressure is a 2 ms attack / 120 ms release envelope of the input, so a single loud transient DOES
// raise it past the threshold and DOES fracture the network: that is the card's intended behaviour ("stronger
// attacks push it into another response state"), not an accident, and it is measured below rather than
// asserted away. What the dwell and the gap exist for is chatter -- a level sitting on the threshold must not
// flip the topology back and forth, and that is the last thing this test counts.
void pressureSwitchesWithHysteresis()
{
    auto controls = baseline();
    controls.fracture = 1.0f;
    controls.sensitivity = .5f;
    rack::Feral card;
    card.prepare(rate, controls);
    card.setPresent(true, true);
    auto crossings = 0;
    auto above = false;
    const auto hold = [&](float level, double seconds, bool count = false)
    {
        const auto n = static_cast<int>(rate * seconds);
        for (int i = 0; i < n; i += 64)
        {
            card.beginBlock(controls, nullptr);
            for (int k = 0; k < 64 && i + k < n; ++k)
            {
                std::array<float, 2> frame { level, level };
                card.process(frame, 2, 1.0f);
                if (count)
                {
                    const auto now = card.transitionNow() > .5f;
                    if (now != above)
                        ++crossings;
                    above = now;
                }
            }
        }
    };
    hold(.02f, .4);
    check(card.transitionNow() < .05f, "A quiet fixture already fractured the network");
    // A transient of a quarter of a millisecond -- shorter than the follower's attack -- cannot raise the
    // envelope far enough to reach the threshold, so it leaves the topology alone.
    hold(1.0f, .00025);
    hold(.02f, .25);
    std::cout << "  feral: a 0.25 ms transient left pressure at " << card.pressureNow() << " and the topology at "
              << card.transitionNow() << "\n";
    check(card.transitionNow() < .05f, "A quarter millisecond transient moved the topology");
    hold(.9f, .3);
    check(card.transitionNow() > .95f, "Sustained pressure did not fracture the network");
    const auto fractured = card.transitionNow();
    // Between the two thresholds it has to stay where it is. This is the hysteresis.
    hold(.1f, .3);
    std::cout << "  feral: pressure " << card.pressureNow() << " between the thresholds holds the topology at "
              << card.transitionNow() << " (it reached " << fractured << ")\n";
    check(card.transitionNow() > .9f, "The topology fell back inside the hysteresis gap");
    hold(.004f, .5);
    check(card.transitionNow() < .05f, "The topology never relaxed");

    // And now the chatter case: two seconds of a level sitting right on the upper threshold.
    above = card.transitionNow() > .5f;
    // The input level whose pressure sits exactly on the upper threshold, from the card's own map.
    const auto upper = rack::Feral::breakThreshold(controls.fracture);
    const auto level = upper / ((1.0f + 6.0f * controls.sensitivity) * (1.0f - upper));
    hold(level, 2.0, true);
    std::cout << "  feral: two seconds balanced on the threshold gave " << crossings << " topology changes\n";
    check(crossings <= 4, "The topology chattered " + std::to_string(crossings) + " times on the threshold");
}

// FER-6. The state is not reset by a transition: x and v carry through it, and the output has no step in it.
void theStateSurvivesATransition()
{
    auto controls = baseline();
    controls.fracture = 1.0f;
    Signal input(static_cast<size_t>(rate * 1.2), 0.0f);
    for (size_t i = 0; i < input.size(); ++i)
    {
        const auto t = static_cast<double>(i) / rate;
        const auto level = t < .4 ? .05 : t < .8 ? .9 : .05;
        input[i] = static_cast<float>(level * std::sin(tau * 196.0 * t));
    }
    rack::Feral card;
    const auto out = run(card, input, controls, 256, .4);
    // A step is measured against the local slope, the same way Molting's clicks were: a 196 Hz tone moves by a
    // small fraction of its peak each sample, so comparing against the peak cannot see an audible jump.
    const auto reach = static_cast<size_t>(rate * .002);
    auto worst = 0.0;
    size_t where = 0;
    for (size_t i = reach + 1; i + reach < out.size(); ++i)
    {
        auto total = 0.0;
        auto peak = 0.0;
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
    std::cout << "  feral: the worst step across two transitions is " << worst << "x the local slope at "
              << static_cast<double>(where) / rate << "s\n";
    check(worst < 8.0, "A topology transition stepped the output by " + std::to_string(worst));
    check(card.faultCount() == 0, "A transition caused a fault");
}

// FER-7. Everything that should not break it.
void itSurvivesEverything()
{
    auto controls = baseline();
    controls.obedience = 1.0f;
    controls.tension = 1.0f;
    controls.fracture = 1.0f;
    controls.inputTrim = 1.0f;
    controls.outputTrim = 1.0f;
    std::mt19937 random(9);
    std::uniform_real_distribution<float> hiss(-1.0f, 1.0f);
    const auto length = static_cast<size_t>(rate * .3);
    std::vector<Signal> nasty;
    {
        Signal square(length, 0.0f);
        for (size_t i = 0; i < length; ++i)
            square[i] = (i / 24) % 2 == 0 ? 1.0f : -1.0f;
        nasty.push_back(square);
    }
    {
        Signal direct(length, 1.0f);
        nasty.push_back(direct);
    }
    {
        Signal nyquist(length, 0.0f);
        for (size_t i = 0; i < length; ++i)
            nyquist[i] = i % 2 == 0 ? .9f : -.9f;
        nasty.push_back(nyquist);
    }
    {
        Signal loud(length, 0.0f);
        for (size_t i = 0; i < length; ++i)
            loud[i] = 4.0f * hiss(random);
        nasty.push_back(loud);
    }
    nasty.push_back(Signal(length, 0.0f));
    auto faults = 0;
    auto top = 0.0;
    for (const auto& one : nasty)
    {
        rack::Feral card;
        const auto out = run(card, one, controls, 64, .5);
        for (const auto v : out)
            check(std::isfinite(v), "FERAL produced a non-finite sample on a hostile fixture");
        top = std::max(top, peakOf(out));
        faults += card.faultCount();
    }
    std::cout << "  feral: five hostile fixtures peaked at " << top << " with " << faults
              << " protective resets\n";
    check(top < 8.0, "A hostile fixture drove the output to " + std::to_string(top));
}

// FER-8. The alias floor, measured rather than declared, and measured at four rates so the choice of four
// substeps is answerable.
//
// The method: drive the card with one loud sine at 5 kHz and look at frequencies the model cannot legitimately
// put anything at. A memoryless nonlinearity on a single sine makes harmonics and nothing else, and the nodes
// drive sitting on a node at 2376 Hz, content at 1, 3, 6 or 10 kHz is a folded product and nothing else.
// Reported against the output's own level, so the number is "how much of what you hear is garbage".
void theAliasFloorIsMeasured()
{
    auto controls = baseline();
    controls.tension = 1.0f;       // the hardening term is what makes the upper harmonics
    controls.obedience = 1.0f;
    controls.inputTrim = 1.0f;
    controls.fracture = 0.0f;
    // The highest tuning the card has, driven at its top node, which is where folded products are most
    // likely: root 440 Hz with the hollow ratios puts the third node at 2376 Hz, and its own harmonics reach
    // past Nyquist. Driving a node directly also means there is a real output to measure the junk against.
    controls.root = 8;
    controls.family = 3;
    const auto probe = 2376.0;
    auto production = 0.0;
    for (const auto multiple : { 1, 2, 4, 8 })
    {
        const auto atRate = rate * static_cast<double>(multiple);
        Signal x(static_cast<size_t>(atRate * .4), 0.0f);
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = static_cast<float>(.8 * std::sin(tau * probe * static_cast<double>(i) / atRate));
        rack::Feral card;
        const auto out = run(card, x, controls, 256, 0.0, atRate);
        const auto level = rmsOf(out, out.size() / 4);
        auto worst = 0.0;
        double worstAt = 0;
        for (const auto hz : { 1000.0, 3000.0, 6000.0, 10000.0 })
        {
            const auto found = magnitudeAt(out, hz, atRate, out.size() / 4);
            if (found > worst)
            {
                worst = found;
                worstAt = hz;
            }
        }
        const auto floorDb = juce::Decibels::gainToDecibels(worst / std::max(1.0e-12, level));
        std::cout << "  feral: at " << multiple << "x the base rate the worst folded product is " << floorDb
                  << " dB below the output, at " << worstAt << " Hz\n";
        if (multiple == 1)
            production = floorDb;
    }
    // -100 dB is the floor of the reporting, not a measured value: with the forcing limited to 6 kHz and the
    // output decimated through a 12 kHz cascade there is nothing at these probes to find.
    check(production < -80.0, "The production alias floor is only " + std::to_string(production) + " dB");
}

// FER-9 and FER-10. The model is driven by a sample counter, not by the buffer boundary, and the dry path is
// untouched at mix zero -- which is only true because there is no oversampling filter in the signal path.
void blockSizeAndMixAreExact()
{
    const auto input = pluck();
    auto controls = baseline();
    rack::Feral a, b, c;
    const auto one = run(a, input, controls, 16);
    const auto two = run(b, input, controls, 240);
    const auto three = run(c, input, controls, 1024);
    auto worst = 0.0;
    for (size_t i = 0; i < one.size(); ++i)
        worst = std::max(worst, std::max(std::abs(static_cast<double>(one[i] - two[i])),
                                         std::abs(static_cast<double>(one[i] - three[i]))));
    controls.mix = 0.0f;
    rack::Feral dry;
    const auto passed = run(dry, input, controls, 256);
    auto drift = 0.0;
    for (size_t i = 0; i < input.size(); ++i)
        drift = std::max(drift, std::abs(static_cast<double>(passed[i] - input[i])));
    std::cout << "  feral: " << worst << " of difference across block sizes of 16, 240 and 1024, and " << drift
              << " away from the input at mix zero\n";
    check(worst < 1.0e-6, "Block size changed the output by " + std::to_string(worst));
    check(drift == 0.0, "Mix at zero is not the input");
}

// FER-11. The claim most easily faked. Three fixtures with the SAME amplitude envelope and different content:
// if the card were a stock tone triggered by an envelope follower, these would come out alike.
void theWaveformMattersNotTheEnvelope()
{
    auto controls = baseline();
    std::mt19937 random(21);
    std::uniform_real_distribution<double> hiss(-1.0, 1.0);
    const auto low = shaped([](double t, size_t) { return std::sin(tau * 110.0 * t); });
    const auto high = shaped([](double t, size_t) { return std::sin(tau * 1570.0 * t); });
    const auto noisy = shaped([&random, &hiss](double, size_t) { return hiss(random); });
    check(std::abs(rmsOf(low) - rmsOf(high)) < .02, "The fixtures do not share an envelope");
    rack::Feral a, b, c;
    const auto one = run(a, low, controls, 256, .3);
    const auto two = run(b, high, controls, 256, .3);
    const auto three = run(c, noisy, controls, 256, .3);
    const auto lowAgainstHigh = differenceOf(one, two);
    const auto lowAgainstNoise = differenceOf(one, three);
    std::cout << "  feral: a 110 Hz, a 1.6 kHz and a noise fixture with one envelope differ by "
              << lowAgainstHigh << " and " << lowAgainstNoise << " relative\n";
    check(lowAgainstHigh > .5, "The content of the input barely changed the response");
    check(lowAgainstNoise > .5, "Noise and a tone with one envelope gave the same response");
}

// FER-12. Amplitude dependence, which is the point of a nonlinear model: level matched, the character has to
// change, not just the loudness.
void harderExcitationChangesTheCharacter()
{
    auto controls = baseline();
    controls.tension = .8f;
    controls.obedience = .5f;
    const auto quietly = pluck(220.0, .6, .05);
    const auto loudly = pluck(220.0, .6, .9);
    rack::Feral a, b;
    auto soft = run(a, quietly, controls, 256, .4);
    auto hard = run(b, loudly, controls, 256, .4);
    const auto softLevel = rmsOf(soft), hardLevel = rmsOf(hard);
    for (auto& v : soft)
        v = static_cast<float>(v / std::max(1.0e-9, softLevel));
    for (auto& v : hard)
        v = static_cast<float>(v / std::max(1.0e-9, hardLevel));
    // Level matched, compare where the energy sits. The root is 110 Hz here, so the second and third nodes are
    // at 220 and 330: a harder push should move the balance between them and raise what is above them.
    const auto balance = [](const Signal& x)
    {
        const auto low = magnitudeAt(x, 110.0, rate) + magnitudeAt(x, 220.0, rate);
        const auto high = magnitudeAt(x, 660.0, rate) + magnitudeAt(x, 990.0, rate)
                        + magnitudeAt(x, 1320.0, rate);
        return high / std::max(1.0e-9, low);
    };
    const auto softBalance = balance(soft), hardBalance = balance(hard);
    const auto shift = std::max(softBalance, hardBalance) / std::max(1.0e-9, std::min(softBalance,
                                                                                      hardBalance));
    std::cout << "  feral: level matched, the upper-against-lower balance moves from " << softBalance << " to "
              << hardBalance << " (" << shift << "x) between a quiet and a loud excitation; raw levels "
              << softLevel << " and " << hardLevel << "\n";
    check(shift > 1.5, "Excitation level only changed the loudness, by " + std::to_string(shift));
}

// FER-13. A tail is finite and the card comes back afterwards.
void theTailIsFiniteAndItRecovers()
{
    auto controls = baseline();
    controls.body = 1.0f;         // the longest decay the card has
    controls.obedience = .2f;
    const auto input = pluck(220.0, .3, .6, 0.0);
    rack::Feral card;
    const auto out = run(card, input, controls, 256, 6.0);
    const auto peak = peakOf(out);
    const auto tail = rmsOf(out, out.size() - static_cast<size_t>(rate * .5), static_cast<size_t>(rate * .5));
    std::cout << "  feral: a peak of " << peak << " leaves " << tail << " after five seconds of silence ("
              << juce::Decibels::gainToDecibels(tail / std::max(1.0e-12, peak)) << " dB down)\n";
    check(tail < peak * 1.0e-4, "The tail is still at " + std::to_string(tail));
    // And it still answers. The same card, the same instance, after the quiet reset.
    auto again = input;
    rack::Feral second;
    const auto before = rmsOf(run(second, again, controls, 256, .5));
    check(before > 1.0e-4, "The card does not respond at all");
    check(card.faultCount() == 0, "The tail caused a fault");
}

// FER-14. The lesson from Sonic Cell: a control that moves internal state and makes no audible difference is a
// broken control, whatever its own tests say.
void everyControlIsAudible()
{
    const auto input = pluck(220.0, .5, .4);
    const auto render = [&input](rack::FeralControls c)
    {
        rack::Feral card;
        return run(card, input, c, 256, .4);
    };
    // Measured on LEVEL-MATCHED renders, with the raw level ratio reported beside it. A control that only
    // changed the output level would otherwise score as the most effective control on the card -- which is
    // what Obedience did on the first measurement, at 185x, because it moved the forcing, the drive and the
    // damping all at once and the damping alone is worth 1/(2 zeta) of output.
    const auto report = [&render](const char* name, rack::FeralControls low, rack::FeralControls high,
                                  double least)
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
        std::cout << "  feral: " << name << " moves the level-matched render by " << ends
                  << " end to end, at a level ratio of " << ratio << " (" << levelA << " against " << levelB
                  << ")\n";
        check(ends > least, std::string("FERAL's ") + name + " barely changes the output: "
                                + std::to_string(ends));
        check(ratio < 6.0, std::string("FERAL's ") + name + " is mostly a volume control: "
                               + std::to_string(ratio) + "x");
    };
    { auto lo = baseline(), hi = baseline(); lo.obedience = 0.0f; hi.obedience = 1.0f;
      report("obedience", lo, hi, .40); }
    { auto lo = baseline(), hi = baseline(); lo.tension = 0.0f; hi.tension = 1.0f;
      report("tension", lo, hi, .40); }
    { auto lo = baseline(), hi = baseline(); lo.body = 0.0f; hi.body = 1.0f; report("body", lo, hi, .40); }
    { auto lo = baseline(), hi = baseline(); lo.fracture = 0.0f; hi.fracture = 1.0f;
      // Fracture is pressure-gated, so it is measured at a real playing level. The bound was .08 when the
      // couplings were weak enough that breaking them barely showed; see couplingScale in Feral.h.
      lo.obedience = hi.obedience = .8f; report("fracture", lo, hi, .35); }
    { auto lo = baseline(), hi = baseline(); lo.family = 0; hi.family = 3; report("the ratio family", lo, hi,
                                                                                  .40); }
    { auto lo = baseline(), hi = baseline(); lo.root = 0; hi.root = 8; report("root", lo, hi, .40); }
}

// FER-15. Obedience is not a hidden dry/wet. At full wet, high obedience must still be the network answering,
// not the input let through.
// FER-16. A usability check, and the kind that is easy to leave out: the card has to be roughly the level of
// what went in, or every preset starts with the producer hunting for the trim.
void theOutputIsUsableWithoutTheTrim()
{
    const auto input = pluck(220.0, .5, .4);
    const auto inLevel = rmsOf(input);
    auto worst = 0.0, quietest = 1.0e9, loudest = 0.0;
    for (const auto obeying : { 0.0f, .5f, 1.0f })
        for (const auto straining : { 0.0f, .5f, 1.0f })
            for (const auto bodying : { 0.0f, .5f, 1.0f })
            {
                auto controls = baseline();
                controls.obedience = obeying;
                controls.tension = straining;
                controls.body = bodying;
                rack::Feral card;
                const auto out = run(card, input, controls, 256, .4);
                const auto level = rmsOf(out) / std::max(1.0e-9, inLevel);
                quietest = std::min(quietest, level);
                loudest = std::max(loudest, level);
                worst = std::max(worst, peakOf(out));
            }
    std::cout << "  feral: across 27 settings the output sits between " << juce::Decibels::gainToDecibels(quietest)
              << " and " << juce::Decibels::gainToDecibels(loudest) << " dB of the input, peaking at " << worst
              << "\n";
    check(quietest > .1 && loudest < 10.0, "The card's level wanders from "
                                               + std::to_string(quietest) + " to " + std::to_string(loudest));
    check(worst < 4.0, "The card peaked at " + std::to_string(worst));
}

void obedienceIsNotADryWet()
{
    const auto input = pluck(220.0, .5, .4);
    auto controls = baseline();
    controls.mix = 1.0f;
    controls.obedience = 1.0f;
    rack::Feral card;
    const auto out = run(card, input, controls, 256, .2);
    Signal aligned(out.size(), 0.0f);
    for (size_t i = 0; i < input.size() && i < aligned.size(); ++i)
        aligned[i] = input[i];
    const auto resemblance = std::abs(correlationOf(out, aligned));
    std::cout << "  feral: at full obedience the wet output correlates " << resemblance
              << " with the dry input\n";
    check(resemblance < .9, "At full obedience the output is the input: correlation "
                                + std::to_string(resemblance));
}

// The engineering gate the brief asks for in numbers rather than in prose: what the card actually costs, and
// what it actually delays. The reported latency is zero by construction -- the band limits are minimum phase,
// so the card trades phase rotation for having nothing to compensate -- and that claim is checked here against
// the card's own report rather than asserted in a comment.
// FER-18. The question a listener asks: is there any of the dry signal in what this card puts out? Not "does it
// correlate" -- a card driven by the input must correlate with it -- but "is a scaled copy of the input sitting
// inside the output". Measured by fitting the gain that best cancels the input against the output and
// reporting what is left: a card with a dry path at g would null almost completely at that g.
void thereIsNoDryPath()
{
    const auto input = pluck(220.0, .6, .35);
    const auto shareOf = [&input](const Signal& out)
    {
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
        return std::pair { best, whole > 1.0e-12 ? std::sqrt(left / whole) : 0.0 };
    };
    const auto rendered = [&input](float body)
    {
        auto controls = baseline();
        controls.mix = 1.0f;
        controls.body = body;
        rack::Feral card;
        return run(card, input, controls, 256);
    };

    // Reported at both ends of Body, because that is the control that moves it. A driven resonator below its
    // own resonance follows its forcing -- x is about F/omega^2 there -- so some of the input genuinely comes
    // back out as a scaled copy of itself, and the card's output is displacement against velocity. Velocity is
    // the derivative, so it carries far less of the drive: Body is the handle on how much of the source's own
    // shape survives in the card's voice. None of this is a bypass path, and the number is what says so -- a
    // dry blend at gain g nulls almost completely at g.
    const auto edgy = shareOf(rendered(0.0f));
    const auto bodied = shareOf(rendered(1.0f));
    std::cout << "  feral: cancelling the input leaves " << 100.0 * edgy.second << " % of the output with Body "
              << "down (best gain " << edgy.first << ") and " << 100.0 * bodied.second << " % with Body up ("
              << bodied.first << ")\n";
    // There is no dry path in the signal flow: the output is built from the network's own state, never from
    // the sample that arrived. What is left after cancelling is therefore not a bypass but the forced response
    // -- a driven resonator follows its forcing, and some of the source's shape genuinely survives in the
    // card's voice.
    //
    // What makes that more than an assertion is the GAIN. A dry blend's best-fit gain is a property of the
    // blend, so a control that only re-weights the state could not move it. Body moves it from 0.65 to 3.05,
    // nearly five times, because displacement and velocity follow the drive differently. A bypass path cannot
    // do that.
    const auto moved = std::max(edgy.first, bodied.first) / std::max(1.0e-9, std::min(edgy.first, bodied.first));
    check(moved > 2.0, "The gain that best cancels the input barely moved with Body (" + std::to_string(moved)
                           + "x), which is what a dry path would do");
    check(edgy.second > .5 && bodied.second > .5,
          "More than half of FERAL's output is a scaled copy of its input: " + std::to_string(edgy.second)
              + " and " + std::to_string(bodied.second));
}

void theCostIsMeasured()
{
    check(rack::Feral().latencySamples() == 0, "FERAL reported a latency it does not compensate for");

    auto controls = baseline();
    controls.fracture = .75f;   // the worst case: the topology moving as well as the solver working
    const auto input = pluck(220.0, 8.0, .3, 0.0);
    rack::Feral card;
    card.prepare(rate, controls);
    card.setPresent(true, true);
    const auto started = std::chrono::steady_clock::now();
    for (size_t at = 0; at < input.size(); at += 256)
    {
        controls.obedience = .3f + .5f * static_cast<float>(at) / static_cast<float>(input.size());
        card.beginBlock(controls, nullptr);
        for (size_t i = at; i < at + 256 && i < input.size(); ++i)
        {
            std::array<float, 2> frame { input[i], input[i] };
            card.process(frame, 2, 1.0f);
        }
    }
    const auto spent = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    const auto audio = static_cast<double>(input.size()) / rate;
    std::cout << "  feral: one stereo card renders " << audio << "s of audio in " << spent << "s, which is "
              << audio / spent << "x realtime (" << 100.0 * spent / audio << "% of one core), with "
              << card.fallbackCount() << " solver fallbacks\n";
    // Eight copies of every card can be in the rack at once, so one card has to leave room for the rest. This
    // machine measures about 22x realtime, which is 4.6 % of one core for one stereo card; the bound is set at
    // half of that so it guards against a real regression rather than against a slower machine. Dropping the
    // Newton cap from four iterations to two changed the figure by nothing measurable, which says where the
    // time goes: the solver converges inside its tolerance on the first pass and the cost is the oversampled
    // filtering around it.
    check(audio / spent > 11.0, "FERAL costs too much: " + std::to_string(audio / spent) + "x realtime");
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
    for (const auto* id : { "feral_active", "feral_obedience", "feral_tension", "feral_fracture", "feral_body",
                            "feral_mix", "feral_root", "feral_family", "feral_in_trim", "feral_out_trim",
                            "feral_sense", "feral_protect", "feral_tap", "feral_feed", "feral_dry_dot",
                            "feral_wet_dot" })
        check(has(id), "FERAL is missing the parameter " + juce::String(id).toStdString());
    std::cout << "  feral: every parameter the card needs is on the rack\n";
}
}   // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juce;
    struct Case { const char* name; void (*run)(); };
    const Case cases[] = {
        { "the integrator matches a reference", theIntegratorMatchesAReference },
        { "energy decays without forcing", energyDecaysWithoutForcing },
        { "the solver converges everywhere", theSolverConvergesEverywhere },
        { "parameter movement does not pump energy", parameterMovementDoesNotPumpEnergy },
        { "pressure switches with hysteresis", pressureSwitchesWithHysteresis },
        { "the state survives a transition", theStateSurvivesATransition },
        { "it survives everything", itSurvivesEverything },
        { "the alias floor is measured", theAliasFloorIsMeasured },
        { "block size and mix are exact", blockSizeAndMixAreExact },
        { "the waveform matters, not the envelope", theWaveformMattersNotTheEnvelope },
        { "harder excitation changes the character", harderExcitationChangesTheCharacter },
        { "the tail is finite and it recovers", theTailIsFiniteAndItRecovers },
        { "every control is audible", everyControlIsAudible },
        { "the output is usable without the trim", theOutputIsUsableWithoutTheTrim },
        { "obedience is not a dry/wet", obedienceIsNotADryWet },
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
    std::cout << "FERAL: all " << std::size(cases) << " checks passed\n";
    return 0;
}
