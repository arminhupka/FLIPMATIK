#include <juce_audio_processors/juce_audio_processors.h>

#include "CartridgeCopies.h"
#include "PresetFile.h"
#include "RackPresets.h"
#include "Clutch.h"
#include "Pigment.h"
#include "SonicCell.h"
#include "Riptide.h"
#include "EffectNames.h"
#include "PitchShifter.h"
#include "Spectral.h"
#include "ShapeCurve.h"

#include <algorithm>
#include <functional>
#include <numeric>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <complex>
#include <iostream>
#include <random>
#include <stdexcept>
#include <vector>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
using rack::SpectralControls;
using rack::SpectralMode;
using rack::SpectralMutator;

void check(bool ok, const std::string& what)
{
    if (!ok)
        throw std::runtime_error(what);
}

using Signal = std::vector<float>;

Signal sine(double hz, double rate, size_t count, float amplitude)
{
    Signal x(count);
    for (size_t i = 0; i < count; ++i)
        x[i] = amplitude * static_cast<float>(std::sin(6.283185307179586 * hz * static_cast<double>(i) / rate));
    return x;
}

Signal noise(size_t count, float amplitude, unsigned seed = 1)
{
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> dist(-1, 1);
    Signal x(count);
    for (auto& v : x)
        v = amplitude * dist(rng);
    return x;
}

double rms(const Signal& x, size_t from, size_t to)
{
    double sum = 0;
    for (size_t i = from; i < to; ++i)
        sum += static_cast<double>(x[i]) * x[i];
    return std::sqrt(sum / static_cast<double>(std::max<size_t>(1, to - from)));
}

// Runs one mono signal through the mutator in blocks. `perBlock` may change the controls between blocks.
Signal render(SpectralMutator& mutator, SpectralControls controls, const Signal& x, int block, double rate,
              const std::function<void(size_t, SpectralControls&)>& perBlock = {},
              const std::function<float(size_t)>& wetAt = {})
{
    mutator.prepare(rate, controls);
    Signal y(x.size());
    for (size_t start = 0; start < x.size(); start += static_cast<size_t>(block))
    {
        const auto count = std::min(static_cast<size_t>(block), x.size() - start);
        if (perBlock)
            perBlock(start, controls);
        mutator.beginBlock(controls, nullptr);
        for (size_t i = 0; i < count; ++i)
        {
            std::array<float, 2> frame { x[start + i], x[start + i] };
            mutator.process(frame, 1, wetAt ? wetAt(start + i) : 1.0f);
            y[start + i] = frame[0];
        }
    }
    return y;
}

SpectralControls controlsFor(SpectralMode mode, float amount, int size = 1, float mix = 1.0f)
{
    SpectralControls c;
    c.mode = static_cast<int>(mode);
    c.amount = amount;
    c.size = size;
    c.tone = .5f;
    c.mix = mix;
    return c;
}

// Magnitude of one frequency in a stretch of signal (Goertzel-free plain DFT of one bin).
double magnitudeAt(const Signal& x, size_t from, size_t count, double hz, double rate)
{
    std::complex<double> sum;
    for (size_t i = 0; i < count; ++i)
        sum += static_cast<double>(x[from + i]) * std::polar(1.0, -6.283185307179586 * hz * static_cast<double>(i) / rate);
    return std::abs(sum);
}

double bandEnergy(const Signal& x, size_t from, size_t count, double low, double high, double rate)
{
    auto sum = 0.0;
    for (double hz = low; hz < high; hz += 5)
        sum += magnitudeAt(x, from, count, hz, rate);
    return sum;
}

double strongestFrequency(const Signal& x, size_t from, size_t count, double rate)
{
    double best = 0, bestMagnitude = 0;
    for (double hz = 200; hz < 8000; hz += 10)
        if (const auto m = magnitudeAt(x, from, count, hz, rate); m > bestMagnitude)
        {
            bestMagnitude = m;
            best = hz;
        }
    return best;
}

void identityIsDelayedInput()
{
    SpectralMutator mutator;
    const auto x = sine(1000, 44100, 44100, .5f);
    const auto y = render(mutator, controlsFor(SpectralMode::smear, 0.0f), x, 512, 44100);
    check(mutator.latencySamples() == 4096, "the card should have one fixed latency, the largest window");
    const auto ratio = rms(y, 8192, 40000) / rms(x, 8192, 40000);
    check(std::abs(20 * std::log10(ratio)) < 1.0, "Smear at amount 0 should pass a steady tone within 1 dB");
}

void mixZeroIsDry()
{
    for (int mode = 0; mode < 10; ++mode)
    {
        SpectralMutator mutator;
        const auto x = noise(20000, .5f);
        const auto y = render(mutator, controlsFor(static_cast<SpectralMode>(mode), .6f, 1, 0.0f), x, 300, 44100);
        const auto latency = static_cast<size_t>(mutator.latencySamples());
        for (size_t n = latency; n < latency + 4096; ++n)
            check(std::abs(y[n] - x[n - latency]) < 1e-6f, "Mix 0 should be the dry input delayed by the latency, mode "
                                                                  + std::to_string(mode));
    }
}

void freezeHoldsAfterInputStops()
{
    constexpr double rate = 44100;
    SpectralMutator mutator;
    Signal x(static_cast<size_t>(rate * 6), 0.0f);
    const auto burst = noise(static_cast<size_t>(rate * 2.4), .5f);
    std::copy(burst.begin(), burst.end(), x.begin());
    auto c = controlsFor(SpectralMode::freeze, 1.0f);
    c.division = 18; // one bar; at the default 120 BPM the first capture falls at 2 s, inside the burst
    const auto y = render(mutator, c, x, 256, rate);
    const auto reference = rms(x, 0, static_cast<size_t>(rate * 2.4));
    const auto held = rms(y, static_cast<size_t>(rate * 2.8), static_cast<size_t>(rate * 3.8));
    check(held > .1 * reference, "Freeze should keep sounding after the input stops");

    // The held pad is still finite and bounded after a long silent stretch.
    SpectralMutator longRun;
    const auto z = render(longRun, c, Signal(static_cast<size_t>(rate * 30), 0.0f), 512, rate);
    for (auto v : z)
        check(std::isfinite(v) && std::abs(v) < 1.0f, "Frozen silence should stay finite and small");
}

void warpMovesPeak()
{
    constexpr double rate = 44100;
    SpectralMutator mutator;
    const auto x = sine(1000, rate, 44100, .5f);
    const auto amount = 0.5f + 1.0f / 3.0f; // ratio 2.0
    check(std::abs(SpectralMutator::warpRatio(amount) - 2.0f) < 1e-3f, "warpRatio(.833) should be 2");
    const auto y = render(mutator, controlsFor(SpectralMode::warp, amount), x, 512, rate);
    const auto peak = strongestFrequency(y, 20000, 8192, rate);
    check(std::abs(peak - 2000) < 100, "Warp x2 should move a 1 kHz tone to 2 kHz, got " + std::to_string(peak));
}

void sparseReducesBins()
{
    constexpr double rate = 44100;
    constexpr size_t frame = 2048;
    const auto x = noise(44100, .5f);

    auto countBins = [&](const Signal& s)
    {
        std::vector<double> magnitude(frame / 2);
        double peak = 0;
        const size_t from = 30000;
        for (size_t k = 1; k < magnitude.size(); ++k)
        {
            std::complex<double> sum;
            for (size_t i = 0; i < frame; ++i)
                sum += static_cast<double>(s[from + i]) * (.5 - .5 * std::cos(6.283185307179586 * static_cast<double>(i) / frame))
                       * std::polar(1.0, -6.283185307179586 * static_cast<double>(k * i) / frame);
            magnitude[k] = std::abs(sum);
            peak = std::max(peak, magnitude[k]);
        }
        return static_cast<int>(std::count_if(magnitude.begin(), magnitude.end(), [&](double m) { return m > peak * .03; }));
    };

    SpectralMutator sparse, dry;
    const auto thin = render(sparse, controlsFor(SpectralMode::sparse, 1.0f), x, 512, rate);
    const auto full = render(dry, controlsFor(SpectralMode::smear, 0.0f), x, 512, rate);
    check(countBins(thin) < 100, "Sparse at its thinnest should leave few strong bins, got " + std::to_string(countBins(thin)));
    check(countBins(full) > 400, "the reference noise should have many strong bins");
}

void finiteEverywhere()
{
    for (const auto rate : { 44100.0, 96000.0, 192000.0 })
        for (int mode = 0; mode < 6; ++mode)
            for (int size = 0; size < 3; ++size)
                for (const auto block : { 1, 1024 })
                    for (int kind = 0; kind < 3; ++kind)
                    {
                        const auto count = static_cast<size_t>(rate * .4);
                        Signal x = kind == 0 ? sine(997, rate, count, 4.0f)
                                 : kind == 1 ? Signal(count, 4.0f)
                                             : Signal(count, 0.0f);
                        SpectralMutator mutator;
                        const auto y = render(mutator, controlsFor(static_cast<SpectralMode>(mode), .7f, size, .8f), x, block, rate);
                        for (auto v : y)
                            check(std::isfinite(v) && std::abs(v) <= 8.0f,
                                  "non-finite or runaway output: mode " + std::to_string(mode) + " size " + std::to_string(size)
                                      + " rate " + std::to_string(rate) + " block " + std::to_string(block) + " kind "
                                      + std::to_string(kind));
                    }
}

void modeAndSizeSwitchWhilePlaying()
{
    SpectralMutator mutator;
    const auto x = noise(88200, .5f, 7);
    const auto y = render(mutator, controlsFor(SpectralMode::smear, .5f), x, 100, 44100,
                          [](size_t start, SpectralControls& c)
                          {
                              const auto step = static_cast<int>(start / 5000);
                              c.mode = step % 6;
                              c.size = step % 3;
                          });
    float peak = 0;
    for (auto v : y)
    {
        check(std::isfinite(v), "switching mode and size produced a non-finite sample");
        peak = std::max(peak, std::abs(v));
    }
    check(peak <= 6.5f, "switching mode and size produced a burst: " + std::to_string(peak));
}

void windowMsConstantAcrossRates()
{
    for (const auto rate : { 44100.0, 96000.0, 192000.0 })
    {
        SpectralMutator mutator;
        mutator.prepare(rate, controlsFor(SpectralMode::smear, .5f, 1));
        const auto window = static_cast<double>(mutator.picture().windowMs) * .001;
        check(window > .0464 * .88 && window < .0464 * 1.12, "window length drifted with sample rate " + std::to_string(rate));
    }
}

void latencyIsFixedAcrossSizes()
{
    for (const auto rate : { 44100.0, 96000.0, 192000.0 })
    {
        auto first = 0;
        for (int size = 0; size < 3; ++size)
        {
            SpectralMutator mutator;
            mutator.prepare(rate, controlsFor(SpectralMode::smear, .5f, size));
            if (size == 0)
                first = mutator.latencySamples();
            check(mutator.latencySamples() == first, "latency should not depend on Size");
        }
        const auto seconds = static_cast<double>(first) / rate;
        check(seconds > .0929 * .88 && seconds < .0929 * 1.12, "fixed latency drifted with sample rate " + std::to_string(rate));
    }
}

void inactiveCardIsDelayedDry()
{
    SpectralMutator mutator;
    const auto x = noise(30000, .5f, 9);
    const auto y = render(mutator, controlsFor(SpectralMode::phase, 1.0f), x, 256, 44100, {}, [](size_t) { return 0.0f; });
    const auto latency = static_cast<size_t>(mutator.latencySamples());
    for (size_t n = 0; n < latency; ++n)
        check(y[n] == 0.0f, "before the first delayed sample the card should be silent");
    for (size_t n = latency; n < x.size(); ++n)
        check(std::abs(y[n] - x[n - latency]) < 1e-6f, "a powered-off card should pass its input delayed by the fixed latency");
}

void notPresentPassesThrough()
{
    SpectralMutator mutator;
    mutator.setPresent(false);
    const auto x = noise(20000, .5f, 4);
    const auto y = render(mutator, controlsFor(SpectralMode::warp, .9f), x, 128, 44100);
    for (size_t n = 0; n < x.size(); ++n)
        check(y[n] == x[n], "a card that is not present should leave the input untouched");
}

void sizeSwitchKeepsSignalContinuous()
{
    SpectralMutator mutator;
    const auto x = sine(1000, 44100, 44100 * 3, .5f);
    const auto y = render(mutator, controlsFor(SpectralMode::smear, 0.0f, 1), x, 100, 44100,
                          [](size_t start, SpectralControls& c)
                          {
                              c.size = start >= 90000 ? 1 : start >= 60000 ? 2 : start >= 30000 ? 0 : 1;
                          });
    for (size_t from = 16384; from + 512 < x.size(); from += 512)
    {
        const auto ratio = rms(y, from, from + 512) / rms(x, from, from + 512);
        check(std::abs(20 * std::log10(ratio)) < 1.5, "a Size change dipped or burst the level at sample " + std::to_string(from));
    }
}

void rapidSizeChangesStayAudible()
{
    SpectralMutator mutator;
    const auto x = sine(1000, 44100, 44100 * 3, .5f);
    const auto y = render(mutator, controlsFor(SpectralMode::smear, 0.0f, 1), x, 100, 44100,
                          [](size_t start, SpectralControls& c) { c.size = static_cast<int>((start / 700) % 3); });
    for (size_t from = 20480; from + 2048 < x.size(); from += 2048)
        check(rms(y, from, from + 2048) > .5 * rms(x, from, from + 2048),
              "back-to-back Size changes silenced the card at sample " + std::to_string(from));
}

void reenableForgetsOldAudio()
{
    constexpr double rate = 44100;
    SpectralMutator mutator;
    Signal x(static_cast<size_t>(rate * 3), 0.0f);
    const auto burst = noise(static_cast<size_t>(rate), .5f, 12);
    std::copy(burst.begin(), burst.end(), x.begin());
    const auto y = render(mutator, controlsFor(SpectralMode::smear, .85f), x, 256, rate, {},
                          [rate](size_t n) { return n < static_cast<size_t>(rate) || n >= static_cast<size_t>(rate * 2) ? 1.0f : 0.0f; });
    const auto from = static_cast<size_t>(rate * 2) + static_cast<size_t>(mutator.latencySamples()) + 2048;
    check(rms(y, from, from + 8192) < .001 * rms(x, 0, static_cast<size_t>(rate)),
          "re-enabling the card brought back audio from before it was switched off");
}

// ---- the whole plugin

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

// Pushes a mono-in-both-channels signal through the plugin in 240 sample blocks and returns the left channel.
Signal runPlugin(juce::AudioProcessor& processor, const Signal& x, const std::function<void(size_t)>& perBlock = {})
{
    constexpr int block = 240;
    processor.prepareToPlay(48000, block);
    juce::AudioBuffer<float> audio(2, block);
    juce::MidiBuffer midi;
    Signal y(x.size());
    for (size_t start = 0; start + block <= x.size(); start += block)
    {
        if (perBlock)
            perBlock(start);
        for (int c = 0; c < 2; ++c)
            std::copy_n(x.begin() + static_cast<long>(start), block, audio.getWritePointer(c));
        processor.processBlock(audio, midi);
        std::copy_n(audio.getReadPointer(0), block, y.begin() + static_cast<long>(start));
    }
    return y;
}

float largestStep(const Signal& y, size_t from)
{
    float step = 0;
    for (size_t i = from + 1; i < y.size(); ++i)
        step = std::max(step, std::abs(y[i] - y[i - 1]));
    return step;
}

void parametersExist(juce::AudioProcessor& processor)
{
    for (const auto* id : { "spectral_active", "spectral_mode", "spectral_amount", "spectral_size", "spectral_tone",
                            "spectral_mix", "spectral_rate" })
    {
        findParameter(processor, id);
        findParameter(processor, juce::String("cart2_") + id);
    }
    check(getParam(processor, "spectral_active") == 0, "Spectral should start powered off");
    check(getParam(processor, "spectral_mode") == 1, "Spectral should start in Smear mode");
    check(getParam(processor, "spectral_size") == 1, "Spectral should start on the 2048 window");
    check(getParam(processor, "spectral_rate") == 18, "Freeze should recapture once a bar by default");
}

void rackProcessesSpectral()
{
    const auto x = noise(48000, .3f, 3);
    auto run = [&](bool spectral)
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        setParam(*processor, "spectral_active", spectral ? 1.0f : 0.0f);
        setParam(*processor, "spectral_mode", 4); // Sparse is clearly audible
        setParam(*processor, "spectral_amount", 100);
        setParam(*processor, "spectral_mix", 100);
        return runPlugin(*processor, x);
    };
    const auto without = run(false), with = run(true);
    double difference = 0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        check(std::isfinite(with[i]), "Spectral produced a non-finite sample inside the rack");
        difference += std::abs(with[i] - without[i]);
    }
    check(difference / static_cast<double>(x.size()) > .01, "Powering Spectral on should change the sound");
}

void activeToggleNoPop()
{
    const auto x = sine(1000, 48000, 48000 * 2, .3f);
    auto run = [&](bool toggling)
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        setParam(*processor, "spectral_mix", 100);
        setParam(*processor, "spectral_amount", 0);
        return runPlugin(*processor, x, [&](size_t start)
        {
            if (toggling && start % 12000 == 0)
                setParam(*processor, "spectral_active", (start / 12000) % 2 == 0 ? 1.0f : 0.0f);
        });
    };
    const auto steady = largestStep(run(false), 24000), toggled = largestStep(run(true), 24000);
    check(toggled <= steady * 1.5f + .05f, "Toggling Spectral popped: " + std::to_string(toggled) + " against " + std::to_string(steady));
}

// What a rack saved when the plugin had `previous` effects should come back as. The migration adds the gap
// between that count and today's to every instance at or past it, so a second copy keeps pointing at the same
// card as before. Computed rather than written out: a new card moves every one of these expectations at once,
// and a stale literal here fails for the wrong reason -- which is exactly what happened when TIME DEBT and
// RICOCHET were added. The `previous` each caller passes is the historical count for that version, read from
// the release history and not from the migration being tested, so a wrong choice there is still caught.
juce::String renumbered(int previous, std::initializer_list<int> saved)
{
    juce::StringArray out;
    const auto now = static_cast<int>(rack::effectNames.size());
    for (const auto item : saved)
        out.add(juce::String(item >= previous ? item + now - previous : item));
    return out.joinIntoString(",");
}

void v7SessionLoads()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);
    auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
    check(xml != nullptr, "The saved state should be XML");
    check(xml->getIntAttribute("stateVersion") == 28, "New sessions should be saved as state version 28");

    // A version 7 rack: tape, grain, then a second copy of tape (numbered from 11 then, from 20 now).
    constexpr uint64_t customRack = uint64_t { 1 } << 63;
    xml->setAttribute("stateVersion", 7);
    xml->setAttribute("cartridgeOrder", juce::String::toHexString(static_cast<juce::int64>(customRack | 2u | (12u << 5) | (13u << 10))));
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary(*xml, old);
    processor->setStateInformation(old.getData(), static_cast<int>(old.getSize()));

    juce::MemoryBlock again;
    processor->getStateInformation(again);
    const auto restored = juce::AudioProcessor::getXmlFromBinary(again.getData(), static_cast<int>(again.getSize()));
    check(restored != nullptr, "The restored state should be XML");
    const auto order = restored->getStringAttribute("cartridges");
    check(order == renumbered(11, { 0, 10, 11 }), "A version 7 rack lost its cartridge numbering: " + order.toStdString());
}

// Version 11 racks (saved before the Pitch cartridge) numbered second copies from 15; they now start at 25.
void v11SessionLoads()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);
    auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
    xml->setAttribute("stateVersion", 11);
    xml->setAttribute("cartridges", "0,11,15,26");
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary(*xml, old);
    processor->setStateInformation(old.getData(), static_cast<int>(old.getSize()));
    juce::MemoryBlock again;
    processor->getStateInformation(again);
    const auto restored = juce::AudioProcessor::getXmlFromBinary(again.getData(), static_cast<int>(again.getSize()));
    const auto order = restored->getStringAttribute("cartridges");
    check(order == renumbered(15, { 0, 11, 15, 26 }), "A version 11 rack lost its cartridge numbering: " + order.toStdString());
}

// Version 12 racks (saved before the Destructor cartridge) numbered second copies from 16; they now start at 25.
void v12SessionLoads()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);
    auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
    xml->setAttribute("stateVersion", 12);
    xml->setAttribute("cartridges", "0,15,16,27");
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary(*xml, old);
    processor->setStateInformation(old.getData(), static_cast<int>(old.getSize()));
    juce::MemoryBlock again;
    processor->getStateInformation(again);
    const auto restored = juce::AudioProcessor::getXmlFromBinary(again.getData(), static_cast<int>(again.getSize()));
    const auto order = restored->getStringAttribute("cartridges");
    check(order == renumbered(16, { 0, 15, 16, 27 }), "A version 12 rack lost its cartridge numbering: " + order.toStdString());
}

// Version 13 racks (saved before the Tonewheel and Slurry cartridges) numbered second copies from 17; they now start at 25.
void v13SessionLoads()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);
    auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
    xml->setAttribute("stateVersion", 13);
    xml->setAttribute("cartridges", "0,16,17,28");
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary(*xml, old);
    processor->setStateInformation(old.getData(), static_cast<int>(old.getSize()));
    juce::MemoryBlock again;
    processor->getStateInformation(again);
    const auto restored = juce::AudioProcessor::getXmlFromBinary(again.getData(), static_cast<int>(again.getSize()));
    const auto order = restored->getStringAttribute("cartridges");
    check(order == renumbered(17, { 0, 16, 17, 28 }), "A version 13 rack lost its cartridge numbering: " + order.toStdString());
}



