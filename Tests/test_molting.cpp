// MOLTING. The card's claim is that each event follows a bounded transformation graph through two to four
// rendering states, so the tests are about the graph first and the sound second. Three of them carry most of the
// weight: that Mutation at zero is the input sample for sample, that time and pitch move independently, and that
// the last stage is audibly a DIFFERENT articulation from the body rather than the same cloud at a new level.
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "Molting.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
using Signal = std::vector<float>;
using Frames = std::vector<std::array<float, 2>>;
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

double peakOf(const Signal& x)
{
    auto top = 0.0;
    for (const auto v : x)
        top = std::max(top, std::abs(static_cast<double>(v)));
    return top;
}

// The pitch of a window. This is the measuring instrument, so it carries the same two corrections the card's own
// tracker needed: an octave guard (normalised autocorrelation peaks almost as high at twice the true period, so
// the plain argmax reports a note an octave or a fifth out) and parabolic interpolation (an integer lag is 46
// cents wide at 440 Hz). It returns 0 rather than a guess when the window has no periodicity, so a test can tell
// "it moved" apart from "it could not be measured".
double pitchOf(const Signal& x, size_t from, size_t count)
{
    if (from >= x.size())
        return 0;
    const auto window = juce::jmin(count, x.size() - from);
    if (window < 1200)
        return 0;
    auto zero = 1.0e-12;
    for (size_t i = 0; i < window; ++i)
        zero += static_cast<double>(x[from + i]) * x[from + i];
    const size_t shortest = 40, longest = juce::jmin(window / 2, size_t { 700 });
    std::vector<double> score(longest + 2, 0.0);
    auto best = 0.0;
    auto bestLag = size_t { 0 };
    for (size_t lag = shortest; lag <= longest; ++lag)
    {
        auto sum = 0.0, energy = 1.0e-12;
        for (size_t i = 0; i + lag < window; ++i)
        {
            const auto a = static_cast<double>(x[from + i]);
            const auto b = static_cast<double>(x[from + i + lag]);
            sum += a * b;
            energy += b * b;
        }
        score[lag] = sum / std::sqrt(zero * energy);
        if (score[lag] > best)
        {
            best = score[lag];
            bestLag = lag;
        }
    }
    if (bestLag == 0 || best < .4)
        return 0;
    auto chosen = bestLag;
    for (size_t lag = shortest + 1; lag < bestLag; ++lag)
        if (score[lag] >= best * .9 && score[lag] > score[lag - 1] && score[lag] >= score[lag + 1])
        {
            chosen = lag;
            break;
        }
    auto refined = static_cast<double>(chosen);
    if (chosen > shortest && chosen < longest)
        if (const auto curve = score[chosen - 1] - 2 * score[chosen] + score[chosen + 1]; std::abs(curve) > 1e-12)
            refined += std::max(-.5, std::min(.5, .5 * (score[chosen - 1] - score[chosen + 1]) / curve));
    return rate / refined;
}

// How often the signal's envelope restarts: a count of rises through a threshold. A body and a fragment ending
// differ in exactly this, which is how "a different articulation" gets measured rather than asserted.
int onsetsIn(const Signal& x, size_t from, size_t count)
{
    auto fast = 0.0f, slow = 0.0f;
    auto found = 0, since = 0;
    for (size_t i = from; i < from + count && i < x.size(); ++i)
    {
        const auto power = std::abs(x[i]);
        fast = power > fast ? power : fast + (power - fast) * .002f;
        slow += (power - slow) * .0002f;
        if (since > 0)
            --since;
        else if (fast > slow * 2.2f + 1.0e-3f)
        {
            ++found;
            since = static_cast<int>(rate * .02);
        }
    }
    return found;
}

// A second, independent estimate of frequency, so a disagreement between the two says the instrument is wrong
// rather than the engine. Counts rising zero crossings of the signal after a light smoothing.
double crossingsHz(const Signal& x, size_t from, size_t count)
{
    if (from >= x.size())
        return 0;
    const auto window = juce::jmin(count, x.size() - from);
    auto smoothed = 0.0, previous = 0.0;
    auto crossings = 0;
    for (size_t i = 0; i < window; ++i)
    {
        smoothed += (static_cast<double>(x[from + i]) - smoothed) * .25;
        if (previous <= 0 && smoothed > 0)
            ++crossings;
        previous = smoothed;
    }
    return static_cast<double>(crossings) * rate / static_cast<double>(window);
}

// The strongest frequency in a range, by direct evaluation at a fine grid. Autocorrelation on a granular signal
// has sidebands to trip over and zero crossings are quantised by the window length; this is neither, so it is
// what settles an argument about a few tens of cents.
double strongestHz(const Signal& x, size_t from, size_t count, double low, double high)
{
    if (from >= x.size())
        return 0;
    const auto window = juce::jmin(count, x.size() - from);
    auto bestHz = 0.0, best = -1.0;
    for (auto hz = low; hz <= high; hz += .25)
    {
        auto real = 0.0, imaginary = 0.0;
        for (size_t i = 0; i < window; ++i)
        {
            const auto phase = tau * hz * static_cast<double>(i) / rate;
            real += static_cast<double>(x[from + i]) * std::cos(phase);
            imaginary += static_cast<double>(x[from + i]) * std::sin(phase);
        }
        if (const auto power = real * real + imaginary * imaginary; power > best)
        {
            best = power;
            bestHz = hz;
        }
    }
    return bestHz;
}

// How many times a NEW sound starts in a window. The envelope's running minimum is tracked, and a restart is
// counted when the envelope climbs clear of it again.
//
// The obvious measure -- what fraction of the window is quiet relative to its peak -- does not work here, and
// measuring it proved so: a stretched body reading a decaying source was quiet for 84% of its length and a
// scattered ending for 34%, which says the body is the sparser of the two. It is not; it is one sound that fades.
// A decay only ever falls, so it never climbs clear of its own running minimum and scores zero restarts, while a
// sequence of separate fragments scores one each. That is the difference the card actually claims.
int restartsIn(const Signal& x, size_t from, size_t count)
{
    if (from >= x.size())
        return 0;
    const auto window = juce::jmin(count, x.size() - from);
    auto level = 0.0f, lowest = 1.0e9f;
    auto restarts = 0, hold = 0;
    for (size_t i = 0; i < window; ++i)
    {
        const auto v = std::abs(x[from + i]);
        level = v > level ? v : level + (v - level) * .0012f;     // ~20 ms release
        lowest = std::min(lowest, level);
        if (hold > 0)
            --hold;
        else if (level > lowest * 2.5f + 2.0e-4f)
        {
            ++restarts;
            lowest = level;
            hold = static_cast<int>(rate * .012);
        }
    }
    return restarts;
}

Signal mono(const Frames& frames)
{
    Signal out(frames.size(), 0.0f);
    for (size_t i = 0; i < frames.size(); ++i)
        out[i] = .5f * (frames[i][0] + frames[i][1]);
    return out;
}

