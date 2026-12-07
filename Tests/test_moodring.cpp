// Tests owned by the MOODRING card: the claim is that a major loop comes out minor with its beat untouched, so
// that is what gets measured. Every test here holds one thing fixed and names the direction it expects.
//
// Run with a directory as argv[1] and it also writes an audition set: the same chord through every mood.
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "Moodring.h"

#include <algorithm>
#include <cmath>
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
constexpr double rate = 48000;
constexpr double c4 = 261.6256, e4 = 329.6276, ef4 = 311.1270, g4 = 391.9954, a4 = 440.0;

void check(bool condition, const std::string& message)
{
    if (!condition)
        throw std::runtime_error(message);
}

double magnitudeAt(const Signal& x, size_t from, size_t count, double hz)
{
    std::complex<double> sum;
    for (size_t i = 0; i < count && from + i < x.size(); ++i)
        sum += static_cast<double>(x[from + i])
             * std::polar(1.0, -6.283185307179586 * hz * static_cast<double>(i) / rate);
    return std::abs(sum) / static_cast<double>(count);
}

double rmsOf(const Signal& x, size_t from, size_t count)
{
    auto total = 0.0;
    for (size_t i = from; i < from + count && i < x.size(); ++i)
        total += static_cast<double>(x[i]) * x[i];
    return std::sqrt(total / static_cast<double>(count));
}

Signal tones(const std::vector<double>& hz, const std::vector<double>& level, double seconds)
{
    Signal y(static_cast<size_t>(rate * seconds), 0.0f);
    for (size_t n = 0; n < hz.size(); ++n)
        for (size_t i = 0; i < y.size(); ++i)
            y[i] += static_cast<float>(level[n] * std::sin(6.283185307179586 * hz[n] * static_cast<double>(i) / rate));
    return y;
}

// A plucked harmonic stack: a real note's worth of partials, so the harmonic sieve has something to group.
Signal stack(double hz, int partials, double seconds)
{
    Signal y(static_cast<size_t>(rate * seconds), 0.0f);
    for (int h = 1; h <= partials; ++h)
    {
        if (hz * h > rate * .4)
            break;
        const auto level = .4 / h;
        for (size_t i = 0; i < y.size(); ++i)
            y[i] += static_cast<float>(level * std::sin(6.283185307179586 * hz * h * static_cast<double>(i) / rate));
    }
    return y;
}

struct Run
{
    Signal out;
    int root = 0;
};

Run runMoodring(rack::MoodringControls controls, const Signal& input)
{
    rack::Moodring card;
    card.prepare(rate, controls);
    card.setPresent(true, true);
    card.beginBlock(controls, nullptr);
    Run result;
    result.out.resize(input.size());
    for (size_t i = 0; i < input.size(); ++i)
    {
        std::array<float, 2> frame { input[i], input[i] };
        card.process(frame, 2, 1.0f);
        result.out[i] = frame[0];
    }
    result.root = card.workingRoot();
    return result;
}

// The window the measurements are taken in: well past the card's own latency and the first few frames.
constexpr size_t measureFrom = static_cast<size_t>(rate * 1.5);
constexpr size_t measureFor = static_cast<size_t>(rate * .5);


// ---- the claim -----------------------------------------------------------------------------------------------

void theMajorThirdWalksDownAndNothingElseMoves()
{
    const auto chord = tones({ c4, e4, g4 }, { .3, .3, .3 }, 3.0);
    rack::MoodringControls controls;
    controls.mood = 0;      // Minor
    controls.key = 1;       // C
    controls.flip = 1;
    const auto played = runMoodring(controls, chord);

    const auto dryThird = magnitudeAt(chord, measureFrom, measureFor, e4);
    const auto dryRoot = magnitudeAt(chord, measureFrom, measureFor, c4);
    const auto dryFifth = magnitudeAt(chord, measureFrom, measureFor, g4);
    const auto wetThird = magnitudeAt(played.out, measureFrom, measureFor, e4);
    const auto wetFlat = magnitudeAt(played.out, measureFrom, measureFor, ef4);
    const auto wetRoot = magnitudeAt(played.out, measureFrom, measureFor, c4);
    const auto wetFifth = magnitudeAt(played.out, measureFrom, measureFor, g4);

    check(wetFlat > wetThird * 4.0, "The major third did not become a minor third: E at "
                                        + std::to_string(wetThird) + ", Eb at " + std::to_string(wetFlat));
    check(wetFlat > dryThird * .3, "The third arrived at the minor but far too quiet: " + std::to_string(wetFlat / dryThird));
    check(wetRoot > dryRoot * .5 && wetRoot < dryRoot * 2.0,
          "The root moved when it should not have: " + std::to_string(wetRoot / dryRoot));
    check(wetFifth > dryFifth * .5 && wetFifth < dryFifth * 2.0,
          "The fifth moved when it should not have: " + std::to_string(wetFifth / dryFifth));
    std::cout << "minor: E " << dryThird << " -> " << wetThird << ", Eb -> " << wetFlat
              << ", root held at " << wetRoot / dryRoot << " and fifth at " << wetFifth / dryFifth << "\n";
}