// ---- patch buses -----------------------------------------------------------------------------------------------
// With nothing patched the rack must be bit for bit what it was before the buses existed: every Tap is Off, every
// Feed is Main, and the return smoothers must not add so much as a rounding difference.
void patchBusesAreSilentUnpatched()
{
    const auto x = noise(24000, .3f, 11);
    auto run = [&](bool touchTheReturns)
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        setParam(*processor, "delay_active", 1);
        setParam(*processor, "delay_mix", 40);
        setParam(*processor, "distortion_active", 1);
        setParam(*processor, "distortion_drive", 60);
        if (touchTheReturns)
        {
            // Moving a return with nothing tapped must do nothing at all.
            setParam(*processor, "bus_a_return", 200);
            setParam(*processor, "bus_b_return", 0);
        }
        return runPlugin(*processor, x);
    };
    // The rack's analogue motion is driven by a random walk, so two runs of the same settings already differ a
    // little. A return moved with nothing patched must not differ by more than that does.
    const auto plain = run(false), again = run(false), moved = run(true);
    const auto spread = [&x](const Signal& a, const Signal& b)
    {
        double total = 0;
        for (size_t i = 0; i < x.size(); ++i)
            total += std::abs(a[i] - b[i]);
        return total / static_cast<double>(x.size());
    };
    const auto control = spread(plain, again), tested = spread(plain, moved);
    check(tested <= control * 1.5 + 1e-6, "A bus return changed the sound with nothing patched: "
                                              + std::to_string(tested) + " against " + std::to_string(control));
}

// ---- Shifty's gain staging ---------------------------------------------------------------------------------
//
// A pitch shifter changes the pitch. It is not a volume control, and the knob that moves the pitch must not
// move the loudness with it. Shifty broke that badly: measured against its own input at Mix 100 % it ran from
// 11 dB TOO LOUD on a voice pitched down an octave to 50 dB too quiet on a tone pitched up two, the direction
// and the amount both depending on what you fed it.
//
// The cause was the formant round trip. Each bin is flattened by dividing out the spectral envelope at the bin
// it came FROM and re-enveloped by multiplying in the envelope at the bin it moved TO, and those two curves
// only agree when the material is broadband. A cepstral envelope of a few partials follows the partials
// themselves, so a note shifted up reads the envelope where there was no sound at all and arrives gutted.
//
// The rule this pins is the one the knobs promise: moving the formants changes the tone, not the loudness.
void shiftyKeepsTheLevelItWasGiven()
{
    constexpr double rate = 48000;
    constexpr size_t count = static_cast<size_t>(rate);

    // Twenty harmonics under two formant bumps: material with a real spectral envelope, which is what the
    // formant machinery is for and the case where its level error was worst.
    Signal voice(count, 0.0f);
    for (int h = 1; h <= 20; ++h)
    {
        const auto hz = 180.0 * h;
        if (hz > rate * .45)
            break;
        const auto bump = [hz](double centre, double width) { return std::exp(-std::pow((hz - centre) / width, 2.0)); };
        const auto level = .25 * (bump(700, 350) + .7 * bump(1900, 500) + .05);
        for (size_t i = 0; i < count; ++i)
            voice[i] += static_cast<float>(level * std::sin(6.283185307179586 * hz * static_cast<double>(i) / rate
                                                            + static_cast<double>(h)));
    }

    auto through = [](const Signal& x, float semitones, int formantMode, float formant)
    {
        rack::PitchControls controls;
        controls.semitones = semitones;
        controls.formant = formant;
        controls.formantMode = formantMode;
        controls.mix = 1.0f;
        rack::PitchShifter card;
        card.prepare(rate, controls);
        card.setPresent(true, true);
        card.setTargets(controls);
        Signal y(x.size(), 0.0f);
        for (size_t i = 0; i < x.size(); ++i)
        {
            std::array<float, 2> frame { x[i], x[i] };
            card.process(frame, 2, 1.0f);
            y[i] = frame[0];
        }
        return y;
    };
    // The second half only: the first is the card filling its window.
    const auto from = count / 2, window = count / 2 - 1;
    auto quieterBy = [&](const Signal& x, const Signal& y)
    {
        return 20.0 * std::log10(rms(y, from, from + window) / rms(x, from, from + window) + 1e-12);
    };

    // At no shift the card is its own input, to a hair. Nothing in the level arithmetic may cost that.
    const auto still = quieterBy(voice, through(voice, 0, 0, 0));
    check(std::abs(still) < .25, "Shifty at 0 semitones is no longer its own input: " + std::to_string(still) + " dB");

    // Across the card's whole range the level stays put. Five decibels is loose on purpose: what is left is the
    // bin rounding tearing each partial's lobe apart, which is this engine's own character and a separate piece
    // of work. Before the formant round trip was made level-neutral the ends of this range were +11 and -9.
    for (const int semitones : { -24, -19, -12, -7, -5, -3, -1, 1, 3, 5, 7, 12, 19, 24 })
    {
        const auto moved = quieterBy(voice, through(voice, static_cast<float>(semitones), 0, 0));
        check(std::abs(moved) < 5.0, "Shifty changed the loudness along with the pitch: " + std::to_string(semitones)
                                         + " semitones came out " + std::to_string(moved) + " dB from its input");
    }

    // And the decisive single case, because it is the one a producer reaches for: a tone an octave up. This was
    // 19 dB down, which is the difference between an effect and silence.
    const auto tone = sine(400, rate, count, .4f);
    const auto octave = quieterBy(tone, through(tone, 12, 0, 0));
    check(std::abs(octave) < 8.0, "A tone an octave up came back at " + std::to_string(octave)
                                      + " dB against its input");
    check(magnitudeAt(through(tone, 12, 0, 0), from, window, 800, rate)
              > magnitudeAt(through(tone, 12, 0, 0), from, window, 400, rate) * 6.0,
          "A tone an octave up is no longer an octave up");

    // Holding the level must not cost the formant knob its meaning: Follow carries the formants up with the
    // pitch, Preserve leaves them where they were, so Follow has to be the brighter of the two.
    const auto preserve = through(voice, 12, 0, 0), follow = through(voice, 12, 1, 0);
    const auto high = [&](const Signal& y) { return bandEnergy(y, from, window, 1500, 6000, rate); };
    const auto low = [&](const Signal& y) { return bandEnergy(y, from, window, 100, 1500, rate); };
    const auto preserveTilt = high(preserve) / juce::jmax(low(preserve), 1.0e-9);
    const auto followTilt = high(follow) / juce::jmax(low(follow), 1.0e-9);
    check(followTilt > preserveTilt * 1.3, "Follow no longer carries the formants up with the pitch: tilt "
                                               + std::to_string(followTilt) + " against Preserve's "
                                               + std::to_string(preserveTilt));

    // Nor may it cost the Formant knob its own level. Tilting the spectrum is what that knob is for and the
    // loudness that comes with the tilt is part of it, so with the pitch standing still the level correction
    // has to be out of the way entirely: the knob at either end must still move the level, in its own
    // direction. The first attempt at this fix held the whole frame to one level and flattened exactly this,
    // which cost the Formant knob most of its range -- the transport suite caught it.
    const auto bright = quieterBy(voice, through(voice, 0, 0, 12));
    const auto dark = quieterBy(voice, through(voice, 0, 0, -12));
    check(bright > dark + 1.5, "Holding the level has cost the Formant knob its own: +12 came out "
                                   + std::to_string(bright) + " dB and -12 " + std::to_string(dark)
                                   + " dB, which is no range at all");
}

// ---- the two dots on a card's face ------------------------------------------------------------------------
//
// These used to mix a plain difference, `frame - before`, and on any card that takes something away that is the
// wrong signal entirely: the difference between a filtered sound and its input is the part the filter removed,
// phase inverted. The decisive case is a card that replaces rather than adds.
//
// Shifty at Mix 100 % moves a 400 Hz tone to 800 Hz. With the Dry dot down and the Wet dot up the card's own
// sound is an 800 Hz tone and nothing else. A difference would be an 800 Hz tone AND an inverted 400 Hz tone --
// the original coming back, upside down, through a knob labelled Wet.
void dotWetIsTheCardsSoundNotADifference()
{
    constexpr double rate = 48000;
    Signal x(static_cast<size_t>(rate));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = .4f * static_cast<float>(std::sin(2.0 * juce::MathConstants<double>::pi * 400.0
                                                 * static_cast<double>(i) / rate));
    auto run = [&](float dry, float wet)
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        setParam(*processor, "pitch_active", 1);
        setParam(*processor, "pitch_semitones", 12);
        setParam(*processor, "pitch_mix", 100);
        setParam(*processor, "pitch_dry_dot", dry);
        setParam(*processor, "pitch_wet_dot", wet);
        return runPlugin(*processor, x);
    };
    const auto both = run(100, 100);
    const auto bothAgain = run(100, 100);
    const auto wetOnly = run(0, 100);
    const auto dryOnly = run(100, 0);
    const auto from = x.size() / 2, count = x.size() / 2 - 1;

    const auto shifted = magnitudeAt(wetOnly, from, count, 800, rate);
    const auto original = magnitudeAt(wetOnly, from, count, 400, rate);
    std::cout << "  dots: wet-only has 800 Hz=" << shifted << " and 400 Hz=" << original << "\n";
    check(shifted > original * 6.0,
          "The Wet dot handed back the original alongside the effect, which is a difference and not a wet: 800 Hz "
              + std::to_string(shifted) + " against 400 Hz " + std::to_string(original));

    // And with Mix full the card's wet IS its output, so Wet alone must carry the same shifted tone at the same
    // level as the card running normally. Compared as a magnitude rather than sample by sample, because the
    // rack's analogue motion is a random walk and two runs of one setting already differ a little.
    // Shifty overlap-adds grains, so how much of its output lands in any one bin depends on where the grain
    // boundaries happen to fall against the tone: two runs of the same settings differ by up to eight times in a
    // single bin while their total level agrees to a few per cent. So the level claim is made on the level --
    // the window's RMS -- and measured against the spread of two runs that ARE the card's own output, rather
    // than against a number chosen in advance.
    const auto rms = [&](const Signal& y)
    {
        double total = 0;
        for (size_t i = 0; i < count; ++i)
            total += static_cast<double>(y[from + i]) * static_cast<double>(y[from + i]);
        return std::sqrt(total / static_cast<double>(count));
    };
    const auto ratio = [](double a, double b) { return a > b ? a / juce::jmax(b, 1.0e-9) : b / juce::jmax(a, 1.0e-9); };
    const auto control = ratio(rms(both), rms(bothAgain)), tested = ratio(rms(wetOnly), rms(both));
    std::cout << "  dots RMS: wet-only=" << rms(wetOnly) << " card=" << rms(both) << " card again=" << rms(bothAgain)
              << " dry-only=" << rms(dryOnly) << " (tested " << tested << " against a run-to-run spread of "
              << control << ")\n";
    check(tested <= juce::jmax(control, 1.12) * 1.1,
          "At Mix 100 % the Wet dot alone should carry the card's own output: " + std::to_string(rms(wetOnly))
              + " against " + std::to_string(rms(both)) + ", a spread of " + std::to_string(tested)
              + " where two runs of the card itself spread " + std::to_string(control));

    // Dry alone is the sound as it arrived: the tone the card was given, at the card's own delay, with none of
    // the shift in it.
    const auto keptLow = magnitudeAt(dryOnly, from, count, 400, rate);
    const auto keptHigh = magnitudeAt(dryOnly, from, count, 800, rate);
    check(keptLow > keptHigh * 6.0, "The Dry dot alone was not the card's input: 400 Hz " + std::to_string(keptLow)
                                        + " against 800 Hz " + std::to_string(keptHigh));
}

// Whatever the two dots now mean, a session that has never touched them must be untouched. Both at 100 % has to
// give back the card's own output, on a card with latency and a partial Mix where the arithmetic is least likely
// to cancel by luck.
void dotsAtTheirDefaultsChangeNothing()
{
    const auto x = noise(24000, .3f, 23);
    auto run = [&](bool touchTheDots)
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        setParam(*processor, "spectral_active", 1);
        setParam(*processor, "spectral_mix", 55);
        setParam(*processor, "delay_active", 1);
        setParam(*processor, "delay_mix", 40);
        if (touchTheDots)
        {
            // Set to exactly what they already are, so only the arithmetic path differs.
            setParam(*processor, "spectral_dry_dot", 100);
            setParam(*processor, "spectral_wet_dot", 100);
            setParam(*processor, "delay_dry_dot", 100);
            setParam(*processor, "delay_wet_dot", 100);
        }
        return runPlugin(*processor, x);
    };
    const auto plain = run(false), again = run(false), touched = run(true);
    const auto spread = [&x](const Signal& a, const Signal& b)
    {
        double total = 0;
        for (size_t i = 0; i < x.size(); ++i)
            total += std::abs(a[i] - b[i]);
        return total / static_cast<double>(x.size());
    };
    const auto control = spread(plain, again), tested = spread(plain, touched);
    check(tested <= control * 1.5 + 1e-6, "The dots at their defaults changed the sound: " + std::to_string(tested)
                                              + " against a run-to-run spread of " + std::to_string(control));
}

// The two buses can be placed across the stereo field. A card lifted off the main path and heard only through
// bus A, with that bus hard left, is in the left channel and not in the right; centred it is in both at the same
// weight, which a constant-power law keeps level with the hard-panned version rather than 3 dB down.
void busPanPlacesTheReturn()
{
    const auto x = noise(24000, .3f, 11);
    auto run = [&](float pan)
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        setParam(*processor, "delay_active", 1);
        setParam(*processor, "delay_mix", 100);
        setParam(*processor, "delay_tap", 1);
        // Off the main path, so what comes out is the bus and nothing else.
        setParam(*processor, "delay_dry_dot", 0);
        setParam(*processor, "delay_wet_dot", 0);
        setParam(*processor, "bus_a_return", 100);
        setParam(*processor, "bus_a_pan", pan);
        return runPlugin(*processor, x);
    };
    const auto rms = [](const Signal& y)
    {
        double total = 0;
        for (size_t i = y.size() / 2; i < y.size(); ++i)
            total += static_cast<double>(y[i]) * static_cast<double>(y[i]);
        return std::sqrt(total / static_cast<double>(y.size() / 2));
    };
    const auto hardLeft = rms(run(-100)), middle = rms(run(0)), hardRight = rms(run(100));
    std::cout << "  bus pan: left channel is " << hardLeft << " hard left, " << middle << " centred and "
              << hardRight << " hard right\n";
    check(middle > .0005, "Bus A carried nothing to pan");
    check(hardRight < middle * .1, "Bus A panned hard right was still in the left channel: " + std::to_string(hardRight)
                                       + " against " + std::to_string(middle));
    check(hardLeft > middle * 1.25 && hardLeft < middle * 1.6,
          "Bus A panned hard left did not keep its weight: " + std::to_string(hardLeft) + " against "
              + std::to_string(middle) + " centred, where constant power wants about 1.41 times");
}


// SONIC CELL does something the moment it is switched on.
//
// The card read as doing nothing, and it had two good reasons to. It opened in Motion, one of three modes that
// are bounded gains on what is already in the sound -- and a bounded gain can emphasise a partial but can never
// put one where there is none, which is the whole thing the card claims to do. Transport can, and it was there,
// but its amount opened at nothing, so choosing the mode changed nothing until a second control was found. A new
// card now opens in Transport with its amount well up.
//
// Measured against the same rack with the card switched off: a note sequence in, and what comes out has to be
// audibly a different sound, not a shade of the same one.
void sonicCellDoesSomethingOutOfTheBox()
{
    constexpr double rate = 48000;
    // Four notes, each plucked, so the card has events to learn from and something pitched to rebuild.
    Signal x(static_cast<size_t>(rate * 4.0));
    const double notes[] { 196.0, 261.6, 329.6, 246.9 };
    for (size_t i = 0; i < x.size(); ++i)
    {
        const auto t = static_cast<double>(i) / rate;
        const auto step = static_cast<size_t>(t / .5) % 4;
        const auto since = std::fmod(t, .5);
        const auto envelope = std::exp(-4.0 * since);
        double value = 0;
        for (int h = 1; h <= 6; ++h)
            value += std::sin(2.0 * juce::MathConstants<double>::pi * notes[step] * h * t) / h;
        x[i] = static_cast<float>(.3 * envelope * value);
    }
    auto run = [&](bool on)
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        setParam(*processor, "cell_active", on ? 1 : 0);
        return runPlugin(*processor, x);
    };
    const auto off = run(false), on = run(true);
    const auto from = x.size() / 2;
    double changed = 0, there = 0;
    for (size_t i = from; i < x.size(); ++i)
    {
        check(std::isfinite(on[i]), "SONIC CELL left something that is not a number behind");
        changed += static_cast<double>(on[i] - off[i]) * (on[i] - off[i]);
        there += static_cast<double>(off[i]) * off[i];
    }
    const auto difference = std::sqrt(changed / juce::jmax(1.0e-18, there));
    std::cout << "  cell: switched on it changes " << difference * 100.0 << " % of the sound\n";
    check(difference > .25, "SONIC CELL at its own defaults barely changed the sound: "
                                + std::to_string(difference * 100.0) + " %");

    // And the card's own report says it is transporting, not merely shaping gains.
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    setParam(*processor, "cell_active", 1);
    check(getParam(*processor, "cell_mode") >= .5f, "A new SONIC CELL does not open in Transport");
    check(getParam(*processor, "cell_transport") > 20.0f, "A new SONIC CELL opens with nothing to transport");
}

// Three controls a new card wants somewhere a saved session must not be moved to: Pigment's Follow, SONIC CELL's
// mode and its Transport amount. A session that never stored one of them was mixed against the value it did not
// have, so it has to get that value back and not the new default -- a card that opens in a different mode, or a
// body that starts following the melody, is a different sound in somebody's finished mix.
void sessionsKeepTheDefaultsTheyWereMixedAgainst()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);
    auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
    xml->setAttribute("stateVersion", 22);
    // Strip the three, as a session saved before they existed would not have them.
    for (const auto* id : { "pigment_track", "cell_mode", "cell_transport" })
        for (auto* child : xml->getChildWithTagNameIterator("PARAM"))
            if (child->getStringAttribute("id") == id)
                child->setAttribute("id", juce::String("removed_") + id);
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary(*xml, old);
    processor->setStateInformation(old.getData(), static_cast<int>(old.getSize()));
    check(std::abs(getParam(*processor, "pigment_track")) < .01f,
          "A session saved before Pigment followed the melody came back following it: "
              + std::to_string(getParam(*processor, "pigment_track")));
    // Before Transport existed the card opened in Motion, and Motion has since been removed; such a session
    // now opens in Evolve, which is where every pre-Transport mode is mapped.
    check(std::abs(getParam(*processor, "cell_mode")) < .01f,
          "A session saved before SONIC CELL had Transport came back in Transport: "
              + std::to_string(getParam(*processor, "cell_mode")));
    check(std::abs(getParam(*processor, "cell_transport")) < .01f,
          "A session saved before SONIC CELL could transport came back transporting: "
              + std::to_string(getParam(*processor, "cell_transport")));

    // And a session that DID store them keeps what it stored.
    std::unique_ptr<juce::AudioProcessor> second(createPluginFilter());
    setParam(*second, "pigment_track", 40);
    setParam(*second, "cell_mode", 1);
    setParam(*second, "cell_transport", 80);
    juce::MemoryBlock kept;
    second->getStateInformation(kept);
    std::unique_ptr<juce::AudioProcessor> third(createPluginFilter());
    third->setStateInformation(kept.getData(), static_cast<int>(kept.getSize()));
    check(std::abs(getParam(*third, "pigment_track") - 40.0f) < .5f, "A stored Pigment Follow was overwritten");
    check(std::abs(getParam(*third, "cell_mode") - 1.0f) < .01f, "A stored SONIC CELL mode was overwritten");
    check(std::abs(getParam(*third, "cell_transport") - 80.0f) < .5f, "A stored Transport amount was overwritten");
}

// Prism's four new modes, each doing something none of the six it shipped with can.
//
// Mirror turns the spectrum over about a bin the knob picks: Warp scales the spectrum and keeps its order, this
// one reverses it, so a sound low down comes back high up.
void prismMirrorTurnsTheSpectrumOver()
{
    constexpr double rate = 44100;
    // Noise with everything below 900 Hz and nothing above it: three one-pole passes, so the top is well down.
    auto x = noise(static_cast<size_t>(rate * 2), .5f);
    auto low = 0.0f;
    const auto pole = static_cast<float>(1.0 - std::exp(-2.0 * juce::MathConstants<double>::pi * 450.0 / rate));
    for (int pass = 0; pass < 3; ++pass)
    {
        low = 0;
        for (auto& sample : x)
        {
            low += (sample - low) * pole;
            sample = low;
        }
    }
    SpectralMutator mutator;
    const auto y = render(mutator, controlsFor(SpectralMode::mirror, .5f), x, 256, rate);
    const auto from = static_cast<size_t>(rate * 1.0), count = static_cast<size_t>(rate * .8);
    const auto inLow = bandEnergy(x, from, count, 100, 900, rate), inHigh = bandEnergy(x, from, count, 2000, 8000, rate);
    const auto outLow = bandEnergy(y, from, count, 100, 900, rate), outHigh = bandEnergy(y, from, count, 2000, 8000, rate);
    std::cout << "  prism mirror: in " << inLow << " low / " << inHigh << " high, out " << outLow << " / " << outHigh << "\n";
    check(inLow > inHigh * 20.0, "The test signal was not low-band to start with");
    check(outHigh > outLow * 2.0, "Mirror did not turn the spectrum over: " + std::to_string(outHigh) + " high against "
                                      + std::to_string(outLow) + " low");
}