// A one-bar phrase at 120 bpm whose four events fall into four different families on purpose: a sharp short
// tonal pluck, a long steady tone, a noise hit with no pitch at all, and a soft tone with a slow attack.
Signal phrase(unsigned seed = 11)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> hiss(-1.0f, 1.0f);
    Signal x(static_cast<size_t>(rate * 2.0), 0.0f);
    const auto place = [&x](double at, double seconds, double hz, double attack, double decay, float level)
    {
        const auto from = static_cast<size_t>(rate * at);
        const auto length = static_cast<size_t>(rate * seconds);
        auto phase = 0.0;
        for (size_t i = 0; i < length && from + i < x.size(); ++i)
        {
            phase += tau * hz / rate;
            const auto u = static_cast<double>(i) / static_cast<double>(length);
            const auto rise = std::min(1.0, i / (rate * attack));
            const auto fall = std::exp(-decay * u) * std::min(1.0, (length - i) / (rate * .01));
            x[from + i] += static_cast<float>(level * rise * fall * (std::sin(phase) + .25 * std::sin(2 * phase)));
        }
    };
    // 0: a sharp short pluck -- Bloom then Scatter.
    place(.02, .18, 330.0, .0005, 5.0, .45f);
    // 1: a long steady tone -- Bend then Collapse.
    place(.40, .50, 220.0, .004, .3, .40f);
    // 2: a noise hit with no pitch -- Ring then Shed.
    {
        const auto from = static_cast<size_t>(rate * 1.05);
        const auto length = static_cast<size_t>(rate * .09);
        for (size_t i = 0; i < length && from + i < x.size(); ++i)
        {
            const auto fade = std::min(1.0, i / (rate * .001))
                            * std::exp(-20.0 * static_cast<double>(i) / static_cast<double>(length));
            x[from + i] += static_cast<float>(.45 * fade * hiss(random));
        }
    }
    // 3: a soft slow tone -- Stretch then Reverse.
    place(1.40, .45, 440.0, .060, .8, .35f);
    return x;
}

Signal silence(double seconds) { return Signal(static_cast<size_t>(rate * seconds), 0.0f); }

// A transport that can be stopped. The card does not need one to work -- it keeps its own clock over the
// captured phrase -- which is exactly why it has to be asked what it does when the song is not running.
struct Transport : juce::AudioPlayHead
{
    bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm(120.0);
        info.setIsPlaying(playing);
        info.setPpqPosition(0.0);
        info.setTimeSignature(TimeSignature { 4, 4 });
        return info;
    }
};

// Drives the card over an input and returns what came out, at a given block size so the stage clocks can be
// checked against it.
Frames run(rack::Molting& card, const Signal& input, rack::MoltingControls controls, int block = 256,
           double extraSeconds = 0, const juce::AudioPlayHead* playHead = nullptr)
{
    const auto total = input.size() + static_cast<size_t>(rate * extraSeconds);
    Frames out(total);
    for (size_t i = 0; i < total; ++i)
    {
        if (i % static_cast<size_t>(block) == 0)
            card.beginBlock(controls, playHead);
        const auto v = i < input.size() ? input[i] : 0.0f;
        std::array<float, 2> frame { v, v };
        card.process(frame, 2, 1.0f);
        out[i] = frame;
    }
    return out;
}

// A card that has already heard the phrase once, so a bank and its plans exist.
std::unique_ptr<rack::Molting> learned(const Signal& input, rack::MoltingControls controls)
{
    auto card = std::make_unique<rack::Molting>();
    card->prepare(rate, controls);
    card->setPresent(true, true);
    run(*card, input, controls);
    return card;
}

// One event on its own, so a graph can be followed stage by stage without another voice over it.
Signal single(double hz, double seconds, double attack, double decay, float level = .45f)
{
    Signal x(static_cast<size_t>(rate * 2.0), 0.0f);
    const auto from = static_cast<size_t>(rate * .02);
    const auto length = static_cast<size_t>(rate * seconds);
    auto phase = 0.0;
    for (size_t i = 0; i < length && from + i < x.size(); ++i)
    {
        phase += tau * hz / rate;
        const auto u = static_cast<double>(i) / static_cast<double>(length);
        const auto rise = std::min(1.0, i / (rate * attack));
        const auto fall = std::exp(-decay * u) * std::min(1.0, (length - i) / (rate * .01));
        x[from + i] += static_cast<float>(level * rise * fall * (std::sin(phase) + .25 * std::sin(2 * phase)));
    }
    return x;
}

// Where each stage of a plan starts in the output, in samples from the start of the phrase.
std::vector<size_t> boundaries(const rack::MoltPlan& plan)
{
    std::vector<size_t> at { static_cast<size_t>(plan.onsetSamples) };
    for (int i = 0; i < plan.count; ++i)
        at.push_back(at.back() + static_cast<size_t>(plan.stages[static_cast<size_t>(i)].outputSamples));
    return at;
}

// MO-01. It hears the phrase, gives every event a bounded graph, and every stage reads a span that exists.
void itLearnsThePhrase()
{
    rack::MoltingControls controls;
    const auto card = learned(phrase(), controls);
    check(card->learnedEvents() >= 3, "MOLTING found " + std::to_string(card->learnedEvents())
                                          + " events in a phrase with four");
    check(card->plannedEvents() > 0, "No event was given a plan");
    std::cout << "  molting: " << card->learnedEvents() << " events, " << card->plannedEvents() << " plans\n";
    for (int i = 0; i < card->plannedEvents(); ++i)
    {
        const auto& plan = card->planAt(i);
        check(plan.valid, "A plan was kept but is not valid");
        check(plan.count >= 2 && plan.count <= rack::moltStages,
              "A plan has " + std::to_string(plan.count) + " stages");
        check(plan.stages[0].kind == rack::MoltStageKind::identity, "A plan does not begin with Identity");
        check(plan.fragments <= rack::moltFragments, "A plan was granted more fragments than exist");
        check(plan.totalSamples > 0 && plan.totalSamples <= rack::moltMaxTailSeconds * rate + 1,
              "A plan's lifetime is outside the tail bound: " + std::to_string(plan.totalSamples));
        for (int s = 0; s < plan.count; ++s)
        {
            const auto& stage = plan.stages[static_cast<size_t>(s)];
            check(stage.outputSamples > 0, "A stage has no duration");
            check(stage.source.from >= 0 && stage.source.length > 0,
                  "A stage reads a span that is not in the bank");
        }
        std::cout << "    plan " << i << ": family " << static_cast<int>(plan.family) << ", " << plan.count
                  << " stages, " << plan.fragments << " fragments, "
                  << (plan.totalSamples / rate) << " s" << (plan.generatedPitch ? ", generated pitch" : "")
                  << "\n";
    }
}

// MO-02. Mix at zero is the input, sample for sample.
void mixZeroIsTheInput()
{
    rack::MoltingControls controls;
    controls.mix = 0;
    const auto x = phrase();
    auto card = learned(x, controls);
    const auto out = mono(run(*card, x, controls));
    auto worst = 0.0;
    for (size_t i = 0; i < x.size(); ++i)
        worst = std::max(worst, std::abs(static_cast<double>(out[i]) - x[i]));
    std::cout << "  molting: Mix at zero is " << worst << " away from the input\n";
    check(worst < 1.0e-6, "Mix at zero changed the input by " + std::to_string(worst));
}

