// Tests owned by the PARADOX card: the mechanism proof the pitch document asks for before any UI exists.
//
// The two operators each get a controlled demonstration with a PREDICTED direction, not a "the numbers differ"
// check: moving a hit inside the source must change the waveform's harmonics while the playback rhythm is held
// fixed, and moving the source's spectral energy must move the accent in the bar while the waveform and the
// pitch are held fixed. Anything weaker than that would pass on a plain envelope follower driving an oscillator.
//
// Run with a directory as argv[1] and it also writes the audition set: dry, A only, B only, A+B and A+B+Weave.
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "Paradox.h"

#include <algorithm>
#include <cmath>
#include <complex>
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
constexpr double rate = 48000;
constexpr double bar = 2.0;                              // seconds, at the card's own default 120 bpm
constexpr size_t barSamples = static_cast<size_t>(rate * bar);

void check(bool condition, const std::string& message)
{
    if (!condition)
        throw std::runtime_error(message);
}

double magnitudeAt(const Signal& x, size_t from, size_t count, double hz)
{
    std::complex<double> sum;
    for (size_t i = 0; i < count; ++i)
        sum += static_cast<double>(x[from + i])
             * std::polar(1.0, -6.283185307179586 * hz * static_cast<double>(i) / rate);
    return std::abs(sum);
}

double rmsOf(const Signal& x, size_t from, size_t count)
{
    auto total = 0.0;
    for (size_t i = from; i < from + count && i < x.size(); ++i)
        total += static_cast<double>(x[i]) * x[i];
    return std::sqrt(total / static_cast<double>(count));
}

juce::RangedAudioParameter& findParameter(juce::AudioProcessor& processor, const juce::String& id)
{
    for (auto* parameter : processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameter); ranged != nullptr && ranged->paramID == id)
            return *ranged;
    throw std::runtime_error("Missing parameter: " + id.toStdString());
}

void setParam(juce::AudioProcessor& processor, const juce::String& id, float value)
{
    auto& parameter = findParameter(processor, id);
    parameter.setValueNotifyingHost(parameter.convertTo0to1(value));
}

// Pushes a mono-in-both-channels signal through the whole plugin in 240 sample blocks, left channel back.
Signal runPlugin(juce::AudioProcessor& processor, const Signal& x)
{
    constexpr int block = 240;
    processor.prepareToPlay(rate, block);
    juce::AudioBuffer<float> audio(2, block);
    juce::MidiBuffer midi;
    Signal y(x.size(), 0.0f);
    for (size_t start = 0; start + block <= x.size(); start += block)
    {
        for (int c = 0; c < 2; ++c)
            std::copy_n(x.begin() + static_cast<long>(start), block, audio.getWritePointer(c));
        processor.processBlock(audio, midi);
        std::copy_n(audio.getReadPointer(0), block, y.begin() + static_cast<long>(start));
    }
    return y;
}

// One percussive hit: a band-limited noise burst with a fast decay. `low` and `high` set where its energy sits,
// which is what Operator B reads; `at` is its position in the bar, which is what Operator A reads.
void strike(Signal& into, double at, double low, double high, double level, double decay, unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> spread(-1.0f, 1.0f);
    const auto start = static_cast<size_t>(at * rate);
    const auto length = static_cast<size_t>(decay * 4.0 * rate);
    // Two one-poles either side of the band, so the burst really is where it claims to be.
    auto lowState = 0.0, highState = 0.0;
    const auto lowPole = 1.0 - std::exp(-6.283185307179586 * high / rate);
    const auto highPole = 1.0 - std::exp(-6.283185307179586 * low / rate);
    for (size_t i = 0; i < length; ++i)
    {
        const auto index = start + i;
        if (index >= into.size())
            break;
        const auto envelope = std::exp(-static_cast<double>(i) / rate / decay);
        const auto source = static_cast<double>(spread(random)) * envelope * level;
        lowState += (source - lowState) * lowPole;
        highState += (lowState - highState) * highPole;
        into[index] += static_cast<float>(lowState - highState);
    }
}

// A two-bar loop of four hits at the given positions within each bar. Identical hit sounds and levels: only the
// internal spacing changes, which is what Demo 1 requires -- a global time shift would move the waveform's phase
// without moving its harmonic magnitudes, and would prove nothing.
Signal loopOfHits(const std::vector<double>& places, size_t bars, double low = 60, double high = 400)
{
    Signal y(barSamples * bars, 0.0f);
    for (size_t b = 0; b < bars; ++b)
        for (size_t h = 0; h < places.size(); ++h)
            strike(y, static_cast<double>(b) * bar + places[h] * bar, low, high, .9, .07, 1234 + 7 * static_cast<unsigned>(h));
    return y;
}

struct Run
{
    Signal out;
    rack::Paradox::Fingerprint learned;
};

Run runParadox(rack::ParadoxControls controls, const Signal& input,
               const rack::Paradox::Fingerprint* adopt = nullptr)
{
    rack::Paradox card;
    card.prepare(rate, controls);
    if (adopt != nullptr)
        card.adopt(*adopt);
    card.beginBlock(controls, nullptr);
    Run result;
    result.out.resize(input.size());
    for (size_t i = 0; i < input.size(); ++i)
    {
        std::array<float, 2> frame { input[i], input[i] };
        card.process(frame, 2, 1.0f);
        result.out[i] = frame[0];
    }
    result.learned = card.fingerprint();
    return result;
}