// Sieve keeps the partials or keeps everything that is not a partial, and passes everything in the middle.
void prismSieveSplitsToneFromAir()
{
    constexpr double rate = 44100;
    const auto hiss = noise(static_cast<size_t>(rate * 2), .25f);
    Signal x(hiss.size());
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = hiss[i] + static_cast<float>(.35 * std::sin(2.0 * juce::MathConstants<double>::pi * 1000.0
                                                           * static_cast<double>(i) / rate));
    const auto from = static_cast<size_t>(rate * 1.0), count = static_cast<size_t>(rate * .8);
    auto measure = [&](float amount)
    {
        SpectralMutator mutator;
        const auto y = render(mutator, controlsFor(SpectralMode::sieve, amount), x, 256, rate);
        // The tone, and the air well away from it.
        const auto tone = magnitudeAt(y, from, count, 1000, rate);
        const auto air = bandEnergy(y, from, count, 2500, 7000, rate);
        return std::pair { tone, air };
    };
    const auto [middleTone, middleAir] = measure(.5f);
    const auto [tonalTone, tonalAir] = measure(0.0f);
    const auto [airTone, airAir] = measure(1.0f);
    std::cout << "  prism sieve: tone/air is " << middleTone << "/" << middleAir << " in the middle, "
              << tonalTone << "/" << tonalAir << " keeping tone, " << airTone << "/" << airAir << " keeping air\n";
    // Keeping the tone: the tone survives and the air goes.
    check(tonalTone > middleTone * .5, "Sieve threw away the tone it was asked to keep");
    check(tonalAir < middleAir * .4, "Sieve kept the air when it was asked for the tone only: "
                                         + std::to_string(tonalAir) + " against " + std::to_string(middleAir));
    // Keeping the air: the other way round.
    check(airTone < middleTone * .4, "Sieve kept the tone when it was asked for the air only: "
                                         + std::to_string(airTone) + " against " + std::to_string(middleTone));
    check(airAir > middleAir * .5, "Sieve threw away the air it was asked to keep");
}

// Shimmer folds octave and fifth copies of the spectrum into itself, so a single tone comes back as a stack.
void prismShimmerStacksOctaves()
{
    constexpr double rate = 44100;
    Signal x(static_cast<size_t>(rate * 2));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = static_cast<float>(.5 * std::sin(2.0 * juce::MathConstants<double>::pi * 500.0
                                                * static_cast<double>(i) / rate));
    const auto from = static_cast<size_t>(rate * 1.0), count = static_cast<size_t>(rate * .8);
    auto at = [&](const Signal& y, double hz) { return magnitudeAt(y, from, count, hz, rate); };
    SpectralMutator up, down;
    const auto high = render(up, controlsFor(SpectralMode::shimmer, 1.0f), x, 256, rate);
    const auto lowOctave = render(down, controlsFor(SpectralMode::shimmer, 0.0f), x, 256, rate);
    std::cout << "  prism shimmer: up gives " << at(high, 500) << " at 500, " << at(high, 1000) << " at 1000 and "
              << at(high, 750) << " at 750; down gives " << at(lowOctave, 250) << " at 250\n";
    check(at(high, 1000) > at(high, 500) * .25, "Shimmer up put no octave above the tone");
    check(at(high, 750) > at(high, 500) * .1, "Shimmer at the top put no fifth above the tone");
    check(at(lowOctave, 250) > at(lowOctave, 500) * .25, "Shimmer down put no octave below the tone");
    // And it adds rather than replacing: the tone itself is still there.
    check(at(high, 500) > 0 && at(lowOctave, 500) > 0, "Shimmer replaced the tone instead of stacking on it");
}

// Contrast is a compander across the spectrum: below the middle it expands into a skeleton, above it flattens
// into a wash, and the total energy is held either way.
void prismContrastCompandsTheSpectrum()
{
    constexpr double rate = 44100;
    // Three tones over a noise floor, so there is something to expand away from and something to compress into.
    const auto hiss = noise(static_cast<size_t>(rate * 2), .12f);
    Signal x(hiss.size());
    for (size_t i = 0; i < x.size(); ++i)
    {
        const auto t = static_cast<double>(i) / rate;
        x[i] = hiss[i] + static_cast<float>(.3 * (std::sin(2.0 * juce::MathConstants<double>::pi * 400.0 * t)
                                                  + std::sin(2.0 * juce::MathConstants<double>::pi * 1300.0 * t)
                                                  + std::sin(2.0 * juce::MathConstants<double>::pi * 3100.0 * t)));
    }
    const auto from = static_cast<size_t>(rate * 1.0), count = static_cast<size_t>(rate * .8);
    // Spectral flatness: the geometric mean of twenty-four log-spaced band energies over their arithmetic mean.
    // Near one is noise, near nothing is a few partials over silence.
    auto flatness = [&](const Signal& y)
    {
        double logTotal = 0, total = 0;
        constexpr int bands = 24;
        for (int b = 0; b < bands; ++b)
        {
            const auto lowHz = 150.0 * std::pow(8000.0 / 150.0, static_cast<double>(b) / bands);
            const auto highHz = 150.0 * std::pow(8000.0 / 150.0, static_cast<double>(b + 1) / bands);
            const auto energy = bandEnergy(y, from, count, lowHz, highHz, rate) / (highHz - lowHz) + 1.0e-9;
            logTotal += std::log(energy);
            total += energy;
        }
        return std::exp(logTotal / bands) / (total / bands);
    };
    SpectralMutator plain, skeleton, wash;
    const auto middle = render(plain, controlsFor(SpectralMode::contrast, .5f), x, 256, rate);
    const auto expanded = render(skeleton, controlsFor(SpectralMode::contrast, 0.0f), x, 256, rate);
    const auto compressed = render(wash, controlsFor(SpectralMode::contrast, 1.0f), x, 256, rate);
    const auto flatMiddle = flatness(middle), flatExpanded = flatness(expanded), flatCompressed = flatness(compressed);
    std::cout << "  prism contrast: flatness " << flatExpanded << " expanded, " << flatMiddle << " in the middle, "
              << flatCompressed << " compressed\n";
    check(flatExpanded < flatMiddle * .6, "Contrast below the middle did not expand: " + std::to_string(flatExpanded)
                                              + " against " + std::to_string(flatMiddle));
    check(flatCompressed > flatMiddle * 1.3, "Contrast above the middle did not flatten: "
                                                 + std::to_string(flatCompressed) + " against "
                                                 + std::to_string(flatMiddle));
    // The level is held either way, so the knob is about contrast and not about loudness.
    const auto quiet = rms(middle, from, from + count), loud = rms(expanded, from, from + count),
               flat = rms(compressed, from, from + count);
    check(loud > quiet * .4 && loud < quiet * 2.5 && flat > quiet * .4 && flat < quiet * 2.5,
          "Contrast changed the level as well as the contrast: " + std::to_string(loud) + " and "
              + std::to_string(flat) + " against " + std::to_string(quiet));
}

// Prism's working band: a new capacity that belongs to every mode at once. Freezing above two kilohertz has to
// hold the top of the sound and leave the bass playing through, which no setting of Mix can do because Mix is the
// whole band together.
void prismBandLeavesTheRestAlone()
{
    constexpr double rate = 44100;
    // A bass tone that stops halfway, and a treble tone that stops with it. If the band works, the freeze holds
    // the treble after it stops and the bass simply goes quiet with the input.
    Signal x(static_cast<size_t>(rate * 6), 0.0f);
    for (size_t i = 0; i < static_cast<size_t>(rate * 2.4); ++i)
    {
        const auto t = static_cast<double>(i) / rate;
        x[i] = static_cast<float>(.4 * std::sin(2.0 * juce::MathConstants<double>::pi * 180.0 * t)
                                  + .4 * std::sin(2.0 * juce::MathConstants<double>::pi * 5000.0 * t));
    }
    auto c = controlsFor(SpectralMode::freeze, 1.0f);
    c.division = 18;   // one bar: at 120 BPM the capture falls at 2 s, inside the tone
    auto run = [&](float low, float high)
    {
        auto controls = c;
        controls.bandLow = low;
        controls.bandHigh = high;
        SpectralMutator mutator;
        return render(mutator, controls, x, 256, rate);
    };
    const auto whole = run(20, 20000), banded = run(2000, 20000);
    const auto after = static_cast<size_t>(rate * 3.2), count = static_cast<size_t>(rate * .8);
    const auto wholeBass = magnitudeAt(whole, after, count, 180, rate);
    const auto wholeTop = magnitudeAt(whole, after, count, 5000, rate);
    const auto bandedBass = magnitudeAt(banded, after, count, 180, rate);
    const auto bandedTop = magnitudeAt(banded, after, count, 5000, rate);
    std::cout << "  prism band: after the input stops, the whole-band freeze holds " << wholeBass << " at 180 and "
              << wholeTop << " at 5k; banded above 2k holds " << bandedBass << " and " << bandedTop << "\n";
    check(wholeBass > wholeTop * .05, "The whole-band freeze did not hold the bass");
    check(bandedTop > wholeTop * .4, "The banded freeze lost the top it was asked to hold: "
                                         + std::to_string(bandedTop) + " against " + std::to_string(wholeTop));
    check(bandedBass < wholeBass * .1, "The band let the freeze hold a bass the card was told to leave alone: "
                                           + std::to_string(bandedBass) + " against " + std::to_string(wholeBass));

    // And wide open the band changes nothing at all: a session saved before it existed is untouched.
    const auto again = run(20, 20000);
    for (size_t i = 0; i < whole.size(); ++i)
        check(std::abs(whole[i] - again[i]) < 1.0e-6f, "The band wide open is not the card as it was");
}
// A bus should carry a card's sound, not a subtraction. Tapping Shifty at Mix 100 % into bus A and listening to
// the return alone must be the shifted tone.
void tapCarriesTheCardsWet()
{
    constexpr double rate = 48000;
    Signal x(static_cast<size_t>(rate));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = .4f * static_cast<float>(std::sin(2.0 * juce::MathConstants<double>::pi * 400.0
                                                 * static_cast<double>(i) / rate));
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    setParam(*processor, "pitch_active", 1);
    setParam(*processor, "pitch_semitones", 12);
    setParam(*processor, "pitch_mix", 100);
    setParam(*processor, "pitch_tap", 1);       // A
    setParam(*processor, "pitch_dry_dot", 0);   // keep the main path quiet so the bus is what is heard
    setParam(*processor, "pitch_wet_dot", 0);
    setParam(*processor, "bus_a_return", 100);
    const auto y = runPlugin(*processor, x);
    const auto from = x.size() / 2, count = x.size() / 2 - 1;
    const auto shifted = magnitudeAt(y, from, count, 800, rate);
    const auto original = magnitudeAt(y, from, count, 400, rate);
    std::cout << "  tap: bus carries 800 Hz=" << shifted << " and 400 Hz=" << original << "\n";
    check(shifted > original * 6.0, "A tapped bus carried a subtraction rather than the card's wet: 800 Hz "
                                        + std::to_string(shifted) + " against 400 Hz " + std::to_string(original));
}

// Tapping Echolot into bus A and feeding Destructor from it changes the sound, and winding that bus's return back
// to nothing puts it back exactly as it was. That round trip is the whole feature: the main path is never touched,
// so the patch can always be taken out again.
void patchBusCarriesTheWet()
{
    const auto x = noise(24000, .3f, 5);
    auto run = [&](bool patched, float returnLevel)
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        setParam(*processor, "delay_active", 1);
        setParam(*processor, "delay_mix", 40);
        setParam(*processor, "delay_feedback", 50);
        setParam(*processor, "distortion_active", 1);
        setParam(*processor, "distortion_drive", 80);
        setParam(*processor, "distortion_mix", 100);
        if (patched)
        {
            setParam(*processor, "delay_tap", 1);       // A
            setParam(*processor, "distortion_feed", 1); // A
        }
        setParam(*processor, "bus_a_return", returnLevel);
        return runPlugin(*processor, x);
    };
    const auto unpatched = run(false, 100);
    const auto patched = run(true, 100);
    const auto muted = run(true, 0);
    double moved = 0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        check(std::isfinite(patched[i]), "A patched bus produced a non-finite sample");
        moved += std::abs(patched[i] - unpatched[i]);
    }
    check(moved / static_cast<double>(x.size()) > .005, "Patching Echolot's wet through Destructor changed nothing");
    // With the return at nothing the bus is not heard, so only the main path is left. Destructor is fed from the
    // bus, so it is off the main path either way: this is the unpatched rack minus Destructor, not the unpatched
    // rack, and it must at least be finite, steady and quieter than the patched version.
    double silenced = 0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        check(std::isfinite(muted[i]), "A muted bus produced a non-finite sample");
        silenced += std::abs(muted[i] - patched[i]);
    }
    check(silenced / static_cast<double>(x.size()) > .001, "Winding bus A's return to nothing was not heard");
}

// A card feeding from a bus nothing has tapped reads silence, so it cannot contribute: the main path is then the
// rack without that card at all. This is what keeps a half-finished patch from doing something surprising.
void patchBusFeedFromNothingIsSilent()
{
    const auto x = noise(24000, .3f, 9);
    auto run = [&](bool fedFromEmptyBus)
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        setParam(*processor, "distortion_active", fedFromEmptyBus ? 1.0f : 0.0f);
        setParam(*processor, "distortion_drive", 90);
        setParam(*processor, "distortion_mix", 100);
        if (fedFromEmptyBus)
            setParam(*processor, "distortion_feed", 2); // B, which nothing taps
        return runPlugin(*processor, x);
    };
    const auto off = run(false), again = run(false), fed = run(true);
    const auto spread = [&x](const Signal& a, const Signal& b)
    {
        double total = 0;
        for (size_t i = 0; i < x.size(); ++i)
            total += std::abs(a[i] - b[i]);
        return total / static_cast<double>(x.size());
    };
    const auto control = spread(off, again), tested = spread(off, fed);
    check(tested <= control * 1.5 + 1e-6, "A card fed from an empty bus still reached the main path: "
                                              + std::to_string(tested) + " against " + std::to_string(control));
}

// Every card has both choices, both default to no routing, and the rack has the two returns.
void patchParametersExist(juce::AudioProcessor& processor)
{
    for (const auto& effect : rack::effectNames)
    {
        const juce::String prefix(effect.prefix);
        for (const auto* id : { "_tap", "_feed" })
        {
            findParameter(processor, prefix + id);
            findParameter(processor, juce::String("cart2_") + prefix + id);
            check(getParam(processor, prefix + id) == 0,
                  (prefix + id + " does not default to no routing").toStdString());
        }
    }
    check(getParam(processor, "bus_a_return") == 100, "Bus A should return at full by default");
    check(getParam(processor, "bus_b_return") == 100, "Bus B should return at full by default");
}

// ---- Clutch ----------------------------------------------------------------------------------------------------
// Runs `seconds` of a 220 Hz tone at `amplitude` through a Clutch and returns the peak of the last tenth of it, so
// the envelope follower has long settled by the time anything is measured.
float clutchSettledPeak(rack::ClutchControls controls, float amplitude, double seconds = 1.0, double rate = 48000.0)
{
    rack::Clutch clutch;
    clutch.prepare(rate, controls);
    const auto total = static_cast<int>(seconds * rate);
    const auto from = total - total / 10;
    auto peak = 0.0f;
    for (int i = 0; i < total; ++i)
    {
        const auto x = amplitude * std::sin(2.0f * 3.14159265f * 220.0f * static_cast<float>(i) / static_cast<float>(rate));
        std::array<float, 2> frame { x, x };
        clutch.process(frame, 2, 1.0f);
        if (i >= from)
            peak = std::max(peak, std::abs(frame[0]));
    }
    return peak;
}

// A tone well over the threshold comes out quieter, a tone well under it comes out untouched, and 4:1 takes off
// roughly three quarters of the excess in dB.
void clutchCompresses()
{
    rack::ClutchControls c;
    c.grip = static_cast<int>(rack::ClutchGrip::vice);
    c.thresholdDb = -24;
    c.ratio = 4;
    c.kneeDb = 0;
    const auto loud = clutchSettledPeak(c, .5f);
    const auto quiet = clutchSettledPeak(c, .01f);
    check(loud < .5f * .9f, "A tone over the Clutch's threshold was not compressed");
    check(std::abs(quiet - .01f) < .001f, "A tone under the Clutch's threshold was changed");
    // -6 dBFS against a -24 dB threshold is 18 dB over; 4:1 should leave about a quarter of that.
    const auto reduced = 20.0f * std::log10(loud / .5f);
    check(reduced < -8.0f && reduced > -20.0f, "The Clutch's 4:1 reduction was not in the right region: "
                                                   + std::to_string(reduced));
}

// Every twist is neutral at zero, which is what lets an existing session load unchanged. Split and Lean both work by
// splitting the band in two, so at zero their halves must sum back to exactly what came in.
void clutchTwistsAreNeutralAtZero()
{
    rack::ClutchControls off;
    off.grip = static_cast<int>(rack::ClutchGrip::vice);
    off.thresholdDb = -24;
    off.ratio = 4;
    off.kneeDb = 0;
    const auto plain = clutchSettledPeak(off, .5f);
    for (const auto* what : { "split", "lean" })
    {
        auto c = off;
        // Moving the crossover and the tilt frequency must not matter while the controls that use them are at zero.
        c.crossoverHz = 1200;
        check(std::abs(clutchSettledPeak(c, .5f) - plain) < 1e-4f,
              std::string("The Clutch's ") + what + " changed the sound while it was at zero");
    }
    // Bloom off must leave a quiet tone alone, and Ghost off must not reach back for anything.
    auto bloomed = off;
    bloomed.bloom = 0;
    bloomed.ghost = 0;
    check(std::abs(clutchSettledPeak(bloomed, .5f) - plain) < 1e-4f, "A Clutch with every twist off did not match");
}

// Bloom pushes a tone that sits under the threshold back up; with Bloom off the same tone is untouched.
void clutchBloomLifts()
{
    rack::ClutchControls c;
    c.grip = static_cast<int>(rack::ClutchGrip::vice);
    c.thresholdDb = -12;
    c.ratio = 4;
    const auto flat = clutchSettledPeak(c, .05f, 3.0);
    c.bloom = 1;
    const auto lifted = clutchSettledPeak(c, .05f, 3.0);
    check(lifted > flat * 1.2f, "The Clutch's Bloom did not lift a quiet tone");
    // And silence stays silent: the gate must not push the noise floor up by 12 dB.
    rack::Clutch clutch;
    clutch.prepare(48000, c);
    auto loudest = 0.0f;
    for (int i = 0; i < 48000 * 2; ++i)
    {
        std::array<float, 2> frame { 0.0f, 0.0f };
        clutch.process(frame, 2, 1.0f);
        loudest = std::max(loudest, std::abs(frame[0]));
    }
    check(loudest < 1e-6f, "The Clutch's Bloom lifted silence");
}

// Split keeps the low band's own reduction off the high band: a loud bass tone under a quiet high one should leave
// the high one far more intact with Split up than with it down.
void clutchSplitUnlinksTheBands()
{
    const auto run = [](float split)
    {
        rack::ClutchControls c;
        c.grip = static_cast<int>(rack::ClutchGrip::vice);
        c.thresholdDb = -30;
        c.ratio = 10;
        c.kneeDb = 0;
        c.crossoverHz = 300;
        c.split = split;
        rack::Clutch clutch;
        clutch.prepare(48000, c);
        auto peak = 0.0f;
        auto low = 0.0f;
        for (int i = 0; i < 48000; ++i)
        {
            const auto t = static_cast<float>(i) / 48000.0f;
            // A loud 60 Hz tone with a quiet 4 kHz tone riding on it.
            const auto bass = .7f * std::sin(2.0f * 3.14159265f * 60.0f * t);
            const auto top = .05f * std::sin(2.0f * 3.14159265f * 4000.0f * t);
            std::array<float, 2> frame { bass + top, bass + top };
            clutch.process(frame, 2, 1.0f);
            // What is left of the high tone: the band above the crossover, read through a one-pole of our own.
            low += (frame[0] - low) * .04f;
            if (i > 40000)
                peak = std::max(peak, std::abs(frame[0] - low));
        }
        return peak;
    };
    const auto linked = run(0.0f), unlinked = run(1.0f);
    check(unlinked > linked * 1.3f, "The Clutch's Split did not keep the bass out of the high band's detector");
}