// MO-03. Mutation at zero is the aligned baseline, exactly -- not nearly.
void mutationZeroIsTheBaseline()
{
    rack::MoltingControls controls;
    controls.mutation = 0;
    const auto x = phrase();
    auto card = learned(x, controls);
    const auto out = mono(run(*card, x, controls));
    auto worst = 0.0;
    for (size_t i = 0; i < x.size(); ++i)
        worst = std::max(worst, std::abs(static_cast<double>(out[i]) - x[i]));
    std::cout << "  molting: Mutation at zero is " << worst << " away from the input\n";
    check(worst < 1.0e-6, "Mutation at zero is not the aligned baseline: " + std::to_string(worst));
}

// MO-04. Before it has learned anything it is its own input, not silence.
void itPassesThroughUntilItHasLearned()
{
    rack::MoltingControls controls;
    auto card = std::make_unique<rack::Molting>();
    card->prepare(rate, controls);
    card->setPresent(true, true);
    const auto x = phrase();
    const auto out = mono(run(*card, x, controls));
    auto worst = 0.0;
    for (size_t i = 0; i < x.size() / 2; ++i)
        worst = std::max(worst, std::abs(static_cast<double>(out[i]) - x[i]));
    std::cout << "  molting: before it has a bank it is " << worst << " away from its input\n";
    check(worst < 1.0e-6, "While learning the card did not pass its input: " + std::to_string(worst));
}

// MO-05. The same event at the same seed gives the same graph; a different seed gives a different one. Both
// matter: without the first the card cannot be recalled, without the second the seed does nothing.
void thePlanIsDeterministic()
{
    const auto x = phrase();
    rack::MoltingControls controls;
    controls.seed = 4;
    const auto one = learned(x, controls);
    const auto two = learned(x, controls);
    check(one->plannedEvents() == two->plannedEvents(), "The same seed gave a different number of plans");
    for (int i = 0; i < one->plannedEvents(); ++i)
    {
        const auto& a = one->planAt(i);
        const auto& b = two->planAt(i);
        check(a.family == b.family && a.count == b.count && a.fragments == b.fragments,
              "The same seed gave a different graph");
        for (int s = 0; s < a.count; ++s)
            check(a.stages[static_cast<size_t>(s)].kind == b.stages[static_cast<size_t>(s)].kind
                      && a.stages[static_cast<size_t>(s)].outputSamples
                             == b.stages[static_cast<size_t>(s)].outputSamples
                      && std::abs(a.stages[static_cast<size_t>(s)].centsTo
                                  - b.stages[static_cast<size_t>(s)].centsTo) < .01f,
                  "The same seed gave a different stage");
    }
    controls.seed = 77;
    const auto other = learned(x, controls);
    auto different = 0;
    for (int i = 0; i < juce::jmin(one->plannedEvents(), other->plannedEvents()); ++i)
        for (int s = 0; s < one->planAt(i).count; ++s)
            if (std::abs(one->planAt(i).stages[static_cast<size_t>(s)].centsTo
                         - other->planAt(i).stages[static_cast<size_t>(s)].centsTo) > 1.0f)
                ++different;
    std::cout << "  molting: one seed repeats exactly, another moves " << different << " stage trajectories\n";
    check(different > 0, "Changing the seed changed nothing about the graphs");
}

// MO-06. Two different kinds of event, at identical settings, are given different graphs -- which is the claim
// that the transformation is conditioned on the material and not on a preset.
void differentEventsGetDifferentGraphs()
{
    rack::MoltingControls controls;
    const auto card = learned(phrase(), controls);
    std::vector<int> families;
    for (int i = 0; i < card->plannedEvents(); ++i)
        families.push_back(static_cast<int>(card->planAt(i).family));
    std::sort(families.begin(), families.end());
    const auto distinct = static_cast<int>(std::unique(families.begin(), families.end()) - families.begin());
    std::cout << "  molting: " << card->plannedEvents() << " events fell into " << distinct << " families\n";
    check(distinct >= 2, "Every event in a deliberately mixed phrase was given the same family");

    // And the noise hit must not be handed a pitch that was never in it.
    for (int i = 0; i < card->plannedEvents(); ++i)
    {
        const auto& plan = card->planAt(i);
        const auto& source = card->sourceAt(i);
        if (source.tonalConfidence < .35f)
            check(plan.generatedPitch, "An untuned event's plan claims a pitch was measured in it");
    }
}

// MO-07. Stage and fragment clocks are output sample counts, so the host's block size cannot move them.
void blockSizeChangesNothing()
{
    const auto x = phrase();
    rack::MoltingControls controls;
    Signal first;
    auto worst = 0.0;
    for (const auto block : { 16, 240, 1024 })
    {
        auto card = learned(x, controls);
        const auto out = mono(run(*card, x, controls, block));
        if (first.empty())
            first = out;
        else
            for (size_t i = 0; i < out.size(); ++i)
                worst = std::max(worst, std::abs(static_cast<double>(out[i]) - first[i]));
    }
    std::cout << "  molting: " << worst << " difference across block sizes of 16, 240 and 1024\n";
    check(worst < 1.0e-5, "The render depends on the block size: " + std::to_string(worst));
}