rack::Paradox::Fingerprint learnFrom(const Signal& input, int capture = 2)
{
    rack::ParadoxControls controls;
    controls.capture = capture;
    controls.recast = 0;   // learning only; the output is not under test here
    return runParadox(controls, input).learned;
}

// One cycle of a lane's wave, rendered at full detail, as the harness renders it: no envelope, no articulation.
Signal oneCycle(const rack::Paradox::Fingerprint& print, int lane, size_t length = 2048)
{
    rack::ParadoxControls controls;
    rack::Paradox card;
    card.prepare(rate, controls);
    card.adopt(print);
    Signal y(length);
    for (size_t i = 0; i < length; ++i)
        y[i] = card.readWave(lane, rack::paradoxDetail - 1, static_cast<float>(i) / static_cast<float>(length));
    return y;
}

// The angle between two harmonic-magnitude vectors, as one minus their cosine similarity. Zero means the same
// harmonic fingerprint whatever the overall level; one means nothing in common.
double harmonicDistance(const std::array<float, rack::paradoxHarmonics + 1>& a,
                        const std::array<float, rack::paradoxHarmonics + 1>& b)
{
    auto dot = 0.0, na = 0.0, nb = 0.0;
    for (size_t h = 1; h < a.size(); ++h)
    {
        dot += static_cast<double>(a[h]) * b[h];
        na += static_cast<double>(a[h]) * a[h];
        nb += static_cast<double>(b[h]) * b[h];
    }
    if (na < 1e-18 || nb < 1e-18)
        return 1.0;
    return 1.0 - dot / std::sqrt(na * nb);
}

int busiestLane(const rack::Paradox::Fingerprint& print)
{
    auto best = 0;
    for (int l = 1; l < rack::paradoxLanes; ++l)
        if (print.gain[static_cast<size_t>(l)] > print.gain[static_cast<size_t>(best)])
            best = l;
    return best;
}

// ---- Demo 1: the rhythm changes the tone ---------------------------------------------------------------------

void movingAHitChangesTheWaveform()
{
    const auto straight = loopOfHits({ 0, .25, .5, .75 }, 3);
    const auto swung = loopOfHits({ 0, .33, .5, .83 }, 3);
    const auto a = learnFrom(straight);
    const auto b = learnFrom(swung);
    check(a.learned && b.learned, "PARADOX learned nothing from a four-hit bar");

    const auto lane = busiestLane(a);
    check(lane == busiestLane(b), "The two phrases put their energy in different lanes; not a controlled pair");

    // The envelopes must differ, because the hits are in different places...
    auto envelope = 0.0;
    for (size_t j = 0; j < rack::paradoxCycle; ++j)
        envelope = std::max<double>(envelope, std::abs(a.envelopes[static_cast<size_t>(lane)][j]
                                                       - b.envelopes[static_cast<size_t>(lane)][j]));
    check(envelope > 1e-3, "The two phrases measured the same envelope: " + std::to_string(envelope));

    // ...and so, decisively, must the harmonic magnitudes. This is the claim: the spacing of the hits, with
    // nothing else changed, is now a difference of timbre.
    const auto distance = harmonicDistance(a.magnitude[static_cast<size_t>(lane)], b.magnitude[static_cast<size_t>(lane)]);
    check(distance > .05, "Straight and swung produced the same harmonics: " + std::to_string(distance));

    // And it survives being rendered: the two waves are not matched-level copies of each other.
    const auto waveA = oneCycle(a, lane), waveB = oneCycle(b, lane);
    const auto levelA = rmsOf(waveA, 0, waveA.size()), levelB = rmsOf(waveB, 0, waveB.size());
    check(levelA > 1e-4 && levelB > 1e-4, "A rendered PARADOX wave was silent");
    auto worst = 0.0;
    for (size_t i = 0; i < waveA.size(); ++i)
        worst = std::max(worst, std::abs(waveA[i] / levelA - waveB[i] / levelB));
    check(worst > .05, "The two rendered waves are the same at matched level: " + std::to_string(worst));
    std::cout << "demo 1: lane " << lane << ", harmonic distance " << distance << ", matched-level gap " << worst << "\n";
}

// ---- Demo 2: the tone changes the rhythm ---------------------------------------------------------------------

