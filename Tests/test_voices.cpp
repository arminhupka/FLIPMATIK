// Tests owned by the voices work. A file of its own so two sessions can add tests at the same time without
// standing on each other in test_spectral.cpp.
#include <juce_audio_processors/juce_audio_processors.h>

#include "EffectNames.h"
#include "Pigment.h"
#include "Resonator.h"
#include "Vocoder.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <complex>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
using Signal = std::vector<float>;

void check(bool condition, const std::string& message)
{
    if (!condition)
        throw std::runtime_error(message);
}

Signal noise(size_t count, float level, unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> spread(-level, level);
    Signal y(count);
    for (auto& sample : y)
        sample = spread(random);
    return y;
}

// One bin of a DFT, at an exact frequency rather than a bin centre.
double magnitudeAt(const Signal& x, size_t from, size_t count, double hz, double rate)
{
    std::complex<double> sum;
    for (size_t i = 0; i < count; ++i)
        sum += static_cast<double>(x[from + i])
             * std::polar(1.0, -6.283185307179586 * hz * static_cast<double>(i) / rate);
    return std::abs(sum);
}

// A drum-like excitation: short broadband hits on the beat, which is what these cards are for.
Signal hits(size_t count, double rate, double beat)
{
    std::mt19937 random(99);
    std::uniform_real_distribution<float> spread(-1.0f, 1.0f);
    Signal y(count, 0.0f);
    const auto period = static_cast<size_t>(rate * beat);
    for (size_t i = 0; i < count; ++i)
    {
        const auto since = static_cast<double>(i % period) / rate;
        const auto envelope = std::exp(-90.0 * since);
        y[i] = static_cast<float>(.7 * envelope) * spread(random);
    }
    return y;
}