// MO-08. Time and pitch are independent. A stretched body must last longer than the material it came from AND
// still be at the source's pitch where its trajectory asks for no shift. A resampler cannot do both, so this is
// the test that separates a real stretch from tape speed.
void timeAndPitchAreIndependent()
{
    rack::MoltingControls controls;
    controls.family = 1;          // Bloom: a pitch-preserving stretch in the body
    controls.mutation = .8f;
    controls.lifetime = .8f;
    controls.stages = .5f;        // three stages
    // A tone that does not decay: a decaying source makes overlapping grains of very different levels, and the
    // instruments then disagree with each other about what the pitch even is. The claim under test is duration
    // against pitch, so the fixture holds everything else still.
    const auto x = single(220.0, .40, .004, 0.0);
    auto card = learned(x, controls);
    check(card->plannedEvents() > 0, "The single-event fixture produced no plan");
    for (int i = 0; i < card->plannedEvents(); ++i)
        std::cout << "      plan " << i << " onset " << card->planAt(i).onsetSamples << " length "
                  << card->sourceAt(i).full.length << " total " << card->planAt(i).totalSamples << "\n";
    // A COPY of the plan, taken before the run below. The run captures the phrase again and commits a fresh
    // bank at its end, which rebuilds the plans -- so a reference would be read AFTER that rebuild while the
    // audio being measured was rendered from the plan as it is now. The two banks differ by a few samples of
    // segmentation, which is enough to put every stage boundary in the wrong place.
    const auto plan = card->planAt(0);
    const auto& source = card->sourceAt(0);
    const auto& body = plan.stages[1];
    check(body.kind == rack::MoltStageKind::bloom, "Bloom was asked for and not given");

    // The time change: the stage lasts longer than the span it reads.
    const auto stretch = static_cast<double>(body.outputSamples) / juce::jmax(1, body.source.length);
    std::cout << "  molting: the body reads " << body.source.length << " samples over " << body.outputSamples
              << " (" << stretch << "x) at a traversal of " << body.traversal << "\n";
    check(stretch > 1.4, "The body did not stretch: " + std::to_string(stretch));
    check(std::abs(body.traversal - 1.0f / static_cast<float>(stretch)) < .05f,
          "The traversal rate does not match the stretch, so the cursor and the clock disagree");

    // The pitch: at the start of the body its trajectory asks for no shift, so it must be the source's pitch.
    const auto out = mono(run(*card, x, controls));
    const auto marks = boundaries(plan);
    const auto heard = pitchOf(out, marks[1] + static_cast<size_t>(rate * .04), static_cast<size_t>(rate * .10));
    // Measured with the same instrument, over the source's own audio, so the comparison cannot be a method
    // artefact rather than a pitch change.
    const auto wanted = pitchOf(x, static_cast<size_t>(source.full.from + rate * .02),
                                static_cast<size_t>(rate * .10));
    check(heard > 20 && wanted > 20, "The stretched body or its source could not be measured");
    const auto apart = std::abs(1200.0 * std::log2(heard / wanted));
    std::cout << "  molting: the stretched body starts at " << heard << " Hz against a source of " << wanted
              << " (" << apart << " cents)\n";
    {
        // Isolate the stretch engine: with Mutation almost zero the plan asks for almost no pitch movement, so
        // anything the body does to the pitch is the stretch itself.
        rack::MoltingControls flat;
        flat.family = 1;
        flat.mutation = .02f;
        flat.lifetime = 1.0f;
        flat.stages = .5f;
        auto quiet = learned(x, flat);
        const auto flatPlan = quiet->planAt(0);
        const auto flatOut = mono(run(*quiet, x, flat));
        const auto flatMarks = boundaries(flatPlan);
        std::cout << "      flat body: cents to " << flatPlan.stages[1].centsTo << ", traversal "
                  << flatPlan.stages[1].traversal << "\n";
        // Measured with two independent instruments. They agreed to within a quarter of a hertz only once the
        // grains were phase-locked to each other; while they disagreed by 130 cents, that disagreement WAS the
        // finding -- the output was not a clean tone at all.
        const auto at = flatMarks[1] + (flatMarks[2] - flatMarks[1]) / 2;
        const auto byCorrelation = pitchOf(flatOut, at, static_cast<size_t>(rate * .08));
        const auto byTransform = strongestHz(flatOut, at, static_cast<size_t>(rate * .08), 190.0, 250.0);
        std::cout << "      with the trajectory flat (" << flatPlan.stages[1].centsTo << " cents) the body is "
                  << byCorrelation << " Hz by correlation and " << byTransform << " Hz by narrow dft\n";
        check(std::abs(1200.0 * std::log2(byCorrelation / byTransform)) < 25,
              "The two instruments disagree, so the stretched output is not a clean tone");
        check(std::abs(1200.0 * std::log2(byCorrelation / 220.0)) < 30,
              "A stretch asked for no pitch change moved the pitch to " + std::to_string(byCorrelation) + " Hz");
    }
    check(apart < 70, "A pitch-preserving stretch moved the pitch by " + std::to_string(apart) + " cents");
}

// MO-09. The pitch movement is real, follows the plan, and never leaves the range the user chose.
void thePitchMovementIsRealAndBounded()
{
    rack::MoltingControls controls;
    controls.family = 2;          // Bend
    controls.mutation = 1.0f;
    controls.lifetime = .7f;
    controls.stages = .5f;
    controls.pitchRange = 1;      // 7 semitones
    const auto x = single(220.0, .50, .004, .2);
    auto card = learned(x, controls);
    const auto plan = card->planAt(0);
    const auto& body = plan.stages[1];
    check(body.kind == rack::MoltStageKind::bend, "Bend was asked for and not given");
    check(std::abs(body.centsTo) <= 700.0f + .01f,
          "The trajectory left the chosen range: " + std::to_string(body.centsTo));

    const auto out = mono(run(*card, x, controls));
    const auto marks = boundaries(plan);
    const auto window = static_cast<size_t>(rate * .10);
    const auto early = pitchOf(out, marks[1] + static_cast<size_t>(rate * .03), window);
    const auto late = pitchOf(out, marks[2] - window - static_cast<size_t>(rate * .02), window);
    std::cout << "  molting: bend windows hold " << rmsOf(out, marks[1] + static_cast<size_t>(rate * .03), window)
              << " and " << rmsOf(out, marks[2] - window - static_cast<size_t>(rate * .02), window) << " rms\n";
    check(early > 20 && late > 20, "The bend could not be measured at both ends");
    const auto moved = 1200.0 * std::log2(late / early);
    std::cout << "  molting: the bend goes from " << early << " Hz to " << late << " Hz (" << moved
              << " cents against a planned " << body.centsTo << ")\n";
    check(std::abs(moved) > 120, "The bend did not move the pitch: " + std::to_string(moved) + " cents");
    check(moved * body.centsTo > 0, "The bend moved the opposite way to its own plan");
    check(std::abs(moved) < 1000, "The bend moved further than the range allows: " + std::to_string(moved));
}

// MO-10. The ending is a DIFFERENT ARTICULATION, not the body at another level. A body is one continuous sound
// and a scattered ending is a sequence of separate ones, so the envelope restarts far more often in it.
void theEndingIsADifferentArticulation()
{
    rack::MoltingControls controls;
    controls.family = 1;          // Bloom then Scatter
    controls.mutation = .9f;
    controls.lifetime = .8f;
    controls.scatter = .8f;
    controls.stages = .5f;
    const auto x = single(330.0, .18, .0005, 5.0);
    auto card = learned(x, controls);
    const auto plan = card->planAt(0);
    check(plan.count == 3 && plan.stages[2].kind == rack::MoltStageKind::scatter,
          "The fixture did not get a scattered ending to measure");
    const auto out = mono(run(*card, x, controls));
    const auto marks = boundaries(plan);
    const auto bodyRestarts = restartsIn(out, marks[1], marks[2] - marks[1]);
    const auto endRestarts = restartsIn(out, marks[2], marks[3] - marks[2]);
    const auto bodyLevel = rmsOf(out, marks[1], marks[2] - marks[1]);
    const auto endLevel = rmsOf(out, marks[2], marks[3] - marks[2]);
    std::cout << "  molting: source " << card->sourceAt(0).full.length << " samples, plan "
              << plan.totalSamples << "; " << plan.stages[1].outputSamples << " samples of body then "
              << plan.stages[2].outputSamples << " of ending with " << plan.fragments << " fragments; restarts "
              << bodyRestarts << " against " << endRestarts << ", levels " << bodyLevel << " and " << endLevel
              << "\n";
    check(endLevel > 1.0e-4, "The scattered ending was silent");
    check(endRestarts > bodyRestarts + 2,
          "The ending is not a different articulation from the body: " + std::to_string(bodyRestarts)
              + " restarts against " + std::to_string(endRestarts));
}