// Two sources with the SAME broadband amplitude envelope and different spectral peaks. Only the profile is then
// swapped between two otherwise identical fingerprints, so any change in the output's accent pattern can only
// have come from Operator B.
void movingTheSpectrumMovesTheAccent()
{
    const auto lowLoop = loopOfHits({ 0, .25, .5, .75 }, 3, 80, 200);
    const auto highLoop = loopOfHits({ 0, .25, .5, .75 }, 3, 4000, 9000);
    const auto lowPrint = learnFrom(lowLoop);
    const auto highPrint = learnFrom(highLoop);
    check(lowPrint.learned && highPrint.learned, "PARADOX learned nothing from a banded loop");

    // Where each profile's energy sits on the band axis, at the middle snapshot.
    const auto centre = [](const rack::Paradox::Fingerprint& print)
    {
        auto weighted = 0.0, total = 0.0;
        for (int q = 0; q < rack::paradoxSnapshots; ++q)
            for (int b = 0; b < rack::paradoxBands; ++b)
            {
                const auto v = static_cast<double>(print.profile[static_cast<size_t>(q)][static_cast<size_t>(b)]);
                weighted += v * b;
                total += v;
            }
        return total > 1e-9 ? weighted / total : 0.0;
    };
    const auto lowCentre = centre(lowPrint), highCentre = centre(highPrint);
    check(highCentre > lowCentre + 4.0, "The two sources profiled to the same place on the band axis: "
                                            + std::to_string(lowCentre) + " vs " + std::to_string(highCentre));

    // One fingerprint, one performance, two profiles.
    auto shared = lowPrint;
    auto swapped = lowPrint;
    swapped.profile = highPrint.profile;

    rack::ParadoxControls controls;
    controls.recast = 1;
    controls.pulse = 1;      // spectral articulation only
    controls.weave = 0;      // no lane redistribution: one common accent pattern
    controls.fold = 1;
    controls.hold = true;    // the fingerprint under test must not be replaced mid-render
    controls.envelopeMode = 1;   // Carry, so the accents are audible between the source's own hits

    const auto performance = loopOfHits({ 0, .5 }, 3, 200, 2000);
    const auto fromLow = runParadox(controls, performance, &shared);
    const auto fromHigh = runParadox(controls, performance, &swapped);

    // Where the accent falls inside the last scan cycle. The scan runs once per bar, low bands first, so energy
    // low in the source should accent early in the bar and energy high in it should accent late.
    const auto accentAt = [](const Signal& y)
    {
        const auto from = 2 * barSamples;
        auto best = 0.0;
        size_t where = 0;
        const auto step = barSamples / 64;
        for (size_t i = 0; i + step < barSamples; i += step)
            if (const auto level = rmsOf(y, from + i, step); level > best)
            {
                best = level;
                where = i;
            }
        return static_cast<double>(where) / static_cast<double>(barSamples);
    };
    const auto early = accentAt(fromLow.out), late = accentAt(fromHigh.out);
    check(rmsOf(fromLow.out, 2 * barSamples, barSamples) > 1e-4, "PARADOX produced nothing to accent");
    check(late > early + .1, "Moving the source's spectrum did not move the accent: "
                                 + std::to_string(early) + " vs " + std::to_string(late));
    std::cout << "demo 2: band centre " << lowCentre << " -> " << highCentre
              << ", accent at " << early << " of the bar -> " << late << "\n";
}

// ---- Demo 4: the output depends on the source, and the instrument survives a new performance -----------------

void swappingTheFingerprintChangesTheInstrument()
{
    const auto a = learnFrom(loopOfHits({ 0, .25, .5, .75 }, 3, 60, 300));
    const auto b = learnFrom(loopOfHits({ 0, .17, .33, .5, .67, .83 }, 3, 60, 300));

    rack::ParadoxControls controls;
    controls.recast = 1;
    controls.pulse = .4f;
    controls.weave = .3f;
    controls.hold = true;
    const auto performance = loopOfHits({ 0, .5 }, 3, 200, 2000);
    const auto fromA = runParadox(controls, performance, &a);
    const auto fromB = runParadox(controls, performance, &b);

    // Same performance, same settings, same pitch: only the learned phrase changed.
    const auto at = [](const Signal& y, double hz)
    { return magnitudeAt(y, 2 * barSamples, barSamples / 2, hz); };
    auto spread = 0.0;
    for (int h = 1; h <= 8; ++h)
    {
        const auto hz = 65.40639 * h;
        const auto one = at(fromA.out, hz), two = at(fromB.out, hz);
        spread = std::max(spread, std::abs(std::log((one + 1.0) / (two + 1.0))));
    }
    check(spread > .15, "Swapping the learned phrase did not change the output: " + std::to_string(spread));

    // Hold the fingerprint and change only the performance: the instrument must stay recognisable, which means
    // its harmonic proportions move far less than they did when the fingerprint itself was swapped.
    const auto otherPerformance = loopOfHits({ 0, .25, .5, .75 }, 3, 150, 1500);
    const auto sameInstrument = runParadox(controls, otherPerformance, &a);
    auto drift = 0.0;
    const auto reference = at(fromA.out, 65.40639);
    const auto compared = at(sameInstrument.out, 65.40639);
    for (int h = 2; h <= 8; ++h)
    {
        const auto hz = 65.40639 * h;
        const auto one = at(fromA.out, hz) / std::max(1e-9, reference);
        const auto two = at(sameInstrument.out, hz) / std::max(1e-9, compared);
        drift = std::max(drift, std::abs(std::log((one + .01) / (two + .01))));
    }
    check(drift < spread * 4.0, "A new performance changed the instrument more than a new fingerprint did: "
                                    + std::to_string(drift) + " vs " + std::to_string(spread));
    std::cout << "demo 4: new fingerprint moves the output by " << spread
              << ", a new performance moves its proportions by " << drift << "\n";
}

