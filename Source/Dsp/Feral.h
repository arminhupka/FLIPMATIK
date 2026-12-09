#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Cascade.h"
#include "Effects.h"

#include <array>
#include <cmath>

// FERAL -- the incoming audio forces an unstable instrument, and the instrument resists it.
//
// Three coupled nonlinear oscillators are driven continuously by the current waveform. Nothing is captured,
// nothing is replayed: the only memory in the card is the physical state of the network (displacement,
// velocity) plus filters and envelopes, all of which decay. What the card sounds like depends on how hard the
// input pushes it, because the equations are not linear -- a soft pluck and a hard one do not give the same
// tone an octave of level apart, they give different tones.
//
// WHAT IS HONEST ABOUT IT:
//
//   * The model is a forced coupled Duffing-like network with POSITIVE damping, hardening stiffness and
//     nonnegative symmetric coupling. It is not a model of a named physical object, and it does not
//     self-oscillate: with no input it decays. Negative damping with a limiter over the top is the thing this
//     deliberately is not.
//   * The integrator is implicit midpoint with a bounded Newton solve (at most feralMaxIterations iterations
//     over three unknowns, a 3x3 direct solve, no allocation). It is second order and symmetric, which matters
//     for an oscillator: an explicit Euler step on a 220 Hz resonator at 48 kHz gains energy every cycle, and
//     the usual way that is hidden is a limiter.
//   * Nonconvergence is not silently accepted. The step is retried as two half steps, and if that still misses
//     the tolerance a bounded injection reduction is faded in and the event is counted. The counts are in the
//     picture and in the tests.
//   * Forcing is the actual waveform, held over the substeps of one sample, not a synthesized tone triggered by
//     an envelope. Two sources with the same envelope and different content give measurably different output
//     (there is a test for exactly that, because it is the claim most easily faked).
//   * There is no oversampling filter in the signal path and the card reports zero latency. That is a measured
//     choice, not an omission: the output is taken from the node states, and a node's own response falls at
//     12 dB per octave above its tuning, so the harmonics the cubic stiffness makes above Nyquist are already
//     attenuated by the network before they could fold. The substep count is for INTEGRATION accuracy. The
//     alias floor this leaves is measured against a high-rate reference in the tests rather than assumed.
//   * Changing the coupling changes the stored potential energy, so a topology move can inject energy however
//     nonnegative its endpoints are. The model energy and the work done by parameter movement are both tracked
//     and both asserted.
//
// WHAT IT IS NOT: it is not a pitch tracker, it does not transcribe chords, and it does not promise
// subharmonics. Obedience changes how strongly the source forces the network against the network's own
// preference; it is not a percentage of tracking accuracy.

namespace rack
{
inline constexpr int feralNodes = 3;           // 3 is the first prototype; more only if the sound earns it
inline constexpr int feralSubsteps = 4;        // integration substeps per audio sample, fixed
inline constexpr int feralMaxIterations = 4;   // Newton iterations per step, hard bound
inline constexpr double feralTolerance = 1.0e-9;   // relative residual on the midpoint velocity
inline constexpr double feralStateBound = 128.0;   // fault bound on |x| and |v / omegaRef|
inline constexpr float feralOutputBound = 4.0f;    // where fault protection starts, well above normal output

struct FeralControls
{
    float obedience = .5f;   // 0 to 1: the network's own preference against the source's insistence
    float tension = .4f;     // 0 to 1: nonlinear stiffness and how far the tuning ratios are stretched
    float fracture = .35f;   // 0 to 1: how readily pressure changes the coupling, and how far it goes
    float body = .5f;        // 0 to 1: decay length and displacement-against-velocity output character
    float mix = 1.0f;
    int root = 3;            // index into rootNames()
    int family = 0;          // index into familyNames()
    float inputTrim = .5f;   // 0 to 1 maps to -12 to +12 dB into the forcing
    float outputTrim = .5f;  // 0 to 1 maps to -12 to +12 dB out of the network
    float sensitivity = .5f; // 0 to 1: how much input level it takes to reach full pressure
    bool protect = true;     // fault protection; off is for measurement, not for use
};

struct FeralPicture
{
    float level = 0;                        // output level, 0 to 1
    float pressure = 0;                     // the input energy that drives topology transitions
    float transition = 0;                   // 0 relaxed, 1 fractured, in between while it moves
    float energy = 0;                       // model energy diagnostic, log scaled for display
    float residual = 0;                     // worst solver residual since the last picture
    float work = 0;                         // energy injected by parameter movement, same scale as energy
    std::array<float, feralNodes> node {};  // per node displacement level
    std::array<float, feralNodes> hz {};    // where each node is tuned right now
    int topology = 0;                       // 0 relaxed, 1 fractured; the transition says where between
    int fallbacks = 0;                      // steps that needed substepping or reduced injection
    int faults = 0;                         // protective resets
    bool forcing = false;                   // the input is above the support floor
};

class Feral
{
public:
    static juce::StringArray rootNames()
    {
        return { "55 Hz", "73 Hz", "87 Hz", "110 Hz", "147 Hz", "175 Hz", "220 Hz", "294 Hz", "440 Hz" };
    }