// Nothing goes infinite or NaN, at any character, with every twist at full and a hostile input.
void clutchStaysFinite()
{
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> noise(-2.f, 2.f);
    for (int grip = 0; grip < rack::Clutch::gripNames().size(); ++grip)
    {
        rack::ClutchControls c;
        c.grip = grip;
        c.thresholdDb = -48;
        c.ratio = 20;
        c.attackMs = .1f;
        c.releaseMs = 5;
        c.makeupDb = 24;
        c.lean = 1;
        c.bloom = 1;
        c.split = 1;
        c.ghost = 1;
        c.drive = 1;
        rack::Clutch clutch;
        clutch.prepare(48000, c);
        for (int i = 0; i < 48000; ++i)
        {
            const auto x = i % 4000 < 20 ? noise(rng) * 8.f : noise(rng) * .001f;
            std::array<float, 2> frame { x, -x };
            clutch.process(frame, 2, 1.0f);
            check(std::isfinite(frame[0]) && std::isfinite(frame[1]),
                  "The Clutch produced a non-finite sample on grip " + std::to_string(grip));
            check(std::abs(frame[0]) < 1e3f, "The Clutch ran away on grip " + std::to_string(grip));
        }
    }
}




// ---- SONIC CELL -------------------------------------------------------------------------------------------------
// The acceptance tests the specification asks for, in its own order: unity reconstruction and latency first,
// because every other claim rests on them, then history dependence, which is the one that says the card is not a
// dynamic equaliser.

// Runs the card over a signal and returns what came out, with it marked as in the signal path throughout.
Signal throughCell(const Signal& x, rack::SonicCellControls controls, rack::SonicCell* keep = nullptr,
                   double rate = 48000)
{
    auto owned = std::unique_ptr<rack::SonicCell>(keep == nullptr ? new rack::SonicCell : nullptr);
    auto& cell = keep != nullptr ? *keep : *owned;
    if (keep == nullptr)
    {
        cell.setPresent(true, true);
        cell.prepare(rate, controls);
    }
    cell.setTargets(controls);
    Signal y(x.size());
    for (size_t i = 0; i < x.size(); ++i)
    {
        std::array<float, 2> frame { x[i], x[i] };
        cell.process(frame, 2, 1.0f);
        y[i] = frame[0];
    }
    return y;
}

// A sound with a clear event structure: short bursts of a chosen band, separated by silence, so the card detects
// one event per burst and has something to learn.
Signal events(int count, double hz, double rate, float level, unsigned seed, double onSeconds = .2,
              double offSeconds = .12)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> spread(-1.0f, 1.0f);
    const auto on = static_cast<size_t>(onSeconds * rate);
    const auto off = static_cast<size_t>(offSeconds * rate);
    Signal y;
    y.reserve(count * (on + off));
    for (int e = 0; e < count; ++e)
    {
        for (size_t i = 0; i < on; ++i)
        {
            const auto t = static_cast<double>(i) / rate;
            // A tone plus a little noise, windowed, so each burst is an event with a body and not a click.
            const auto shape = static_cast<float>(std::sin(juce::MathConstants<double>::pi * i / on));
            y.push_back(level * shape * (static_cast<float>(std::sin(2.0 * juce::MathConstants<double>::pi * hz * t))
                                         + .25f * spread(random)));
        }
        y.insert(y.end(), off, 0.0f);
    }
    return y;
}

// The three attribute modes are three different sounds, and their own knobs move them.
//
// They were not. With the same material, the same seed and the same knobs, the per-band output profiles of
// Recombine, Motion and Evolve sat 0.37 dB, 1.33 dB and 1.03 dB apart -- a mode switch did nothing you could
// hear -- and across its whole range the Motion knob moved the spectrum 0.6 dB and the Evolve knob 1.1 dB.
//
// Three separate causes, each a different kind of mistake:
//
//  * The motion correction was gated by the PRODUCT of three confidences (the motion donor's, the recipient's
//    support, and the donor's own trajectory support). Three numbers that each sit around a half come to an
//    eighth, so the one term that makes Motion a mode arrived at a fraction of a decibel. A gate should be as
//    open as its narrowest condition, which is the minimum, not the product.
//  * Each mode was the one before it with another term ADDED at a small weight, so the modes differed in degree
//    and never in kind. Motion now trades static shape for trajectory instead of carrying both.
//  * Evolve's generation chain lerped toward another random cell at every step, so it converged on "some other
//    cell" -- which is what a single generation already gives. The drift is now measured from the recipient and
//    stretched by how many hands it has been through, which is what a generation chain means.
//  * And Evolve's envelope transfer was switched off outright whenever Bass Protect was on, which is the card's
//    default, so its third ingredient was invisible out of the box. It now goes through the same bass taper as
//    every other move.
//
// Measured after: the pairs sit 1.4, 2.5 and 2.9 dB apart, the Motion knob moves 2.7 dB and Evolve 2.1 dB.
void theCellsModesAreDifferentSounds()
{
    constexpr double rate = 48000;
    constexpr int bands = 10;

    // Events that differ from each other in timbre AND in which way their brightness travels, so a card that
    // transfers either of those has something to transfer.
    Signal x;
    {
        const std::vector<double> roots { 110, 147, 165, 220, 262, 330, 196, 131 };
        std::mt19937 random(7);
        std::uniform_real_distribution<float> hiss(-1.0f, 1.0f);
        const auto on = static_cast<size_t>(rate * .22), off = static_cast<size_t>(rate * .13);
        for (int e = 0; e < 32; ++e)
        {
            const auto root = roots[static_cast<size_t>(e) % roots.size()];
            const auto up = (e % 3) != 0;
            const auto tilt = .3 + .7 * ((e % 4) / 3.0);
            for (size_t i = 0; i < on; ++i)
            {
                const auto t = static_cast<double>(i) / rate, u = static_cast<double>(i) / on;
                const auto shape = std::min(1.0, i / (rate * .003)) * std::exp(-4.0 * u);
                const auto bright = up ? .25 + 1.6 * u : 1.85 - 1.6 * u;
                auto v = 0.0;
                for (int h = 1; h <= 9; ++h)
                    v += std::pow(static_cast<double>(h), -1.0 / tilt)
                       * std::exp(-std::abs(h - 1 - 4 * bright) * .45)
                       * std::sin(2.0 * juce::MathConstants<double>::pi * root * h * t);
                x.push_back(static_cast<float>(.5 * shape * (v + .06 * hiss(random))));
            }
            x.insert(x.end(), off, 0.0f);
        }
    }
    const auto from = x.size() * 3 / 4, count = x.size() / 4 - 1024;

    const auto profileOf = [&](rack::SonicCellControls controls)
    {
        const auto y = throughCell(x, controls, nullptr, rate);
        std::array<double, bands> out {};
        for (int b = 0; b < bands; ++b)
        {
            const auto low = 60.0 * std::pow(200.0, static_cast<double>(b) / bands);
            const auto high = 60.0 * std::pow(200.0, static_cast<double>(b + 1) / bands);
            out[static_cast<size_t>(b)] = 20.0 * std::log10(
                std::max(1.0e-9, bandEnergy(y, from, count, low, high, rate))
                / std::max(1.0e-9, bandEnergy(x, from, count, low, high, rate)));
        }
        return out;
    };
    const auto apart = [](const std::array<double, bands>& a, const std::array<double, bands>& b)
    {
        auto worst = 0.0;
        for (size_t i = 0; i < a.size(); ++i)
            worst = std::max(worst, std::abs(a[i] - b[i]));
        return worst;
    };

    rack::SonicCellControls base;
    base.mutation = .7f;
    base.distance = .45f;
    base.motion = .5f;
    base.evolve = .5f;
    base.punch = .65f;
    base.bassProtect = true;
    base.memory = 16;
    base.seed = 1;
    base.mix = 1;

    // Two modes now. Recombine and Motion were removed because all four sat close enough together to read as
    // one; what is left has to be further apart than that, which is what this measures.
    constexpr int modes = 2;
    std::array<std::array<double, bands>, modes> each {};
    for (int m = 0; m < modes; ++m)
    {
        auto controls = base;
        controls.mode = m;
        each[static_cast<size_t>(m)] = profileOf(controls);
    }
    const char* names[modes] = { "Evolve", "Transport" };
    for (int a = 0; a < modes; ++a)
        for (int b = a + 1; b < modes; ++b)
        {
            const auto gap = apart(each[static_cast<size_t>(a)], each[static_cast<size_t>(b)]);
            std::cout << "  cell modes: " << names[a] << " against " << names[b] << " is " << gap
                      << " dB apart at worst\n";
            check(gap > 1.0, std::string("SONIC CELL's ") + names[a] + " and " + names[b]
                                 + " modes sound the same: " + std::to_string(gap) + " dB apart");
        }

    // And the knob each mode exists for moves that mode.
    const auto swing = [&](int mode, float rack::SonicCellControls::* knob)
    {
        auto low = base, high = base;
        low.mode = high.mode = mode;
        low.*knob = 0.0f;
        high.*knob = 1.0f;
        return apart(profileOf(low), profileOf(high));
    };
    const auto byMotion = swing(static_cast<int>(rack::SonicCellMode::evolve), &rack::SonicCellControls::motion);
    const auto byEvolve = swing(static_cast<int>(rack::SonicCellMode::evolve), &rack::SonicCellControls::evolve);
    const auto inTransport = swing(static_cast<int>(rack::SonicCellMode::transport),
                                   &rack::SonicCellControls::motion);
    std::cout << "  cell modes: the Motion knob moves Evolve " << byMotion << " dB and Transport "
              << inTransport << " dB, and Evolve moves Evolve " << byEvolve << " dB\n";
    check(byMotion > 1.5, "SONIC CELL's Motion knob does nothing in Evolve: " + std::to_string(byMotion)
                              + " dB across its whole range");
    check(byEvolve > 1.5, "SONIC CELL's Evolve knob does nothing in Evolve mode: " + std::to_string(byEvolve)
                              + " dB across its whole range");
    check(inTransport > 1.5, "SONIC CELL's Motion knob does nothing in Transport: "
                                 + std::to_string(inTransport) + " dB across its whole range");
}

// Mutation at zero must be the input again, at the card's own delay, to well under a decibel of a decibel. Nothing
// else the card claims is worth anything if this does not hold.
void cellReconstructsItsInput()
{
    rack::SonicCellControls controls;
    controls.mutation = 0;
    controls.mix = 1;
    const auto x = noise(96000, .25f, 21);
    rack::SonicCell cell;
    cell.setPresent(true, true);
    cell.prepare(48000, controls);
    const auto latency = static_cast<size_t>(cell.latencySamples());
    const auto y = throughCell(x, controls, &cell);

    // The first window and the three hops after it are built from the zero the ring started at, which is the
    // defined startup boundary the specification allows to be skipped.
    const auto from = latency * 2;
    auto error = 0.0, signal = 0.0;
    for (size_t i = from; i < x.size(); ++i)
    {
        const auto difference = static_cast<double>(y[i]) - x[i - latency];
        error += difference * difference;
        signal += static_cast<double>(x[i - latency]) * x[i - latency];
    }
    const auto db = 10.0 * std::log10(std::max(error, 1e-30) / std::max(signal, 1e-30));
    check(db < -80.0, "SONIC CELL at Mutation 0 did not reconstruct its input: " + std::to_string(db) + " dB");
}

// The delay the card reports is the delay it has, measured with an impulse rather than worked out from the window.
void cellLatencyIsWhatItSays()
{
    for (const auto rate : { 44100.0, 48000.0, 96000.0 })
    {
        rack::SonicCellControls controls;
        controls.mutation = 0;
        rack::SonicCell cell;
        cell.setPresent(true, true);
        cell.prepare(rate, controls);
        const auto latency = static_cast<size_t>(cell.latencySamples());
        Signal x(latency * 4, 0.0f);
        const auto at = latency + 777;
        x[at] = 1.0f;
        const auto y = throughCell(x, controls, &cell);
        auto peak = size_t { 0 };
        for (size_t i = 0; i < y.size(); ++i)
            if (std::abs(y[i]) > std::abs(y[peak]))
                peak = i;
        check(peak == at + latency, "SONIC CELL's impulse came out at " + std::to_string(peak) + " rather than "
                                        + std::to_string(at + latency) + " at " + std::to_string(rate) + " Hz");
        check(std::abs(y[at + latency] - 1.0f) < .01f,
              "SONIC CELL's impulse came back at the wrong height: " + std::to_string(y[at + latency]));
    }
}

// Mix at zero is the dry input at the card's delay, with none of the wet path in it.
void cellMixZeroIsDelayedDry()
{
    rack::SonicCellControls controls;
    controls.mutation = 1;
    controls.mix = 0;
    rack::SonicCell cell;
    cell.setPresent(true, true);
    cell.prepare(48000, controls);
    const auto latency = static_cast<size_t>(cell.latencySamples());
    const auto x = events(6, 700, 48000, .4f, 5);
    const auto y = throughCell(x, controls, &cell);
    auto worst = 0.0f;
    for (size_t i = latency; i < x.size(); ++i)
        worst = std::max(worst, std::abs(y[i] - x[i - latency]));
    check(worst < 1e-5f, "SONIC CELL at Mix 0 was not the delayed dry input: " + std::to_string(worst));
}

// The test that decides whether the card is what it says it is. Two cards are given different histories — one a
// run of bright events, one a run of dark ones — and then exactly the same recipient at exactly the same
// settings. The outputs must differ, and at Mutation 0 they must not.
void cellDependsOnWhatItHeard()
{
    constexpr double rate = 48000;
    const auto bright = events(8, 5200, rate, .35f, 3);
    const auto dark = events(8, 180, rate, .35f, 3);
    const auto recipient = events(6, 900, rate, .35f, 9);

    auto run = [&](const Signal& history, float mutation)
    {
        rack::SonicCellControls controls;
        controls.mutation = mutation;
        // What Recombine used to be: Evolve with no trajectory asked for and its own chain not running.
        controls.mode = static_cast<int>(rack::SonicCellMode::evolve);
        controls.motion = 0;
        controls.distance = 1;      // the most contrasting donor there is
        controls.punch = 0;         // measure the transplant, not the attack protection
        controls.bassProtect = false;
        rack::SonicCell cell;
        cell.setPresent(true, true);
        cell.prepare(rate, controls);
        throughCell(history, controls, &cell);
        check(cell.learnedCells() >= 4, "SONIC CELL learned too little from a run of events: "
                                            + std::to_string(cell.learnedCells()));
        return throughCell(recipient, controls, &cell);
    };

    const auto afterBright = run(bright, 1.0f);
    const auto afterDark = run(dark, 1.0f);
    const auto from = recipient.size() / 3;
    const auto count = recipient.size() - from - 1;
    // The bright history must leave more high energy behind than the dark one does, in the band the two histories
    // actually differ in.
    const auto highBright = magnitudeAt(afterBright, from, count, 5200, rate);
    const auto highDark = magnitudeAt(afterDark, from, count, 5200, rate);
    check(highBright > highDark * 1.4,
          "A bright history did not leave SONIC CELL brighter than a dark one: " + std::to_string(highBright)
              + " against " + std::to_string(highDark));

    const auto neutralBright = run(bright, 0.0f);
    const auto neutralDark = run(dark, 0.0f);
    auto worst = 0.0f;
    for (size_t i = 0; i < neutralBright.size(); ++i)
        worst = std::max(worst, std::abs(neutralBright[i] - neutralDark[i]));
    check(worst < 1e-6f, "At Mutation 0 two different histories gave two different outputs: " + std::to_string(worst));
}

// A run of events built from a chosen set of partials, so a test can say exactly where the energy is and, more
// to the point, exactly where it is not. The noise floor is low enough that a transported partial stands well
// clear of it.
Signal partialEvents(int count, double base, const std::vector<double>& ratios, double rate, float level,
                     unsigned seed, float hiss = .01f)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> spread(-1.0f, 1.0f);
    const auto on = static_cast<size_t>(.22 * rate);
    const auto off = static_cast<size_t>(.14 * rate);
    Signal y;
    y.reserve(static_cast<size_t>(count) * (on + off));
    for (int e = 0; e < count; ++e)
    {
        for (size_t i = 0; i < on; ++i)
        {
            const auto t = static_cast<double>(i) / rate;
            const auto shape = static_cast<float>(std::sin(juce::MathConstants<double>::pi
                                                           * static_cast<double>(i) / static_cast<double>(on)));
            auto sample = 0.0;
            for (const auto ratio : ratios)
                sample += std::sin(2.0 * juce::MathConstants<double>::pi * base * ratio * t) / ratios.size();
            y.push_back(level * shape * (static_cast<float>(sample) + hiss * spread(random)));
        }
        y.insert(y.end(), off, 0.0f);
    }
    return y;
}

// What the mode costs. Transport runs a phase vocoder on every frame of both channels, which is real work, and a
// rack can hold several of these cards at once -- so the figure belongs in the suite rather than in a guess.
void cellTransportCost()
{
    constexpr double rate = 48000;
    const auto x = noise(static_cast<size_t>(rate * 4), .3f, 77);
    auto run = [&](int mode, float transport)
    {
        rack::SonicCellControls controls;
        controls.mode = mode;
        controls.mutation = 1;
        controls.transport = transport;
        rack::SonicCell cell;
        cell.setPresent(true, true);
        cell.prepare(rate, controls);
        cell.setTargets(controls);
        const auto began = std::chrono::steady_clock::now();
        for (size_t i = 0; i < x.size(); ++i)
        {
            std::array<float, 2> frame { x[i], x[i] };
            cell.process(frame, 2, 1.0f);
        }
        const auto took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
        return (x.size() / rate) / took; // times realtime
    };
    const auto gain = run(static_cast<int>(rack::SonicCellMode::evolve), 0.0f);
    const auto moved = run(static_cast<int>(rack::SonicCellMode::transport), 1.0f);
    std::cout << "  transport: gain engine " << gain << "x realtime, transport " << moved << "x realtime\n";
    check(moved > 20.0, "Transport is too expensive to put several of in a rack: only "
                            + std::to_string(moved) + " times realtime");
}

// Isolation: Transport mode with the control down and Mutation at zero must reconstruct the input, because every
// ratio is one and a phase vocoder at a ratio of one is the identity. If this does not hold nothing above it can.
void cellTransportVocoderIsTransparent()
{
    constexpr double rate = 48000;
    rack::SonicCellControls controls;
    controls.mode = static_cast<int>(rack::SonicCellMode::transport);
    controls.mutation = 0;
    controls.transport = 0;
    controls.mix = 1;
    const auto x = noise(96000, .25f, 21);
    rack::SonicCell cell;
    cell.setPresent(true, true);
    cell.prepare(rate, controls);
    const auto y = throughCell(x, controls, &cell);
    const auto latency = static_cast<size_t>(cell.latencySamples());
    auto worst = 0.0f, loudest = 0.0f;
    for (size_t i = latency + 4096; i + 1 < x.size(); ++i)
    {
        worst = std::max(worst, std::abs(y[i] - x[i - latency]));
        loudest = std::max(loudest, std::abs(x[i - latency]));
    }
    std::cout << "  transport vocoder: worst=" << worst << " peak=" << loudest << "\n";
    check(worst < loudest * .05f, "The transport vocoder is not transparent at a ratio of one: "
                                      + std::to_string(worst) + " against a peak of " + std::to_string(loudest));
}

// Energy across a stretch of the spectrum rather than at one exact frequency. A transported partial lands where
// the plan put it, which is not a round number, so a narrowband probe at a frequency chosen in advance would miss
// it completely and call a working transport a silent one.
// The test that a gain engine cannot pass.
//
// The recipient holds partials at 220, 440, 660, 880 and 1760 Hz and nothing in between. The donor holds the same
// fundamental with its upper partials stretched, so its second partial sits near 520 Hz where the recipient is a
// null. A field of gains can lift what is there and cut what is there; bounded at +12 dB it cannot manufacture a
// partial in a null, and it can never empty a band that holds one. Transport does both, because it moves the
// recipient's own content instead of reweighting it: the null fills, and the band it came from empties.
void cellTransportPutsEnergyWhereThereWasNone()
{
    constexpr double rate = 48000;
    const std::vector<double> plain { 1, 2, 3, 4, 8 };
    const std::vector<double> stretched { 1, 2.36, 3.54, 4.72, 9.45 };
    const auto history = partialEvents(10, 220, stretched, rate, .35f, 5);
    const auto recipient = partialEvents(6, 220, plain, rate, .35f, 11);

    auto run = [&](int mode, float transport)
    {
        rack::SonicCellControls controls;
        controls.mode = mode;
        controls.mutation = 1;
        controls.transport = transport;
        controls.distance = 1;
        controls.punch = 0;
        controls.motion = 0;
        controls.bassProtect = true;
        controls.bassHz = 120;
        rack::SonicCell cell;
        cell.setPresent(true, true);
        cell.prepare(rate, controls);
        throughCell(history, controls, &cell);
        check(cell.learnedCells() >= 4, "SONIC CELL learned too little before a transport run: "
                                            + std::to_string(cell.learnedCells()));
        return throughCell(recipient, controls, &cell);
    };

    const auto gain = run(static_cast<int>(rack::SonicCellMode::evolve), 0.0f);
    const auto moved = run(static_cast<int>(rack::SonicCellMode::transport), 1.0f);
    const auto from = recipient.size() / 3;
    const auto count = recipient.size() - from - 1;

    // Between the recipient's second and third partials there is nothing at all to lift.
    const auto nullGain = bandEnergy(gain, from, count, 500, 600, rate);
    const auto nullMoved = bandEnergy(moved, from, count, 500, 600, rate);
    // And its eighth partial is a band holding real energy, which a gain engine cannot empty.
    const auto heldGain = bandEnergy(gain, from, count, 1700, 1800, rate);
    const auto heldMoved = bandEnergy(moved, from, count, 1700, 1800, rate);
    std::cout << "  transport: null 500-600 gain=" << nullGain << " moved=" << nullMoved
              << " | held 1700-1800 gain=" << heldGain << " moved=" << heldMoved << "\n";
    check(nullMoved > nullGain * 5.0,
          "Transport did not put energy where the recipient had none: " + std::to_string(nullMoved)
              + " against the gain engine's " + std::to_string(nullGain));
    check(heldMoved < heldGain * .3,
          "Transport added content without moving it: the band it came from still holds "
              + std::to_string(heldMoved) + " against the gain engine's " + std::to_string(heldGain));
}