// ---- Demo 5: the sanity checks -------------------------------------------------------------------------------

void levelAndSilenceAndFlatnessBehave()
{
    const auto quietLoop = loopOfHits({ 0, .33, .5, .83 }, 3);
    auto loudLoop = quietLoop;
    for (auto& sample : loudLoop)
        sample *= 8.0f;

    const auto soft = learnFrom(quietLoop), loud = learnFrom(loudLoop);
    const auto lane = busiestLane(soft);
    const auto distance = harmonicDistance(soft.magnitude[static_cast<size_t>(lane)],
                                           loud.magnitude[static_cast<size_t>(lane)]);
    check(distance < .02, "Scaling the input level changed the fingerprint: " + std::to_string(distance));

    // Silence must not be learned, and must not play.
    const Signal nothing(barSamples * 3, 0.0f);
    rack::ParadoxControls controls;
    controls.recast = 1;
    const auto fromNothing = runParadox(controls, nothing);
    check(!fromNothing.learned.learned, "PARADOX learned a fingerprint from silence");
    for (const auto sample : fromNothing.out)
        check(sample == 0.0f, "PARADOX made a sound out of silence");

    // A constant envelope has no rhythm in it. It must not be normalised up into a complex wave: the lanes that
    // measured nothing are gated off, so what comes out is quiet rather than a loud invented oscillator.
    Signal steady(barSamples * 3);
    for (size_t i = 0; i < steady.size(); ++i)
        steady[i] = .5f * std::sin(6.283185307179586 * 220.0 * static_cast<double>(i) / rate);
    const auto fromSteady = runParadox(controls, steady);
    const auto gates = fromSteady.learned.gain[0] + fromSteady.learned.gain[1] + fromSteady.learned.gain[2];
    const auto played = rmsOf(fromSteady.out, 2 * barSamples, barSamples);
    const auto drySteady = rmsOf(steady, 2 * barSamples, barSamples);
    check(played < drySteady * 3.0, "A constant envelope was amplified into something loud: "
                                        + std::to_string(played) + " against " + std::to_string(drySteady));
    // A held note has no rhythm in it to become a waveform, so the card declines to build one at all and
    // passes its input through instead.
    check(gates == 0.0f, "A steady tone was learned as an instrument: lane gates sum to " + std::to_string(gates));
    check(!fromSteady.learned.learned, "A steady tone was reported as a learned phrase");
    for (const auto sample : fromSteady.out)
        check(std::isfinite(sample), "PARADOX left a non-finite sample behind on a steady tone");
    std::cout << "demo 5: level invariance " << distance << ", steady-tone lane gates sum to " << gates << "\n";
}

// ---- the mechanism tests -------------------------------------------------------------------------------------

void recastZeroAndMixZeroAreTheInput()
{
    const auto loop = loopOfHits({ 0, .25, .5, .75 }, 3);
    for (const auto zeroMix : { false, true })
    {
        rack::ParadoxControls controls;
        controls.recast = zeroMix ? 1.0f : 0.0f;
        controls.mix = zeroMix ? 0.0f : 1.0f;
        const auto y = runParadox(controls, loop);
        auto worst = 0.0f;
        for (size_t i = 0; i < loop.size(); ++i)
            worst = juce::jmax(worst, std::abs(y.out[i] - loop[i]));
        check(worst == 0.0f, std::string(zeroMix ? "Mix" : "Recast") + " 0 changed the sound: "
                                 + std::to_string(worst));
    }
}

void itPassesThroughUntilItHasLearned()
{
    const auto loop = loopOfHits({ 0, .25, .5, .75 }, 3);
    rack::ParadoxControls controls;
    controls.recast = 1;
    const auto y = runParadox(controls, loop);
    // Nothing may be synthesized before the first phrase has completed: no factory waveform standing in for one
    // the card has not measured yet.
    for (size_t i = 0; i < barSamples; ++i)
        check(y.out[i] == loop[i], "PARADOX played something before it had learned a phrase");
    check(rmsOf(y.out, 2 * barSamples, barSamples) > 1e-5, "PARADOX never started playing");
}

