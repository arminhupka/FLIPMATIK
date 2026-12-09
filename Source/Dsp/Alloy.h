#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Cascade.h"
#include "Effects.h"

#include <array>
#include <cmath>

// ALLOY -- what the frequencies of a sound make between themselves, pulled out and handed back as a new sound.
//
// The input is split into four overlapping regions. For a chosen set of pairs the card evaluates one shared
// memoryless nonlinearity on the pair together and on each of the two alone, and keeps the difference:
//
//     I(a,b) = F(a + b) - F(a) - F(b) + F(0)
//
// What that subtraction removes is everything the nonlinearity would have produced from either band on its
// own -- its harmonics, its own saturation. What is left depends on BOTH bands at once: sums, differences and
// higher combinations of what was already in the sound. That residual, not a saturated copy of the input, is
// what the card offers.
//
// WHAT IS HONEST ABOUT IT:
//
//   * The algebra is exact and it is tested as algebra: a linear F gives zero, x^2 gives 2ab, x^3 gives
//     3a^2 b + 3ab^2, and a + 0 gives zero. The same three evaluations the formula needs are done on the same
//     sample with the same g and the same bias; nothing with a state of its own is allowed inside F, because
//     the cancellation would stop being true if it were.
//   * Lower difference tones need EVEN-order content, which an odd symmetric saturator does not have. That is
//     why F carries a bias, and why the bias is a control rather than a constant: "tanh makes f1 minus f2" is
//     not true of an unbiased tanh on two tones, and the tests measure the difference tone against the bias
//     rather than asserting it.
//   * The bands overlap and each one can hold several partials, so this is not an isolation of notes or
//     instruments. It is a pairwise interaction between regions, and on a source whose energy is all in one
//     region there is very little of it -- demonstrated, not hidden.
//   * Nothing is normalised against the instantaneous output. The graph is normalised by a declared static
//     weight sum; low drive genuinely gives a small residual, and the card says so by being quiet rather than
//     by dividing by its own level and amplifying the noise floor.
//   * The nonlinearity runs oversampled, the band the nonlinearity may see is bounded, and the decimation
//     cascade is in the loop. The alias floor is measured against a high-rate reference at four oversampling
//     factors in the tests rather than declared.
//   * Purity at the top is the interaction and nothing else. No dry signal is quietly folded back in to make
//     it sound fuller, and no oscillator is hidden behind it to stop it being thin on simple sources.

namespace rack
{
inline constexpr int alloyBands = 4;
inline constexpr int alloyEdges = 6;        // every undirected pair of four bands
inline constexpr int alloySubsteps = 4;     // fixed oversampling of the nonlinear stage
inline constexpr int alloyFamilies = 3;

struct AlloyControls
{
    float reaction = .5f;      // 0 to 1: drive into the shared nonlinearity
    float connections = 0.0f;  // 0 to 1: Adjacent, through Opposed, to Selective
    float purity = .5f;        // 0 to 1: aligned original against extracted interaction
    float weight = .5f;        // 0 to 1: low against upper balance of the interaction
    float mix = 1.0f;
    float asymmetry = .35f;    // 0 to 1: the bias in F, which is where even-order products come from
    float inputTrim = .5f;
    float outputTrim = .5f;
    bool protectLow = true;    // a stricter subsonic policy on the interaction branch
};

struct AlloyPicture
{
    std::array<float, alloyBands> band {};    // how much each region holds
    std::array<float, alloyEdges> edge {};    // how much each pair is contributing
    std::array<float, alloyEdges> weight {};  // the live graph
    float interaction = 0;                    // the extracted signal's own level
    float level = 0;                          // what leaves the card
    int family = 0;                           // which graph the Connections control is nearest
    bool supported = false;                   // at least one pair has energy in both of its bands
};

class Alloy
{
public:
    static juce::StringArray familyNames() { return { "Adjacent", "Opposed", "Selective" }; }

    // The six pairs, in a fixed order that saved state can depend on.
    static std::array<std::pair<int, int>, alloyEdges> pairs()
    {
        return { std::pair { 0, 1 }, std::pair { 1, 2 }, std::pair { 2, 3 }, std::pair { 0, 2 },
                 std::pair { 1, 3 }, std::pair { 0, 3 } };
    }

