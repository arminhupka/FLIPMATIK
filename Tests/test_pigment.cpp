// Tests owned by the pigment work. A file of its own so two sessions can add tests at the same time without
// standing on each other in test_spectral.cpp.
#include <juce_audio_processors/juce_audio_processors.h>

#include "EffectNames.h"
#include "Pigment.h"
#include "Resonator.h"
#include "Vocoder.h"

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

// A tone at `hz`, replucked every `beat` seconds so the Material body is struck rather than poured through. The
// decay is slow enough that the follower still has a note to hear at the end of each beat.
Signal plucked(size_t count, double hz, double rate, double beat)
{
    Signal y(count);
    const auto period = static_cast<size_t>(rate * beat);
    for (size_t i = 0; i < count; ++i)
    {
        const auto since = static_cast<double>(i % period) / rate;
        const auto envelope = std::exp(-3.0 * since);
        y[i] = static_cast<float>(.5 * envelope * std::sin(6.283185307179586 * hz * static_cast<double>(i) / rate));
    }
    return y;
}

double strongestBetween(const Signal& x, size_t from, size_t count, double low, double high, double rate)
{
    double best = low, bestMagnitude = -1;
    for (double hz = low; hz <= high; hz += (high - low) / 600.0)
        if (const auto m = magnitudeAt(x, from, count, hz, rate); m > bestMagnitude)
        {
            bestMagnitude = m;
            best = hz;
        }
    return best;
}

double windowRms(const Signal& x, size_t from)
{
    double total = 0;
    for (size_t i = from; i < x.size(); ++i)
        total += static_cast<double>(x[i]) * static_cast<double>(x[i]);
    return std::sqrt(total / static_cast<double>(x.size() - from));
}

// Runs a Pigment through a signal and gives back the left channel.
Signal runPigment(rack::PigmentControls controls, const rack::PigmentDna& dna, const Signal& x, double rate)
{
    rack::PigmentDnaExchange exchange;
    exchange.store(dna);
    rack::Pigment card;
    card.prepare(rate, controls);
    card.beginBlock(controls, exchange, nullptr);
    Signal y(x.size());
    for (size_t i = 0; i < x.size(); ++i)
    {
        if (i % 240 == 0)
            card.beginBlock(controls, exchange, nullptr);
        std::array<float, 2> frame { x[i], x[i] };
        card.process(frame, 2, 1.0f);
        y[i] = frame[0];
    }
    return y;
}

// The pitch follower is the whole of Pigment's answer to "it always plays the same note", so it is tested on its
// own: a note in, that note out, and nothing claimed about a signal that has no note in it.
void followerHearsTheNote()
{
    constexpr double rate = 48000;
    for (const double hz : { 82.4, 146.8, 220.0, 440.0 })
    {
        rack::PitchFollower follower;
        follower.prepare(rate);
        for (size_t i = 0; i < 24000; ++i)
            follower.push(static_cast<float>(.4 * std::sin(6.283185307179586 * hz * static_cast<double>(i) / rate)
                                             + .2 * std::sin(12.56637061435917 * hz * static_cast<double>(i) / rate)));
        const auto heard = follower.pitch();
        std::cout << "  follower: " << hz << " Hz heard as " << heard << " (sure " << follower.confidence() << ")\n";
        check(follower.confidence() > .7f, "The follower was not sure of a plain note at " + std::to_string(hz));
        check(std::abs(std::log2(heard / static_cast<float>(hz))) < .03f,
              "The follower heard " + std::to_string(heard) + " for a note at " + std::to_string(hz));
    }
    // Noise has no note. The follower must say so rather than pick one, because the body falls back to the
    // picture's own ladder when it does -- which is the right answer for a drum.
    rack::PitchFollower follower;
    follower.prepare(rate);
    const auto hiss = noise(48000, .4f, 7);
    for (const auto sample : hiss)
        follower.push(sample);
    std::cout << "  follower: noise is sure " << follower.confidence() << "\n";
    check(follower.confidence() < .55f, "The follower found a note in white noise: sure "
                                            + std::to_string(follower.confidence()));
    // And silence lets go rather than holding the last note for ever.
    rack::PitchFollower quiet;
    quiet.prepare(rate);
    for (size_t i = 0; i < 24000; ++i)
        quiet.push(static_cast<float>(.4 * std::sin(6.283185307179586 * 220.0 * static_cast<double>(i) / rate)));
    check(quiet.confidence() > .7f, "The follower lost a note it had already heard");
    for (size_t i = 0; i < 24000; ++i)
        quiet.push(0.0f);
    check(quiet.confidence() < .1f, "The follower kept a note through silence: sure "
                                        + std::to_string(quiet.confidence()));
}