void pulseAndWeaveZeroDoNotTouchTheLearnedData()
{
    const auto loop = loopOfHits({ 0, .33, .5, .83 }, 3);
    const auto reference = learnFrom(loop);
    const auto lane = busiestLane(reference);
    for (const auto pulse : { 0.0f, 1.0f })
        for (const auto weave : { 0.0f, 1.0f })
        {
            rack::ParadoxControls controls;
            controls.pulse = pulse;
            controls.weave = weave;
            controls.recast = 1;
            const auto run = runParadox(controls, loop);
            check(harmonicDistance(reference.magnitude[static_cast<size_t>(lane)],
                                   run.learned.magnitude[static_cast<size_t>(lane)]) < 1e-6,
                  "Pulse or Weave changed the learned waveform");
        }

    // And Pulse really is the only thing that makes the output move: with it off, the card's level is steady
    // through the bar; with it up, it is not.
    const auto variation = [&](float pulse)
    {
        rack::ParadoxControls controls;
        controls.recast = 1;
        controls.pulse = pulse;
        controls.weave = 0;
        controls.envelopeMode = 1;
        controls.hold = true;
        const auto run = runParadox(controls, loopOfHits({ 0, .5 }, 3, 200, 2000), &reference);
        const auto step = barSamples / 32;
        // Floored at a thousandth of the bar's own level, so the ratio says how much the card articulates and
        // not how close to zero the quietest moment of a Carry envelope happens to get.
        const auto floorAt = rmsOf(run.out, 2 * barSamples, barSamples) * 1e-3;
        auto lowest = 1.0e9, highest = 0.0;
        for (size_t i = 0; i + step < barSamples; i += step)
        {
            const auto level = rmsOf(run.out, 2 * barSamples + i, step);
            lowest = std::min(lowest, level);
            highest = std::max(highest, level);
        }
        return highest / std::max(floorAt, lowest);
    };
    const auto off = variation(0), on = variation(1);
    check(on > off * 1.5, "Pulse did not articulate the output: " + std::to_string(off) + " -> " + std::to_string(on));
    std::cout << "pulse: level range across the bar " << off << " -> " << on << "\n";
}

void theWaveHasNoDcAndNoAliases()
{
    const auto print = learnFrom(loopOfHits({ 0, .33, .5, .83 }, 3));
    const auto lane = busiestLane(print);
    check(print.magnitude[static_cast<size_t>(lane)][0] == 0.0f, "The learned wave kept its DC term");
    const auto cycle = oneCycle(print, lane);
    auto mean = 0.0;
    for (const auto sample : cycle)
        mean += sample;
    mean /= static_cast<double>(cycle.size());
    check(std::abs(mean) < 1e-4, "The rendered wave has DC on it: " + std::to_string(mean));

    // Anti-aliasing, measured as the card applies it. 2800 Hz is chosen so that a harmonic folding back does
    // NOT land on another harmonic, which is what makes the probe below meaningful.
    rack::Paradox card;
    rack::ParadoxControls controls;
    card.prepare(rate, controls);
    card.adopt(print);
    constexpr auto hertz = 2800.0;
    const auto detail = card.detailFor(1.0f, static_cast<float>(hertz));
    Signal rendered(static_cast<size_t>(rate / 4));
    auto phase = 0.0f;
    for (auto& sample : rendered)
    {
        sample = card.readWave(lane, detail, phase);
        phase += static_cast<float>(hertz / rate);
        phase -= std::floor(phase);
    }
    const auto fundamental = magnitudeAt(rendered, 0, rendered.size(), hertz);
    // Harmonic 9 at 25.2 kHz would fold to 22.8 kHz, which is 8.14 harmonics up: nothing may be there.
    const auto alias = magnitudeAt(rendered, 0, rendered.size(), 48000.0 - 9.0 * hertz);
    check(fundamental > 1e-3, "The anti-aliasing probe rendered nothing");
    check(alias < fundamental * .01, "PARADOX aliased at 2800 Hz: " + std::to_string(alias / fundamental));
    std::cout << "band limit: detail " << detail << " at 2800 Hz, alias at "
              << alias / fundamental * 100.0 << " % of the fundamental\n";
}

void aHeldFingerprintRoundTrips()
{
    const auto print = learnFrom(loopOfHits({ 0, .25, .5, .75 }, 3));
    rack::Paradox card;
    rack::ParadoxControls controls;
    card.prepare(rate, controls);
    card.adopt(print);
    const auto back = card.fingerprint();
    check(back.learned == print.learned, "A held fingerprint lost its learned flag");
    for (int l = 0; l < rack::paradoxLanes; ++l)
    {
        check(back.gain[static_cast<size_t>(l)] == print.gain[static_cast<size_t>(l)], "A lane gain did not survive");
        check(harmonicDistance(back.magnitude[static_cast<size_t>(l)], print.magnitude[static_cast<size_t>(l)]) < 1e-9
                  || print.gain[static_cast<size_t>(l)] == 0.0f,
              "A learned wave did not survive a round trip");
    }
    // An empty memory must restore as empty and not as invented content.
    rack::Paradox fresh;
    fresh.prepare(rate, controls);
    fresh.adopt(rack::Paradox::Fingerprint {});
    check(!fresh.hasLearned(), "An empty fingerprint restored as a learned one");
}

void itSurvivesEverything()
{
    std::mt19937 random(99);
    std::uniform_real_distribution<float> spread(-20.0f, 20.0f);
    for (const auto sampleRate : { 44100.0, 48000.0, 96000.0 })
        for (const auto capture : { 0, 3 })
            for (const auto mode : { 0, 1 })
            {
                rack::ParadoxControls controls;
                controls.capture = capture;
                controls.pitchMode = mode;
                controls.envelopeMode = mode;
                controls.recast = 1;
                controls.trim = 2;
                controls.rootSemitones = mode == 0 ? -36.0f : 36.0f;
                rack::Paradox card;
                card.prepare(sampleRate, controls);
                card.beginBlock(controls, nullptr);
                Signal hostile(static_cast<size_t>(sampleRate * 3));
                for (size_t i = 0; i < hostile.size(); ++i)
                    hostile[i] = i % 4801 == 0 ? spread(random) * 3.0f : spread(random) * .01f;
                for (size_t i = 0; i < hostile.size(); ++i)
                {
                    std::array<float, 2> frame { hostile[i], -hostile[i] };   // antiphase, so the mono sum is zero
                    card.process(frame, 2, 1.0f);
                    check(std::isfinite(frame[0]) && std::abs(frame[0]) < 80.0f,
                          "PARADOX ran away on a hostile input: " + std::to_string(frame[0]));
                }
            }
}

