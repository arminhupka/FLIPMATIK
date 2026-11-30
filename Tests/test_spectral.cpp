#include <juce_audio_processors/juce_audio_processors.h>

#include "PresetFile.h"
#include "RackPresets.h"
#include "Spectral.h"

#include <algorithm>
#include <cmath>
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
              const std::function<void(size_t, SpectralControls&)>& perBlock = {})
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
            mutator.process(frame, 1, 1.0f);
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
    check(mutator.latencySamples() == 2048, "size 1 at 44.1 kHz should be a 2048 sample window");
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
        const auto seconds = static_cast<double>(mutator.latencySamples()) / rate;
        check(seconds > .0464 * .88 && seconds < .0464 * 1.12, "window length drifted with sample rate " + std::to_string(rate));
    }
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
    check(xml->getIntAttribute("stateVersion") == 8, "New sessions should be saved as state version 8");

    // A version 7 rack: tape, grain, then a second copy of tape (numbered from 11 then, from 12 now).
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
    const auto order = static_cast<uint64_t>(restored->getStringAttribute("cartridgeOrder").getHexValue64());
    const auto expected = customRack | 2u | (12u << 5) | (14u << 10);
    check(order == expected, "A version 7 rack lost its cartridge numbering: "
                                 + juce::String::toHexString(static_cast<juce::int64>(order)).toStdString());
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
        {
            std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
            parametersExist(*processor);
        }
        rackProcessesSpectral();
        activeToggleNoPop();
        v7SessionLoads();
        factoryPresetsLoad();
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