double rmsOf(const Signal& x, size_t from, size_t count)
{
    double total = 0;
    for (size_t i = 0; i < count; ++i)
        total += static_cast<double>(x[from + i]) * static_cast<double>(x[from + i]);
    return std::sqrt(total / static_cast<double>(std::max<size_t>(1, count)));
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

float getParam(juce::AudioProcessor& processor, const juce::String& id)
{
    auto& parameter = findParameter(processor, id);
    return parameter.convertFrom0to1(parameter.getValue());
}

// Pushes a mono-in-both-channels signal through the whole plugin in 240 sample blocks, left channel back.
Signal runPlugin(juce::AudioProcessor& processor, const Signal& x)
{
    constexpr int block = 240;
    processor.prepareToPlay(48000, block);
    juce::AudioBuffer<float> audio(2, block);
    juce::MidiBuffer midi;
    Signal y(x.size());
    for (size_t start = 0; start + block <= x.size(); start += block)
    {
        for (int c = 0; c < 2; ++c)
            std::copy_n(x.begin() + static_cast<long>(start), block, audio.getWritePointer(c));
        processor.processBlock(audio, midi);
        std::copy_n(audio.getReadPointer(0), block, y.begin() + static_cast<long>(start));
    }
    return y;
}

Signal runResonator(int body, const Signal& x, double rate)
{
    rack::ResonatorControls controls;
    controls.body = body;
    controls.chord = 0;
    controls.key = 9;
    controls.decay = 1.2f;
    controls.tone = .5f;
    controls.spread = 5.0f;
    controls.width = .6f;
    controls.mix = 1.0f;
    rack::ResonatorBank bank;
    bank.prepare(rate, controls);
    Signal y(x.size());
    for (size_t i = 0; i < x.size(); ++i)
    {
        if (i % 240 == 0)
            bank.setTargets(controls);
        std::array<float, 2> frame { x[i], x[i] };
        bank.process(frame, 2, 1.0f);
        y[i] = .5f * (frame[0] + frame[1]);
    }
    return y;
}

// A body's fingerprint: how its energy is spread over sixteen log-spaced bands, and how fast it dies. Two
// instruments that a listener would call different sound different in at least one of those.
struct Fingerprint
{
    std::array<double, 16> bands {};
    double tail = 0;   // how much of the ring is left three quarters of the way to the next hit
};

Fingerprint fingerprintOf(const Signal& y, double rate, double beat)
{
    Fingerprint print;
    // The last beat of the run, so the bank has settled.
    const auto from = static_cast<size_t>(rate * 3.0 * beat);
    const auto count = static_cast<size_t>(rate * beat) - 1;
    double total = 0;
    for (size_t b = 0; b < print.bands.size(); ++b)
    {
        const auto low = 80.0 * std::pow(10000.0 / 80.0, static_cast<double>(b) / 16.0);
        const auto high = 80.0 * std::pow(10000.0 / 80.0, static_cast<double>(b + 1) / 16.0);
        double energy = 0;
        for (int step = 0; step < 6; ++step)
        {
            const auto hz = low * std::pow(high / low, (static_cast<double>(step) + .5) / 6.0);
            const auto m = magnitudeAt(y, from, count, hz, rate);
            energy += m * m;
        }
        print.bands[b] = energy;
        total += energy;
    }
    for (auto& band : print.bands)
        band = std::sqrt(band / std::max(1.0e-18, total));
    const auto head = rmsOf(y, from + static_cast<size_t>(rate * beat * .05), static_cast<size_t>(rate * beat * .1));
    const auto rest = rmsOf(y, from + static_cast<size_t>(rate * beat * .75), static_cast<size_t>(rate * beat * .2));
    print.tail = rest / std::max(1.0e-9, head);
    return print;
}

// Euclidean distance between two fingerprints. The band profile is a unit vector, so a distance of 0 is the same
// spectrum and anything above about .25 is plainly a different instrument.
double distanceBetween(const Fingerprint& a, const Fingerprint& b)
{
    double total = 0;
    for (size_t i = 0; i < a.bands.size(); ++i)
        total += (a.bands[i] - b.bands[i]) * (a.bands[i] - b.bands[i]);
    // How long it rings counts as much as what it is made of: a marimba and a bell can share a spectrum and
    // nobody would mistake one for the other.
    const auto decay = std::log(std::max(1.0e-4, a.tail)) - std::log(std::max(1.0e-4, b.tail));
    return std::sqrt(total + .02 * decay * decay);
}


Signal runVocoder(int carrier, const Signal& x, double rate)
{
    rack::VocoderControls controls;
    controls.carrier = carrier;
    controls.chord = 0;
    controls.key = 9;
    controls.bands = 1;
    controls.formant = 0;
    controls.responseMs = 20;
    controls.sibilance = 0;   // the hiss is the input's, not the carrier's, and would flatten the comparison
    controls.mix = 1.0f;
    rack::VocoderBank bank;
    bank.prepare(rate, controls);
    Signal y(x.size());
    for (size_t i = 0; i < x.size(); ++i)
    {
        if (i % 240 == 0)
            bank.setTargets(controls);
        std::array<float, 2> frame { x[i], x[i] };
        bank.process(frame, 2, 1.0f);
        y[i] = .5f * (frame[0] + frame[1]);
    }
    return y;
}

// Choirbot's nine carriers are nine voices, not one voice with nine tints.
//
// A channel vocoder flattens the carrier band by band before the voice shapes it, which is what keeps words
// clear -- and which also erases the carrier's own spectrum completely. All nine were flattened to nothing and
// then handed the same envelope, so the only thing left to tell them apart was their fine structure inside a
// band. Each carrier now says how far it wants to be flattened, which end of the voice it leans on, how long its
// bands hold, how dirty it arrives and whether it breathes.
void everyCarrierIsItsOwnVoice()
{
    constexpr double rate = 48000, beat = .5;
    // Something with words in it: a buzz at 110 Hz whose spectrum is swept, which is what a voice does.
    Signal x(static_cast<size_t>(rate * 4.0 * beat));
    double phase = 0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        const auto t = static_cast<double>(i) / rate;
        phase += 110.0 / rate;
        phase -= std::floor(phase);
        const auto buzz = 2.0 * phase - 1.0;
        // A formant sweeping between 400 and 2000 Hz: the "words".
        const auto formant = 400.0 * std::pow(5.0, .5 + .5 * std::sin(6.283185307179586 * 1.5 * t));
        const auto shaped = buzz * std::cos(6.283185307179586 * formant * t) * .6 + buzz * .25;
        x[i] = static_cast<float>(.5 * shaped * (.4 + .6 * std::abs(std::sin(6.283185307179586 * 2.0 * t))));
    }

    const auto names = rack::VocoderBank::carrierNames();
    std::vector<Fingerprint> prints;
    std::vector<double> levels;
    for (int c = 0; c < names.size(); ++c)
    {
        const auto y = runVocoder(c, x, rate);
        for (const auto sample : y)
            check(std::isfinite(sample) && std::abs(sample) < 12.0f,
                  ("Choirbot's " + names[c] + " left " + juce::String(sample) + " behind").toStdString());
        prints.push_back(fingerprintOf(y, rate, beat));
        levels.push_back(rmsOf(y, static_cast<size_t>(rate * 3.0 * beat), static_cast<size_t>(rate * beat) - 1));
        std::cout << "  choirbot " << names[c] << ": level " << levels.back() << ", from Choir "
                  << distanceBetween(prints.back(), prints.front()) << "\n";
    }

    const auto loudest = *std::max_element(levels.begin(), levels.end());
    const auto quietest = *std::min_element(levels.begin(), levels.end());
    std::cout << "  choirbot: loudest " << loudest << " against quietest " << quietest << "\n";
    check(loudest < quietest * 1.6, "Choirbot's carriers are not the same loudness: " + std::to_string(loudest)
                                        + " against " + std::to_string(quietest));

    auto closest = 1.0e9;
    juce::String pair;
    for (int a = 0; a < names.size(); ++a)
        for (int b = a + 1; b < names.size(); ++b)
            if (const auto apart = distanceBetween(prints[static_cast<size_t>(a)], prints[static_cast<size_t>(b)]);
                apart < closest)
            {
                closest = apart;
                pair = names[a] + " and " + names[b];
            }
    std::cout << "  choirbot: the closest pair is " << pair << " at " << closest << "\n";
    check(closest > .22, ("Two of Choirbot's carriers sound the same: " + pair + " are "
                          + juce::String(closest) + " apart").toStdString());
    // The four added after the card shipped are plainly unlike the Choir they used to be a tint of.
    for (int c = 5; c < names.size(); ++c)
        check(distanceBetween(prints[static_cast<size_t>(c)], prints.front()) > .3,
              ("Choirbot's " + names[c] + " still sounds like Choir").toStdString());
}
// Windharp's thirteen bodies are thirteen instruments, not one instrument with thirteen tints.
//
// They used to differ only in their partial ratios: every body led with the fundamental at full level, every
// partial decayed by the same law, and every one was driven by the same filtered input. So all ten came out as
// "a resonator on that chord", and the five added after the card shipped were the five hardest to tell from
// Strings. Each body now carries its own per-partial damping, its own strike-or-drive character, its own colour,
// its own beating and its own dirt.
void everyBodyIsItsOwnInstrument()
{
    constexpr double rate = 48000, beat = .5;
    const auto x = hits(static_cast<size_t>(rate * 4.0 * beat), rate, beat);
    const auto names = rack::ResonatorBank::bodyNames();
    std::vector<Fingerprint> prints;
    std::vector<double> levels;
    for (int b = 0; b < names.size(); ++b)
    {
        const auto y = runResonator(b, x, rate);
        for (const auto sample : y)
            check(std::isfinite(sample) && std::abs(sample) < 12.0f,
                  ("Windharp's " + names[b] + " left " + juce::String(sample) + " behind").toStdString());
        prints.push_back(fingerprintOf(y, rate, beat));
        levels.push_back(rmsOf(y, static_cast<size_t>(rate * 3.0 * beat), static_cast<size_t>(rate * beat) - 1));
        std::cout << "  windharp " << names[b] << ": level " << levels.back() << ", tail " << prints.back().tail
                  << ", from Strings " << distanceBetween(prints.back(), prints.front()) << "\n";
    }

    // No body may be conspicuously louder or quieter than another, or the choice reads as a volume control.
    const auto loudest = *std::max_element(levels.begin(), levels.end());
    const auto quietest = *std::min_element(levels.begin(), levels.end());
    std::cout << "  windharp: loudest " << loudest << " against quietest " << quietest << "\n";
    check(loudest < quietest * 2.0, "Windharp's bodies are not the same loudness: " + std::to_string(loudest)
                                        + " against " + std::to_string(quietest));

    // Every pair is a different instrument, and the five added after the card shipped are plainly unlike Strings.
    auto closest = 1.0e9;
    juce::String pair;
    for (int a = 0; a < names.size(); ++a)
        for (int b = a + 1; b < names.size(); ++b)
            if (const auto apart = distanceBetween(prints[static_cast<size_t>(a)], prints[static_cast<size_t>(b)]);
                apart < closest)
            {
                closest = apart;
                pair = names[a] + " and " + names[b];
            }
    std::cout << "  windharp: the closest pair is " << pair << " at " << closest << "\n";
    check(closest > .12, ("Two of Windharp's bodies sound the same: " + pair + " are "
                          + juce::String(closest) + " apart").toStdString());
    for (int b = 5; b < names.size(); ++b)
        check(distanceBetween(prints[static_cast<size_t>(b)], prints.front()) > .3,
              ("Windharp's " + names[b] + " still sounds like Strings").toStdString());
}