void minorBecomesMajorAgain()
{
    const auto chord = tones({ c4, ef4, g4 }, { .3, .3, .3 }, 3.0);
    rack::MoodringControls controls;
    controls.mood = 1;      // Major
    controls.key = 1;
    controls.flip = 1;
    const auto played = runMoodring(controls, chord);
    const auto wetFlat = magnitudeAt(played.out, measureFrom, measureFor, ef4);
    const auto wetThird = magnitudeAt(played.out, measureFrom, measureFor, e4);
    check(wetThird > wetFlat * 4.0, "The minor third did not become a major third: Eb at "
                                        + std::to_string(wetFlat) + ", E at " + std::to_string(wetThird));
    std::cout << "major: Eb -> " << wetFlat << ", E -> " << wetThird << "\n";
}

// Every mood has to actually move the degrees it claims to move, or it is a name with nothing behind it. Each
// degree is tested on its own, as a four-partial note, with the key given explicitly: no root note is needed in
// the audio, and nothing else is sounding that the note could be mistaken for a harmonic of.
void everyMoodMovesWhatItClaims()
{
    const auto names = rack::Moodring::moodNames();
    auto tested = 0;
    for (int m = 0; m < names.size(); ++m)
    {
        const auto& mapping = rack::Moodring::mood(m);
        for (int degree = 0; degree < rack::moodClasses; ++degree)
        {
            const auto step = mapping[static_cast<size_t>(degree)];
            if (step == 0.0f)
                continue;
            const auto was = c4 * std::exp2(static_cast<double>(degree) / 12.0);
            const auto now = c4 * std::exp2((static_cast<double>(degree) + step) / 12.0);
            const auto note = stack(was, 4, 1.6);
            rack::MoodringControls controls;
            controls.mood = m;
            controls.key = 1;
            controls.flip = 1;
            const auto played = runMoodring(controls, note);
            const auto from = static_cast<size_t>(rate * .9), count = static_cast<size_t>(rate * .4);
            const auto left = magnitudeAt(played.out, from, count, was);
            const auto arrived = magnitudeAt(played.out, from, count, now);
            check(arrived > left * 4.0, names[m].toStdString() + " degree " + std::to_string(degree)
                                            + " did not move: " + std::to_string(left) + " -> "
                                            + std::to_string(arrived));
            ++tested;
        }
    }
    std::cout << "all " << names.size() << " moods move their " << tested << " degrees\n";
}

// ---- the thing that must not happen --------------------------------------------------------------------------