// MO-11. The fragment sequence is finite and the voice ends. A card that can keep shedding for ever is not a
// transformation, it is a drone with a trigger.
void theFragmentsAreFinite()
{
    rack::MoltingControls controls;
    controls.family = 1;
    controls.mutation = 1.0f;
    controls.lifetime = 1.0f;
    controls.scatter = 1.0f;
    controls.stages = .5f;
    const auto x = single(330.0, .18, .0005, 5.0);
    auto card = learned(x, controls);
    const auto plan = card->planAt(0);
    check(plan.fragments <= rack::moltFragments, "A plan was granted more fragments than the card owns");

    // Run far past the plan's lifetime with nothing coming in, and it must stop.
    const auto out = mono(run(*card, x, controls, 256, 6.0));
    const auto tail = rmsOf(out, out.size() - static_cast<size_t>(rate * .5), static_cast<size_t>(rate * .5));
    std::cout << "  molting: " << plan.fragments << " fragments granted, tail level after six quiet seconds "
              << tail << ", voices " << card->activeVoices() << "\n";
    check(tail < 1.0e-3, "The card was still sounding long after the input stopped: " + std::to_string(tail));
}

// MO-12. Silence spawns nothing.
void silenceSpawnsNothing()
{
    rack::MoltingControls controls;
    auto card = std::make_unique<rack::Molting>();
    card->prepare(rate, controls);
    card->setPresent(true, true);
    const auto quiet = silence(4.0);
    const auto out = mono(run(*card, quiet, controls));
    std::cout << "  molting: silence gives " << card->learnedEvents() << " events and a peak of " << peakOf(out)
              << "\n";
    check(card->learnedEvents() == 0, "Silence was segmented into events");
    check(peakOf(out) < 1.0e-6, "Silence produced output");
}

// MO-13. The ringing body decays on its own. It is a resonator, not a feedback loop: once the excitation stops
// it must fall away, and it must never grow.
void theRingingBodyDecays()
{
    rack::MoltingControls controls;
    controls.family = 3;          // Ring
    controls.mutation = 1.0f;
    controls.lifetime = 1.0f;
    controls.stages = .5f;
    Signal x(static_cast<size_t>(rate * 2.0), 0.0f);
    {
        std::mt19937 random(3);
        std::uniform_real_distribution<float> hiss(-1.0f, 1.0f);
        const auto from = static_cast<size_t>(rate * .02);
        const auto length = static_cast<size_t>(rate * .08);
        for (size_t i = 0; i < length; ++i)
            x[from + i] = static_cast<float>(.5 * std::exp(-18.0 * static_cast<double>(i) / length)
                                             * hiss(random));
    }
    auto card = learned(x, controls);
    check(card->plannedEvents() > 0, "The noise hit produced no plan");
    const auto plan = card->planAt(0);
    check(plan.stages[1].kind == rack::MoltStageKind::ring, "Ring was asked for and not given");
    check(plan.generatedPitch, "An untuned hit's ringing body did not report a generated pitch");

    const auto out = mono(run(*card, x, controls, 256, 8.0));
    const auto marks = boundaries(plan);
    // Across the ringing stage the level must not be rising at the end, and well after everything is over it
    // must be gone.
    const auto quarter = (marks[2] - marks[1]) / 4;
    const auto third = rmsOf(out, marks[1] + 2 * quarter, quarter);
    const auto fourth = rmsOf(out, marks[1] + 3 * quarter, quarter);
    const auto after = rmsOf(out, out.size() - static_cast<size_t>(rate * .5), static_cast<size_t>(rate * .5));
    const auto heard = rmsOf(out, marks[1], marks[2] - marks[1]);
    const auto input = rmsOf(x, static_cast<size_t>(rate * .02), static_cast<size_t>(rate * .08));
    std::cout << "  molting: the ringing body goes " << third << " then " << fourth << ", and " << after
              << " long after; its level is " << heard << " against an input of " << input << "\n";
    // It has to be AUDIBLE. A test that only checks the body decays and stays bounded is passed perfectly by
    // silence, and the first version of this resonator was within 55 dB of exactly that.
    check(heard > input * .02, "The ringing body is inaudible next to the hit that excited it: "
                                   + std::to_string(heard) + " against " + std::to_string(input));
    check(fourth <= third * 1.6 + 1.0e-5, "The resonant body grew instead of decaying");
    check(after < 1.0e-3, "The resonant body was still sounding long after the input stopped");
    check(peakOf(out) < 2.1, "The resonant body was not bounded: " + std::to_string(peakOf(out)));
}

// MO-14. Identity keeps the attack. The first stage is the source, at its own speed and its own pitch, so it
// should come back very nearly sample for sample -- that is what makes the later stages a departure FROM
// something.
void identityKeepsTheAttack()
{
    rack::MoltingControls controls;
    controls.family = 1;
    controls.mutation = .5f;
    controls.protect = 1.0f;
    const auto x = single(330.0, .30, .0005, 2.0);
    auto card = learned(x, controls);
    const auto plan = card->planAt(0);
    const auto out = mono(run(*card, x, controls));
    const auto marks = boundaries(plan);
    // Only the part of the identity stage before its crossfade into the body begins. The fade is 25 ms and the
    // stage itself is about 40, so measuring the whole stage measures the transition too.
    const auto length = juce::jmin(static_cast<int>(plan.stages[0].outputSamples * .55f),
                                   static_cast<int>(rate * .04));
    check(length > 100, "The identity stage is too short to measure");
    auto dot = 0.0, left = 1.0e-12, right = 1.0e-12;
    for (int i = 0; i < length; ++i)
    {
        const auto a = static_cast<double>(out[marks[0] + static_cast<size_t>(i)]);
        const auto b = static_cast<double>(x[marks[0] + static_cast<size_t>(i)]);
        dot += a * b;
        left += a * a;
        right += b * b;
    }
    const auto correlation = dot / std::sqrt(left * right);
    std::cout << "  molting: the identity stage correlates " << correlation << " with the source attack\n";
    check(correlation > .9, "The identity stage does not hold the attack: " + std::to_string(correlation));
}

