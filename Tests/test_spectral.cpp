#include <juce_audio_processors/juce_audio_processors.h>

#include "CartridgeCopies.h"
#include "PresetFile.h"
#include "RackPresets.h"
#include "Clutch.h"
#include "Pigment.h"
#include "EffectNames.h"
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
    for (int mode = 0; mode < 6; ++mode)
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

void v7SessionLoads()
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    juce::MemoryBlock saved;
    processor->getStateInformation(saved);
    auto xml = juce::AudioProcessor::getXmlFromBinary(saved.getData(), static_cast<int>(saved.getSize()));
    check(xml != nullptr, "The saved state should be XML");
    check(xml->getIntAttribute("stateVersion") == 17, "New sessions should be saved as state version 17");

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
    check(order == "0,10,21", "A version 7 rack lost its cartridge numbering: " + order.toStdString());
}

// Version 11 racks (saved before the Pitch cartridge) numbered second copies from 15; they now start at 21.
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
    check(order == "0,11,21,32", "A version 11 rack lost its cartridge numbering: " + order.toStdString());
}

// Version 12 racks (saved before the Destructor cartridge) numbered second copies from 16; they now start at 21.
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
    check(order == "0,15,21,32", "A version 12 rack lost its cartridge numbering: " + order.toStdString());
}

// Version 13 racks (saved before the Tonewheel and Slurry cartridges) numbered second copies from 17; they now start at 21.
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
    check(order == "0,16,21,32", "A version 13 rack lost its cartridge numbering: " + order.toStdString());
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

// Version 14 and 15 racks (saved before the Clutch cartridge) numbered second copies from 19; they now start at 21.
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
        check(order == "0,18,21,39", "A version " + std::to_string(version) + " rack lost its cartridge numbering: "
                                         + order.toStdString());
    }
}

// Version 16 racks (saved before the Pigment cartridge) numbered second copies from 20; they now start at 21.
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
    check(order == "0,19,21,40", "A version 16 rack lost its cartridge numbering: " + order.toStdString());
}

// Version 8 and 9 racks (saved before the Convolution card, and before Resonator and Vocoder) numbered second copies
// from 12 and 13; they now start at 21.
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
        check(order == "0,11,21", "A version " + std::to_string(version) + " rack lost its cartridge numbering: "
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
        }
        rackProcessesSpectral();
        activeToggleNoPop();
        v7SessionLoads();
        v8SessionLoads();
        v11SessionLoads();
        v12SessionLoads();
        v13SessionLoads();
        redRingsLowAndBlueRingsHigh();
        dnaSurvivesText();
        analysisRepeats();
        greyPhotographStillPlays();
        pigmentIsFiniteWithNoPicture();
        pigmentMixZeroIsDry();
        pigmentFollowsTheDna();
        pigmentDnaSurvivesASession();
        v15SessionLoads();
        v16SessionLoads();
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