void theBeatDoesNotMove()
{
    // A click train with noise between the hits: no fundamental to find anywhere, so the card must leave it be.
    std::mt19937 random(7);
    std::uniform_real_distribution<float> spread(-.05f, .05f);
    Signal drums(static_cast<size_t>(rate * 3), 0.0f);
    for (auto& sample : drums)
        sample = spread(random);
    const auto every = static_cast<size_t>(rate * .25);
    for (size_t at = every; at < drums.size(); at += every)
        for (size_t i = 0; i < 200; ++i)
            drums[at + i] += static_cast<float>(.9 * std::exp(-static_cast<double>(i) / 60.0)
                                                * (i % 2 == 0 ? 1 : -1));

    rack::MoodringControls controls;
    controls.mood = 0;
    controls.key = 1;
    controls.flip = 1;
    const auto played = runMoodring(controls, drums);

    // Where each hit landed, in the input and in the output, allowing for the card's own latency.
    const auto peaks = [](const Signal& y, size_t offset)
    {
        std::vector<size_t> found;
        const auto step = static_cast<size_t>(rate * .005);
        for (size_t at = offset; at + step * 4 < y.size(); at += step)
        {
            const auto here = rmsOf(y, at, step);
            if (here > .08 && here > rmsOf(y, at - step, step) && here >= rmsOf(y, at + step, step))
                found.push_back(at);
        }
        return found;
    };
    const auto dryHits = peaks(drums, static_cast<size_t>(rate * .5));
    const auto wetHits = peaks(played.out, static_cast<size_t>(rate * .5) + rack::moodWindow);
    check(dryHits.size() >= 6, "The drum fixture did not produce hits to track");
    check(wetHits.size() >= dryHits.size() - 1, "MOODRING lost the hits: " + std::to_string(dryHits.size())
                                                    + " in, " + std::to_string(wetHits.size()) + " out");
    auto worst = 0.0;
    for (size_t i = 0; i < std::min(dryHits.size(), wetHits.size()); ++i)
    {
        const auto drift = (static_cast<double>(wetHits[i]) - static_cast<double>(dryHits[i])
                            - rack::moodWindow) / rate;
        worst = std::max(worst, std::abs(drift));
    }
    check(worst < .02, "MOODRING moved the beat by " + std::to_string(worst * 1000.0) + " ms");

    const auto dryLevel = rmsOf(drums, measureFrom, measureFor);
    const auto wetLevel = rmsOf(played.out, measureFrom + rack::moodWindow, measureFor);
    check(wetLevel > dryLevel * .7 && wetLevel < dryLevel * 1.4,
          "MOODRING changed the drums' level by " + std::to_string(wetLevel / dryLevel));
    std::cout << "drums: " << dryHits.size() << " hits, worst drift " << worst * 1000.0
              << " ms, level " << wetLevel / dryLevel << "\n";
}

void flipZeroAndMixZeroAreTheInput()
{
    const auto chord = tones({ c4, e4, g4 }, { .3, .3, .3 }, 2.0);
    rack::MoodringControls zeroMix;
    zeroMix.key = 1;
    zeroMix.flip = 1;
    zeroMix.mix = 0;
    const auto exact = runMoodring(zeroMix, chord);
    auto worst = 0.0f;
    for (size_t i = rack::moodWindow; i < chord.size(); ++i)
        worst = juce::jmax(worst, std::abs(exact.out[i] - chord[i - rack::moodWindow]));
    check(worst == 0.0f, "Mix 0 was not the aligned input: " + std::to_string(worst));

    // Flip 0 leaves every class where it is, so the frame goes back through the transform untouched: the only
    // difference from the input should be the window's own overlap-add error.
    rack::MoodringControls zeroFlip;
    zeroFlip.key = 1;
    zeroFlip.flip = 0;
    const auto through = runMoodring(zeroFlip, chord);
    auto gap = 0.0;
    const auto level = rmsOf(chord, measureFrom, measureFor);
    for (size_t i = measureFrom; i < measureFrom + measureFor; ++i)
        gap = std::max(gap, std::abs(static_cast<double>(through.out[i]) - chord[i - rack::moodWindow]));
    check(gap < level * .02, "Flip 0 did not come back as the input: " + std::to_string(gap / level));
    std::cout << "flip 0: round trip within " << gap / level * 100.0 << " % of the signal\n";
}

// ---- the parts that make it sound like a note and not like a spectrum --------------------------------------

void theHarmonicsTravelWithTheirNote()
{
    const auto note = stack(e4, 6, 3.0);
    rack::MoodringControls controls;
    controls.mood = 0;
    controls.key = 1;
    controls.flip = 1;
    controls.body = 1;
    const auto played = runMoodring(controls, note);
    for (int h = 1; h <= 3; ++h)
    {
        const auto stayed = magnitudeAt(played.out, measureFrom, measureFor, e4 * h);
        const auto arrived = magnitudeAt(played.out, measureFrom, measureFor, ef4 * h);
        check(arrived > stayed * 2.0, "Harmonic " + std::to_string(h) + " was left behind: "
                                          + std::to_string(stayed) + " at E, " + std::to_string(arrived) + " at Eb");
    }
    std::cout << "harmonics: all three travelled with the fundamental\n";
}