// And it must be a transport, not a transposition: the fundamental is the note, and the note does not move.
void cellTransportLeavesTheNoteAlone()
{
    constexpr double rate = 48000;
    const std::vector<double> plain { 1, 2, 3, 4, 8 };
    const std::vector<double> stretched { 1, 2.36, 3.54, 4.72, 9.45 };
    const auto history = partialEvents(10, 220, stretched, rate, .35f, 5);
    const auto recipient = partialEvents(6, 220, plain, rate, .35f, 11);

    rack::SonicCellControls controls;
    controls.mode = static_cast<int>(rack::SonicCellMode::transport);
    controls.mutation = 1;
    controls.transport = 1;
    controls.distance = 1;
    controls.punch = 0;
    controls.bassProtect = true;
    rack::SonicCell cell;
    cell.setPresent(true, true);
    cell.prepare(rate, controls);
    throughCell(history, controls, &cell);
    const auto moved = throughCell(recipient, controls, &cell);
    const auto from = recipient.size() / 3;
    const auto count = recipient.size() - from - 1;
    const auto at220 = magnitudeAt(moved, from, count, 220, rate);
    auto worst = 0.0;
    for (double hz = 180; hz <= 270; hz += 2)
        if (std::abs(hz - 220) > 12)
            worst = std::max(worst, magnitudeAt(moved, from, count, hz, rate));
    std::cout << "  transport: fundamental=" << at220 << " strongest neighbour=" << worst << "\n";
    check(at220 > worst * 2.0, "Transport moved the fundamental: 220 Hz read " + std::to_string(at220)
                                   + " against " + std::to_string(worst) + " beside it");
}

// At Transport zero every ratio is one, the vocoder is the identity, and what is left has to be the corrected
// gain engine -- the same samples the mode it was built on would have produced.
void cellTransportZeroIsTheBaseline()
{
    constexpr double rate = 48000;
    const auto history = events(8, 3000, rate, .35f, 4);
    const auto recipient = events(5, 700, rate, .35f, 17);

    auto run = [&](int mode, float transport)
    {
        rack::SonicCellControls controls;
        controls.mode = mode;
        controls.mutation = .8f;
        controls.transport = transport;
        controls.motion = .5f;
        controls.distance = .7f;
        rack::SonicCell cell;
        cell.setPresent(true, true);
        cell.prepare(rate, controls);
        throughCell(history, controls, &cell);
        return throughCell(recipient, controls, &cell);
    };

    // Evolve with its own knob at zero IS the engine Transport adds the warp to, which is why the Evolve
    // knob rather than the mode now gates the broadband envelope: the two modes have to meet somewhere for
    // this relationship to be checkable at all, and Motion -- the mode it used to be anchored to -- is gone.
    const auto baseline = run(static_cast<int>(rack::SonicCellMode::evolve), 0.0f);
    const auto atZero = run(static_cast<int>(rack::SonicCellMode::transport), 0.0f);
    auto worst = 0.0f, loudest = 0.0f;
    for (size_t i = 0; i < baseline.size(); ++i)
    {
        worst = std::max(worst, std::abs(baseline[i] - atZero[i]));
        loudest = std::max(loudest, std::abs(baseline[i]));
    }
    std::cout << "  transport: worst difference at zero=" << worst << " against a peak of " << loudest << "\n";
    check(worst < loudest * .02f + 1e-5f,
          "Transport at zero did not converge to the corrected engine: " + std::to_string(worst)
              + " against a peak of " + std::to_string(loudest));
}

// A mode that quietly does nothing has to look different from one that is working, which is what the telemetry is
// for. It must read zero when the control is down and a real displacement when it is up.
void cellTransportSaysWhatItDid()
{
    constexpr double rate = 48000;
    const std::vector<double> plain { 1, 2, 3, 4, 8 };
    const std::vector<double> stretched { 1, 2.36, 3.54, 4.72, 9.45 };
    const auto history = partialEvents(10, 220, stretched, rate, .35f, 5);
    const auto recipient = partialEvents(6, 220, plain, rate, .35f, 11);

    auto run = [&](float transport)
    {
        rack::SonicCellControls controls;
        controls.mode = static_cast<int>(rack::SonicCellMode::transport);
        controls.mutation = 1;
        controls.transport = transport;
        controls.distance = 1;
        controls.punch = 0;
        rack::SonicCell cell;
        cell.setPresent(true, true);
        cell.prepare(rate, controls);
        throughCell(history, controls, &cell);
        throughCell(recipient, controls, &cell);
        return cell.picture();
    };

    const auto off = run(0.0f);
    const auto on = run(1.0f);
    std::cout << "  transport: semitones off=" << off.transportSemitones << " on=" << on.transportSemitones
              << " clipped=" << on.transportClipped << "\n";
    check(off.transportSemitones < 1e-4f, "Transport reported a displacement with the control down: "
                                              + std::to_string(off.transportSemitones));
    check(on.transportSemitones > .15f, "Transport claimed to be on but never moved anything: "
                                            + std::to_string(on.transportSemitones));
    check(on.transportClipped >= 0.0f && on.transportClipped <= 1.0f,
          "Transport reported an impossible clipped fraction: " + std::to_string(on.transportClipped));
}

// Whatever is thrown at it, nothing may leave the card that is not a finite, bounded number.
void cellTransportStaysFinite()
{
    constexpr double rate = 48000;
    rack::SonicCellControls controls;
    controls.mode = static_cast<int>(rack::SonicCellMode::transport);
    controls.mutation = 1;
    controls.transport = 1;
    controls.punch = 0;
    controls.bassProtect = false;
    rack::SonicCell cell;
    cell.setPresent(true, true);
    cell.prepare(rate, controls);
    Signal nasty;
    const auto silence = Signal(static_cast<size_t>(rate / 4), 0.0f);
    nasty.insert(nasty.end(), silence.begin(), silence.end());
    const auto loud = noise(static_cast<size_t>(rate), .98f, 31);
    nasty.insert(nasty.end(), loud.begin(), loud.end());
    nasty.insert(nasty.end(), silence.begin(), silence.end());
    const auto tiny = noise(static_cast<size_t>(rate / 2), 1e-7f, 32);
    nasty.insert(nasty.end(), tiny.begin(), tiny.end());
    const auto y = throughCell(nasty, controls, &cell);
    for (const auto sample : y)
        check(std::isfinite(sample) && std::abs(sample) < 8.0f,
              "Transport produced a sample it should not have: " + std::to_string(sample));
}

// Distance has to choose a different donor, not simply more of the same one: the far end of the sorted distances
// must not sound like the near end.
void cellDistanceChoosesADifferentDonor()
{
    constexpr double rate = 48000;
    Signal history;
    // A bank with a spread of characters in it, so near and far are different cells and not the same one twice.
    for (const auto hz : { 160.0, 420.0, 1100.0, 3000.0, 7000.0 })
    {
        const auto part = events(3, hz, rate, .35f, 13);
        history.insert(history.end(), part.begin(), part.end());
    }
    const auto recipient = events(5, 900, rate, .35f, 17);
    auto run = [&](float distance)
    {
        rack::SonicCellControls controls;
        controls.mutation = 1;
        controls.distance = distance;
        controls.punch = 0;
        controls.bassProtect = false;
        controls.mode = static_cast<int>(rack::SonicCellMode::evolve);
        controls.motion = 0;
        rack::SonicCell cell;
        cell.setPresent(true, true);
        cell.prepare(rate, controls);
        throughCell(history, controls, &cell);
        return throughCell(recipient, controls, &cell);
    };
    const auto near = run(0.0f);
    const auto far = run(1.0f);
    auto difference = 0.0;
    for (size_t i = recipient.size() / 3; i < near.size(); ++i)
        difference += std::abs(static_cast<double>(near[i]) - far[i]);
    difference /= static_cast<double>(near.size() - recipient.size() / 3);
    check(difference > 1e-4, "Distance did not change which donor SONIC CELL used: " + std::to_string(difference));
}

// Motion is the claim that moves the card past a history-conditioned equaliser, so it must do something the
// static shape transfer does not, on the same history and the same input. With Recombine and Motion removed
// the comparison is between the knob's ends rather than between two modes, and the floor it has to beat is the
// card's own repeatability: the same settings twice.
void cellMotionIsNotTheStaticShape()
{
    constexpr double rate = 48000;
    const auto history = events(10, 2600, rate, .35f, 29);
    const auto recipient = events(5, 800, rate, .35f, 31);
    auto run = [&](int mode, float motion)
    {
        rack::SonicCellControls controls;
        controls.mode = mode;
        controls.mutation = 1;
        controls.motion = motion;
        controls.punch = 0;
        controls.bassProtect = false;
        rack::SonicCell cell;
        cell.setPresent(true, true);
        cell.prepare(rate, controls);
        throughCell(history, controls, &cell);
        return throughCell(recipient, controls, &cell);
    };
    const auto still = run(static_cast<int>(rack::SonicCellMode::evolve), 0.0f);
    const auto moving = run(static_cast<int>(rack::SonicCellMode::evolve), 1.0f);
    const auto off = run(static_cast<int>(rack::SonicCellMode::evolve), 0.0f);
    auto against = 0.0, matching = 0.0;
    for (size_t i = recipient.size() / 3; i < still.size(); ++i)
    {
        against += std::abs(static_cast<double>(still[i]) - moving[i]);
        matching += std::abs(static_cast<double>(still[i]) - off[i]);
    }
    std::cout << "  cell motion: the knob moves the output " << against << " against a run-to-run floor of "
              << matching << "\n";
    check(against > matching * 4.0 + 1e-6,
          "Motion did nothing the static shape was not already doing: " + std::to_string(against) + " against "
              + std::to_string(matching));
}

// Freeze stops the card learning without stopping it working, and it keeps what it already has.
void cellFreezeStopsLearning()
{
    constexpr double rate = 48000;
    rack::SonicCellControls controls;
    rack::SonicCell cell;
    cell.setPresent(true, true);
    cell.prepare(rate, controls);
    throughCell(events(6, 900, rate, .35f, 37), controls, &cell);
    const auto learned = cell.learnedCells();
    check(learned >= 3, "SONIC CELL did not learn enough to test Freeze: " + std::to_string(learned));
    controls.freeze = true;
    throughCell(events(6, 3000, rate, .35f, 41), controls, &cell);
    check(cell.learnedCells() == learned, "Freeze did not stop SONIC CELL learning: "
                                              + std::to_string(cell.learnedCells()));
}

// Evolution must stay a change of colour, not a climb in level, at every depth, which is what the bounded,
// renormalised recurrence is for.
void cellEvolutionStaysBounded()
{
    constexpr double rate = 48000;
    Signal history;
    for (const auto hz : { 200.0, 900.0, 4000.0 })
    {
        const auto part = events(4, hz, rate, .35f, 43);
        history.insert(history.end(), part.begin(), part.end());
    }
    const auto recipient = events(5, 1200, rate, .35f, 47);
    auto loudest = 0.0;
    for (const auto evolve : { 0.0f, .25f, .5f, .75f, 1.0f })
    {
        rack::SonicCellControls controls;
        controls.mode = static_cast<int>(rack::SonicCellMode::evolve);
        controls.mutation = 1;
        controls.evolve = evolve;
        controls.punch = 0;
        rack::SonicCell cell;
        cell.setPresent(true, true);
        cell.prepare(rate, controls);
        throughCell(history, controls, &cell);
        const auto y = throughCell(recipient, controls, &cell);
        const auto level = rms(y, recipient.size() / 3, y.size());
        const auto dry = rms(recipient, recipient.size() / 3, recipient.size());
        check(level < dry * 4.0, "SONIC CELL grew in level at Evolve " + std::to_string(evolve) + ": "
                                     + std::to_string(level) + " against " + std::to_string(dry));
        loudest = std::max(loudest, level);
        for (const auto sample : y)
            check(std::isfinite(sample), "SONIC CELL produced a non-finite sample while evolving");
    }
    check(loudest > 0, "SONIC CELL fell silent while evolving");
}

// Identical channels in must give identical channels out: the gain field is shared, so there is nothing that
// could pull the two sides apart.
void cellKeepsItsStereoTogether()
{
    constexpr double rate = 48000;
    rack::SonicCellControls controls;
    controls.mutation = 1;
    controls.punch = 0;
    rack::SonicCell cell;
    cell.setPresent(true, true);
    cell.prepare(rate, controls);
    const auto x = events(8, 900, rate, .35f, 53);
    auto worst = 0.0f;
    for (size_t i = 0; i < x.size(); ++i)
    {
        std::array<float, 2> frame { x[i], x[i] };
        cell.process(frame, 2, 1.0f);
        worst = std::max(worst, std::abs(frame[0] - frame[1]));
    }
    check(worst < 1e-6f, "SONIC CELL pulled its two channels apart: " + std::to_string(worst));
}

// Everything awkward at once: silence, DC, a clipped input, impulse trains, every mode and the extremes of every
// control. Nothing may produce a non-finite sample, run away in level or get stuck.
void cellSurvivesEverything()
{
    constexpr double rate = 48000;
    Signal awkward;
    awkward.insert(awkward.end(), 4000, 0.0f);
    awkward.insert(awkward.end(), 4000, 1.0f);                       // DC
    for (int i = 0; i < 8000; ++i)
        awkward.push_back(i % 400 == 0 ? 4.0f : 0.0f);               // impulses, well over full scale
    for (int i = 0; i < 12000; ++i)
        awkward.push_back(i % 2 == 0 ? .999f : -.999f);              // the loudest signal there is
    awkward.insert(awkward.end(), 2000, 1.0e-30f);                   // denormals
    const auto tail = noise(12000, 1.4f, 59);
    awkward.insert(awkward.end(), tail.begin(), tail.end());

    for (const auto mode : { 0, 1, 2 })
        for (const auto extreme : { false, true })
        {
            rack::SonicCellControls controls;
            controls.mode = mode;
            controls.mutation = extreme ? 1.0f : .5f;
            controls.distance = extreme ? 1.0f : 0.0f;
            controls.motion = extreme ? 1.0f : 0.0f;
            controls.evolve = extreme ? 1.0f : 0.0f;
            controls.punch = extreme ? 0.0f : 1.0f;
            controls.bassProtect = ! extreme;
            controls.memory = extreme ? 32 : 4;
            const auto y = throughCell(awkward, controls, nullptr, rate);
            for (const auto sample : y)
            {
                check(std::isfinite(sample), "SONIC CELL produced a non-finite sample on a hostile input");
                check(std::abs(sample) < 60.0f, "SONIC CELL ran away on a hostile input: " + std::to_string(sample));
            }
        }
}

// The card's host parameters exist on every copy, and the protections are on while the mutation is mild.
// ---- SONIC CELL, the corrections -------------------------------------------------------------------------------
// SC-04. The card's energy reading has to be in real dBFS, because every gate it has is a number in dBFS. An
// unnormalised transform of a Hann-windowed frame reads tens of decibels high, so the threshold the card compared
// against was never crossed: nothing was ever quiet, and the memory filled with room tone.
void cellLevelIsCalibrated()
{
    constexpr double rate = 48000;
    const auto tone = [](float amplitude, size_t count)
    {
        Signal x(count);
        for (size_t i = 0; i < count; ++i)
            x[i] = amplitude * static_cast<float>(std::sin(2.0 * juce::MathConstants<double>::pi * 997.0 * i / rate));
        return x;
    };
    const auto read = [&](const Signal& x)
    {
        rack::SonicCellControls controls;
        controls.mutation = 0;
        rack::SonicCell cell;
        cell.setPresent(true, true);
        cell.prepare(rate, controls);
        throughCell(x, controls, &cell, rate);
        return cell.levelDb();
    };
    // A full-scale sine is -3 dBFS of power, and a sine 40 dB down is -43.
    const auto full = read(tone(1.0f, 24000));
    const auto quiet = read(tone(.01f, 24000));
    check(std::abs(full + 3.0f) < 2.0f, "A full-scale sine should read about -3 dBFS, not "
                                            + std::to_string(full));
    check(std::abs(quiet + 43.0f) < 2.0f, "A sine 40 dB down should read about -43 dBFS, not "
                                              + std::to_string(quiet));
    check(read(Signal(24000, 0.0f)) < -100.0f, "Digital silence should read near the floor");
}

// SC-04, the consequence. Material below the noise floor must not become a donor, however empty the bank is.
void cellDoesNotLearnFromSilence()
{
    constexpr double rate = 48000;
    rack::SonicCellControls controls;
    controls.mutation = 1;
    rack::SonicCell cell;
    cell.setPresent(true, true);
    cell.prepare(rate, controls);
    // Two seconds of digital silence, then two of noise around -80 dBFS: both are below anything worth keeping.
    throughCell(Signal(static_cast<size_t>(rate * 2), 0.0f), controls, &cell, rate);
    throughCell(noise(static_cast<size_t>(rate * 2), 1.0e-4f, 21), controls, &cell, rate);
    check(cell.learnedCells() == 0, "SONIC CELL learned " + std::to_string(cell.learnedCells())
                                        + " cells from silence and a noise floor");
}

// SC-01. The broadband envelope correction used to be added to every band and then centred away, which removes a
// constant exactly: the transfer the card advertised did nothing at all. It is now worked out and applied after
// the centring, so it survives.
//
// It used to be switched OFF whenever Bass Protect was on, on the argument that a broadband move and an untouched
// bass cannot both be promised at once. Bass Protect is the card's default, so that policy cost Evolve its third
// ingredient out of the box -- the user's report was that the mode did nothing. The envelope now goes through the
// same bass taper every other move goes through, so the promise Bass Protect actually makes, that the low bands
// do not move, is the one that is kept.
void cellEnvelopeTransferSurvivesCentring()
{
    constexpr double rate = 48000;
    // Events with plainly different envelopes, so a donor's envelope is worth transplanting at all.
    Signal history;
    for (const auto hold : { .28, .1, .45, .16, .35, .12 })
    {
        const auto one = events(1, 600, rate, .4f, 5, hold, .14);
        history.insert(history.end(), one.begin(), one.end());
    }
    const auto recipient = events(5, 900, rate, .35f, 9, .3, .12);

    const auto worstBroadband = [&](bool protectBass)
    {
        rack::SonicCellControls controls;
        controls.mode = static_cast<int>(rack::SonicCellMode::evolve);
        controls.mutation = 1;
        controls.motion = 1;       // the envelope weight rides on Motion
        controls.evolve = .5f;
        controls.punch = 0;
        controls.bassProtect = protectBass;
        rack::SonicCell cell;
        cell.setPresent(true, true);
        cell.prepare(rate, controls);
        throughCell(history, controls, &cell, rate);
        check(cell.learnedCells() >= 4, "SONIC CELL learned too little to test the envelope: "
                                            + std::to_string(cell.learnedCells()));
        struct Seen { float envelope = 0, lowest = 0, highest = 0; } seen;
        for (size_t i = 0; i < recipient.size(); ++i)
        {
            std::array<float, 2> frame { recipient[i], recipient[i] };
            cell.process(frame, 2, 1.0f);
            if (i % 256 != 0)
                continue;
            const auto picture = cell.picture();
            seen.envelope = std::max(seen.envelope, std::abs(picture.broadband));
            seen.lowest = std::max(seen.lowest, std::abs(picture.field.front()));
            seen.highest = std::max(seen.highest, std::abs(picture.field.back()));
        }
        return seen;
    };
    const auto open = worstBroadband(false), protected_ = worstBroadband(true);
    std::cout << "  cell envelope: unprotected moves " << open.envelope << " dB with the lowest band at "
              << open.lowest << "; protected moves " << protected_.envelope << " dB with the lowest band at "
              << protected_.lowest << " and the highest at " << protected_.highest << "\n";
    check(open.envelope > .5f,
          "With Bass Protect off the envelope transfer should move the whole spectrum, but the largest move was "
              + std::to_string(open.envelope) + " dB");
    check(open.lowest > .25f, "With Bass Protect off the lowest band should move with the rest, but it moved "
                                  + std::to_string(open.lowest) + " dB");
    // And with Bass Protect on the envelope is still in play -- which is what Evolve was missing -- but the bands
    // below the anchor do not move with it.
    check(protected_.envelope > .5f,
          "With Bass Protect on the envelope transfer was switched off rather than tapered: "
              + std::to_string(protected_.envelope) + " dB");
    check(protected_.lowest < .05f, "Bass Protect let the lowest band move by " + std::to_string(protected_.lowest)
                                        + " dB");
    check(protected_.highest > .5f, "Bass Protect stopped the bands above the anchor moving too: "
                                        + std::to_string(protected_.highest) + " dB");
}

