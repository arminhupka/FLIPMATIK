#include <juce_audio_processors/juce_audio_processors.h>

#include "Spectral.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <iostream>
#include <random>
#include <stdexcept>
#include <vector>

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
} // namespace

int main()
{
    try
    {
        identityIsDelayedInput();
        mixZeroIsDry();
        freezeHoldsAfterInputStops();
        warpMovesPeak();
        sparseReducesBins();
        finiteEverywhere();
        modeAndSizeSwitchWhilePlaying();
        windowMsConstantAcrossRates();
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
    std::cout << "Spectral tests OK\n";
    return 0;
}