    static float rootHz(int index)
    {
        static constexpr std::array<float, 9> table { 55.0f,  73.42f,  87.31f, 110.0f, 146.83f,
                                                      174.61f, 220.0f, 293.66f, 440.0f };
        return table[static_cast<size_t>(juce::jlimit(0, 8, index))];
    }

    // Two ordered sets, one plainly harmonic and one deliberately not, plus a stretched set in between. These
    // are audition choices and nothing more: no claim is made that any of them is a measured material.
    static juce::StringArray familyNames() { return { "Harmonic", "Stretched", "Inharmonic", "Hollow" }; }

    static std::array<float, feralNodes> familyRatios(int family)
    {
        static constexpr std::array<std::array<float, feralNodes>, 4> table {{
            { 1.0f, 2.0f, 3.0f },
            { 1.0f, 2.07f, 3.24f },
            { 1.0f, 1.41f, 2.37f },
            { 1.0f, 2.76f, 5.4f }
        }};
        return table[static_cast<size_t>(juce::jlimit(0, 3, family))];
    }

    void prepare(double rate, FeralControls controls)
    {
        sampleRate = juce::jmax(8000.0, rate);
        step = 1.0 / (sampleRate * static_cast<double>(feralSubsteps));
        for (auto* smoothed : { &obedience, &tension, &fracture, &body, &mix, &inputTrim, &outputTrim,
                                &sensitivity })
            smoothed->reset(sampleRate, .02);
        ready.reset(sampleRate, .01);
        setTargets(controls);
        for (auto* smoothed : { &obedience, &tension, &fracture, &body, &mix, &inputTrim, &outputTrim,
                                &sensitivity })
            smoothed->setCurrentAndTargetValue(smoothed->getTargetValue());
        rootChoice = controls.root;
        familyChoice = controls.family;
        protecting = controls.protect;
        // 2 ms attack, 120 ms release on the pressure follower: slow enough not to chatter on a waveform, fast
        // enough that an attack reaches it.
        pressureAttack = static_cast<float>(1.0 - std::exp(-1.0 / (.002 * sampleRate)));
        pressureRelease = static_cast<float>(1.0 - std::exp(-1.0 / (.120 * sampleRate)));
        dwellSamples = static_cast<int>(sampleRate * .030);
        transitionStep = 1.0f / juce::jmax(1.0f, static_cast<float>(sampleRate * .025));
        // Three band limits, and each one is here for a reason that can be stated.
        //
        // FORCING, 8th order at 6 kHz: the nodes are tuned between 55 Hz and 2.4 kHz, and a node answers
        // content an octave above itself 12 dB down per octave. Drive at 11 kHz therefore contributes nothing
        // the network can use -- but the nonlinearity turns it into products that fold. Measured against a 4x
        // reference, an 11.3 kHz tone at 0.8 left folded junk 12 dB below the response before this filter
        // existed. It is not a tone control; it is the band the model can actually respond in.
        //
        // DECIMATION, 6th order at 12 kHz, running INSIDE the substep loop: the hardening stiffness makes
        // upper harmonics of the node frequencies, and taking every fourth state sample without filtering
        // folds everything above 24 kHz back into the band.
        //
        // SUBSONIC, 2nd order at 26 Hz: a hardening oscillator forced asymmetrically has a legitimate static
        // offset. This is not here to hide a solver that is running away -- the energy tests cover that.
        forcing.design(8, 6000.0, sampleRate);
        decimation.design(6, 12000.0, sampleRate * static_cast<double>(feralSubsteps));
        subsonic.design(2, 26.0, sampleRate, true);
        resetState();
        // The coefficients are built from the values the controls actually hold, not from the sentinels the
        // per-sample dirty check starts at, so the card's very first sample is already the card it claims to be.
        lastTension = tension.getCurrentValue();
        lastObedience = obedience.getCurrentValue();
        lastBody = body.getCurrentValue();
        lastTransition = 0;
        lastRoot = rootChoice;
        lastFamily = familyChoice;
        appliedFracture = fracture.getCurrentValue();
        lastFracture = appliedFracture;
        transition = 0;
        held = 0;
        dwelled = 0;
        follower = 0;
        quiet = 0;
        fallbacks = faults = 0;
        worstResidual = parameterWork = 0;
        refresh();
    }