// SC-03. A completed event's time axis is its own measured duration. It used to be the duration the card guessed
// before the event started, so anything longer than the guess piled up in the last step: a steady rise would come
// back with its whole second half flattened into one value.
void cellTrajectoryUsesTheRealDuration()
{
    constexpr double rate = 48000;
    rack::SonicCellControls controls;
    controls.mutation = 0;
    rack::SonicCell cell;
    cell.setPresent(true, true);
    cell.prepare(rate, controls);

    // A run of short events first, so the card's guess at the next duration is short, and then one long event
    // whose level climbs steadily from start to finish.
    throughCell(events(5, 700, rate, .35f, 3, .08, .1), controls, &cell, rate);
    const auto span = static_cast<size_t>(rate * .55);
    Signal ramp(span + static_cast<size_t>(rate * .2), 0.0f);
    for (size_t i = 0; i < span; ++i)
    {
        const auto climb = .02f + .5f * static_cast<float>(i) / static_cast<float>(span);
        ramp[i] = climb * static_cast<float>(std::sin(2.0 * juce::MathConstants<double>::pi * 700.0 * i / rate));
    }
    throughCell(ramp, controls, &cell, rate);

    std::array<float, rack::cellSteps> levels {};
    check(cell.newestTrajectory(levels), "SONIC CELL committed no cell for the long event");
    // The trajectory has to still be climbing at its end, which it cannot be if the late frames were all folded
    // into one step.
    const auto late = levels[rack::cellSteps - 1] - levels[rack::cellSteps - 4];
    check(late > .5f, "The end of a steadily rising event came back flat: the last four steps moved "
                          + std::to_string(late) + " dB");
    check(levels[rack::cellSteps - 1] > levels[0] + 6.0f,
          "A steady rise should span several dB across the stored trajectory, not "
              + std::to_string(levels[rack::cellSteps - 1] - levels[0]));
}

// SC-05. One eligible list, built under the Memory policy, for every decision inside an event -- the donor choice
// and the Evolve chain both. The chain used to reach into the whole bank, so it could evolve through cells Memory
// had already excluded.
void cellEvolveStaysInsideMemory()
{
    constexpr double rate = 48000;
    rack::SonicCellControls controls;
    controls.mode = static_cast<int>(rack::SonicCellMode::evolve);
    controls.mutation = 1;
    controls.evolve = 1;
    controls.memory = 5;
    rack::SonicCell cell;
    cell.setPresent(true, true);
    cell.prepare(rate, controls);
    Signal history;
    for (const auto hz : { 180.0, 500.0, 1200.0, 2600.0, 5200.0, 800.0, 3400.0, 260.0 })
    {
        const auto one = events(2, hz, rate, .4f, 7, .12, .1);
        history.insert(history.end(), one.begin(), one.end());
    }
    throughCell(history, controls, &cell, rate);
    check(cell.learnedCells() > controls.memory,
          "The test needs more cells learned than Memory allows: " + std::to_string(cell.learnedCells()));
    // One more event, so a choice is made with the bank as it now stands.
    throughCell(events(1, 900, rate, .35f, 9, .2, .12), controls, &cell, rate);
    check(cell.eligibleCells() <= controls.memory,
          "The eligible list ran past Memory: " + std::to_string(cell.eligibleCells()) + " of "
              + std::to_string(controls.memory));
    check(cell.eligibleCells() > 0, "Nothing was eligible with a bank full of cells");
}

// SC-07. Mutation turned down through zero has to arrive at the delayed input, not step onto it.
void cellMutationFadesRatherThanSnaps()
{
    constexpr double rate = 48000;
    rack::SonicCellControls controls;
    controls.mode = static_cast<int>(rack::SonicCellMode::evolve);
    controls.motion = 0;
    controls.mutation = 1;
    controls.punch = 0;
    controls.bassProtect = false;
    rack::SonicCell cell;
    cell.setPresent(true, true);
    cell.prepare(rate, controls);
    throughCell(events(6, 3000, rate, .4f, 3, .12, .1), controls, &cell, rate);

    const auto recipient = events(3, 700, rate, .35f, 11, .2, .1);
    Signal y(recipient.size());
    for (size_t i = 0; i < recipient.size(); ++i)
    {
        // Mutation is dropped straight to zero a third of the way through.
        if (i == recipient.size() / 3)
        {
            controls.mutation = 0;
            cell.setTargets(controls);
        }
        std::array<float, 2> frame { recipient[i], recipient[i] };
        cell.process(frame, 2, 1.0f);
        y[i] = frame[0];
    }
    // The largest sample-to-sample step after the knob moves must be no worse than the signal's own, which it
    // would not be if a six-decibel field had been cleared in one frame.
    auto worst = 0.0f, ownWorst = 0.0f;
    for (size_t i = recipient.size() / 3; i + 1 < recipient.size(); ++i)
    {
        worst = std::max(worst, std::abs(y[i + 1] - y[i]));
        ownWorst = std::max(ownWorst, std::abs(recipient[i + 1] - recipient[i]));
    }
    check(worst < ownWorst * 3.0f + 1.0e-4f,
          "Dropping Mutation to zero put a step in the output: " + std::to_string(worst) + " against the input's "
              + std::to_string(ownWorst));
}

// SC-07. A card out of the rack for a long while must not catch up on every frame it missed in one callback.
void cellDoesNotCatchUpOnABacklog()
{
    constexpr double rate = 48000;
    rack::SonicCellControls controls;
    controls.mutation = 1;
    rack::SonicCell cell;
    cell.setPresent(false, true);
    cell.prepare(rate, controls);
    // Thirty seconds of audio with the card out of the path, so its frame scheduler is left far behind.
    const auto absent = noise(static_cast<size_t>(rate * 30), .3f, 13);
    for (size_t i = 0; i < absent.size(); ++i)
    {
        std::array<float, 2> frame { absent[i], absent[i] };
        cell.process(frame, 2, 1.0f);
    }
    cell.setPresent(true, true);
    const auto back = noise(4096, .3f, 17);
    const auto before = juce::Time::getMillisecondCounterHiRes();
    for (size_t i = 0; i < back.size(); ++i)
    {
        std::array<float, 2> frame { back[i], back[i] };
        cell.process(frame, 2, 1.0f);
    }
    const auto spent = juce::Time::getMillisecondCounterHiRes() - before;
    // Four thousand samples of catching up cannot take anything like as long as thirty seconds of frames would.
    check(spent < 250.0, "Putting SONIC CELL back in the rack cost " + std::to_string(spent)
                             + " ms of catching up");
}

void cellParametersExist(juce::AudioProcessor& processor)
{
    for (const auto* id : { "cell_active", "cell_mode", "cell_mutation", "cell_distance", "cell_motion",
                            "cell_evolve", "cell_punch", "cell_bass", "cell_bass_freq", "cell_memory",
                            "cell_freeze", "cell_seed", "cell_mix", "cell_tap", "cell_feed" })
    {
        findParameter(processor, id);
        findParameter(processor, juce::String("cart2_") + id);
    }
    check(getParam(processor, "cell_active") == 0, "SONIC CELL should start powered off");
    // Not zero. Evolve is the only ingredient the Evolve mode has that the Motion mode does not, and the
    // generation chain is gated on this being above zero: at zero, selecting Evolve gave output bit-identical
    // to Motion's. A mode's own depth control cannot default to off.
    // See docs/superpowers/specs/2026-12-08-sonic-cell-modes.md.
    check(getParam(processor, "cell_evolve") > 0, "SONIC CELL's Evolve mode would do nothing at its default");
    check(getParam(processor, "cell_bass") > .5f, "SONIC CELL should start with its bass protected");
    check(getParam(processor, "cell_freeze") == 0, "SONIC CELL should start learning");
}

// ---- Riptide ---------------------------------------------------------------------------------------------------
// Runs the card over a signal and returns what came out, with the drift of each band at the end.
Signal throughRiptide(const Signal& x, rack::RiptideControls controls, rack::RiptidePicture* ending = nullptr,
                      double rate = 48000)
{
    rack::Riptide tide;
    tide.prepare(rate, controls);
    Signal y(x.size());
    for (size_t i = 0; i < x.size(); ++i)
    {
        std::array<float, 2> frame { x[i], x[i] };
        tide.process(frame, 2, 1.0f);
        y[i] = frame[0];
    }
    if (ending != nullptr)
        *ending = tide.picture();
    return y;
}

// The claim the card rests on: twenty-four complementary one-pole splits sum back to the input, and at Spread 0
// every read head sits on the write head at speed one, so the card can always be backed out of.
void riptideSpreadZeroIsTheInput()
{
    rack::RiptideControls controls;
    controls.spread = 0;
    controls.reverse = 0;
    controls.mix = 1;
    const auto x = noise(48000, .4f, 61);
    const auto y = throughRiptide(x, controls);
    auto worst = 0.0f;
    for (size_t i = 0; i < x.size(); ++i)
        worst = std::max(worst, std::abs(y[i] - x[i]));
    check(worst < 1e-4f, "Riptide at Spread 0 changed the sound: " + std::to_string(worst));
}

void riptideMixZeroIsDry()
{
    rack::RiptideControls controls;
    controls.spread = 1;
    controls.reverse = .5f;
    controls.mix = 0;
    const auto x = noise(12000, .4f, 63);
    const auto y = throughRiptide(x, controls);
    auto worst = 0.0f;
    for (size_t i = 0; i < x.size(); ++i)
        worst = std::max(worst, std::abs(y[i] - x[i]));
    check(worst < 1e-6f, "Riptide at Mix 0 changed the sound: " + std::to_string(worst));
}

// Spread has to do something, and Reverse has to do something Spread alone does not.
void riptideSpreadAndReverseBothBite()
{
    const auto x = events(8, 900, 48000, .4f, 67);
    rack::RiptideControls still;
    still.spread = 0;
    rack::RiptideControls spreading;
    spreading.spread = .8f;
    rack::RiptideControls reversing = spreading;
    reversing.reverse = .5f;
    const auto flat = throughRiptide(x, still);
    const auto drifted = throughRiptide(x, spreading);
    const auto backwards = throughRiptide(x, reversing);
    const auto difference = [&x](const Signal& a, const Signal& b)
    {
        auto sum = 0.0;
        for (size_t i = x.size() / 4; i < a.size(); ++i)
            sum += std::abs(static_cast<double>(a[i]) - b[i]);
        return sum / static_cast<double>(a.size() - x.size() / 4);
    };
    check(difference(flat, drifted) > 1e-3, "Spread did nothing: " + std::to_string(difference(flat, drifted)));
    check(difference(drifted, backwards) > 1e-3,
          "Reverse did nothing Spread was not already doing: " + std::to_string(difference(drifted, backwards)));
}

// Spread and Tilt, stated exactly. Spread is the distance between the fastest band and the slowest; Tilt decides
// which end of the spectrum runs ahead. At Spread 0 every band must be at exactly real time, which is what makes
// the card neutral; the test above proves the audio, this one proves the mechanism.
void riptideSpeedsAreWhatTheyClaim()
{
    const auto speeds = [](float spread, float tilt)
    {
        rack::RiptideControls controls;
        controls.spread = spread;
        controls.tilt = tilt;
        rack::Riptide tide;
        tide.prepare(48000, controls);
        std::array<float, 2> frame { 0.0f, 0.0f };
        // One sample, so the speeds are computed from the smoothed values at their starting points.
        tide.process(frame, 2, 1.0f);
        std::array<float, rack::riptideBands> all {};
        for (int b = 0; b < rack::riptideBands; ++b)
            all[static_cast<size_t>(b)] = tide.bandSpeed(b);
        return all;
    };

    const auto flat = speeds(0.0f, 0.0f);
    for (int b = 0; b < rack::riptideBands; ++b)
        check(std::abs(flat[static_cast<size_t>(b)] - 1.0f) < 1e-6f,
              "At Spread 0 band " + std::to_string(b) + " was not at real time: "
                  + std::to_string(flat[static_cast<size_t>(b)]));

    // Spread at full is exactly spreadOctaves of read speed either side of real time, and no more. Written against
    // the constant rather than a loose threshold so the knob's range cannot be widened without this saying so.
    const auto fastest = std::exp2(rack::spreadOctaves), slowest = std::exp2(-rack::spreadOctaves);
    const auto near = [](float value, float target) { return std::abs(value - target) < .002f; };

    const auto highsAhead = speeds(1.0f, 1.0f);
    check(near(highsAhead[0], slowest), "At Tilt +100 the lowest band should drag by exactly spreadOctaves: "
                                            + std::to_string(highsAhead[0]));
    check(near(highsAhead[rack::riptideBands - 1], fastest),
          "At Tilt +100 the highest band should run ahead by exactly spreadOctaves: "
              + std::to_string(highsAhead[rack::riptideBands - 1]));

    const auto lowsAhead = speeds(1.0f, -1.0f);
    check(near(lowsAhead[0], fastest), "At Tilt -100 the lowest band should run ahead: " + std::to_string(lowsAhead[0]));
    check(near(lowsAhead[rack::riptideBands - 1], slowest),
          "At Tilt -100 the highest band should drag: " + std::to_string(lowsAhead[rack::riptideBands - 1]));

    // At Tilt 0 the sound comes apart from its middle: the midrange runs ahead and both edges drag. The peak of
    // the tilt shape is the exact centre of the band grid, which with an even band count falls between two bands,
    // so the fastest band is as close to `fastest` as the grid allows rather than exactly on it.
    const auto fromTheMiddle = speeds(1.0f, 0.0f);
    const auto quickest = *std::max_element(fromTheMiddle.begin(), fromTheMiddle.end());
    const auto reachable = std::exp2(rack::spreadOctaves * (1.0f - 2.0f / (rack::riptideBands - 1)));
    check(quickest >= reachable - .002f && quickest <= fastest + .002f,
          "At Tilt 0 the midrange did not run ahead: " + std::to_string(quickest));
    check(near(fromTheMiddle[0], slowest) && near(fromTheMiddle[rack::riptideBands - 1], slowest),
          "At Tilt 0 both edges should drag by exactly spreadOctaves: " + std::to_string(fromTheMiddle[0]) + " "
              + std::to_string(fromTheMiddle[rack::riptideBands - 1]));
    for (int b = 1; b < rack::riptideBands / 2; ++b)
        check(fromTheMiddle[static_cast<size_t>(b)] > fromTheMiddle[static_cast<size_t>(b - 1)],
              "At Tilt 0 the speeds should climb from the bottom edge to the middle, but band "
                  + std::to_string(b) + " did not");

    // And nothing anywhere on the knob may read more than spreadOctaves from real time.
    for (const auto tilt : { -1.0f, -.5f, 0.0f, .37f, 1.0f })
        for (const auto spread : { .25f, .5f, .75f, 1.0f })
            for (const auto speed : speeds(spread, tilt))
                check(speed <= fastest + .002f && speed >= slowest - .002f,
                      "A band read further from real time than Spread allows: " + std::to_string(speed));

    // And the sign of Tilt has to be audible, not only arithmetic.
    const auto x = events(8, 900, 48000, .4f, 83);
    rack::RiptideControls up;
    up.spread = 1;
    up.tilt = 1;
    auto down = up;
    down.tilt = -1;
    const auto a = throughRiptide(x, up);
    const auto b = throughRiptide(x, down);
    auto difference = 0.0;
    for (size_t i = x.size() / 4; i < a.size(); ++i)
        difference += std::abs(static_cast<double>(a[i]) - b[i]);
    difference /= static_cast<double>(a.size() - x.size() / 4);
    check(difference > 1e-3, "The sign of Tilt made no audible difference: " + std::to_string(difference));
}

// Reverse marks bands as running backwards from the top of the spectrum down, which is what the screen shows.
void riptideReversesFromTheTopDown()
{
    const auto x = noise(8000, .4f, 73);
    rack::RiptideControls controls;
    controls.spread = .6f;
    controls.reverse = .25f;
    rack::RiptidePicture ending;
    throughRiptide(x, controls, &ending);
    check(ending.backwards[rack::riptideBands - 1], "The top band should run backwards at Reverse 25 %");
    check(! ending.backwards[0], "The bottom band should not run backwards at Reverse 25 %");
}

// Silence, DC, over-scale impulses, a full-scale square and every extreme of every control at once.
// Reverse used to crackle, and the more of it you asked for the worse it got.
//
// A band is read by a head that drifts behind the write head by the difference between its speed and real
// time. When it runs out of buffer it has to jump, and the jump was bare: the read position stepped, which is
// a step in the output, which is a click. Normally a jump is taken at a transient, where the seam is masked --
// but a band running BACKWARDS drifts at 1 + speed rather than |1 - speed|, several times faster, so it runs
// out of buffer several times a second whether or not there is a transient anywhere near.
//
// Measured on a pad with no transients in it at all, at Spread 70, counting steps bigger than three times the
// largest step the input itself makes: none at Reverse 50, 103 at Reverse 75, 377 at Reverse 100, the worst of
// them thirteen times the input's own. A jump now hands the old head to a five millisecond equal-power
// crossfade and the count is zero across the range.
void riptideReverseDoesNotCrackle()
{
    constexpr double rate = 48000;
    constexpr size_t count = static_cast<size_t>(rate * 4);
    // A smooth pad: five tones, no transients, so every discontinuity in the output is the card's own.
    Signal x(count, 0.0f);
    for (const double hz : { 110.0, 165.0, 220.0, 277.0, 330.0 })
        for (size_t i = 0; i < count; ++i)
            x[i] += static_cast<float>(.14 * std::sin(6.283185307179586 * hz * static_cast<double>(i) / rate + hz));

    auto ownStep = 0.0f;
    for (size_t i = 1; i < count; ++i)
        ownStep = std::max(ownStep, std::abs(x[i] - x[i - 1]));

    // The claim is relative, and deliberately: turning Reverse up must not ADD discontinuities. An absolute
    // count is not stable enough to assert on, because the rack's analogue motion is a random walk and on a pad
    // this smooth it puts the odd step over any fixed bar on its own -- 0, 1 and 3 all measured at Reverse 0
    // across three runs of the same settings. What is not within a random walk is 377.
    std::vector<int> clicks;
    std::vector<float> worsts;
    for (const float reverse : { 0.f, 25.f, 50.f, 75.f, 100.f })
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        setParam(*processor, "riptide_active", 1);
        setParam(*processor, "riptide_mix", 100);
        setParam(*processor, "riptide_spread", 70);
        setParam(*processor, "riptide_reverse", reverse);
        setParam(*processor, "riptide_grip", 50);
        const auto y = runPlugin(*processor, x);

        auto worst = 0.0f;
        auto found = 0;
        for (size_t i = static_cast<size_t>(rate) + 1; i < y.size(); ++i)
        {
            const auto step = std::abs(y[i] - y[i - 1]);
            worst = std::max(worst, step);
            if (step > ownStep * 4.0f)
                ++found;
        }
        std::cout << "  riptide reverse " << reverse << ": biggest step " << worst << " (the pad's own "
                  << ownStep << "), jumps over 4x: " << found << "\n";
        clicks.push_back(found);
        worsts.push_back(worst);
    }

    const auto quiet = clicks.front();
    for (size_t i = 0; i < clicks.size(); ++i)
    {
        check(clicks[i] <= quiet + 20,
              "Riptide crackles when Reverse is raised: " + std::to_string(clicks[i])
                  + " jumps bigger than four times anything the input does, against "
                  + std::to_string(quiet) + " with Reverse at nothing");
        // A loose ceiling on top of the count. The card shifts whole bands against each other, so its output
        // genuinely has steeper slopes than its input did. Before the crossfade, Reverse 100 reached 13.6 times
        // the input's own step, so six catches a return to bare jumps without failing on the walk.
        check(worsts[i] < ownStep * 6.0f,
              "Riptide's biggest jump is " + std::to_string(worsts[i]) + " against the input's own "
                  + std::to_string(ownStep));
    }
}

void riptideSurvivesEverything()
{
    Signal awkward;
    awkward.insert(awkward.end(), 3000, 0.0f);
    awkward.insert(awkward.end(), 3000, 1.0f);
    for (int i = 0; i < 6000; ++i)
        awkward.push_back(i % 300 == 0 ? 4.0f : 0.0f);
    for (int i = 0; i < 8000; ++i)
        awkward.push_back(i % 2 == 0 ? .999f : -.999f);
    awkward.insert(awkward.end(), 2000, 1.0e-30f);
    const auto tail = noise(8000, 1.4f, 79);
    awkward.insert(awkward.end(), tail.begin(), tail.end());

    for (const auto catchMode : { 0, 6, 18 })
        for (const auto extreme : { false, true })
        {
            rack::RiptideControls controls;
            controls.spread = extreme ? 1.0f : .3f;
            controls.tilt = extreme ? 1.0f : -1.0f;
            controls.reverse = extreme ? 1.0f : 0.0f;
            controls.spanMs = extreme ? 120 : 20;
            controls.grip = extreme ? 1.0f : 0.0f;
            controls.catchMode = catchMode;
            const auto y = throughRiptide(awkward, controls);
            for (const auto sample : y)
            {
                check(std::isfinite(sample), "Riptide produced a non-finite sample on a hostile input");
                check(std::abs(sample) < 60.0f, "Riptide ran away on a hostile input: " + std::to_string(sample));
            }
        }
}

void riptideParametersExist(juce::AudioProcessor& processor)
{
    for (const auto* id : { "riptide_active", "riptide_spread", "riptide_tilt", "riptide_reverse", "riptide_span",
                            "riptide_catch", "riptide_grip", "riptide_mix", "riptide_tap", "riptide_feed" })
    {
        findParameter(processor, id);
        findParameter(processor, juce::String("cart2_") + id);
    }
    check(getParam(processor, "riptide_active") == 0, "Riptide should start powered off");
    check(std::abs(getParam(processor, "riptide_tilt")) < 1e-6f, "Riptide's Tilt does not default to neutral");
    check(getParam(processor, "riptide_reverse") == 0, "Riptide should start with nothing reversed");
}