// Material plays the melody, not one note of its own.
//
// The body was a ladder of fixed frequencies, 60 Hz to 12 kHz in even geometric steps, with hue allowed to detune
// a mode by a sixth of an octave. Whatever went in, the same notes came out: the card had no melody in it. Tuned
// to the note playing, the modes are its harmonics -- the picture still decides which of them ring, how long for
// and how rough -- so the body sings what is played and the photograph is its timbre.
//
// Struck rather than poured through (Excite full), so what is measured is the body itself and not the input
// leaking past it.
void materialSingsTheMelody()
{
    constexpr double rate = 48000;
    const auto dna = rack::PigmentDna::neutral();
    auto controls = rack::PigmentControls {};
    controls.engine = 1;
    controls.excite = 1;
    controls.mix = 1;
    controls.resonance = .78f;   // a ring long enough to measure after the strike's own click has passed
    controls.scanAmount = 0;   // the whole body rings, so no mode is windowed out of the measurement
    controls.depth = 0;        // a flat body: every mode equal, so only the tuning is under test
    controls.texture = 0;
    constexpr double beat = .4;
    for (const double hz : { 165.0, 247.0 })
    {
        const auto x = plucked(static_cast<size_t>(rate * 1.6), hz, rate, beat);
        controls.track = 1;
        const auto following = runPigment(controls, dna, x, rate);
        controls.track = 0;
        const auto ladder = runPigment(controls, dna, x, rate);
        // The last beat's ring, from forty milliseconds after it was struck: the strike is a short broadband
        // click repeated every beat, so measuring across one would put the same click floor in both runs and hide
        // the difference between them.
        const auto from = static_cast<size_t>(rate * (3.0 * beat + .04));
        const auto count = static_cast<size_t>(rate * (beat - .06));

        // Tuned to the note, the body's lowest strong partial IS the note.
        const auto sung = strongestBetween(following, from, count, hz * .6, hz * 1.5, rate);
        std::cout << "  material: " << hz << " Hz sung as " << sung << "\n";
        check(std::abs(std::log2(sung / hz)) < .04,
              "The body sang " + std::to_string(sung) + " for a note at " + std::to_string(hz));

        // And its partials are that note's harmonics. A geometric ladder of ratio 1.254 cannot be harmonic: its
        // modes fall wherever the ratio puts them, so twice and three times its own lowest partial land between
        // modes as often as on them. So each body is asked how much louder it is ON its own fundamental's
        // harmonics than exactly half way BETWEEN them -- a number that is large for anything harmonic and near
        // one for anything that is not, and that needs no tolerance window to be read.
        const auto harmonicity = [&](const Signal& y)
        {
            const auto fundamental = strongestBetween(y, from, count, hz * .6, hz * 1.5, rate);
            double on = 0, off = 0;
            for (int n = 2; n <= 4; ++n)
            {
                on += magnitudeAt(y, from, count, fundamental * n, rate);
                off += magnitudeAt(y, from, count, fundamental * (static_cast<double>(n) + .5), rate);
            }
            return on / juce::jmax(1.0e-9, off);
        };
        const auto tuned = harmonicity(following), fixed = harmonicity(ladder);
        std::cout << "  material: on its harmonics against between them, " << tuned << " tuned and " << fixed
                  << " on the ladder\n";
        check(tuned > 5.0 && tuned > fixed * 3.0,
              "The body tuned to the note was not harmonic: " + std::to_string(tuned)
                  + " against the fixed ladder's " + std::to_string(fixed));
    }
}