// ---- the knob has to reach what the table holds ------------------------------------------------------------
//
// Both tests above drive the DSP class directly: they set `controls.body` and `controls.carrier` to a number and
// listen. That proved the bodies and the voices were real instruments, and it proved nothing at all about
// whether you can GET to them, because the number never went through a parameter.
//
// It could not get to them. The processor read the knob through a clamp written as a literal:
//
//     c.body    = juce::jlimit(0, 4, option(resonatorBody, layer));     // ten bodies in the list
//     c.carrier = juce::jlimit(0, 4, option(vocoderCarrier, layer));    // nine voices in the list
//
// Both were right when they were written and neither grew with its list, so every body past Pipe played as
// Pipe and every voice past Organ played as Organ -- five of ten and four of nine, silently, with the names
// still on the knob and the tests still green.
//
// This one goes through the parameter, which is the only way to catch that.
void everyChoiceOnTheKnobReachesItsOwnSound()
{
    constexpr double rate = 48000, beat = .5;

    auto renderThrough = [&](const juce::String& card, const juce::String& choiceId, int index, const Signal& x)
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        setParam(*processor, card + "_active", 1);
        setParam(*processor, card + "_mix", 100);
        setParam(*processor, choiceId, static_cast<float>(index));
        // The knob has to report back what it was given, or the render below is measuring the wrong thing.
        const auto echoed = getParam(*processor, choiceId);
        check(std::abs(echoed - static_cast<float>(index)) < .5f,
              ("The " + choiceId + " knob would not hold " + juce::String(index) + ": it reads "
               + juce::String(echoed)).toStdString());
        return runPlugin(*processor, x);
    };

    auto walk = [&](const juce::String& card, const juce::String& choiceId, const juce::StringArray& names,
                    const Signal& x, int firstAdded, double apartEnough)
    {
        std::vector<Fingerprint> prints;
        for (int i = 0; i < names.size(); ++i)
            prints.push_back(fingerprintOf(renderThrough(card, choiceId, i, x), rate, beat));

        // The decisive claim, and the one that was false: every choice added after the card shipped has to
        // differ from the one the stale clamp used to pin it to -- the last choice the clamp still allowed.
        const auto pinned = static_cast<size_t>(firstAdded - 1);
        for (int i = firstAdded; i < names.size(); ++i)
        {
            const auto apart = distanceBetween(prints[static_cast<size_t>(i)], prints[pinned]);
            std::cout << "  " << card << " " << names[i] << " against " << names[static_cast<int>(pinned)] << ": "
                      << apart << "\n";
            check(apart > apartEnough,
                  ("Choosing " + names[i] + " on the " + card + " card still plays "
                   + names[static_cast<int>(pinned)] + ": " + juce::String(apart) + " apart, through the knob")
                      .toStdString());
        }

        // And no two choices on the knob may land on the same sound, whichever pair they are.
        auto closest = 1.0e9;
        juce::String pair;
        for (int a = 0; a < names.size(); ++a)
            for (int b = a + 1; b < names.size(); ++b)
                if (const auto apart = distanceBetween(prints[static_cast<size_t>(a)], prints[static_cast<size_t>(b)]);
                    apart < closest)
                {
                    closest = apart;
                    pair = names[a] + " and " + names[b];
                }
        std::cout << "  " << card << " through the knob: the closest pair is " << pair << " at " << closest << "\n";
        check(closest > apartEnough * .4,
              ("Two choices on the " + card + " knob play the same sound: " + pair + " are "
               + juce::String(closest) + " apart").toStdString());
    };

    walk("resonator", "resonator_body", rack::ResonatorBank::bodyNames(),
         hits(static_cast<size_t>(rate * 4.0 * beat), rate, beat), 5, .3);

    // Choirbot needs something with words in it, the same buzz the carrier test uses.
    Signal words(static_cast<size_t>(rate * 4.0 * beat));
    double phase = 0;
    for (size_t i = 0; i < words.size(); ++i)
    {
        const auto t = static_cast<double>(i) / rate;
        phase += 110.0 / rate;
        phase -= std::floor(phase);
        const auto buzz = 2.0 * phase - 1.0;
        const auto formant = 400.0 * std::pow(5.0, .5 + .5 * std::sin(6.283185307179586 * 1.5 * t));
        const auto shaped = buzz * std::cos(6.283185307179586 * formant * t) * .6 + buzz * .25;
        words[i] = static_cast<float>(.5 * shaped * (.4 + .6 * std::abs(std::sin(6.283185307179586 * 2.0 * t))));
    }
    walk("vocoder", "vocoder_carrier", rack::VocoderBank::carrierNames(), words, 5, .3);
}
}

int main(int, char**)
{
    juce::ScopedJuceInitialiser_GUI juce;
    try
    {
        (void) &noise;
        everyBodyIsItsOwnInstrument();
        everyCarrierIsItsOwnVoice();
        everyChoiceOnTheKnobReachesItsOwnSound();
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
    std::cout << "voices tests OK\n";
    return 0;
}