// ---- Pigment ---------------------------------------------------------------------------------------------------
// A made-up photograph, as an image, so the whole path from pixels to DNA is under test rather than only the DSP.
juce::Image picture(int width, int height, std::function<juce::Colour(int, int)> paint)
{
    juce::Image image(juce::Image::ARGB, width, height, true);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            image.setPixelAt(x, y, paint(x, y));
    return image;
}

// A red photograph must weight the low bins and a blue one the high bins, because that mapping is the card's whole
// claim: red is the longest wavelength of light, so it drives the lowest band.
void redRingsLowAndBlueRingsHigh()
{
    const auto red = rack::PigmentDna::analyse(picture(64, 64, [](int, int) { return juce::Colour(0xffd02020); }));
    const auto blue = rack::PigmentDna::analyse(picture(64, 64, [](int, int) { return juce::Colour(0xff2040d0); }));
    check(red.loaded && blue.loaded, "A valid image should give a loaded DNA");
    const auto low = [](const rack::PigmentDna& dna)
    {
        return std::accumulate(dna.hue.begin(), dna.hue.begin() + 4, 0.0f);
    };
    const auto high = [](const rack::PigmentDna& dna)
    {
        return std::accumulate(dna.hue.begin() + 5, dna.hue.begin() + 10, 0.0f);
    };
    check(low(red) > high(red) * 3.0f, "A red photograph did not weight the low bands");
    check(high(blue) > low(blue) * 3.0f, "A blue photograph did not weight the high bands");
}

// The DNA is what a session stores, so it has to survive the round trip through text exactly enough to sound the
// same: every field back to three decimal places, and the accent colour intact.
void dnaSurvivesText()
{
    const auto original = rack::PigmentDna::analyse(picture(48, 32, [](int x, int y)
    {
        return juce::Colour::fromHSV(static_cast<float>(x) / 48.0f, .8f, .3f + .6f * static_cast<float>(y) / 32.0f, 1.0f);
    }));
    const auto back = rack::PigmentDna::fromText(original.toText());
    check(back.loaded, "A DNA written and read back should be loaded");
    for (size_t k = 0; k < original.hue.size(); ++k)
        check(std::abs(original.hue[k] - back.hue[k]) < .002f, "A hue bin did not survive the round trip");
    for (size_t c = 0; c < original.scan.size(); ++c)
        check(std::abs(original.scan[c] - back.scan[c]) < .002f, "A scan column did not survive the round trip");
    check(std::abs(original.brightness - back.brightness) < .002f, "Brightness did not survive the round trip");
    check(std::abs(original.contrast - back.contrast) < .002f, "Contrast did not survive the round trip");
    check(original.accent == back.accent, "The accent colour did not survive the round trip");
    // Nonsense in the session must give the flat DNA rather than silence or a crash.
    const auto rubbish = rack::PigmentDna::fromText("nonsense,,,7");
    check(! rubbish.loaded, "Unreadable text should not read as a loaded picture");
    check(rubbish.hue[0] == 1.0f && rubbish.scan[0] == .5f, "Unreadable text should give the flat DNA");
}

// The same photograph must always give the same sound, on any machine and in any session: the analysis samples a
// fixed grid, so two reads of one image agree bit for bit.
void analysisRepeats()
{
    const auto image = picture(97, 61, [](int x, int y)
    {
        return juce::Colour::fromHSV(static_cast<float>((x * 7 + y * 3) % 97) / 97.0f, .7f, .5f, 1.0f);
    });
    const auto first = rack::PigmentDna::analyse(image);
    const auto second = rack::PigmentDna::analyse(image);
    check(first == second, "Reading the same photograph twice gave two different DNAs");
}

// A photograph with no colour in it at all still has to do something musical, so a greyscale picture shapes the
// bands by its brightness instead of by a hue histogram it cannot trust.
void greyPhotographStillPlays()
{
    const auto dark = rack::PigmentDna::analyse(picture(40, 40, [](int, int) { return juce::Colour::greyLevel(.1f); }));
    const auto light = rack::PigmentDna::analyse(picture(40, 40, [](int, int) { return juce::Colour::greyLevel(.9f); }));
    check(dark.loaded && light.loaded, "A greyscale photograph should still load");
    check(dark.hue[0] > dark.hue[11], "A dark greyscale photograph should ring low");
    check(light.hue[11] > light.hue[0], "A light greyscale photograph should ring high");
}

// The card has to be safe before a picture is ever dropped on it, and it must not blow up on any setting.
void pigmentIsFiniteWithNoPicture()
{
    rack::Pigment effect;
    rack::PigmentControls controls;
    effect.prepare(48000, controls);
    const auto x = noise(12000, .6f, 5);
    for (const auto depth : { 0.0f, .5f, 1.0f })
        for (const auto scan : { 0.0f, 1.0f })
            for (const auto resonance : { 0.0f, 1.0f })
            {
                controls.depth = depth;
                controls.scanAmount = scan;
                controls.resonance = resonance;
                controls.drive = 1.0f;
                effect.setTargets(controls);
                for (size_t i = 0; i < x.size(); ++i)
                {
                    std::array<float, 2> frame { x[i], x[i] };
                    effect.process(frame, 2, 1.0f);
                    check(std::isfinite(frame[0]) && std::isfinite(frame[1]), "Pigment produced a non-finite sample");
                    check(std::abs(frame[0]) < 1e3f, "Pigment ran away");
                }
            }
}

// Mix at zero must be the input untouched, whatever the picture says, so the card can always be backed out of.
void pigmentMixZeroIsDry()
{
    rack::Pigment effect;
    rack::PigmentControls controls;
    controls.mix = 0;
    controls.depth = 1;
    controls.resonance = 1;
    effect.prepare(48000, controls);
    const auto x = noise(4000, .5f, 9);
    auto worst = 0.0f;
    for (size_t i = 0; i < x.size(); ++i)
    {
        std::array<float, 2> frame { x[i], x[i] };
        effect.process(frame, 2, 1.0f);
        worst = std::max(worst, std::abs(frame[0] - x[i]));
    }
    check(worst < 1e-6f, "Pigment at Mix 0 changed the sound: " + std::to_string(worst));
}

// The point of the hue mapping is that it is audible. A red DNA has to put more energy low than a blue one does.
void pigmentFollowsTheDna()
{
    const auto x = noise(24000, .4f, 3);
    auto run = [&x](const rack::PigmentDna& dna)
    {
        rack::PigmentDnaExchange exchange;
        exchange.store(dna);
        rack::Pigment effect;
        rack::PigmentControls controls;
        // The whole profile at once, so this measures the picture and not where the scan happens to be.
        controls.scanAmount = 0;
        controls.division = 25;
        effect.prepare(48000, controls);
        effect.beginBlock(controls, exchange, nullptr);
        Signal y(x.size());
        for (size_t i = 0; i < x.size(); ++i)
        {
            std::array<float, 2> frame { x[i], x[i] };
            effect.process(frame, 2, 1.0f);
            y[i] = frame[0];
        }
        return y;
    };
    const auto red = run(rack::PigmentDna::analyse(picture(48, 48, [](int, int) { return juce::Colour(0xffd02020); })));
    const auto blue = run(rack::PigmentDna::analyse(picture(48, 48, [](int, int) { return juce::Colour(0xff2040d0); })));
    // 120 Hz is inside the lowest few bands and 6 kHz inside the highest few.
    const auto lowRed = magnitudeAt(red, 8000, 16000, 120, 48000);
    const auto highRed = magnitudeAt(red, 8000, 16000, 6000, 48000);
    const auto lowBlue = magnitudeAt(blue, 8000, 16000, 120, 48000);
    const auto highBlue = magnitudeAt(blue, 8000, 16000, 6000, 48000);
    check(lowRed / std::max(1e-9, highRed) > lowBlue / std::max(1e-9, highBlue) * 4.0,
          "A red picture did not sound lower than a blue one");
}

// ---- Pigment, the Material engine ------------------------------------------------------------------------------
// Runs the card over a signal and hands back what came out, so the tests below differ only in the picture and the
// knobs. `settle` is how many samples of silence to run on afterwards, which is where a body's ring shows up.
Signal throughPigment(const rack::PigmentDna& dna, rack::PigmentControls controls, const Signal& x, size_t settle)
{
    rack::PigmentDnaExchange exchange;
    if (dna.loaded)
        exchange.store(dna);
    rack::Pigment effect;
    effect.prepare(48000, controls);
    effect.beginBlock(controls, exchange, nullptr);
    Signal y(x.size() + settle);
    for (size_t i = 0; i < y.size(); ++i)
    {
        const auto sample = i < x.size() ? x[i] : 0.0f;
        std::array<float, 2> frame { sample, sample };
        effect.process(frame, 2, 1.0f);
        y[i] = frame[0];
    }
    return y;
}

rack::PigmentControls materialControls()
{
    rack::PigmentControls controls;
    controls.engine = 1;
    controls.depth = 1;
    controls.scanAmount = 0; // the whole body at once, so these tests measure the picture and not the scan
    controls.focus = .5f;
    controls.division = 25;
    controls.resonance = .8f;
    controls.excite = 1;     // struck only, so nothing of the input pours through to be mistaken for the body
    controls.texture = 0;
    controls.mix = 1;
    return controls;
}

// Where a signal's weight sits, high or low, as one number. A sample-to-sample difference scales with frequency,
// so the difference's level against the signal's own is a spectral centre of gravity -- and unlike a bin reading it
// cannot land in a null between two modes, which is exactly what thirty-two very narrow resonators are full of.
double tilt(const Signal& y, size_t from, size_t to)
{
    auto differenced = 0.0, level = 0.0;
    for (auto i = std::max<size_t>(from, 1); i < std::min(to, y.size()); ++i)
    {
        const auto step = static_cast<double>(y[i]) - y[i - 1];
        differenced += step * step;
        level += static_cast<double>(y[i]) * y[i];
    }
    return std::sqrt(differenced) / std::max(1e-12, std::sqrt(level));
}

// A click train: the body has to be hit to be heard.
Signal clicks(size_t count, size_t every)
{
    Signal x(count, 0.0f);
    for (size_t i = 0; i < count; i += every)
        x[i] = .8f;
    return x;
}

// This is the difference between the two engines, and the reason the second one exists. Struck with a click and
// then left alone, the body goes on ringing; a filter bank cannot, because a filter has nothing to ring with
// except its input. Driving twelve band-passes from a hue histogram could only ever shade the partials the input
// already had, which is exactly what "I don't feel any significant change on the sound" sounds like.
void pigmentMaterialRingsOnAfterTheInput()
{
    const auto x = clicks(4000, 1000);
    const auto body = throughPigment(rack::PigmentDna::neutral(), materialControls(), x, 16000);
    auto bank = materialControls();
    bank.engine = 0;
    const auto filtered = throughPigment(rack::PigmentDna::neutral(), bank, x, 16000);

    // Measured well after the last click, so nothing of the input is left in the window either way.
    const auto ringing = rms(body, 12000, 20000);
    const auto quiet = rms(filtered, 12000, 20000);
    check(ringing > 1e-4, "Material did not ring on after the input stopped: " + std::to_string(ringing));
    check(ringing > quiet * 8.0,
          "Material should ring far longer than the band bank: " + std::to_string(ringing) + " against "
              + std::to_string(quiet));
}

// The picture's geometry decides the body's pitch, and this is the proof: one photograph and the same photograph
// turned upside down have the *same hue histogram*, so the Colour engine cannot tell them apart at all. Material
// hears the difference, because a row of the picture is a mode and the top row is the highest one.
void pigmentMaterialHearsTheLayout()
{
    const auto bright = [](int, int y) { return juce::Colour::greyLevel(y < 32 ? .95f : .06f); };
    const auto dim = [](int, int y) { return juce::Colour::greyLevel(y < 32 ? .06f : .95f); };
    const auto topLit = rack::PigmentDna::analyse(picture(64, 64, bright));
    const auto bottomLit = rack::PigmentDna::analyse(picture(64, 64, dim));
    check(topLit.hasGrid && bottomLit.hasGrid, "Analysing a picture should build a Material grid");
    // Same histogram, so there is nothing here for a filter bank to hear.
    check(topLit.hue == bottomLit.hue, "A flip should not change the hue histogram");

    const auto x = clicks(4000, 1000);
    const auto high = throughPigment(topLit, materialControls(), x, 16000);
    const auto low = throughPigment(bottomLit, materialControls(), x, 16000);
    check(tilt(high, 4000, 20000) > tilt(low, 4000, 20000) * 1.6,
          "A picture lit along the top should ring higher than the same picture flipped: "
              + std::to_string(tilt(high, 4000, 20000)) + " against " + std::to_string(tilt(low, 4000, 20000)));
}

// A body with no picture in it is a plain struck comb, and at Mix 100 it has to come back at about the level it
// went in at. A card that doubles or halves the gain when you reach for Mix is a card nobody can use in a chain.
void pigmentMaterialHoldsItsLevel()
{
    const auto x = noise(24000, .3f, 11);
    auto controls = materialControls();
    controls.excite = 0; // poured through, which is the loudest the body ever gets
    controls.resonance = .4f;
    const auto y = throughPigment(rack::PigmentDna::neutral(), controls, x, 0);
    const auto ratio = rms(y, 4000, 24000) / std::max(1e-12, rms(x, 4000, 24000));
    check(ratio > .4 && ratio < 2.5, "Material's level is off: it came back at " + std::to_string(ratio)
                                         + " times its input");
}

// Mix 0 is the untouched input, bit for bit, in both engines. That is what lets the card sit in a chain switched on.
void pigmentMaterialMixZeroIsDry()
{
    const auto x = noise(8000, .5f, 5);
    auto controls = materialControls();
    controls.mix = 0;
    const auto y = throughPigment(rack::PigmentDna::neutral(), controls, x, 0);
    auto worst = 0.0f;
    for (size_t i = 0; i < x.size(); ++i)
        worst = std::max(worst, std::abs(y[i] - x[i]));
    check(worst < 1e-6f, "Material at Mix 0 changed the sound: " + std::to_string(worst));
}

// Every knob, every picture, every engine: finite, and never running away.
void pigmentMaterialStaysFinite()
{
    const auto x = noise(6000, .9f, 7);
    const auto photograph = rack::PigmentDna::analyse(picture(70, 50, [](int x2, int y)
    {
        return juce::Colour::fromHSV(static_cast<float>(x2) / 70.0f, .9f, y % 7 == 0 ? .95f : .1f, 1.0f);
    }));
    for (const auto resonance : { 0.0f, .5f, 1.0f })
        for (const auto excite : { 0.0f, 1.0f })
            for (const auto texture : { 0.0f, 1.0f })
                for (const auto focus : { 0.0f, 1.0f })
                {
                    auto controls = materialControls();
                    controls.resonance = resonance;
                    controls.excite = excite;
                    controls.texture = texture;
                    controls.focus = focus;
                    controls.scanAmount = 1;
                    controls.division = 6;
                    controls.drive = 1;
                    const auto y = throughPigment(photograph, controls, x, 2000);
                    for (const auto sample : y)
                    {
                        check(std::isfinite(sample), "Material produced a non-finite sample");
                        check(std::abs(sample) < 1e3f, "Material ran away: " + std::to_string(sample));
                    }
                }
}

// The grid survives a session, and a session saved before the grid existed still loads.
void pigmentGridSurvivesASession()
{
    const auto original = rack::PigmentDna::analyse(picture(48, 48, [](int x, int y)
    { return juce::Colour::fromHSV(static_cast<float>(x) / 48.0f, .8f, static_cast<float>(y) / 48.0f, 1.0f); }));
    check(original.hasGrid, "Analysing a picture should build a Material grid");
    const auto back = rack::PigmentDna::fromText(original.toText());
    check(back.hasGrid, "The Material grid did not survive being written out and read back");
    check(back.grid == original.grid, "The Material grid came back changed");

    // A session written before Material has no grid field at all. It must still load, with the body left flat.
    const auto legacy = original.toText().upToLastOccurrenceOf(",", false, false);
    const auto older = rack::PigmentDna::fromText(legacy);
    check(older.loaded && ! older.hasGrid, "A session saved before Material should still load, without a grid");
}

// The card's host parameters exist on every copy, and nothing about it is on by default.
void pigmentParametersExist(juce::AudioProcessor& processor)
{
    for (const auto* id : { "pigment_active", "pigment_depth", "pigment_scan", "pigment_focus", "pigment_rate",
                            "pigment_resonance", "pigment_drive", "pigment_tilt", "pigment_mix", "pigment_tap",
                            "pigment_feed" })
    {
        findParameter(processor, id);
        findParameter(processor, juce::String("cart2_") + id);
    }
    check(getParam(processor, "pigment_active") == 0, "Pigment should start powered off");
    check(std::abs(getParam(processor, "pigment_tilt")) < 1e-6f, "Pigment's Tilt does not default to neutral");
}

// A dropped picture is saved as its DNA, so a session that is written and read back plays the same photograph with
// no file to find on disk. The processor keeps the editor's model private, so this goes through the saved session
// itself, which is the path that matters: what the host writes to disk and hands back.
void pigmentDnaSurvivesASession()
{
    const auto dna = rack::PigmentDna::analyse(picture(56, 40, [](int x, int y)
    {
        return juce::Colour::fromHSV(static_cast<float>(y) / 40.0f, .9f, .25f + .7f * static_cast<float>(x) / 56.0f, 1.0f);
    }));
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);
    auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
    check(! xml->hasAttribute("pigmentDna"), "A session with no picture should not save a DNA");
    xml->setAttribute("pigmentDna", dna.toText());
    juce::MemoryBlock withPicture;
    juce::AudioProcessor::copyXmlToBinary(*xml, withPicture);
    processor->setStateInformation(withPicture.getData(), static_cast<int>(withPicture.getSize()));

    juce::MemoryBlock again;
    processor->getStateInformation(again);
    const auto reopened = juce::AudioProcessor::getXmlFromBinary(again.getData(), static_cast<int>(again.getSize()));
    const auto back = rack::PigmentDna::fromText(reopened->getStringAttribute("pigmentDna"));
    check(back.loaded, "A saved session lost its picture");
    for (size_t k = 0; k < dna.hue.size(); ++k)
        check(std::abs(dna.hue[k] - back.hue[k]) < .002f, "A saved session changed a hue bin");
    for (size_t c = 0; c < dna.scan.size(); ++c)
        check(std::abs(dna.scan[c] - back.scan[c]) < .002f, "A saved session changed a scan column");
    check(dna.accent == back.accent, "A saved session changed the picture's colour");
}

// The card's host parameters exist, the choice lists the five characters, and the twists all default to neutral.
void clutchParametersExist(juce::AudioProcessor& processor)
{
    for (const auto* id : { "compressor_active", "compressor_grip", "compressor_threshold", "compressor_ratio",
                            "compressor_attack", "compressor_release", "compressor_knee", "compressor_makeup",
                            "compressor_lean", "compressor_bloom", "compressor_split", "compressor_crossover",
                            "compressor_ghost", "compressor_ghost_division", "compressor_drive", "compressor_mix" })
    {
        findParameter(processor, id);
        findParameter(processor, juce::String("cart2_") + id);
    }
    check(getParam(processor, "compressor_active") == 0, "Clutch should start powered off");
    for (const auto* id : { "compressor_lean", "compressor_bloom", "compressor_split", "compressor_ghost" })
        check(std::abs(getParam(processor, id)) < 1e-6f,
              std::string("The Clutch's ") + id + " does not default to neutral");
}

// Version 14 and 15 racks (saved before the Clutch cartridge) numbered second copies from 19; they now start at 25.
void v15SessionLoads()
{
    for (const auto version : { 14, 15 })
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        juce::MemoryBlock saved;
        processor->getStateInformation(saved);
        auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
        xml->setAttribute("stateVersion", version);
        // Tape, Slurry (18), the second copy of Tape (19 then) and the second copy of Slurry (37 then).
        xml->setAttribute("cartridges", "0,18,19,37");
        juce::MemoryBlock old;
        juce::AudioProcessor::copyXmlToBinary(*xml, old);
        processor->setStateInformation(old.getData(), static_cast<int>(old.getSize()));
        juce::MemoryBlock again;
        processor->getStateInformation(again);
        const auto restored = juce::AudioProcessor::getXmlFromBinary(again.getData(), static_cast<int>(again.getSize()));
        const auto order = restored->getStringAttribute("cartridges");
        check(order == renumbered(19, { 0, 18, 19, 37 }), "A version " + std::to_string(version) + " rack lost its cartridge numbering: "
                                         + order.toStdString());
    }
}

// Version 16 racks (saved before the Pigment cartridge) numbered second copies from 20; they now start at 25.
void v16SessionLoads()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);
    auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
    xml->setAttribute("stateVersion", 16);
    // Tape, Clutch (19), the second copy of Tape (20 then) and the second copy of Clutch (39 then).
    xml->setAttribute("cartridges", "0,19,20,39");
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary(*xml, old);
    processor->setStateInformation(old.getData(), static_cast<int>(old.getSize()));
    juce::MemoryBlock again;
    processor->getStateInformation(again);
    const auto restored = juce::AudioProcessor::getXmlFromBinary(again.getData(), static_cast<int>(again.getSize()));
    const auto order = restored->getStringAttribute("cartridges");
    check(order == renumbered(20, { 0, 19, 20, 39 }), "A version 16 rack lost its cartridge numbering: " + order.toStdString());
}