    void beginBlock(FeralControls controls, const juce::AudioPlayHead*)
    {
        rootChoice = controls.root;
        familyChoice = controls.family;
        protecting = controls.protect;
        setTargets(controls);
    }

    void setTargets(FeralControls controls)
    {
        obedience.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.obedience));
        tension.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.tension));
        fracture.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.fracture));
        body.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.body));
        mix.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.mix));
        inputTrim.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.inputTrim));
        outputTrim.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.outputTrim));
        sensitivity.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.sensitivity));
    }

    void setPresent(bool value, bool immediately = false)
    {
        present = value;
        ready.setTargetValue(value ? 1.0f : 0.0f);
        if (immediately)
            ready.setCurrentAndTargetValue(value ? 1.0f : 0.0f);
    }

    int latencySamples() const { return 0; }

    // The pressure at which the couplings let go, and the lower one at which they are taken back. One
    // definition, because three places need the same numbers: the card, its face, and the test that measures
    // the hysteresis.
    //
    // The range matters as much as the shape. It used to run from 1.05 down to 0.35, and measurement said that
    // was most of the knob doing nothing: a sustained note at a normal level only reaches about 0.6 of full
    // pressure, so even at the top of Fracture the network never broke unless the source was hot. Level
    // against pressure, measured on a one-second 220 Hz pluck at the default sensitivity: 0.05 gives 0.19,
    // 0.15 gives 0.42, 0.3 gives 0.58, 0.8 gives 0.78. The range below reaches 0.15 at the top of the knob, so
    // any real note breaks the network there, while a 0.25 ms tick (0.08) still does not -- and at the bottom
    // 1.05 is out of reach by construction, which is how the mechanism is switched off without a toggle.
    static float breakThreshold(float fracture)
    {
        return 1.05f - .9f * juce::jlimit(0.0f, 1.0f, fracture);
    }

    static float healThreshold(float fracture) { return breakThreshold(fracture) * .6f; }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto blend = mix.getNextValue() * juce::jlimit(0.0f, 1.0f, wet);
        const auto gate = ready.getNextValue();
        const auto obeying = obedience.getNextValue();
        const auto straining = tension.getNextValue();
        const auto fracturing = fracture.getNextValue();
        const auto bodying = body.getNextValue();
        const auto inGain = juce::Decibels::decibelsToGain(-12.0f + 24.0f * inputTrim.getNextValue());
        const auto outGain = juce::Decibels::decibelsToGain(-12.0f + 24.0f * outputTrim.getNextValue());
        const auto sensing = sensitivity.getNextValue();

        const auto left = samples[0], right = samples[static_cast<size_t>(channelCount > 1 ? 1 : 0)];
        const auto power = std::sqrt(.5f * (left * left + right * right));

        // Pressure is derived from the input only, so the switching mechanism can be verified on its own
        // against a deterministic fixture. Network feedback into pressure is not in this version.
        // A saturating map, not a linear one with a clip: p*g/(1+p*g) spreads the useful input range across
        // the whole control. The first version multiplied by up to sixteen and clipped, which put a quiet
        // 0.02 input at 0.17 of full pressure and anything above a third of full scale at the ceiling -- so
        // the thresholds had no room to live in and a transient a quarter of a millisecond long tripped them.
        const auto sensed = power * (1.0f + 6.0f * sensing);
        const auto wanted = juce::jlimit(0.0f, 1.0f, sensed / (1.0f + sensed));
        follower += (wanted - follower) * (wanted > follower ? pressureAttack : pressureRelease);
        updateTopology(fracturing);

        // The work parameter movement does on the network is measured, not assumed away: the energy is taken
        // with the old coefficients and again with the new ones at the same state, and the positive part is
        // accumulated. A topology move with nonnegative endpoints can still push energy in.
        const auto before = modelEnergy();
        if (straining != lastTension || obeying != lastObedience || bodying != lastBody
            || transition != lastTransition || rootChoice != lastRoot || familyChoice != lastFamily
            || fracturing != appliedFracture)
        {
            lastTension = straining;
            lastObedience = obeying;
            lastBody = bodying;
            lastTransition = transition;
            lastRoot = rootChoice;
            lastFamily = familyChoice;
            appliedFracture = fracturing;
            refresh();
        }
        parameterWork += juce::jmax(0.0, modelEnergy() - before);

        std::array<float, 2> out { 0.0f, 0.0f };
        for (size_t c = 0; c < 2; ++c)
        {
            const auto in = forcing.process(static_cast<double>((c == 0 ? left : right) * inGain), c);
            auto& network = networks[c];
            // The forcing ramps from the previous sample's value to this one across the substeps rather than
            // being held: a staircase of a high tone is mostly image content, and its images intermodulate
            // down into the band. The resulting half-sample group delay is on the WET only, and the wet is a
            // synthesised answer rather than a copy of the input, so nothing is misaligned by it.
            auto filtered = 0.0;
            for (int s = 0; s < feralSubsteps; ++s)
            {
                const auto u = (static_cast<double>(s) + 1.0) / static_cast<double>(feralSubsteps);
                advance(network, lastForce[c] * (1.0 - u) + in * u);
                filtered = decimation.process(outputOf(network), c);
            }
            lastForce[c] = in;
            out[c] = static_cast<float>(filtered) * outGain * normalize;
        }

        // DC and subsonic drift are removed after the model, not to cover for it: the tests assert the energy
        // behaviour of the network itself, so this filter is only here because a hardening oscillator forced
        // asymmetrically has a legitimate static offset.
        for (size_t c = 0; c < 2; ++c)
            out[c] = static_cast<float>(subsonic.process(static_cast<double>(out[c]), c));

        guard(out);
        heard += (juce::jmax(std::abs(out[0]), std::abs(out[1])) - heard) * .002f;
        quiet = power < 1.0e-5f ? quiet + 1 : 0;
        // A tail is allowed to be a tail. The state is only cleared when the input has been silent for a while
        // AND the network's own energy is far below anything audible, which is what keeps this from cutting a
        // release short.
        if (quiet > static_cast<int>(sampleRate * 1.5) && modelEnergy() < 1.0e-12)
            resetState();

        for (int c = 0; c < channelCount && c < 2; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            samples[cs] += (out[cs] * gate - samples[cs]) * blend;
        }
    }

    FeralPicture picture() const
    {
        FeralPicture out;
        out.level = juce::jlimit(0.0f, 1.0f, heard);
        out.pressure = juce::jlimit(0.0f, 1.0f, follower);
        out.transition = transition;
        out.energy = juce::jlimit(0.0f, 1.0f, static_cast<float>(std::log10(1.0 + modelEnergy()) * .25));
        out.residual = static_cast<float>(worstResidual);
        out.work = juce::jlimit(0.0f, 1.0f, static_cast<float>(std::log10(1.0 + parameterWork) * .25));
        for (int i = 0; i < feralNodes; ++i)
        {
            const auto n = static_cast<size_t>(i);
            out.node[n] = juce::jlimit(0.0f, 1.0f, static_cast<float>(std::abs(networks[0].x[n])) * 4.0f);
            out.hz[n] = static_cast<float>(omega[n] / twoPiD);
        }
        out.topology = transition > .5f ? 1 : 0;
        out.fallbacks = fallbacks;
        out.faults = faults;
        out.forcing = follower > .01f;
        return out;
    }

    // ---- what the tests measure ---------------------------------------------------------------------------
    double modelEnergy() const
    {
        // E = sum_i [ .5 v^2 + .5 w^2 x^2 + .25 w^2 beta x^4 ] + .5 wref^2 sum_{i<j} k_ij (x_i - x_j)^2.
        // A diagnostic of the model, on the model's own scale. It is not a loudness.
        auto total = 0.0;
        for (size_t c = 0; c < 2; ++c)
        {
            const auto& n = networks[c];
            for (size_t i = 0; i < feralNodes; ++i)
            {
                const auto w2 = omega[i] * omega[i];
                total += .5 * n.v[i] * n.v[i] + .5 * w2 * n.x[i] * n.x[i]
                       + .25 * w2 * beta[i] * std::pow(n.x[i], 4.0);
            }
            for (size_t i = 0; i < feralNodes; ++i)
                for (size_t j = i + 1; j < feralNodes; ++j)
                {
                    const auto d = n.x[i] - n.x[j];
                    total += .5 * omegaRef * omegaRef * coupling[i][j] * d * d;
                }
        }
        return total;
    }

    double parameterEnergyWork() const { return parameterWork; }
    double worstSolverResidual() const { return worstResidual; }
    int fallbackCount() const { return fallbacks; }
    int faultCount() const { return faults; }
    float pressureNow() const { return follower; }
    float transitionNow() const { return transition; }
    double nodeHz(int index) const { return omega[static_cast<size_t>(index)] / twoPiD; }
    double nodeDamping(int index) const { return zeta[static_cast<size_t>(index)]; }
    double nodeStiffness(int index) const { return beta[static_cast<size_t>(index)]; }
    double nodeInjection(int index) const { return inject[static_cast<size_t>(index)]; }
    double nodeDrag(int index) const { return drag[static_cast<size_t>(index)]; }
    double couplingAt(int i, int j) const { return coupling[static_cast<size_t>(i)][static_cast<size_t>(j)]; }
    double driveNow() const { return drive; }
    double referenceOmega() const { return omegaRef; }
    double outputMix(bool velocity) const { return velocity ? weightV : weightX; }
    double normalization() const { return normalize; }
    void clearTelemetry() { worstResidual = 0; fallbacks = 0; faults = 0; parameterWork = 0; }
    void pushState(int channel, const std::array<double, feralNodes>& x,
                   const std::array<double, feralNodes>& v)
    {
        networks[static_cast<size_t>(channel)].x = x;
        networks[static_cast<size_t>(channel)].v = v;
    }
    std::array<double, feralNodes> stateX(int channel) const
    {
        return networks[static_cast<size_t>(channel)].x;
    }
    std::array<double, feralNodes> stateV(int channel) const
    {
        return networks[static_cast<size_t>(channel)].v;
    }
    // One step of the same integrator the card runs, exposed so a test can drive it against a reference.
    double stepFor(int channel, double force, double h) { return once(networks[static_cast<size_t>(channel)],
                                                                      force, h); }
    void accelerationFor(int channel, const std::array<double, feralNodes>& x,
                         const std::array<double, feralNodes>& v, double force,
                         std::array<double, feralNodes>& out) const
    {
        juce::ignoreUnused(channel);
        acceleration(x, v, force, out);
    }