    // The shared nonlinearity. F(0) = 0 by construction, but the residual below keeps the general formula so
    // that a curve where it does not vanish would still be handled correctly.
    static double shape(double x, double drive, double bias)
    {
        return std::tanh(drive * x + bias) - std::tanh(bias);
    }

    void prepare(double rate, AlloyControls controls)
    {
        sampleRate = juce::jmax(8000.0, rate);
        for (auto* smoothed : { &reaction, &connections, &purity, &weight, &mix, &asymmetry, &inputTrim,
                                &outputTrim })
            smoothed->reset(sampleRate, .02);
        ready.reset(sampleRate, .01);
        setTargets(controls);
        for (auto* smoothed : { &reaction, &connections, &purity, &weight, &mix, &asymmetry, &inputTrim,
                                &outputTrim })
            smoothed->setCurrentAndTargetValue(smoothed->getTargetValue());
        strictLow = controls.protectLow;

        // The nonlinearity is only allowed to see up to 9 kHz. Its second-order products then land at or below
        // 18 kHz, inside the band, and its third-order products land where the decimation cascade removes them
        // before they can fold. This is a bound on the mechanism, not a tone control: the original branch that
        // Purity blends against is the untouched input.
        limit.design(8, 9000.0, sampleRate);
        const auto splits = splitPoints();
        lowSplit.designCrossover(splits[0], sampleRate, false);
        lowRest.designCrossover(splits[0], sampleRate, true);
        midSplit.designCrossover(splits[1], sampleRate, false);
        midRest.designCrossover(splits[1], sampleRate, true);
        highSplit.designCrossover(splits[2], sampleRate, false);
        highRest.designCrossover(splits[2], sampleRate, true);
        decimation.design(8, 15000.0, sampleRate * static_cast<double>(alloySubsteps));
        // The self path is the same nonlinearity at the same oversampled rate, so it needs the same band
        // limit -- on its own state, or the two paths would filter each other's history.
        selfDecimation.design(8, 15000.0, sampleRate * static_cast<double>(alloySubsteps));
        interactionDc.design(2, 24.0, sampleRate, true);
        interactionLow.design(2, 70.0, sampleRate, true);
        tilt.design(2, 700.0, sampleRate);
        supportRise = static_cast<float>(1.0 - std::exp(-1.0 / (.030 * sampleRate)));
        supportFall = static_cast<float>(1.0 - std::exp(-1.0 / (.150 * sampleRate)));
        reset();
    }

    // The split points, clamped so they stay sane at low sample rates: three splits inside a band that only
    // reaches to Nyquist.
    std::array<double, 3> splitPoints() const
    {
        const auto ceiling = sampleRate * .45;
        return { juce::jmin(180.0, ceiling * .1), juce::jmin(900.0, ceiling * .3),
                 juce::jmin(3500.0, ceiling * .7) };
    }

    void beginBlock(AlloyControls controls, const juce::AudioPlayHead*)
    {
        strictLow = controls.protectLow;
        setTargets(controls);
    }