// MO-15. A dense phrase stays inside the voice and fragment budgets, and the output stays bounded.
void theBudgetsHold()
{
    rack::MoltingControls controls;
    controls.mutation = 1.0f;
    controls.lifetime = 1.0f;
    controls.scatter = 1.0f;
    controls.stages = 1.0f;
    std::mt19937 random(9);
    std::uniform_real_distribution<float> hiss(-1.0f, 1.0f);
    Signal x(static_cast<size_t>(rate * 2.0), 0.0f);
    // Hits that last longer than the gap between them, so their transformed voices are forced to overlap. An
    // earlier version used 50 ms hits 80 ms apart: every voice had finished before the next began, the card
    // never needed a second voice, and the test proved nothing about the budget it claims to check.
    for (int hit = 0; hit < 30; ++hit)
    {
        const auto from = static_cast<size_t>(rate * (.02 + .06 * hit));
        const auto length = static_cast<size_t>(rate * .15);
        auto phase = 0.0;
        for (size_t i = 0; i < length && from + i < x.size(); ++i)
        {
            phase += tau * (180.0 + 40.0 * hit) / rate;
            const auto fade = std::exp(-4.0 * static_cast<double>(i) / static_cast<double>(length));
            x[from + i] += static_cast<float>(.5 * fade * (std::sin(phase) + .4 * hiss(random)));
        }
    }
    auto worstVoices = 0, worstFragments = 0;
    for (const auto policy : { 0, 1, 2 })
    {
        controls.retrigger = policy;
        auto card = learned(x, controls);
        for (size_t i = 0; i < x.size(); ++i)
        {
            if (i % 256 == 0)
                card->beginBlock(controls, nullptr);
            std::array<float, 2> frame { x[i], x[i] };
            card->process(frame, 2, 1.0f);
            check(std::isfinite(frame[0]) && std::isfinite(frame[1]), "A dense phrase produced a bad sample");
            check(std::abs(frame[0]) < 1.8f, "A dense phrase was not bounded");
            worstVoices = juce::jmax(worstVoices, card->activeVoices());
            worstFragments = juce::jmax(worstFragments, card->activeFragments());
        }
    }
    std::cout << "  molting: a dense phrase peaked at " << worstVoices << " voices and " << worstFragments
              << " fragments\n";
    check(worstVoices <= rack::moltVoices, "More voices were active than the card owns");
    check(worstFragments <= rack::moltFragments, "More fragments were active than the card owns");
    check(worstVoices > 1, "A dense phrase never used more than one voice, so nothing was tested");
}

// MO-16. Antiphase stereo survives. Analysis uses mean channel power, so material that cancels on L+R is still
// heard -- the mistake this guards against is a card that goes deaf on a wide stereo source.
void antiphaseIsNotSilence()
{
    rack::MoltingControls controls;
    const auto x = phrase();
    auto card = std::make_unique<rack::Molting>();
    card->prepare(rate, controls);
    card->setPresent(true, true);
    for (size_t i = 0; i < x.size(); ++i)
    {
        if (i % 256 == 0)
            card->beginBlock(controls, nullptr);
        std::array<float, 2> frame { x[i], -x[i] };
        card->process(frame, 2, 1.0f);
    }
    std::cout << "  molting: an antiphase fixture gives " << card->learnedEvents() << " events\n";
    check(card->learnedEvents() >= 3, "An antiphase stereo fixture was heard as "
                                          + std::to_string(card->learnedEvents()) + " events");
}

// MO-17. Lock Recipe keeps the graphs while new material arrives; Freeze Source keeps the material itself. They
// are separate features and the test holds them apart.
void lockAndFreezeAreSeparate()
{
    rack::MoltingControls controls;
    controls.seed = 2;
    const auto first = phrase(11);
    const auto second = phrase(31);

    // Locked: the plans must survive a new bank.
    auto locked = learned(first, controls);
    std::vector<int> before;
    for (int i = 0; i < locked->plannedEvents(); ++i)
        before.push_back(static_cast<int>(locked->planAt(i).family));
    controls.lock = true;
    run(*locked, second, controls);
    std::vector<int> after;
    for (int i = 0; i < locked->plannedEvents(); ++i)
        after.push_back(static_cast<int>(locked->planAt(i).family));
    check(after.size() <= before.size(), "Locking the recipe added plans");
    for (size_t i = 0; i < after.size(); ++i)
        check(after[i] == before[i], "Locking the recipe did not keep the graphs");

    // Frozen: the bank must survive new audio.
    controls.lock = false;
    controls.freeze = true;
    auto frozen = learned(first, controls);
    const auto keptId = frozen->sourceAt(0).id;
    const auto keptLength = frozen->sourceAt(0).full.length;
    run(*frozen, second, controls);
    std::cout << "  molting: locked kept " << after.size() << " graphs; frozen kept event " << keptId << "\n";
    check(frozen->sourceAt(0).id == keptId && frozen->sourceAt(0).full.length == keptLength,
          "Freezing the source did not keep the captured audio");
}

// MO-18. Everything at once, over the whole control surface, on material that would clip: bounded, finite and
// no bad samples anywhere.
void itSurvivesEverything()
{
    std::mt19937 random(21);
    std::uniform_real_distribution<float> hiss(-1.0f, 1.0f);
    Signal x(static_cast<size_t>(rate * 2.0), 0.0f);
    for (size_t i = 0; i < x.size(); ++i)
    {
        const auto t = static_cast<double>(i) / rate;
        x[i] = static_cast<float>(1.4 * std::sin(tau * 110.0 * t) * (std::fmod(t, .25) < .12 ? 1.0 : .02)
                                  + .3 * hiss(random));
    }
    auto worst = 0.0;
    auto combinations = 0;
    for (const auto family : { 0, 1, 2, 3, 4 })
        for (const auto stages : { 0.0f, .5f, 1.0f })
            for (const auto range : { 0, 2 })
            {
                rack::MoltingControls controls;
                controls.family = family;
                controls.stages = stages;
                controls.pitchRange = range;
                controls.mutation = 1.0f;
                controls.lifetime = 1.0f;
                controls.scatter = 1.0f;
                auto card = learned(x, controls);
                const auto out = mono(run(*card, x, controls, 128, 2.0));
                for (const auto v : out)
                    check(std::isfinite(v), "A bad sample came out of the card");
                worst = std::max(worst, peakOf(out));
                ++combinations;
            }
    // The honest statement is not "below some number" but "it does not amplify": this fixture already peaks
    // near 1.7, so a card that returns about that much is behaving, and one that returns its own safety bound is
    // not. Asserting against the input's own peak says that, and asserting strictly inside the soft bound says
    // the limiter is not what is holding it there.
    const auto incoming = peakOf(x);
    std::cout << "  molting: " << combinations << " combinations on material peaking at " << incoming
              << ", loudest sample " << worst << "\n";
    check(worst < incoming * 1.15, "The card amplified material that was already clipping: "
                                       + std::to_string(worst) + " out of " + std::to_string(incoming));
    check(worst < 1.95, "The card was sitting against its own safety bound: " + std::to_string(worst));
}

// MO-19. The parameters exist on the rack, with the ids a session will store.
// How far the output departs from the dry input: the wet layer's own level, measured where the card is meant
// to be heard and where it is meant to be gone. Taking the output's level alone would not do, because a sleeping
// card still passes its input through -- silence is not what stopping sounds like, the input is.
double departure(const Signal& out, const Signal& dry, size_t from, size_t count)
{
    auto sum = 0.0;
    for (size_t i = from; i < from + count && i < out.size(); ++i)
    {
        const auto d = static_cast<double>(out[i]) - (i < dry.size() ? dry[i] : 0.0f);
        sum += d * d;
    }
    return std::sqrt(sum / static_cast<double>(count));
}