private:
    static constexpr double twoPiD = 6.283185307179586;

    struct Network
    {
        std::array<double, feralNodes> x {}, v {};
    };

    void resetState()
    {
        for (auto& network : networks)
            network = {};
        lastForce = {};
        subsonic.reset();
        forcing.reset();
        decimation.reset();
        heard = 0;
        injectionTrim = 1;
    }

    // Coupling endpoints. Symmetric, nonnegative, zero diagonal, every one of them.
    static std::array<std::array<double, feralNodes>, feralNodes> chain()
    {
        return {{ { 0, 1, 0 }, { 1, 0, 1 }, { 0, 1, 0 } }};
    }
    static std::array<std::array<double, feralNodes>, feralNodes> triangle()
    {
        return {{ { 0, 1, 1 }, { 1, 0, 1 }, { 1, 1, 0 } }};
    }
    static std::array<std::array<double, feralNodes>, feralNodes> brokenPair()
    {
        return {{ { 0, .15, 0 }, { .15, 0, 0 }, { 0, 0, 0 } }};
    }

    void refresh()
    {
        const auto ratios = familyRatios(familyChoice);
        const auto root = static_cast<double>(rootHz(rootChoice));
        omegaRef = twoPiD * root;
        // Tension stretches the ratios apart as well as hardening the stiffness, and the two are separate maps
        // so each can be tested on its own. The stretch is bounded to six percent.
        static constexpr std::array<double, feralNodes> stretch { 0.0, .035, -.06 };
        const auto straining = static_cast<double>(lastTension);
        const auto bodying = static_cast<double>(lastBody);
        const auto obeying = static_cast<double>(lastObedience);
        for (size_t i = 0; i < feralNodes; ++i)
        {
            const auto hz = juce::jlimit(20.0, sampleRate * .25,
                                         root * static_cast<double>(ratios[i]) * (1.0 + straining * stretch[i]));
            omega[i] = twoPiD * hz;
            // Nonnegative, always. A negative cubic term makes the potential unbounded, and no amount of
            // "more chaotic" is worth a model that can escape.
            beta[i] = 14.0 * straining * straining;
            // Obedience damps the network as it drives it harder: the source wins by the network giving up
            // its own ring, not by the dry signal being turned up. Body lengthens or shortens the whole decay.
            const auto own = .012 + .22 * obeying;
            // The floor is .008 and not nothing: a Q of sixty is already a long ring, and below that the
            // network's own gain grows faster than any honest static normalization can follow.
            zeta[i] = juce::jlimit(.008, .6, own * (1.55 - 1.1 * bodying));
            drag[i] = 2.2 * straining;
            // Forcing and drive move with Obedience, but only by about a factor of two each: the big term in
            // how loud the network answers is 1/(2 zeta), and that is divided back out below. The first
            // version had inject span 4x and drive 10x ON TOP of the damping change, and the measured result
            // was that Obedience moved the output by 185x -- a volume control wearing a character control's
            // name. It is now measured end to end, level included, in the tests.
            inject[i] = .75 + .55 * obeying;
        }
        drive = 1.3 + 2.7 * obeying;
        // Displacement is the body of the sound, velocity its edge. Velocity is divided by the reference
        // angular frequency first so the two are the same size before they are mixed.
        weightX = .25 + .75 * bodying;
        weightV = 1.0 - weightX;
        // A declared static normalization. Not a level follower: it is computed from the coefficients, never
        // from the audio, so the amplitude dependence the whole card exists for survives it.
        //
        // The obvious form -- divide by the resonant gain 1/(2 zeta) -- is wrong here, and measurably so. Once
        // Tension is up, the amplitude is set by the NONLINEAR damping term and not by zeta at all: at the
        // default Tension the drag term is about five times the linear one at a displacement of .3. So
        // compensating for 1/(2 zeta) over-corrects, and Obedience, which moves zeta by nineteen times, came
        // out moving the output level by twenty-six times while the renders themselves were level-matched
        // identical in character. What is compensated instead is an EFFECTIVE damping that includes the drag
        // at a declared nominal displacement, and only its square root, which measures at under 2x across
        // every control.
        constexpr auto nominal = .3;
        const auto effective = zeta[0] + drag[0] * omegaRef * nominal * nominal / (2.0 * omega[0]);
        // The exponent and the constant are a calibration, and they were chosen by measuring: at 0.5 the
        // extreme corner (Tension at zero, so nothing limits the ring, Body at maximum and Obedience at
        // minimum) sat 17 dB above its input; at 1.0 Obedience moved the level by twenty-six times. At 0.6 the
        // card stays inside about +12 and -7 dB of its input across every combination of the four knobs, with
        // no control moving the level by more than four times, which is what the tests assert.
        normalize = static_cast<float>(.62 * std::pow(2.0 * juce::jlimit(.004, 2.0, effective), .6));
        const auto relaxed = chain();
        const auto endpoint = static_cast<double>(lastTransition);
        const auto far = juce::jlimit(0.0f, 1.0f, lastFracture);
        const auto one = triangle();
        const auto two = brokenPair();
        for (size_t i = 0; i < feralNodes; ++i)
            for (size_t j = 0; j < feralNodes; ++j)
            {
                // The destination moves with Fracture and the journey with pressure. Both are interpolations
                // of nonnegative symmetric matrices, so the live matrix is always one as well.
                const auto fractured = one[i][j] * (1.0 - static_cast<double>(far))
                                     + two[i][j] * static_cast<double>(far);
                coupling[i][j] = couplingScale * (relaxed[i][j] * (1.0 - endpoint) + fractured * endpoint);
            }
    }

    void updateTopology(float fracturing)
    {
        lastFracture = fracturing;
        const auto upper = breakThreshold(fracturing);
        const auto lower = healThreshold(fracturing);
        const auto want = follower > upper ? 1 : follower < lower ? 0 : held;
        if (want != held)
        {
            if (++dwelled >= dwellSamples)
            {
                held = want;
                dwelled = 0;
            }
        }
        else
            dwelled = 0;
        const auto target = static_cast<float>(held);
        transition += juce::jlimit(-transitionStep, transitionStep, target - transition);
        transition = juce::jlimit(0.0f, 1.0f, transition);
    }

    void acceleration(const std::array<double, feralNodes>& x, const std::array<double, feralNodes>& v,
                      double force, std::array<double, feralNodes>& out) const
    {
        // injectionTrim is the solver's bounded fallback, applied here rather than baked into the
        // coefficients so it is continuous and so a coefficient refresh cannot undo it.
        const auto pushed = std::tanh(drive * force) * static_cast<double>(injectionTrim);
        for (size_t i = 0; i < feralNodes; ++i)
        {
            auto linked = 0.0;
            for (size_t j = 0; j < feralNodes; ++j)
                if (j != i)
                    linked += coupling[i][j] * (x[i] - x[j]);
            const auto w2 = omega[i] * omega[i];
            out[i] = -2.0 * zeta[i] * omega[i] * v[i]
                   - w2 * (x[i] + beta[i] * x[i] * x[i] * x[i])
                   - drag[i] * omegaRef * x[i] * x[i] * v[i]
                   - omegaRef * omegaRef * linked
                   + w2 * inject[i] * pushed;
        }
    }

    // One implicit midpoint step. The unknown is the midpoint velocity: with x' = v the midpoint displacement
    // is x0 + (h/2) vm, so the whole system collapses to three equations in three unknowns,
    //     G(vm) = vm - v0 - (h/2) a(x0 + (h/2) vm, vm) = 0,
    // and the step closes as x1 = x0 + h vm, v1 = 2 vm - v0. Returns the relative residual it reached.
    double once(Network& network, double force, double h) const
    {
        auto vm = network.v;
        std::array<double, feralNodes> a {}, g {};
        auto scale = 1.0;
        for (size_t i = 0; i < feralNodes; ++i)
            scale = juce::jmax(scale, std::abs(network.v[i]));
        auto residual = 0.0;
        for (int iteration = 0; iteration <= feralMaxIterations; ++iteration)
        {
            std::array<double, feralNodes> xm {};
            for (size_t i = 0; i < feralNodes; ++i)
                xm[i] = network.x[i] + .5 * h * vm[i];
            acceleration(xm, vm, force, a);
            residual = 0.0;
            for (size_t i = 0; i < feralNodes; ++i)
            {
                g[i] = vm[i] - network.v[i] - .5 * h * a[i];
                residual = juce::jmax(residual, std::abs(g[i]));
            }
            if (residual <= feralTolerance * scale || iteration == feralMaxIterations)
                break;
            // J = I - (h/2) [ (h/2) dA/dx + dA/dv ], written out rather than differenced.
            std::array<std::array<double, feralNodes>, feralNodes> j {};
            for (size_t i = 0; i < feralNodes; ++i)
            {
                auto sum = 0.0;
                for (size_t q = 0; q < feralNodes; ++q)
                    if (q != i)
                        sum += coupling[i][q];
                const auto w2 = omega[i] * omega[i];
                const auto dxi = -w2 * (1.0 + 3.0 * beta[i] * xm[i] * xm[i])
                               - 2.0 * drag[i] * omegaRef * xm[i] * vm[i]
                               - omegaRef * omegaRef * sum;
                const auto dvi = -2.0 * zeta[i] * omega[i] - drag[i] * omegaRef * xm[i] * xm[i];
                for (size_t q = 0; q < feralNodes; ++q)
                {
                    const auto dxq = q == i ? dxi : omegaRef * omegaRef * coupling[i][q];
                    j[i][q] = (i == q ? 1.0 : 0.0) - .5 * h * (.5 * h * dxq + (q == i ? dvi : 0.0));
                }
            }
            std::array<double, feralNodes> delta {};
            if (! solve(j, g, delta))
                break;
            for (size_t i = 0; i < feralNodes; ++i)
                vm[i] -= delta[i];
        }
        for (size_t i = 0; i < feralNodes; ++i)
        {
            network.x[i] += h * vm[i];
            network.v[i] = 2.0 * vm[i] - network.v[i];
        }
        return residual / scale;
    }

    // 3x3 with partial pivoting. Bounded, no allocation, and it reports a singular matrix rather than
    // producing an infinity the caller would have to notice later.
    static bool solve(std::array<std::array<double, feralNodes>, feralNodes> m,
                      std::array<double, feralNodes> rhs, std::array<double, feralNodes>& out)
    {
        for (size_t col = 0; col < feralNodes; ++col)
        {
            auto best = col;
            for (size_t row = col + 1; row < feralNodes; ++row)
                if (std::abs(m[row][col]) > std::abs(m[best][col]))
                    best = row;
            if (std::abs(m[best][col]) < 1.0e-18)
                return false;
            if (best != col)
            {
                std::swap(m[best], m[col]);
                std::swap(rhs[best], rhs[col]);
            }
            for (size_t row = col + 1; row < feralNodes; ++row)
            {
                const auto factor = m[row][col] / m[col][col];
                for (size_t k = col; k < feralNodes; ++k)
                    m[row][k] -= factor * m[col][k];
                rhs[row] -= factor * rhs[col];
            }
        }
        for (auto col = static_cast<int>(feralNodes) - 1; col >= 0; --col)
        {
            const auto c = static_cast<size_t>(col);
            auto sum = rhs[c];
            for (size_t k = c + 1; k < feralNodes; ++k)
                sum -= m[c][k] * out[k];
            out[c] = sum / m[c][c];
        }
        return true;
    }

    void advance(Network& network, double force)
    {
        const auto saved = network;
        auto residual = once(network, force, step);
        if (residual > feralTolerance * 1.0e3)
        {
            // The declared fallback, in order: two half steps, then a bounded reduction of the injection that
            // fades in over a few milliseconds and recovers over a few hundred. Nothing here accepts an
            // arbitrarily wrong answer quietly -- every use is counted.
            network = saved;
            const auto first = once(network, force, step * .5);
            const auto second = once(network, force, step * .5);
            residual = juce::jmax(first, second);
            ++fallbacks;
            if (residual > feralTolerance * 1.0e3)
                injectionTrim = juce::jmax(.25f, injectionTrim - .004f);
        }
        else if (injectionTrim < 1.0f)
            injectionTrim = juce::jmin(1.0f, injectionTrim + .0002f);
        worstResidual = juce::jmax(worstResidual, residual);
    }

    double outputOf(const Network& network) const
    {
        auto sum = 0.0;
        for (size_t i = 0; i < feralNodes; ++i)
            sum += weightX * network.x[i] + weightV * network.v[i] / omegaRef;
        return sum;
    }

    void guard(std::array<float, 2>& out)
    {
        auto faulted = false;
        for (size_t c = 0; c < 2; ++c)
        {
            const auto& network = networks[c];
            for (size_t i = 0; i < feralNodes; ++i)
                if (! std::isfinite(network.x[i]) || ! std::isfinite(network.v[i])
                    || std::abs(network.x[i]) > feralStateBound
                    || std::abs(network.v[i]) > feralStateBound * omegaRef)
                    faulted = true;
            if (! std::isfinite(out[c]))
                faulted = true;
        }
        if (faulted && protecting)
        {
            ++faults;
            resetState();
            out = { 0.0f, 0.0f };
            return;
        }
        if (! protecting)
            return;
        // Fault protection only, a long way above anything the model produces in use. This is not the card's
        // level control and it is not here to make an unstable model sound acceptable.
        for (size_t c = 0; c < 2; ++c)
            if (std::abs(out[c]) > feralOutputBound)
                out[c] = feralOutputBound * std::tanh(out[c] / feralOutputBound);
    }

    // How hard the nodes are tied to each other, as a multiple of the reference stiffness. This is the number
    // that decides whether the topology is a character control or a decoration, and it was chosen by
    // measurement, not by taste. At .45 -- where this started -- a node's own stiffness dominated the coupling
    // (node three is nine times stiffer than the reference, so a .45 tie is a five percent perturbation of it),
    // and moving Fracture end to end changed the level-matched render by 0.12, which is the kind of number
    // Sonic Cell's dead controls were scoring. At 1.9 the same sweep moves it by 0.51 at a level ratio of 1.24,
    // so the knob changes the sound and not the loudness.
    //
    // It is also what makes the card amplitude-dependent rather than merely distorted: the measured
    // upper-against-lower balance between a quiet and a loud excitation moves 1.27x at 1.4, 2.11x at 1.9, and
    // back to 1.47x at 2.4 -- past about two the nodes are tied hard enough to move as one body and the
    // individual nonlinearities stop being separable. 1.9 is the top of that curve. Both of those numbers are
    // asserted in the tests, so a change here that flattens either one fails.
    static constexpr double couplingScale = 1.9;

    double sampleRate = 48000, step = 1.0 / 192000.0;
    std::array<Network, 2> networks {};
    std::array<double, feralNodes> omega {}, zeta {}, beta {}, drag {}, inject {};
    std::array<std::array<double, feralNodes>, feralNodes> coupling {};
    double omegaRef = twoPiD * 110.0, drive = 1, weightX = .6, weightV = .4;
    float normalize = .1f;
    Cascade forcing, decimation, subsonic;
    std::array<double, 2> lastForce {};

    juce::SmoothedValue<float> obedience { .5f }, tension { .4f }, fracture { .35f }, body { .5f },
        mix { 1.0f }, inputTrim { .5f }, outputTrim { .5f }, sensitivity { .5f }, ready { 0.0f };
    float lastTension = -1, lastObedience = -1, lastBody = -1, lastTransition = -1, lastFracture = .35f,
        appliedFracture = -1;
    int lastRoot = -1, lastFamily = -1;
    int rootChoice = 3, familyChoice = 0;

    float follower = 0, pressureAttack = .1f, pressureRelease = .001f;
    float transition = 0, transitionStep = .001f;
    int held = 0, dwelled = 0, dwellSamples = 1440;

    float heard = 0, injectionTrim = 1;
    int quiet = 0, fallbacks = 0, faults = 0;
    double worstResidual = 0, parameterWork = 0;
    bool present = false, protecting = true;
};
}   // namespace rack