// The Colour engine does something.
//
// Its twelve bands are shaped by the photograph's hue histogram, red lowest and violet highest, and its level was
// held by `profileSum` -- a number that was declared, read, and never once written. The divisor stood at twelve
// whatever the picture, so a photograph whose colour sits in one or two bands came out an order of magnitude
// quieter than a flat one, and the engine sounded like nothing was happening. On top of that a hue histogram is
// scaled so its loudest bin is 1, and most photographs spread their colour across most of the twelve bins, so the
// profile was nearly flat and the bank nearly a straight wire.
void colourEngineHasTeeth()
{
    constexpr double rate = 48000;
    auto controls = rack::PigmentControls {};
    controls.engine = 0;
    controls.depth = 1;
    controls.scanAmount = 0;
    controls.focus = .5f;
    controls.mix = 1;
    controls.resonance = .5f;
    auto oneBand = [](int bin)
    {
        auto dna = rack::PigmentDna::neutral();
        dna.hue.fill(.04f);
        dna.hue[static_cast<size_t>(bin)] = 1.0f;
        // A DNA standing in for a photograph has to say it is one. With no picture the Colour engine no longer
        // reads the hue histogram at all -- a flat histogram is a flat bank, which is the whole reason the card
        // sounded dead -- so a DNA that forgets this flag is auditioning the no-photo path, not the picture.
        dna.loaded = true;
        return dna;
    };
    const auto hiss = noise(static_cast<size_t>(rate), .3f, 31);
    const auto red = runPigment(controls, oneBand(0), hiss, rate);
    const auto violet = runPigment(controls, oneBand(rack::pigmentBands - 1), hiss, rate);
    const auto from = hiss.size() / 2, count = hiss.size() / 2 - 1;
    const auto low = rack::Pigment::centreHertz(0), high = rack::Pigment::centreHertz(rack::pigmentBands - 1);
    const auto redLow = magnitudeAt(red, from, count, low, rate), redHigh = magnitudeAt(red, from, count, high, rate);
    const auto violetLow = magnitudeAt(violet, from, count, low, rate),
               violetHigh = magnitudeAt(violet, from, count, high, rate);
    std::cout << "  colour: a red picture is " << redLow << " low and " << redHigh << " high; a violet one is "
              << violetLow << " low and " << violetHigh << " high\n";
    check(redLow > redHigh * 8.0, "A red photograph did not ring low: " + std::to_string(redLow) + " against "
                                      + std::to_string(redHigh));
    check(violetHigh > violetLow * 8.0, "A violet photograph did not ring high: " + std::to_string(violetHigh)
                                            + " against " + std::to_string(violetLow));

    // And the card holds the level it was given, whatever the picture is.
    //
    // This is what "colour mode does nothing" actually was, and it was a dimensional error. The bank's output was
    // divided by the ARITHMETIC SUM of the band profile, but the twelve bands sit 0.64 octaves apart and are about
    // a fifth of an octave wide, so their outputs share almost no content: it is their POWER that adds, not their
    // amplitude, and the divisor has to be the profile's root-mean-square. Dividing by the sum over-corrected by
    // up to sqrt(12) -- 11 dB -- and did so in proportion to how many bands the picture named, so a photograph
    // whose colour sits in one band came out about right while a broad or flat one came out buried. Measured on a
    // musical loop before the fix, a flat picture was 19 dB below its own input. A card that quiet is not an
    // effect, it is a volume drop, and switching it on sounds exactly like nothing happening.
    auto flatPicture = rack::PigmentDna::neutral();
    flatPicture.loaded = true;
    const auto dry = windowRms(hiss, hiss.size() / 2);
    const auto held = [&](const char* what, const rack::PigmentDna& dna)
    {
        const auto out = windowRms(runPigment(controls, dna, hiss, rate), hiss.size() / 2);
        const auto db = 20.0 * std::log10(std::max(1.0e-9, out) / std::max(1.0e-9, dry));
        std::cout << "  colour: with " << what << " the card is " << db << " dB against its input\n";
        check(std::abs(db) < 4.0, std::string("The Colour engine did not hold its level with ") + what + ": "
                                      + std::to_string(db) + " dB");
    };
    held("a flat photograph", flatPicture);
    held("a red photograph", oneBand(0));
    held("no photograph at all", rack::PigmentDna::neutral());

    // With no photograph there is nothing to shape the bank with: `neutral()` fills all twelve hue bins with 1, and
    // a flat profile through a bank whose level is held is very nearly a straight wire. So until a picture arrives
    // the scan is the picture -- Depth drives a narrow travelling beam -- and the card is the sweeping resonant
    // bank it always claimed to be rather than a card that waits to be fed before it does anything.
    const auto unevenness = [&](const rack::PigmentDna& dna, float depth)
    {
        auto c = controls;
        c.depth = depth;
        const auto out = runPigment(c, dna, hiss, rate);
        auto quietest = 1.0e9, loudest = 0.0;
        for (int k = 0; k < rack::pigmentBands; ++k)
        {
            const auto hertz = rack::Pigment::centreHertz(k);
            const auto share = magnitudeAt(out, from, count, hertz, rate)
                             / std::max(1.0e-9, magnitudeAt(hiss, from, count, hertz, rate));
            quietest = std::min(quietest, share);
            loudest = std::max(loudest, share);
        }
        return 20.0 * std::log10(std::max(1.0e-9, loudest) / std::max(1.0e-9, quietest));
    };
    const auto shaped = unevenness(rack::PigmentDna::neutral(), 1.0f);
    const auto off = unevenness(rack::PigmentDna::neutral(), 0.0f);
    std::cout << "  colour: with no photograph Depth shapes " << shaped << " dB, against " << off
              << " dB with Depth off\n";
    check(shaped > 8.0 && shaped > off + 5.0,
          "With no photograph the Colour engine's Depth did not shape anything: " + std::to_string(shaped)
              + " dB against " + std::to_string(off) + " dB");
}