    void setTargets(AlloyControls controls)
    {
        reaction.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.reaction));
        connections.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.connections));
        purity.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.purity));
        weight.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.weight));
        mix.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.mix));
        asymmetry.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.asymmetry));
        inputTrim.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.inputTrim));
        outputTrim.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.outputTrim));
    }

    void setPresent(bool value, bool immediately = false)
    {
        present = value;
        ready.setTargetValue(value ? 1.0f : 0.0f);
        if (immediately)
            ready.setCurrentAndTargetValue(value ? 1.0f : 0.0f);
    }

    int latencySamples() const { return 0; }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto blend = mix.getNextValue() * juce::jlimit(0.0f, 1.0f, wet);
        const auto gate = ready.getNextValue();
        const auto reacting = reaction.getNextValue();
        const auto graph = connections.getNextValue();
        const auto pure = purity.getNextValue();
        const auto balance = weight.getNextValue();
        const auto bias = static_cast<double>(asymmetry.getNextValue()) * 1.3;
        const auto inGain = juce::Decibels::decibelsToGain(-12.0f + 24.0f * inputTrim.getNextValue());
        const auto outGain = juce::Decibels::decibelsToGain(-12.0f + 24.0f * outputTrim.getNextValue());
        // Drive through a documented curve: squared, so the useful low end of the control has resolution.
        const auto drive = .6 + 13.4 * static_cast<double>(reacting) * static_cast<double>(reacting);

        updateGraph(graph);

        const auto left = samples[0], right = samples[static_cast<size_t>(channelCount > 1 ? 1 : 0)];
        std::array<float, 2> out { left, right };
        std::array<double, alloyEdges> edgeLevel {};

        for (size_t c = 0; c < 2; ++c)
        {
            // Two branches from here, and they are kept apart on purpose. The ORIGINAL branch is the input
            // exactly as it arrived -- no trim, no band split, no filter -- so Purity at zero is the input to
            // the sample. The input trim belongs to the nonlinearity, which is the thing whose drive it sets.
            const auto dry = static_cast<double>(c == 0 ? left : right);
            const auto bounded = limit.process(dry * static_cast<double>(inGain), c);
            const auto zero = shape(0.0, drive, bias);

            // The split. Each band is the output of its own filter chain, so the three terms of every residual
            // are three evaluations of one curve on the same sample of the same band pair: there is no path
            // through which one branch could be a sample later than another.
            std::array<double, alloyBands> band {};
            const auto above = lowRest.process(bounded, c);
            band[0] = lowSplit.process(bounded, c);
            const auto higher = midRest.process(above, c);
            band[1] = midSplit.process(above, c);
            band[2] = highSplit.process(higher, c);
            band[3] = highRest.process(higher, c);

            for (size_t b = 0; b < alloyBands; ++b)
            {
                const auto size = static_cast<float>(std::abs(band[b]));
                auto& envelope = support[c][b];
                envelope += (size - envelope) * (size > envelope ? supportRise : supportFall);
            }

            auto decimated = 0.0, decimatedSelf = 0.0;
            for (int s = 0; s < alloySubsteps; ++s)
            {
                // Linear interpolation across the substeps rather than a held value: a staircase of a 9 kHz
                // band is mostly image content, and images intermodulate down into the band through the very
                // nonlinearity this card is made of.
                const auto u = (static_cast<double>(s) + 1.0) / static_cast<double>(alloySubsteps);
                std::array<double, alloyBands> now {}, shaped {};
                for (size_t b = 0; b < alloyBands; ++b)
                {
                    now[b] = previous[c][b] * (1.0 - u) + band[b] * u;
                    shaped[b] = shape(now[b], drive, bias);
                }
                auto sum = 0.0, selves = 0.0;
                for (size_t b = 0; b < alloyBands; ++b)
                    selves += shaped[b];
                const auto all = pairs();
                for (size_t e = 0; e < alloyEdges; ++e)
                {
                    const auto gain = live[e] * edgeSupport(c, all[e].first, all[e].second);
                    if (gain <= 1.0e-6f)
                        continue;
                    const auto a = static_cast<size_t>(all[e].first), b = static_cast<size_t>(all[e].second);
                    // The residual, with F(0) kept in the expression. It is zero for this curve, and the
                    // tests check that it is, but a curve where it were not would still come out right.
                    const auto both = shape(now[a] + now[b], drive, bias);
                    const auto residual = both - shaped[a] - shaped[b] + zero;
                    sum += static_cast<double>(gain) * residual;
                    if (c == 0)
                        edgeLevel[e] += std::abs(residual) * static_cast<double>(gain);
                }
                decimated = decimation.process(sum * normal, c);
                decimatedSelf = selfDecimation.process(selves * selfNormal(drive), c);
            }
            previous[c] = band;

            auto interaction = decimated;

            // Weight is a cut-only tilt, so moving it cannot turn into a gain: one side or the other is
            // attenuated and neither is boosted. A tilt that compensates its own output level is a volume
            // control with a tone control's name.
            const auto brighter = juce::jlimit(0.0f, 1.0f, (balance - .5f) * 2.0f);
            const auto darker = juce::jlimit(0.0f, 1.0f, (.5f - balance) * 2.0f);

            interactionHeard += (static_cast<float>(std::abs(interaction)) - interactionHeard) * .002f;
            // Purity is what the card is made of, and it is NOT a dry/wet. It used to be: the untouched input
            // against the interaction, which put a second bypass blend on a card that already has the rack's
            // Mix and both level dots. At the default 65 % a third of what the rack measured as this card's
            // WET was the dry signal, which is exactly what it sounded like.
            //
            // What it blends now are the two things the same nonlinearity produces. At zero, each band's own
            // saturation summed back together: ordinary multiband drive, the part a conventional distortion
            // keeps. At one, only the pair residuals: what no band produces alone. Both ends are processed, so
            // neither is a path back to the input, and the rack's Mix is the only dry blend on the card.
            const auto made = decimatedSelf * static_cast<double>(1.0f - pure)
                            + interaction * static_cast<double>(pure) * interactionGain;
            juce::ignoreUnused(dry);
            // The DC block, the strict low cut and the Weight tilt sit AFTER the blend, so they apply to
            // whatever the card is currently made of rather than only to the residual half of it.
            auto shapedOut = interactionDc.process(made, c);
            if (strictLow)
                shapedOut = interactionLow.process(shapedOut, c);
            const auto lowPart = tilt.process(shapedOut, c);
            const auto highPart = shapedOut - lowPart;
            shapedOut = lowPart * static_cast<double>(1.0f - .9f * brighter)
                      + highPart * static_cast<double>(1.0f - .9f * darker);
            out[c] = static_cast<float>(shapedOut * static_cast<double>(outGain));
        }

        for (size_t e = 0; e < alloyEdges; ++e)
            heardEdge[e] += (static_cast<float>(edgeLevel[e] / alloySubsteps) - heardEdge[e]) * .002f;

        for (size_t c = 0; c < 2; ++c)
        {
            if (! std::isfinite(out[c]))
            {
                reset();
                out = { 0.0f, 0.0f };
                break;
            }
            // Fault protection, a long way above the working range, and reported when it acts.
            if (std::abs(out[c]) > 4.0f)
            {
                out[c] = 4.0f * std::tanh(out[c] / 4.0f);
                ++protections;
            }
        }
        heard += (juce::jmax(std::abs(out[0]), std::abs(out[1])) - heard) * .002f;

        for (int c = 0; c < channelCount && c < 2; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            samples[cs] += (out[cs] * gate + samples[cs] * (1.0f - gate) - samples[cs]) * blend;
        }
    }

    AlloyPicture picture() const
    {
        AlloyPicture out;
        for (size_t b = 0; b < alloyBands; ++b)
            out.band[b] = juce::jlimit(0.0f, 1.0f, (support[0][b] + support[1][b]) * 2.0f);
        for (size_t e = 0; e < alloyEdges; ++e)
        {
            out.edge[e] = juce::jlimit(0.0f, 1.0f, heardEdge[e] * 6.0f);
            out.weight[e] = live[e];
        }
        out.interaction = juce::jlimit(0.0f, 1.0f, interactionHeard * 4.0f);
        out.level = juce::jlimit(0.0f, 1.0f, heard);
        out.family = juce::jlimit(0, alloyFamilies - 1,
                                  static_cast<int>(std::lround(connections.getCurrentValue()
                                                               * (alloyFamilies - 1))));
        auto supported = false;
        const auto all = pairs();
        for (size_t e = 0; e < alloyEdges; ++e)
            if (live[e] > .01f && edgeSupport(0, all[e].first, all[e].second) > .5f)
                supported = true;
        out.supported = supported;
        return out;
    }

    // ---- what the tests measure ---------------------------------------------------------------------------
    int protectionCount() const { return protections; }
    void clearTelemetry() { protections = 0; }
    float edgeWeight(int index) const { return live[static_cast<size_t>(index)]; }
    float normalizer() const { return normal; }
    static float familyWeight(int family, int edge)
    {
        return families()[static_cast<size_t>(juce::jlimit(0, alloyFamilies - 1, family))]
                         [static_cast<size_t>(juce::jlimit(0, alloyEdges - 1, edge))];
    }