// MO-22. The card stops when the song does. Its trigger clock runs off the captured phrase and not off the
// input, so once a bank is learned it goes on starting voices for as long as it is seated -- which is what made
// it keep playing into a stopped session. The input here stays loud throughout, so the silence test below
// cannot be what quietens it: the host's transport is the only thing that changes.
void itStopsWithTheTransport()
{
    const auto x = phrase();
    rack::MoltingControls controls;
    Transport transport;
    auto card = std::make_unique<rack::Molting>();
    card->prepare(rate, controls);
    card->setPresent(true, true);
    run(*card, x, controls, 256, 0, &transport);

    const auto playing = mono(run(*card, x, controls, 256, 0, &transport));
    const auto loud = departure(playing, x, 0, playing.size());
    check(loud > 1.0e-3, "MOLTING was not playing anything to begin with: " + std::to_string(loud));

    transport.playing = false;
    const auto stopped = mono(run(*card, x, controls, 256, 0, &transport));
    const auto late = departure(stopped, x, static_cast<size_t>(rate * 1.0), static_cast<size_t>(rate * 1.0));
    std::cout << "  molting: playing at " << loud << ", a second after the stop at " << late << "\n";
    check(late < loud * 1.0e-3,
          "MOLTING kept playing with the transport stopped: " + std::to_string(late) + " against "
              + std::to_string(loud));
    check(card->activeVoices() == 0 && card->activeFragments() == 0,
          "MOLTING was still holding voices with the transport stopped");
}

// MO-23. And where there is no transport to ask -- a host that reports nothing, or playing live with it parked
// -- the input going quiet is the evidence instead. Half a second of hold first, so a rest inside a phrase does
// not cut the card off, which is slow enough to leave a gap alone and quick enough that a stop is a tail.
void itFallsQuietWhenTheInputDoes()
{
    const auto x = phrase();
    rack::MoltingControls controls;
    const auto card = learned(x, controls);
    const auto playing = mono(run(*card, x, controls));
    const auto loud = departure(playing, x, 0, playing.size());
    check(loud > 1.0e-3, "MOLTING was not playing anything to begin with: " + std::to_string(loud));

    const auto quiet = silence(2.5);
    const auto after = mono(run(*card, quiet, controls));
    const auto late = departure(after, quiet, static_cast<size_t>(rate * 1.5), static_cast<size_t>(rate * 1.0));
    std::cout << "  molting: playing at " << loud << ", a second and a half into silence at " << late << "\n";
    check(late < loud * 1.0e-3,
          "MOLTING kept playing into silence: " + std::to_string(late) + " against " + std::to_string(loud));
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
    for (const auto* id : { "molting_active", "molting_mutation", "molting_stages", "molting_lifetime",
                            "molting_scatter", "molting_mix", "molting_capture", "molting_seed",
                            "molting_range", "molting_family", "molting_retrigger", "molting_protect",
                            "molting_lock", "molting_freeze", "molting_tap", "molting_feed",
                            "molting_dry_dot", "molting_wet_dot" })
        check(has(id), "MOLTING is missing the parameter " + juce::String(id).toStdString());
    std::cout << "  molting: every parameter the card needs is on the rack\n";
}
}   // namespace

namespace
{
// A click is a step much larger than the material around it can account for. Measuring it against the local
// PEAK does not work: a 220 Hz sine at .3 steps by .0086 a sample, so an audible injected step of .08 scores
// only .23 of the peak and a threshold of 1.5 reports a clean signal -- which is exactly what the first
// version of this detector did on every setting of the card. The honest reference is the local step SIZE: a
// click is a jump many times bigger than the jumps on either side of it.
struct Clicks
{
    int count = 0;
    double worst = 0;
    std::vector<size_t> where;
};

std::vector<std::pair<double, size_t>> stepRatios(const Signal& x)
{
    std::vector<std::pair<double, size_t>> out;
    if (x.size() < 8)
        return out;
    const auto reach = static_cast<size_t>(rate * .002);
    std::vector<double> delta(x.size(), 0.0);
    for (size_t i = 1; i < x.size(); ++i)
        delta[i] = static_cast<double>(std::abs(x[i] - x[i - 1]));
    for (size_t i = 1; i < x.size(); ++i)
    {
        const auto from = i > reach ? i - reach : size_t { 1 };
        const auto to = std::min(x.size(), i + reach);
        auto total = 0.0;
        auto peak = 0.0;
        auto count = size_t { 0 };
        for (size_t k = from; k < to; ++k)
        {
            if (k == i)
                continue;
            total += delta[k];
            peak = std::max(peak, static_cast<double>(std::abs(x[k])));
            ++count;
        }
        // Nothing audible here, so nothing to click.
        if (count == 0 || peak < 2.0e-3 || delta[i] < 2.0e-3)
            continue;
        const auto typical = std::max(1.0e-7, total / static_cast<double>(count));
        out.emplace_back(delta[i] / typical, i);
    }
    return out;
}

Clicks clicksIn(const Signal& x, double threshold = 8.0)
{
    Clicks found;
    for (const auto& [ratio, at] : stepRatios(x))
        if (ratio > threshold)
        {
            ++found.count;
            found.worst = std::max(found.worst, ratio);
            if (found.where.size() < 24)
                found.where.push_back(at);
        }
    return found;
}

std::vector<std::pair<double, size_t>> worstSteps(const Signal& x, size_t howMany = 8)
{
    auto all = stepRatios(x);
    std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    all.resize(std::min(all.size(), howMany));
    return all;
}

// Every control has to change what is heard, by an amount measured against the card's own output rather than
// asserted. This is the guard against the complaint that sank three of Sonic Cell's modes: a knob that moves
// internal state, passes every test about that state, and makes no audible difference. The figures below are
// relative RMS of the difference against the reference render, so 1.0 means "a different render", not "louder".
void everyControlIsAudible()
{
    rack::MoltingControls base;
    base.mutation = .7f;
    base.scatter = .5f;
    base.lifetime = .5f;
    base.stages = .5f;
    const auto renderWith = [](rack::MoltingControls c)
    {
        auto card = learned(phrase(), c);
        return mono(run(*card, phrase(), c, 256, 1.5));
    };
    const auto difference = [](const Signal& a, const Signal& b)
    {
        const auto n = std::min(a.size(), b.size());
        auto diff = 0.0, level = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            diff += static_cast<double>(a[i] - b[i]) * static_cast<double>(a[i] - b[i]);
            level += static_cast<double>(a[i]) * static_cast<double>(a[i]);
        }
        return std::sqrt(diff / std::max<size_t>(1, n)) / std::max(1.0e-9, std::sqrt(level / std::max<size_t>(1, n)));
    };
    const auto reference = renderWith(base);
    const auto report = [&](const char* name, rack::MoltingControls low, rack::MoltingControls high, double least)
    {
        const auto a = renderWith(low);
        const auto b = renderWith(high);
        const auto ends = difference(a, b);
        std::cout << "  molting: " << name << " moves the render by " << difference(a, reference) << " at one end, "
                  << difference(b, reference) << " at the other, " << ends << " end to end\n";
        check(ends > least, std::string("Molting's ") + name + " barely changes the output: " + std::to_string(ends)
                                + " end to end, wanted more than " + std::to_string(least));
    };
    // Scatter is the quietest of the four by design -- it moves where in the source a stage reads from, not what
    // the stage does -- and it measures .30 where the other three replace the render outright.
    { auto lo = base, hi = base; lo.scatter = 0.0f; hi.scatter = 1.0f; report("scatter", lo, hi, .12); }
    { auto lo = base, hi = base; lo.lifetime = 0.0f; hi.lifetime = 1.0f; report("lifetime", lo, hi, .40); }
    { auto lo = base, hi = base; lo.stages = 0.0f; hi.stages = 1.0f; report("stages", lo, hi, .40); }
    { auto lo = base, hi = base; lo.mutation = .2f; hi.mutation = 1.0f; report("mutation", lo, hi, .40); }
}