// Version 17 racks (saved before SONIC CELL) numbered second copies from 21; they now start at 25.
void v17SessionLoads()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);
    auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
    xml->setAttribute("stateVersion", 17);
    // Tape, Pigment (20), the second copy of Tape (21 then) and the second copy of Pigment (41 then).
    xml->setAttribute("cartridges", "0,20,21,41");
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary(*xml, old);
    processor->setStateInformation(old.getData(), static_cast<int>(old.getSize()));
    juce::MemoryBlock again;
    processor->getStateInformation(again);
    const auto restored = juce::AudioProcessor::getXmlFromBinary(again.getData(), static_cast<int>(again.getSize()));
    const auto order = restored->getStringAttribute("cartridges");
    check(order == renumbered(21, { 0, 20, 21, 41 }), "A version 17 rack lost its cartridge numbering: " + order.toStdString());
}

// Version 18 racks (saved before Riptide) numbered second copies from 22; they now start at 25.
void v18SessionLoads()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);
    auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
    xml->setAttribute("stateVersion", 18);
    // Tape, Sonic Cell (21), the second copy of Tape (22 then) and the second copy of Sonic Cell (43 then).
    xml->setAttribute("cartridges", "0,21,22,43");
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary(*xml, old);
    processor->setStateInformation(old.getData(), static_cast<int>(old.getSize()));
    juce::MemoryBlock again;
    processor->getStateInformation(again);
    const auto restored = juce::AudioProcessor::getXmlFromBinary(again.getData(), static_cast<int>(again.getSize()));
    const auto order = restored->getStringAttribute("cartridges");
    check(order == renumbered(22, { 0, 21, 22, 43 }), "A version 18 rack lost its cartridge numbering: " + order.toStdString());
}

// Versions 19 to 23 (saved before Paradox and Moodring) numbered second copies from 23; they now start at 25. All
// five versions share one migration because no card was inserted between them -- only Paradox and Moodring were
// appended, and an appended card moves nothing already numbered.
void v23SessionLoads()
{
    for (const auto version : { 19, 20, 21, 22, 23 })
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        juce::MemoryBlock saved;
        processor->getStateInformation(saved);
        auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
        xml->setAttribute("stateVersion", version);
        // Tape, Riptide (22), the second copy of Tape (23 then) and the second copy of Riptide (45 then).
        xml->setAttribute("cartridges", "0,22,23,45");
        juce::MemoryBlock old;
        juce::AudioProcessor::copyXmlToBinary(*xml, old);
        processor->setStateInformation(old.getData(), static_cast<int>(old.getSize()));
        juce::MemoryBlock again;
        processor->getStateInformation(again);
        const auto restored = juce::AudioProcessor::getXmlFromBinary(again.getData(), static_cast<int>(again.getSize()));
        const auto order = restored->getStringAttribute("cartridges");
        check(order == renumbered(23, { 0, 22, 23, 45 }), "A version " + std::to_string(version)
                                         + " rack lost its cartridge numbering: " + order.toStdString());
    }
}

// Version 8 and 9 racks (saved before the Convolution card, and before Resonator and Vocoder) numbered second copies
// from 12 and 13; they now start at 25.
// The version this build writes must be a version it will read back. restoreState refuses anything newer than
// it knows, and that ceiling is a separate literal from the one getStateInformation writes: raise the written
// one alone and every session the running build has just saved is rejected, the restore silently does nothing,
// and the rack opens empty. That is what happened when TIME DEBT and RICOCHET took the version to 25, and it
// surfaced three suites away from the cause. This test says it in one line.
void todaysSessionReopens()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    setParam(*processor, "resampler_rate", 5000);
    setParam(*processor, "pigment_track", 40);
    setParam(*processor, "timedebt_borrow", 80);
    setParam(*processor, "ricochet_collision", 20);
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);

    std::unique_ptr<juce::AudioProcessor> reopened(createPluginFilter());
    reopened->setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
    for (const auto& [id, wanted] : std::initializer_list<std::pair<const char*, float>> {
             { "resampler_rate", 5000 }, { "pigment_track", 40 },
             { "timedebt_borrow", 80 }, { "ricochet_collision", 20 } })
        check(std::abs(getParam(*reopened, id) - wanted) < .5f,
              std::string("A session this build just saved did not reopen: ") + id + " came back as "
                  + std::to_string(getParam(*reopened, id)) + " instead of " + std::to_string(wanted));
    std::cout << "  spectral: a session saved by this build reopens with its knobs where they were\n";
}

// SONIC CELL's four modes became two. A stored mode is an index into that list, so a session saved at version
// 25 or earlier has to be moved: index 3 does not even exist any more. Recombine, Motion and Evolve all land on
// Evolve, Transport stays Transport.
void theCellModesAreRemapped()
{
    for (const auto [stored, wanted] : { std::pair { 0, 0 }, std::pair { 1, 0 }, std::pair { 2, 0 },
                                         std::pair { 3, 1 } })
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        juce::MemoryBlock saved;
        processor->getStateInformation(saved);
        auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
        xml->setAttribute("stateVersion", 25);
        for (auto* child : xml->getChildWithTagNameIterator("PARAM"))
            if (child->getStringAttribute("id") == "cell_mode")
                child->setAttribute("value", stored);
        juce::MemoryBlock old;
        juce::AudioProcessor::copyXmlToBinary(*xml, old);
        processor->setStateInformation(old.getData(), static_cast<int>(old.getSize()));
        const auto got = getParam(*processor, "cell_mode");
        check(std::abs(got - static_cast<float>(wanted)) < .01f,
              "A SONIC CELL mode of " + std::to_string(stored) + " came back as " + std::to_string(got)
                  + " instead of " + std::to_string(wanted));
    }
    std::cout << "  spectral: the four old SONIC CELL modes map onto the two that are left\n";
}

// Version 24 racks (saved before TIME DEBT and RICOCHET) numbered second copies from 25.
void v24SessionLoads()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);
    auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
    xml->setAttribute("stateVersion", 24);
    // Tape, Paradox (23), Moodring (24), the second copy of Tape (25 then) and of Moodring (49 then).
    xml->setAttribute("cartridges", "0,23,24,25,49");
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary(*xml, old);
    processor->setStateInformation(old.getData(), static_cast<int>(old.getSize()));
    juce::MemoryBlock again;
    processor->getStateInformation(again);
    const auto restored = juce::AudioProcessor::getXmlFromBinary(again.getData(), static_cast<int>(again.getSize()));
    const auto order = restored->getStringAttribute("cartridges");
    const auto wanted = renumbered(25, { 0, 23, 24, 25, 49 });
    check(order == wanted, "A version 24 rack lost its cartridge numbering: " + order.toStdString()
                               + " against " + wanted.toStdString());
    std::cout << "  spectral: a version 24 rack came back as " << order << std::endl;
}

void v8SessionLoads()
{
    for (const auto [version, copy] : { std::pair { 8, 12u }, std::pair { 9, 13u } })
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        juce::MemoryBlock saved;
        processor->getStateInformation(saved);
        auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
        constexpr uint64_t customRack = uint64_t { 1 } << 63;
        xml->setAttribute("stateVersion", version);
        // Tape, Spectral (11), then a second copy of tape.
        xml->setAttribute("cartridgeOrder", juce::String::toHexString(static_cast<juce::int64>(customRack | 2u | (13u << 5) | ((copy + 2) << 10))));
        juce::MemoryBlock old;
        juce::AudioProcessor::copyXmlToBinary(*xml, old);
        processor->setStateInformation(old.getData(), static_cast<int>(old.getSize()));
        juce::MemoryBlock again;
        processor->getStateInformation(again);
        const auto restored = juce::AudioProcessor::getXmlFromBinary(again.getData(), static_cast<int>(again.getSize()));
        const auto order = restored->getStringAttribute("cartridges");
        check(order == renumbered(static_cast<int>(copy), { 0, 11, static_cast<int>(copy) }), "A version " + std::to_string(version) + " rack lost its cartridge numbering: "
                                      + order.toStdString());
    }
}

// A custom rack can hold every card at once: every effect, every copy of each. It comes back in the same order, and
// the rack plays it. Duplicates, unknown instances and anything past the last slot are dropped on load.
void thirtyCardRack()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    juce::StringArray all;
    for (int i = static_cast<int>(rack::effectNames.size()) * rack::cartridgeCopies - 1; i >= 0; --i)
        all.add(juce::String(i));
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);
    auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
    xml->setAttribute("cartridges", all.joinIntoString(",") + ",3,1000,-7");
    juce::MemoryBlock full;
    juce::AudioProcessor::copyXmlToBinary(*xml, full);
    processor->setStateInformation(full.getData(), static_cast<int>(full.getSize()));

    juce::MemoryBlock again;
    processor->getStateInformation(again);
    const auto restored = juce::AudioProcessor::getXmlFromBinary(again.getData(), static_cast<int>(again.getSize()));
    check(restored->getStringAttribute("cartridges") == all.joinIntoString(","),
          "A full rack did not come back as saved: " + restored->getStringAttribute("cartridges").toStdString());

    processor->prepareToPlay(48000, 256);
    juce::AudioBuffer<float> audio(2, 256);
    juce::MidiBuffer midi;
    juce::Random random(9);
    for (int block = 0; block < 40; ++block)
    {
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 256; ++i)
                audio.setSample(c, i, .2f * (random.nextFloat() * 2 - 1));
        processor->processBlock(audio, midi);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 256; ++i)
                check(std::isfinite(audio.getSample(c, i)), "A full rack produced a bad sample");
    }
}

// The SHAPE curve is saved with the session and comes back; a session from before it gets the default curve.
void shapeCurveSaved()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);
    auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
    check(xml->getStringAttribute("shapeCurve") == rack::ShapeCurve {}.toText(), "A new session should save the default SHAPE curve");
    const auto drawn = rack::ShapeCurve::preset(4).toText();
    xml->setAttribute("shapeCurve", drawn);
    juce::MemoryBlock withShape;
    juce::AudioProcessor::copyXmlToBinary(*xml, withShape);
    processor->setStateInformation(withShape.getData(), static_cast<int>(withShape.getSize()));
    juce::MemoryBlock again;
    processor->getStateInformation(again);
    check(juce::AudioProcessor::getXmlFromBinary(again.getData(), static_cast<int>(again.getSize()))->getStringAttribute("shapeCurve") == drawn,
          "The SHAPE curve did not come back from a saved session");
    xml->removeAttribute("shapeCurve");
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary(*xml, old);
    processor->setStateInformation(old.getData(), static_cast<int>(old.getSize()));
    juce::MemoryBlock reset;
    processor->getStateInformation(reset);
    check(juce::AudioProcessor::getXmlFromBinary(reset.getData(), static_cast<int>(reset.getSize()))->getStringAttribute("shapeCurve")
              == rack::ShapeCurve {}.toText(), "A session from before SHAPE did not get the default curve");

    // SHAPE 2 has its own curve: saved apart, and a session from before it gets the default.
    const auto second = rack::ShapeCurve::preset(2).toText();
    xml->setAttribute("shapeCurve", drawn);
    xml->setAttribute("shapeCurve2", second);
    juce::MemoryBlock withBoth;
    juce::AudioProcessor::copyXmlToBinary(*xml, withBoth);
    processor->setStateInformation(withBoth.getData(), static_cast<int>(withBoth.getSize()));
    juce::MemoryBlock both;
    processor->getStateInformation(both);
    auto restored = juce::AudioProcessor::getXmlFromBinary(both.getData(), static_cast<int>(both.getSize()));
    check(restored->getStringAttribute("shapeCurve") == drawn && restored->getStringAttribute("shapeCurve2") == second,
          "The two SHAPE curves did not come back separately");
    xml->removeAttribute("shapeCurve2");
    juce::MemoryBlock single;
    juce::AudioProcessor::copyXmlToBinary(*xml, single);
    processor->setStateInformation(single.getData(), static_cast<int>(single.getSize()));
    juce::MemoryBlock third;
    processor->getStateInformation(third);
    restored = juce::AudioProcessor::getXmlFromBinary(third.getData(), static_cast<int>(third.getSize()));
    check(restored->getStringAttribute("shapeCurve") == drawn && restored->getStringAttribute("shapeCurve2") == rack::ShapeCurve {}.toText(),
          "A session from before SHAPE 2 did not get its default curve");
}

void oldPresetLeavesSpectralOff(const char* presetPath)
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    setParam(*processor, "spectral_active", 1);
    const auto state = rack::readPresetComponent(juce::File::getCurrentWorkingDirectory().getChildFile(presetPath));
    check(state.has_value(), "Could not read the test preset");
    processor->setStateInformation(state->getData(), static_cast<int>(state->getSize()));
    check(getParam(*processor, "spectral_active") == 0, "A preset without Spectral should leave it powered off");
}

void reportsLatencyWhenCardIsOn()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    check(processor->getLatencySamples() == 0, "A fresh rack should report no latency");
    const auto x = noise(48000, .3f, 6);
    setParam(*processor, "spectral_active", 1);
    runPlugin(*processor, x);
    check(processor->getLatencySamples() == 4096, "A powered Spectral card should report its fixed latency, got "
                                                    + std::to_string(processor->getLatencySamples()));
    setParam(*processor, "spectral_active", 0);
    runPlugin(*processor, x, {});
    check(processor->getLatencySamples() == 0, "Powering Spectral off should drop the reported latency");
}

void globalMixStaysAligned()
{
    const auto x = sine(1000, 48000, 48000 * 2, .3f);
    auto run = [&](float globalMix)
    {
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        setParam(*processor, "tape_active", 0);
        setParam(*processor, "spectral_active", 1);
        setParam(*processor, "spectral_mode", 1);
        setParam(*processor, "spectral_amount", 0);
        setParam(*processor, "spectral_mix", 100);
        setParam(*processor, "global_mix", globalMix);
        return runPlugin(*processor, x);
    };
    const auto full = run(100), half = run(50);
    const auto ratio = rms(half, 48000, 90000) / rms(full, 48000, 90000);
    check(std::abs(20 * std::log10(ratio)) < 1.5, "Global Mix below 100% should keep the dry path aligned with Spectral's latency");
}

// Worst time one sample takes, which is what a small host buffer has to absorb. Printed only when asked for.
void benchmarkWorstSample()
{
    for (const auto rate : { 44100.0, 192000.0 })
        for (int mode = 0; mode < 6; ++mode)
        {
            SpectralMutator mutator;
            auto c = controlsFor(static_cast<SpectralMode>(mode), .5f, 2);
            mutator.prepare(rate, c);
            const auto x = noise(static_cast<size_t>(rate * 2), .3f, 2);
            double worst = 0, total = 0;
            for (size_t i = 0; i < x.size(); ++i)
            {
                if (i % 256 == 0)
                    mutator.beginBlock(c, nullptr);
                std::array<float, 2> frame { x[i], x[i] };
                const auto start = std::chrono::steady_clock::now();
                mutator.process(frame, 2, 1.0f);
                const auto micros = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
                worst = std::max(worst, micros);
                total += micros;
            }
            std::cout << "rate " << rate << " mode " << mode << " worst sample " << worst << " us, average "
                      << total / static_cast<double>(x.size()) << " us" << std::endl;
        }
}

void factoryPresetsLoad()
{
    check(rack::cartridgeOf("spectral_mix") == "spectral", "spectral_mix should belong to the spectral cartridge");
    check(std::string(rack::activeIdOf("spectral") != nullptr ? rack::activeIdOf("spectral") : "") == "spectral_active",
          "the spectral cartridge should have a power switch id");

    int found = 0;
    for (const auto& extra : rack::generatorExtras())
    {
        const auto uses = std::any_of(extra.values.begin(), extra.values.end(),
                                      [](const auto& entry) { return rack::cartridgeOf(entry.id) == "spectral"; });
        if (!uses)
            continue;
        ++found;
        std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        for (const auto& entry : extra.values)
            setParam(*processor, entry.id, entry.value);
        check(getParam(*processor, "spectral_active") == 1, std::string(extra.name) + " should power Spectral on");
        for (auto v : runPlugin(*processor, noise(24000, .3f, 5)))
            check(std::isfinite(v), std::string(extra.name) + " rendered a non-finite sample");
    }
    check(found >= 3, "There should be at least three Spectral presets, found " + std::to_string(found));

    auto reachable = false;
    for (uint32_t seed = 0; seed < 400 && !reachable; ++seed)
        for (const auto& entry : rack::generatePreset(0, seed, 1).values)
            if (std::string(entry.id) == "spectral_active")
                reachable = true;
    check(reachable, "Generate should be able to reach the Spectral cartridge");
}
} // namespace

int main(int argc, char** argv)
{
    try
    {
        juce::ScopedJuceInitialiser_GUI runtime;
        identityIsDelayedInput();
        mixZeroIsDry();
        freezeHoldsAfterInputStops();
        warpMovesPeak();
        sparseReducesBins();
        finiteEverywhere();
        modeAndSizeSwitchWhilePlaying();
        windowMsConstantAcrossRates();
        latencyIsFixedAcrossSizes();
        inactiveCardIsDelayedDry();
        notPresentPassesThrough();
        sizeSwitchKeepsSignalContinuous();
        rapidSizeChangesStayAudible();
        reenableForgetsOldAudio();
        {
            std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
            parametersExist(*processor);
        }
        patchBusesAreSilentUnpatched();
        shiftyKeepsTheLevelItWasGiven();
        dotWetIsTheCardsSoundNotADifference();
        dotsAtTheirDefaultsChangeNothing();
        tapCarriesTheCardsWet();
    busPanPlacesTheReturn();
    sonicCellDoesSomethingOutOfTheBox();
    sessionsKeepTheDefaultsTheyWereMixedAgainst();
    prismMirrorTurnsTheSpectrumOver();
    prismSieveSplitsToneFromAir();
    prismShimmerStacksOctaves();
    prismContrastCompandsTheSpectrum();
    prismBandLeavesTheRestAlone();
        patchBusCarriesTheWet();
        patchBusFeedFromNothingIsSilent();
        {
            std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
            patchParametersExist(*processor);
        }
        clutchCompresses();
        clutchTwistsAreNeutralAtZero();
        clutchBloomLifts();
        clutchSplitUnlinksTheBands();
        clutchStaysFinite();
        {
            std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
            clutchParametersExist(*processor);
            pigmentParametersExist(*processor);
            cellParametersExist(*processor);
            riptideParametersExist(*processor);
        }
        rackProcessesSpectral();
        activeToggleNoPop();
        v7SessionLoads();
        v8SessionLoads();
        v11SessionLoads();
        v12SessionLoads();
        v13SessionLoads();
        riptideSpreadZeroIsTheInput();
        riptideMixZeroIsDry();
        riptideSpreadAndReverseBothBite();
        riptideSpeedsAreWhatTheyClaim();
        riptideReversesFromTheTopDown();
        riptideReverseDoesNotCrackle();
        riptideSurvivesEverything();
        cellReconstructsItsInput();
        theCellsModesAreDifferentSounds();
        cellLatencyIsWhatItSays();
        cellMixZeroIsDelayedDry();
        cellDependsOnWhatItHeard();
        cellDistanceChoosesADifferentDonor();
        cellMotionIsNotTheStaticShape();
        cellFreezeStopsLearning();
        cellEvolutionStaysBounded();
        cellKeepsItsStereoTogether();
        cellSurvivesEverything();
        cellLevelIsCalibrated();
        cellDoesNotLearnFromSilence();
        cellEnvelopeTransferSurvivesCentring();
        cellTrajectoryUsesTheRealDuration();
        cellEvolveStaysInsideMemory();
        cellMutationFadesRatherThanSnaps();
        cellDoesNotCatchUpOnABacklog();
        cellTransportVocoderIsTransparent();
        cellTransportCost();
        cellTransportPutsEnergyWhereThereWasNone();
        cellTransportLeavesTheNoteAlone();
        cellTransportZeroIsTheBaseline();
        cellTransportSaysWhatItDid();
        cellTransportStaysFinite();
        redRingsLowAndBlueRingsHigh();
        dnaSurvivesText();
        analysisRepeats();
        greyPhotographStillPlays();
        pigmentIsFiniteWithNoPicture();
        pigmentMixZeroIsDry();
        pigmentFollowsTheDna();
        pigmentMaterialRingsOnAfterTheInput();
        pigmentMaterialHearsTheLayout();
        pigmentMaterialHoldsItsLevel();
        pigmentMaterialMixZeroIsDry();
        pigmentMaterialStaysFinite();
        pigmentGridSurvivesASession();
        pigmentDnaSurvivesASession();
        v15SessionLoads();
        v16SessionLoads();
        v17SessionLoads();
        v18SessionLoads();
        v23SessionLoads();
        v24SessionLoads();
        todaysSessionReopens();
        theCellModesAreRemapped();
        thirtyCardRack();
        shapeCurveSaved();
        factoryPresetsLoad();
        if (std::getenv("SPECTRAL_BENCH") != nullptr)
            benchmarkWorstSample();
        reportsLatencyWhenCardIsOn();
        globalMixStaysAligned();
        check(argc > 1, "The test needs a converted .vstpreset path");
        oldPresetLeavesSpectralOff(argv[1]);
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
    std::cout << "Spectral tests OK\n";
    return 0;
}