// ---- the Wet dot must carry the card and not its input ----------------------------------------------------
//
// The rack splits a card's wet from its dry with an identity that assumes the card's only depth control is the
// knob called Mix:
//
//     wetOnly = (frame - aligned) + aligned * cardMix
//
// Paradox has a second one inside it. Recast fades the resynthesis back towards the input on its own, so the
// card's real depth is Mix times Recast, and telling the arithmetic only about Mix made the split wrong in
// exactly that proportion -- at Recast 0 the Wet dot handed back the untouched input at full level, which is
// the opposite of what that dot means. cardMix() now reports the whole depth.
//
// Measured with four swung hits a bar of a single 2500 Hz tone, well above anything the resynthesis puts out,
// so any of the input left in the wet is easy to find.
void theWetDotCarriesNoDryAtAnyRecast()
{
    constexpr double rate = 48000, seconds = 8.0, carrier = 2500.0;
    Signal x(static_cast<size_t>(rate * seconds), 0.0f);
    constexpr double at[4] = { 0, .33, .5, .83 };
    for (double start = 0; start < seconds; start += 2.0)
        for (const auto off : at)
        {
            const auto begin = static_cast<size_t>((start + off * 2.0) * rate);
            for (size_t i = 0; i < static_cast<size_t>(rate * .12) && begin + i < x.size(); ++i)
            {
                const auto t = static_cast<double>(i) / rate;
                x[begin + i] += static_cast<float>(.55 * std::exp(-28.0 * t)
                                                   * std::sin(6.283185307179586 * carrier * t));
            }
        }

    auto render = [&](float recast, float dryDot, float wetDot)
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        setParam(*processor, "paradox_active", 1);
        setParam(*processor, "paradox_mix", 100);
        setParam(*processor, "paradox_recast", recast);
        setParam(*processor, "paradox_dry_dot", dryDot);
        setParam(*processor, "paradox_wet_dot", wetDot);
        return runPlugin(*processor, x);
    };

    // The second half of the run, long after the first phrase has been learned.
    const auto from = static_cast<size_t>(rate * 4.0), count = static_cast<size_t>(rate * 3.9);
    const auto dryCarrier = magnitudeAt(x, from, count, carrier);
    const auto dryLevel = rmsOf(x, from, count);
    check(dryCarrier > 1.0 && dryLevel > .01, "The probe signal is not what this test thinks it is");

    for (const float recast : { 100.f, 75.f, 50.f, 25.f, 0.f })
    {
        const auto wetOnly = render(recast, 0, 100);
        const auto leak = magnitudeAt(wetOnly, from, count, carrier);
        const auto level = rmsOf(wetOnly, from, count);
        std::cout << "  paradox wet-only at Recast " << recast << ": " << carrier << " Hz " << leak
                  << " (input has " << dryCarrier << "), level " << level << "\n";
        check(leak < dryCarrier * .1,
              "The Paradox Wet dot handed back its input at Recast " + std::to_string(recast) + ": "
                  + std::to_string(leak) + " at " + std::to_string(carrier) + " Hz against the input's "
                  + std::to_string(dryCarrier));
        // And the card's own sound scales with its depth, which is what makes the dot mean anything: a quarter
        // of the Recast is a quarter of the wet, and none of it is silence rather than the dry.
        check(level < rmsOf(render(100, 0, 100), from, count) * (recast * .01f + .15f) + .002,
              "The Paradox Wet dot does not scale with Recast at " + std::to_string(recast) + ": "
                  + std::to_string(level));
    }

    // That both dots untouched leaves a card alone is a claim about every card at once, and
    // dotsAtTheirDefaultsChangeNothing() in test_spectral.cpp already makes it the way it has to be made --
    // against the spread of two runs of one setting, because the rack's analogue motion is a random walk and
    // two runs of anything already differ. It is deliberately not repeated here.
}