// Neither engine may leave anything but a finite number behind, whatever it is fed.
void pigmentStaysFinite()
{
    constexpr double rate = 48000;
    auto dna = rack::PigmentDna::neutral();
    dna.hue.fill(1.0f);
    for (int engine = 0; engine < 2; ++engine)
    {
        auto controls = rack::PigmentControls {};
        controls.engine = engine;
        controls.depth = 1;
        controls.drive = 1;
        controls.resonance = 1;
        controls.mix = 1;
        controls.excite = 1;
        controls.texture = 1;
        controls.track = 1;
        auto loud = noise(static_cast<size_t>(rate), 4.0f, 5);
        for (size_t i = 0; i < loud.size(); i += 4800)
            loud[i] = 30.0f;
        const auto y = runPigment(controls, dna, loud, rate);
        for (const auto sample : y)
            check(std::isfinite(sample) && std::abs(sample) < 40.0f,
                  "Pigment engine " + std::to_string(engine) + " left " + std::to_string(sample) + " behind");
    }
}
}

int main(int, char**)
{
    juce::ScopedJuceInitialiser_GUI juce;
    try
    {
        followerHearsTheNote();
        materialSingsTheMelody();
        colourEngineHasTeeth();
        pigmentStaysFinite();
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
    std::cout << "pigment tests OK\n";
    return 0;
}