void bodyDecidesHowMuchOfTheTimbreTravels()
{
    const auto note = stack(e4, 6, 3.0);
    const auto third = [&](float body)
    {
        rack::MoodringControls controls;
        controls.mood = 0;
        controls.key = 1;
        controls.flip = 1;
        controls.body = body;
        const auto played = runMoodring(controls, note);
        return magnitudeAt(played.out, measureFrom, measureFor, ef4 * 3);
    };
    const auto hollow = third(0), full = third(1);
    check(full > hollow * 4.0, "Body did not change how much of the stack travelled: "
                                   + std::to_string(hollow) + " -> " + std::to_string(full));
    std::cout << "body: third harmonic " << hollow << " at 0 and " << full << " at 1\n";
}

void siftSplitsTheNotesFromTheRest()
{
    // A note under a bed of hiss ABOVE 7 kHz. The card only looks for peaks below 6 kHz, so that bed is
    // residual by definition and cannot be mistaken for something the card decided to move -- which is what
    // makes the measurement decisive rather than a question of where the probe happened to land.
    std::mt19937 random(3);
    std::uniform_real_distribution<float> spread(-1.0f, 1.0f);
    auto mixed = stack(e4, 4, 3.0);
    auto state = 0.0, low = 0.0;
    const auto pole = 1.0 - std::exp(-6.283185307179586 * 7000.0 / rate);
    for (auto& sample : mixed)
    {
        const auto source = static_cast<double>(spread(random)) * .5;
        low += (source - low) * pole;
        state = source - low;
        sample += static_cast<float>(state);
    }

    const auto measure = [&](float sift)
    {
        rack::MoodringControls controls;
        controls.mood = 0;
        controls.key = 1;
        controls.flip = 1;
        controls.sift = sift;
        const auto played = runMoodring(controls, mixed);
        const auto note = magnitudeAt(played.out, measureFrom, measureFor, ef4);
        auto bed = 0.0;
        for (const auto hz : { 7500.0, 8900.0, 10300.0, 11700.0, 13100.0, 14500.0 })
            bed += magnitudeAt(played.out, measureFrom, measureFor, hz);
        return std::pair<double, double> { note, bed / 6.0 };
    };
    const auto onlyBed = measure(0), both = measure(.5f), onlyNote = measure(1);
    check(onlyBed.first < both.first * .1, "Sift 0 kept the moved note: " + std::to_string(onlyBed.first)
                                               + " against " + std::to_string(both.first));
    check(onlyNote.second < both.second * .1, "Sift 1 kept the bed: " + std::to_string(onlyNote.second)
                                                  + " against " + std::to_string(both.second));
    check(both.first > 0 && both.second > 0, "Sift 0.5 lost one of the two");
    std::cout << "sift: note " << onlyBed.first << " / " << both.first << " / " << onlyNote.first
              << ", hiss " << onlyBed.second << " / " << both.second << " / " << onlyNote.second << "\n";
}

void autoKeyFindsTheRoot()
{
    // A C major triad with its scale over the top: unambiguous to anybody, so the detector has no excuse.
    auto music = tones({ c4, e4, g4 }, { .25, .25, .25 }, 4.0);
    const std::array<double, 7> scale { 0, 2, 4, 5, 7, 9, 11 };
    for (size_t step = 0; step < scale.size(); ++step)
    {
        const auto hz = c4 * 2.0 * std::exp2(scale[step] / 12.0);
        const auto from = static_cast<size_t>(rate * (.2 + .4 * static_cast<double>(step)));
        for (size_t i = 0; i < static_cast<size_t>(rate * .35) && from + i < music.size(); ++i)
            music[from + i] += static_cast<float>(.3 * std::sin(6.283185307179586 * hz * static_cast<double>(i) / rate));
    }
    rack::MoodringControls controls;
    controls.mood = 0;
    controls.key = 0;   // Auto
    controls.flip = 1;
    const auto played = runMoodring(controls, music);
    check(played.root == 0, "Auto key heard " + std::to_string(played.root) + " instead of C");
    std::cout << "auto key: found C\n";
}