// Follow mode arrives on the melody's notes, and arrives on them in time.
//
// The card followed the shape of a line without ever landing on it. Three delays stacked up in front of the
// oscillator: the follower's fifty-millisecond analysis window, which at a note change is half of the old note
// and half of the new one; its confidence, which rose at the same slow rate it fell, so a clean reading still
// had to wait two or three more before anything downstream would believe it; and the card's own twenty-five
// millisecond portamento, which started every note from wherever the last one left off. Measured on a harmonic
// melody, a note was not at its own pitch until about a tenth of a second in. On sixteenth notes at 120 bpm --
// 125 ms -- that is most of every note, and averaged over a note the line came out the better part of a
// semitone away from itself and never settled at all.
//
// The three fixes are a window truncated at a note onset, a confidence that rises fast and falls slowly, and a
// glide that snaps rather than slides when the interval is bigger than a whole tone.
//
//   notes of 300 ms   before: worst 9 cents, settles in 90-120 ms     after: worst 4 cents, settles in 50-85 ms
//   notes of 125 ms   before: worst 400 cents, mean 90, NEVER settles after: worst 50 cents, mean 5, 50-85 ms
void followModeLandsOnTheNote()
{
    const std::vector<double> melody { 130.81, 155.56, 196.00, 233.08, 261.63, 196.00, 155.56, 130.81 };

    // The output's own period, by normalised autocorrelation with a parabolic refinement, searched either side of
    // the note that went in. Reading the pitch off the card rather than off its follower is the point: it is the
    // oscillator's frequency that reaches the ear.
    const auto heard = [](const Signal& x, size_t from, size_t count, double near)
    {
        const auto centre = rate / near;
        const auto low = static_cast<int>(std::floor(centre / 1.6)), high = static_cast<int>(std::ceil(centre * 1.6));
        if (from + count + static_cast<size_t>(high) >= x.size())
            return 0.0;
        std::vector<double> score(static_cast<size_t>(high) + 2, 0.0);
        auto best = -1;
        auto bestScore = -2.0;
        for (int lag = low; lag <= high; ++lag)
        {
            double num = 0, a = 0, b = 0;
            for (size_t i = 0; i < count; ++i)
            {
                const auto u = x[from + i], v = x[from + i + static_cast<size_t>(lag)];
                num += static_cast<double>(u) * v;
                a += static_cast<double>(u) * u;
                b += static_cast<double>(v) * v;
            }
            const auto r = num / std::sqrt(std::max(1.0e-18, a * b));
            score[static_cast<size_t>(lag)] = r;
            if (r > bestScore) { bestScore = r; best = lag; }
        }
        if (best <= low || best >= high)
            return 0.0;
        auto period = static_cast<double>(best);
        const auto l = score[static_cast<size_t>(best) - 1], c = score[static_cast<size_t>(best)],
                   r = score[static_cast<size_t>(best) + 1];
        if (const auto curve = 2 * c - l - r; curve > 0)
            period += std::max(-.5, std::min(.5, .5 * (r - l) / curve));
        return rate / period;
    };

    for (const double seconds : { .30, .125 })
    {
        const auto span = static_cast<size_t>(rate * seconds);
        Signal x;
        for (int pass = 0; pass < 4; ++pass)   // one to learn, two to measure, one so the readings have room
            for (const auto hertz : melody)
                for (size_t i = 0; i < span; ++i)
                {
                    const auto t = static_cast<double>(i) / rate;
                    auto v = 0.0;
                    for (int h = 1; h <= 8; ++h)
                        v += std::sin(6.283185307179586 * hertz * h * t) / h;
                    const auto fade = std::min(1.0, static_cast<double>(i) / (rate * .006))
                                    * std::min(1.0, static_cast<double>(span - i) / (rate * .010));
                    x.push_back(static_cast<float>(.35 * v * fade));
                }

        rack::ParadoxControls controls;
        controls.recast = 1;
        controls.mix = 1;
        controls.pitchMode = 1;      // Follow
        controls.envelopeMode = 0;
        controls.capture = 2;
        const auto y = runParadox(controls, x).out;

        auto worst = 0.0, total = 0.0, slowest = 0.0;
        auto counted = 0;
        for (int pass = 1; pass < 3; ++pass)
            for (size_t n = 0; n < melody.size(); ++n)
            {
                const auto start = static_cast<size_t>(pass * static_cast<int>(melody.size()) + static_cast<int>(n)) * span;
                const auto out = heard(y, start + static_cast<size_t>(span * .45), static_cast<size_t>(span * .5), melody[n]);
                const auto cents = std::abs(1200.0 * std::log2(std::max(1.0e-6, out) / melody[n]));
                worst = std::max(worst, cents);
                total += cents;
                ++counted;
                if (pass != 2)
                    continue;
                // And how long after the note starts before it is within a quartertone of it.
                auto when = -1.0;
                for (double ms = 0; ms + 25 < seconds * 1000; ms += 5)
                {
                    const auto at = heard(y, start + static_cast<size_t>(rate * ms / 1000),
                                          static_cast<size_t>(rate * .025), melody[n]);
                    if (std::abs(1200.0 * std::log2(std::max(1.0e-6, at) / melody[n])) < 50) { when = ms; break; }
                }
                slowest = when < 0 ? 1.0e6 : std::max(slowest, when);
            }
        const auto mean = total / counted;
        std::cout << "  paradox follow: notes of " << seconds * 1000 << " ms are worst " << worst
                  << " cents off, mean " << mean << ", and land within " << slowest << " ms\n";
        check(worst < 120.0, "PARADOX's Follow mode missed a note badly: " + std::to_string(worst) + " cents");
        check(mean < 25.0, "PARADOX's Follow mode did not land on the melody: mean " + std::to_string(mean)
                               + " cents off over " + std::to_string(counted) + " notes");
        check(slowest < 100.0, "PARADOX's Follow mode took too long to reach a note: " + std::to_string(slowest)
                                   + " ms");
    }
}