void itDoesNotClick()
{
    rack::MoltingControls controls;
    auto worst = 0.0;

    // First, the detector against itself: a step of .08 on a .3 sine, injected on purpose. A detector that
    // cannot see a click it was handed proves nothing about the ones it does not report, and the first version
    // of this test passed on every setting of the card while the card was audibly clicking.
    {
        Signal probe(static_cast<size_t>(rate * .2), 0.0f);
        for (size_t i = 0; i < probe.size(); ++i)
            probe[i] = static_cast<float>(.3 * std::sin(tau * 220.0 * static_cast<double>(i) / rate));
        for (size_t i = probe.size() / 2; i < probe.size(); ++i)
            probe[i] += .08f;
        check(clicksIn(probe).count >= 1, "The click detector cannot see an injected step");
    }

    // The whole mutation and scatter plane, where voices start, cross-fade between stages, run out of stages
    // and are replaced.
    for (const auto depth : { .35f, .55f, .85f })
        for (const auto spread : { .2f, .6f, .9f })
        {
            auto wanted = controls;
            wanted.mutation = depth;
            wanted.scatter = spread;
            auto card = learned(phrase(), wanted);
            const auto out = mono(run(*card, phrase(), wanted, 256, 1.0));
            const auto found = clicksIn(out);
            worst = std::max(worst, worstSteps(out, 1)[0].first);
            check(found.count == 0, std::string("Molting clicks at mutation ") + std::to_string(depth) + " scatter "
                                        + std::to_string(spread) + ": " + std::to_string(found.count) + " steps, worst "
                                        + std::to_string(found.worst));
        }

    // Sustained material, which is where every click this card had actually lived. Each fixture above decays to
    // near silence, and a decay hides a hard stop completely: the stop lands where there is nothing left to
    // step. These four tones are still at full level when their last stage runs out, the phrase boundary at
    // 2.0 s falls while they are sounding, and the two boundaries after it fall on silence -- which is the case
    // that found the bank-swap step, because a phrase with no onset in it used to replace the bank's audio
    // under every voice still reading it.
    for (const auto depth : { .4f, .7f, .95f })
    {
        auto sustained = controls;
        sustained.mutation = depth;
        Signal flat(static_cast<size_t>(rate * 2.0), 0.0f);
        const auto tone = [&flat](double at, double seconds, double hz)
        {
            const auto from = static_cast<size_t>(rate * at);
            const auto length = static_cast<size_t>(rate * seconds);
            auto phase = 0.0;
            for (size_t i = 0; i < length && from + i < flat.size(); ++i)
            {
                phase += tau * hz / rate;
                const auto rise = std::min(1.0, i / (rate * .003));
                flat[from + i] += static_cast<float>(.4 * rise * std::sin(phase));
            }
        };
        tone(.02, .34, 220.0);
        tone(.52, .34, 330.0);
        tone(1.02, .34, 277.0);
        tone(1.52, .34, 440.0);
        auto card = learned(flat, sustained);
        // 2.6 s of tail, not 2.0: at exactly 2.0 the last sample of the buffer is also a phrase boundary, and a
        // step there cannot be told apart from the buffer simply ending.
        const auto out = mono(run(*card, flat, sustained, 256, 2.6));
        const auto found = clicksIn(out);
        worst = std::max(worst, worstSteps(out, 1)[0].first);
        check(found.count == 0, std::string("Molting clicks on sustained material at mutation ") + std::to_string(depth) + ": "
                                    + std::to_string(found.count) + " steps, worst " + std::to_string(found.worst)
                                    + " at " + std::to_string(static_cast<double>(worstSteps(out, 1)[0].second) / rate)
                                    + "s");
    }

    // And one event on its own, where a step can only come from a stage boundary or the end of the voice.
    {
        auto wanted = controls;
        wanted.mutation = .75f;
        wanted.scatter = .6f;
        const auto one = single(330.0, .30, .0005, 4.0);
        auto card = learned(one, wanted);
        const auto out = mono(run(*card, one, wanted, 256, 1.0));
        const auto found = clicksIn(out);
        worst = std::max(worst, worstSteps(out, 1)[0].first);
        check(found.count == 0, std::string("Molting clicks on a single event: ") + std::to_string(found.count) + " steps, worst "
                                    + std::to_string(found.worst));
    }

    std::cout << "  molting: no step anywhere is more than " << worst
              << "x the local slope (a click is 8x; an injected one scores 17x)\n";
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juce;
    struct Case { const char* name; void (*run)(); };
    const Case cases[] = {
        { "every control is audible", everyControlIsAudible },
        { "it does not click", itDoesNotClick },
        { "it learns the phrase", itLearnsThePhrase },
        { "mix zero is the input", mixZeroIsTheInput },
        { "mutation zero is the baseline", mutationZeroIsTheBaseline },
        { "it passes through until it has learned", itPassesThroughUntilItHasLearned },
        { "the plan is deterministic", thePlanIsDeterministic },
        { "different events get different graphs", differentEventsGetDifferentGraphs },
        { "block size changes nothing", blockSizeChangesNothing },
        { "time and pitch are independent", timeAndPitchAreIndependent },
        { "the pitch movement is real and bounded", thePitchMovementIsRealAndBounded },
        { "the ending is a different articulation", theEndingIsADifferentArticulation },
        { "the fragments are finite", theFragmentsAreFinite },
        { "silence spawns nothing", silenceSpawnsNothing },
        { "the ringing body decays", theRingingBodyDecays },
        { "identity keeps the attack", identityKeepsTheAttack },
        { "the budgets hold", theBudgetsHold },
        { "antiphase is not silence", antiphaseIsNotSilence },
        { "lock and freeze are separate", lockAndFreezeAreSeparate },
        { "it stops with the transport", itStopsWithTheTransport },
        { "it falls quiet when the input does", itFallsQuietWhenTheInputDoes },
        { "it survives everything", itSurvivesEverything },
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
    std::cout << "MOLTING: all " << std::size(cases) << " checks passed\n";
    return 0;
}