void itSurvivesEverything()
{
    std::mt19937 random(11);
    std::uniform_real_distribution<float> spread(-20.0f, 20.0f);
    for (const auto sampleRate : { 44100.0, 48000.0, 96000.0 })
        for (int mood = 0; mood < rack::Moodring::moodNames().size(); mood += 3)
        {
            rack::MoodringControls controls;
            controls.mood = mood;
            controls.key = mood % 13;
            controls.flip = 1;
            controls.grip = 1;
            controls.body = 1;
            controls.sift = 1;
            controls.voices = rack::moodVoices;
            rack::Moodring card;
            card.prepare(sampleRate, controls);
            card.setPresent(true, true);
            card.beginBlock(controls, nullptr);
            for (int i = 0; i < static_cast<int>(sampleRate * 1.5); ++i)
            {
                const auto hostile = i % 3001 == 0 ? spread(random) * 3.0f : spread(random) * .02f;
                std::array<float, 2> frame { hostile, -hostile };
                card.process(frame, 2, 1.0f);
                check(std::isfinite(frame[0]) && std::abs(frame[0]) < 400.0f,
                      "MOODRING ran away on a hostile input: " + std::to_string(frame[0]));
            }
        }
}

void theCardsParametersExist()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    for (const auto* id : { "moodring_active", "moodring_flip", "moodring_grip", "moodring_body", "moodring_sift",
                            "moodring_mix", "moodring_mood", "moodring_key", "moodring_voices", "moodring_tap",
                            "moodring_feed", "moodring_dry_dot", "moodring_wet_dot" })
    {
        auto found = false;
        for (auto* item : owner->getParameters())
            if (const auto* with = dynamic_cast<juce::AudioProcessorParameterWithID*>(item); with != nullptr
                && with->paramID == id)
                found = true;
        check(found, std::string("MOODRING is missing the parameter ") + id);
    }
}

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
    // A C major seventh, plucked four times a bar so the card is heard working on something with a shape.
    Signal chord(static_cast<size_t>(rate * 4), 0.0f);
    const std::array<double, 4> voicing { c4 / 2, e4, g4, c4 * 2 * std::exp2(11.0 / 12.0) };
    const auto every = static_cast<size_t>(rate * .5);
    for (size_t at = 0; at + every < chord.size(); at += every)
        for (const auto hz : voicing)
            for (size_t i = 0; i < every; ++i)
            {
                const auto envelope = std::exp(-static_cast<double>(i) / rate * 3.0);
                chord[at + i] += static_cast<float>(.22 * envelope
                                                    * std::sin(6.283185307179586 * hz * static_cast<double>(i) / rate));
            }
    writeWav(into.getChildFile("moodring-dry.wav"), chord);
    juce::String manifest;
    manifest << "MOODRING audition set\nsource: C major seventh (C3 E4 G4 B5), plucked twice a second, 4 s\n"
             << "settings: Key C, Flip 100, Grip 50, Body 100, Sift 50, Mix 100\n";
    const auto names = rack::Moodring::moodNames();
    for (int m = 0; m < names.size(); ++m)
    {
        rack::MoodringControls controls;
        controls.mood = m;
        controls.key = 1;
        controls.flip = 1;
        const auto played = runMoodring(controls, chord);
        writeWav(into.getChildFile("moodring-" + names[m].toLowerCase() + ".wav"), played.out);
        manifest << names[m] << ": moodring-" << names[m].toLowerCase() << ".wav\n";
    }
    into.getChildFile("moodring-manifest.txt").replaceWithText(manifest);
    std::cout << "wrote the MOODRING audition set to " << into.getFullPathName() << "\n";
}
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juce;
    try
    {
        flipZeroAndMixZeroAreTheInput();
        theMajorThirdWalksDownAndNothingElseMoves();
        minorBecomesMajorAgain();
        theHarmonicsTravelWithTheirNote();
        bodyDecidesHowMuchOfTheTimbreTravels();
        siftSplitsTheNotesFromTheRest();
        theBeatDoesNotMove();
        autoKeyFindsTheRoot();
        everyMoodMovesWhatItClaims();
        itSurvivesEverything();
        theCardsParametersExist();
        if (argc >= 2)
            exportTheAuditionSet(juce::File(argv[1]));
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
    std::cout << "moodring tests OK\n";
    return 0;
}