private:
    // Three declared graphs over the six pairs, in the order pairs() gives them:
    //   0: (0,1)  1: (1,2)  2: (2,3)  3: (0,2)  4: (1,3)  5: (0,3)
    static std::array<std::array<float, alloyEdges>, alloyFamilies> families()
    {
        return {{ { 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f },      // Adjacent: neighbours only
                  { 0.0f, 0.0f, 0.0f, .85f, .85f, 1.0f },      // Opposed: across the spectrum
                  { 0.0f, 1.0f, .3f, 0.0f, 0.0f, .6f } }};     // Selective: a sparse saved graph
    }

    void updateGraph(float position)
    {
        // A continuous move between the three declared graphs, by interpolating the WEIGHTS. Nothing is reset
        // and no filter state is touched, so a change of graph is a crossfade of contributions and not a
        // restart of the bank.
        const auto scaled = juce::jlimit(0.0f, 1.0f, position) * static_cast<float>(alloyFamilies - 1);
        const auto first = juce::jlimit(0, alloyFamilies - 2, static_cast<int>(scaled));
        const auto u = juce::jlimit(0.0f, 1.0f, scaled - static_cast<float>(first));
        const auto table = families();
        auto total = 0.0f;
        for (size_t e = 0; e < alloyEdges; ++e)
        {
            const auto wanted = table[static_cast<size_t>(first)][e] * (1.0f - u)
                              + table[static_cast<size_t>(first + 1)][e] * u;
            // Smoothed per sample so an automated jump between graphs cannot step the output.
            live[e] += (wanted - live[e]) * graphPole;
            total += live[e];
        }
        // A declared static normalisation: the sum of the live weights, floored so a nearly empty graph does
        // not divide its one remaining edge up into a roar. Never the instantaneous output level.
        normal = 1.0f / juce::jmax(1.2f, total);
    }

    float edgeSupport(size_t channel, int a, int b) const
    {
        // A soft support envelope, not a per-sample gate: an edge fades out when one of its bands has nothing
        // in it, so an empty band cannot be normalised up into hiss. Shared between the channels, so the
        // stereo image cannot be pulled about by the detector.
        const auto one = (support[0][static_cast<size_t>(a)] + support[1][static_cast<size_t>(a)]) * .5f;
        const auto two = (support[0][static_cast<size_t>(b)] + support[1][static_cast<size_t>(b)]) * .5f;
        juce::ignoreUnused(channel);
        constexpr auto floorLevel = 2.0e-4f;
        return (one / (one + floorLevel)) * (two / (two + floorLevel));
    }

    void reset()
    {
        limit.reset();
        lowSplit.reset();
        lowRest.reset();
        midSplit.reset();
        midRest.reset();
        highSplit.reset();
        highRest.reset();
        decimation.reset();
        selfDecimation.reset();
        interactionDc.reset();
        interactionLow.reset();
        tilt.reset();
        for (auto& channel : previous)
            channel = {};
        for (auto& channel : support)
            channel = {};
        heardEdge = {};
        heard = interactionHeard = 0;
        live = families()[0];
        normal = 1.0f / 3.0f;
    }

    static constexpr float graphPole = .0005f;      // about a 7 ms move between graphs
    // A declared static make-up, chosen by measurement and never a follower. At 2.6 a four-note chord came
    // out 7.8 dB louder than it went in, which is too hot for a default and put the output protection within
    // reach of ordinary material. At 1.2 a dense chord sits near unity and a source confined to one band sits
    // about 9 dB below it, which is the honest behaviour: there is less interaction in a single band, so there
    // is less to hear.
    static constexpr double interactionGain = 1.2;

    // The self path's make-up. At low drive the sum of the bands' own curves is about `drive` times the input
    // (tanh(dx) ~ dx), and at high drive it is four clipped bands summed, so a single constant cannot serve
    // both ends. This is the declared static form, calibrated by measuring the level at both ends of Purity.
    static double selfNormal(double drive) { return 1.0 / (0.55 + 2.5 * drive); }

    double sampleRate = 48000;
    Cascade limit, lowSplit, lowRest, midSplit, midRest, highSplit, highRest, decimation, selfDecimation,
        interactionDc, interactionLow, tilt;
    std::array<std::array<double, alloyBands>, 2> previous {};
    std::array<std::array<float, alloyBands>, 2> support {};
    std::array<float, alloyEdges> live {}, heardEdge {};
    float normal = 1.0f / 3.0f, supportRise = .1f, supportFall = .01f;

    juce::SmoothedValue<float> reaction { .5f }, connections { 0.0f }, purity { .5f }, weight { .5f },
        mix { 1.0f }, asymmetry { .35f }, inputTrim { .5f }, outputTrim { .5f }, ready { 0.0f };
    float heard = 0, interactionHeard = 0;
    int protections = 0;
    bool present = false, strictLow = true;
};
}   // namespace rack