void theCardsParametersExist()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    for (const auto* id : { "paradox_active", "paradox_recast", "paradox_fold", "paradox_pulse", "paradox_weave",
                            "paradox_mix", "paradox_pitch", "paradox_root", "paradox_capture", "paradox_envelope",
                            "paradox_scan", "paradox_hold", "paradox_tilt", "paradox_trim", "paradox_tap",
                            "paradox_feed", "paradox_dry_dot", "paradox_wet_dot" })
    {
        auto found = false;
        for (auto* item : owner->getParameters())
            if (const auto* with = dynamic_cast<juce::AudioProcessorParameterWithID*>(item); with != nullptr
                && with->paramID == id)
                found = true;
        check(found, std::string("PARADOX is missing the parameter ") + id);
    }
}

// ---- Demo 3 and the audition set -----------------------------------------------------------------------------

void writeWav(const juce::File& file, const Signal& mono)
{
    juce::AudioBuffer<float> buffer(1, static_cast<int>(mono.size()));
    std::copy(mono.begin(), mono.end(), buffer.getWritePointer(0));
    file.deleteFile();
    juce::WavAudioFormat format;
    if (auto stream = std::unique_ptr<juce::FileOutputStream>(file.createOutputStream()))
        if (const auto writer = std::unique_ptr<juce::AudioFormatWriter>(
                format.createWriterFor(stream.get(), rate, 1, 24, {}, 0)))
        {
            stream.release();
            writer->writeFromAudioSampleBuffer(buffer, 0, buffer.getNumSamples());
        }
}

void exportTheAuditionSet(const juce::File& into)
{
    const auto loop = loopOfHits({ 0, .33, .5, .83 }, 4, 60, 400);
    const auto print = learnFrom(loop);
    struct Setting { const char* name; float pulse, weave, fold; int envelopeMode; };
    const std::array<Setting, 4> settings {{ { "a-only", 0, 0, 1, 0 },
                                            { "b-only", 1, 0, 0, 1 },
                                            { "a-plus-b", 1, 0, 1, 1 },
                                            { "a-plus-b-plus-weave", 1, 1, 1, 1 } }};
    writeWav(into.getChildFile("paradox-dry.wav"), loop);
    auto loudest = 0.0;
    std::array<Signal, 4> rendered;
    for (size_t s = 0; s < settings.size(); ++s)
    {
        rack::ParadoxControls controls;
        controls.recast = 1;
        controls.pulse = settings[s].pulse;
        controls.weave = settings[s].weave;
        controls.fold = settings[s].fold;
        controls.envelopeMode = settings[s].envelopeMode;
        controls.hold = true;
        rendered[s] = runParadox(controls, loop, &print).out;
        loudest = std::max(loudest, rmsOf(rendered[s], 2 * barSamples, barSamples * 2));
    }
    // Level-matched, so the comparison is about the mechanism and not about which one is louder.
    for (size_t s = 0; s < settings.size(); ++s)
    {
        const auto level = rmsOf(rendered[s], 2 * barSamples, barSamples * 2);
        const auto gain = level > 1e-9 ? static_cast<float>(loudest / level) : 1.0f;
        for (auto& sample : rendered[s])
            sample = juce::jlimit(-1.0f, 1.0f, sample * gain);
        writeWav(into.getChildFile(juce::String("paradox-") + settings[s].name + ".wav"), rendered[s]);
    }

    juce::String manifest;
    manifest << "PARADOX audition set\n"
             << "source: four band-limited hits a bar, swung (0, .33, .5, .83), 60-400 Hz, 120 bpm, 1 bar capture\n"
             << "root: C2 (65.4 Hz), Recast 100, Hold on, level matched across the four renders\n";
    for (size_t s = 0; s < settings.size(); ++s)
        manifest << settings[s].name << ": Pulse " << settings[s].pulse << ", Weave " << settings[s].weave
                 << ", Fold " << settings[s].fold << ", envelope "
                 << (settings[s].envelopeMode == 0 ? "Follow" : "Carry") << "\n";
    for (int l = 0; l < rack::paradoxLanes; ++l)
        manifest << "lane " << l << " gain " << print.gain[static_cast<size_t>(l)] << "\n";
    into.getChildFile("paradox-manifest.txt").replaceWithText(manifest);
    std::cout << "wrote the PARADOX audition set to " << into.getFullPathName() << "\n";
}
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juce;
    try
    {
        recastZeroAndMixZeroAreTheInput();
        itPassesThroughUntilItHasLearned();
        movingAHitChangesTheWaveform();
        movingTheSpectrumMovesTheAccent();
        swappingTheFingerprintChangesTheInstrument();
        levelAndSilenceAndFlatnessBehave();
        pulseAndWeaveZeroDoNotTouchTheLearnedData();
        theWaveHasNoDcAndNoAliases();
        aHeldFingerprintRoundTrips();
        itSurvivesEverything();
        theWetDotCarriesNoDryAtAnyRecast();
        followModeLandsOnTheNote();
        theCardsParametersExist();
        if (argc >= 2)
            exportTheAuditionSet(juce::File(argv[1]));
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
    std::cout << "paradox tests OK\n";
    return 0;
}
