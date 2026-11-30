#pragma once

#include "Granular.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <vector>

namespace rack
{
enum class SpectralMode { freeze, smear, drift, warp, sparse, phase };

struct SpectralControls
{
    int mode = 1;          // SpectralMode
    float amount = .5f;    // 0 to 1; what it means depends on the mode
    int size = 1;          // 0, 1, 2: a 1024, 2048 or 4096 sample window at 44.1 kHz
    float tone = .5f;      // 0 dark, .5 flat, 1 bright
    float mix = .5f;       // 0 to 1
    int division = 10;     // Freeze recapture, see GranularCloud::divisionNames
};

// What the card's screen shows: the output spectrum as log-spaced bars.
struct SpectrumPicture
{
    std::array<float, 48> bars {};
    bool active = false;
};

// A short-time Fourier transform card. Every window of the input is turned into magnitudes and phases, bent by the
// chosen mode (hold, smear, chase, warp, thin out or re-phase) and overlap-added back. A hop is a quarter window.
// The dry path is delayed by the window so Mix stays phase aligned; the card does not report latency to the host.
class SpectralMutator
{
public:
    static constexpr int sizeCount = 3;
    static constexpr int barCount = 48;
    static constexpr float pi = 3.14159265358979323846f;

    // Warp: 0 to .5 maps to ratios .5 to 1, .5 to 1 maps to 1 to 2.5.
    static float warpRatio(float amount)
    {
        amount = juce::jlimit(0.0f, 1.0f, amount);
        return amount < .5f ? .5f + amount : 1.0f + (amount - .5f) * 3.0f;
    }

    // Sparse: how many of the loudest bins survive; 64 at 0 down to 4 at 1.
    static int sparseCount(float amount)
    {
        return juce::jlimit(2, 64, static_cast<int>(std::lround(64.0f - 60.0f * juce::jlimit(0.0f, 1.0f, amount))));
    }

    void prepare(double rate, SpectralControls controls)
    {
        sampleRate = rate;
        for (int s = 0; s < sizeCount; ++s)
        {
            const auto wanted = 1024.0 * static_cast<double>(1 << s) * rate / 44100.0;
            const auto order = juce::jlimit(8, 15, static_cast<int>(std::lround(std::log2(wanted))));
            sizes[static_cast<size_t>(s)] = 1 << order;
            ffts[static_cast<size_t>(s)] = std::make_unique<juce::dsp::FFT>(order);
            auto& window = windows[static_cast<size_t>(s)];
            window.assign(static_cast<size_t>(1 << order), 0.0f);
            for (size_t i = 0; i < window.size(); ++i)
                window[i] = .5f - .5f * std::cos(2.0f * pi * static_cast<float>(i) / static_cast<float>(window.size()));
            // Learn the transform's own scaling instead of assuming it: a unit impulse should come back as 1.
            std::vector<float> probe(window.size() * 2, 0.0f);
            probe[0] = 1.0f;
            ffts[static_cast<size_t>(s)]->performRealOnlyForwardTransform(probe.data(), true);
            ffts[static_cast<size_t>(s)]->performRealOnlyInverseTransform(probe.data());
            scales[static_cast<size_t>(s)] = std::abs(probe[0]) > 1e-9f ? 1.0f / probe[0] : 1.0f;
        }
        const auto largest = sizes[sizeCount - 1];
        for (auto& engine : engines)
            engine.allocate(largest);

        targets = controls;
        active = 0;
        switching = false;
        engines[0].configure(sizes[index(controls.size)], ffts[index(controls.size)].get(), windows[index(controls.size)].data(),
                             scales[index(controls.size)], &targets);
        engines[0].sampleRateForBars = engines[1].sampleRateForBars = rate;
        engines[1].configure(sizes[index(controls.size)], ffts[index(controls.size)].get(), windows[index(controls.size)].data(),
                             scales[index(controls.size)], &targets);
        tempo = 120;
        freezeCountdown = freezeInterval();
        cooldown = 0;
        running = false;
        warmLeft = 0;
        tone = {};
        initialise(mixValue, rate, controls.mix, .005);
        initialise(toneValue, rate, controls.tone, .01);
        publishTail();
    }

    void beginBlock(SpectralControls controls, const juce::AudioPlayHead* playHead)
    {
        setTargets(controls);
        if (playHead == nullptr)
            return;
        if (const auto position = playHead->getPosition())
        {
            if (const auto bpm = position->getBpm(); bpm && std::isfinite(*bpm) && *bpm > 0)
                tempo = *bpm;
            const auto ppq = position->getPpqPosition();
            if (position->getIsPlaying() && ppq && std::isfinite(*ppq))
            {
                // Freeze recaptures on the host's grid.
                const auto beats = GranularCloud::divisionBeats(targets.division);
                const auto phase = *ppq / beats - std::floor(*ppq / beats);
                freezeCountdown = (1.0 - phase) * beats * samplesPerBeat();
            }
        }
    }

    void setTargets(SpectralControls controls)
    {
        controls.mode = juce::jlimit(0, 5, controls.mode);
        controls.size = juce::jlimit(0, sizeCount - 1, controls.size);
        if (controls.size != targets.size)
            startSwitch(controls.size);
        targets = controls;
        mixValue.setTargetValue(controls.mix);
        toneValue.setTargetValue(controls.tone);
        publishTail();
    }

    // One frame in, one frame out. `wet` is the card's own power fade; at 0 the input passes through undelayed.
    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto channels = juce::jlimit(1, 2, channelCount);
        const auto mix = mixValue.getNextValue();
        const auto toneNow = toneValue.getNextValue();

        if (--freezeCountdown <= 0)
        {
            freezeCountdown += freezeInterval();
            for (auto& engine : engines)
                engine.capturePending = true;
        }

        const auto latency = engines[active].n;
        if (wet > 0)
            cooldown = 2 * (std::max(engines[0].n, engines[1].n) + engines[0].hop);
        const auto run = cooldown > 0;
        if (cooldown > 0)
            --cooldown;
        if (run && !running)
            warmLeft = latency;
        running = run;

        std::array<float, 2> wetSignal {}, dry {};
        std::array<float, 2> oldWet {}, oldDry {};
        engines[active].tick(samples, channels, run, wetSignal, dry);
        auto blend = 1.0f;
        if (switching)
        {
            const auto other = 1 - active;
            engines[static_cast<size_t>(other)].tick(samples, channels, run, oldWet, oldDry);
            const auto into = switchElapsed - engines[active].n;
            blend = into <= 0 ? 0.0f : juce::jmin(1.0f, static_cast<float>(into) / static_cast<float>(engines[active].hop));
            if (++switchElapsed > engines[active].n + engines[active].hop)
                switching = false;
            for (int c = 0; c < channels; ++c)
            {
                wetSignal[static_cast<size_t>(c)] = std::lerp(oldWet[static_cast<size_t>(c)], wetSignal[static_cast<size_t>(c)], blend);
                dry[static_cast<size_t>(c)] = std::lerp(oldDry[static_cast<size_t>(c)], dry[static_cast<size_t>(c)], blend);
            }
        }

        const auto warm = warmLeft > 0 ? 1.0f - static_cast<float>(warmLeft) / static_cast<float>(juce::jmax(1, latency)) : 1.0f;
        if (warmLeft > 0)
            --warmLeft;
        const auto amount = wet <= 0 ? 0.0f : wet;
        const auto effective = mix * warm;

        std::array<float, 2> mixed {};
        for (int c = 0; c < channels; ++c)
        {
            auto& state = tone[static_cast<size_t>(c)];
            auto signal = wetSignal[static_cast<size_t>(c)];
            if (toneNow != .5f)
            {
                state += (signal - state) * toneCoefficient;
                const auto highs = signal - state;
                signal += toneNow > .5f ? (toneNow - .5f) * 2.0f * highs : -(.5f - toneNow) * 1.8f * highs;
            }
            else
                state += (signal - state) * toneCoefficient;
            mixed[static_cast<size_t>(c)] = dry[static_cast<size_t>(c)] * (1.0f - effective) + softLimit(signal) * effective;
            if (!std::isfinite(mixed[static_cast<size_t>(c)]))
                mixed[static_cast<size_t>(c)] = 0.0f;
        }
        if (channels < 2)
        {
            samples[0] = std::lerp(samples[0], mixed[0], amount);
            return;
        }
        samples[0] = std::lerp(samples[0], mixed[0], amount);
        samples[1] = std::lerp(samples[1], mixed[1], amount);
    }

    int latencySamples() const { return engines[static_cast<size_t>(active)].n; }

    // Published by the audio thread whenever the controls change; the host may ask from any thread.
    double tailSeconds() const { return tail.load(std::memory_order_relaxed); }

    SpectrumPicture picture() const
    {
        SpectrumPicture result;
        const auto& engine = engines[static_cast<size_t>(active)];
        for (size_t i = 0; i < result.bars.size(); ++i)
            result.bars[i] = engine.display[i].load(std::memory_order_relaxed);
        result.active = running;
        return result;
    }

private:
    static size_t index(int size) { return static_cast<size_t>(juce::jlimit(0, sizeCount - 1, size)); }

    // Quiet and loud inputs both stay inside a bounded range: linear up to 4, then a soft knee that tops out at 6.
    static float softLimit(float x)
    {
        const auto a = std::abs(x);
        if (a <= 4.0f)
            return x;
        return std::copysign(4.0f + 2.0f * std::tanh((a - 4.0f) * .5f), x);
    }

    struct Engine
    {
        struct Channel
        {
            std::vector<float> in, out, time;
            std::vector<float> mag, ph, prevPh, inst, held, acc, adv, chase, frozenTarget, frozenCurrent, frozenPhase,
                outMag, outPhase, sorted;
            int lastMode = -1;
            bool frozen = false;
            float fade = 0;
        };

        void allocate(int largest)
        {
            maxN = largest;
            mask = 2 * largest - 1;
            const auto bins = static_cast<size_t>(largest / 2 + 1);
            for (auto& c : ch)
            {
                c.in.assign(static_cast<size_t>(2 * largest), 0.0f);
                c.out.assign(static_cast<size_t>(2 * largest), 0.0f);
                c.time.assign(static_cast<size_t>(2 * largest), 0.0f);
                for (auto* v : { &c.mag, &c.ph, &c.prevPh, &c.inst, &c.held, &c.acc, &c.adv, &c.chase, &c.frozenTarget,
                                 &c.frozenCurrent, &c.frozenPhase, &c.outMag, &c.outPhase, &c.sorted })
                    v->assign(bins, 0.0f);
            }
        }

        void configure(int window, juce::dsp::FFT* transform, const float* hann, float scale, const SpectralControls* controls)
        {
            n = window;
            hop = window / 4;
            fft = transform;
            win = hann;
            fftScale = scale;
            params = controls;
            position = 0;
            capturePending = false;
            for (auto& c : ch)
            {
                std::fill(c.in.begin(), c.in.end(), 0.0f);
                std::fill(c.out.begin(), c.out.end(), 0.0f);
                c.lastMode = -1;
                c.frozen = false;
                c.fade = 0;
            }
            for (auto& bar : display)
                bar.store(0.0f, std::memory_order_relaxed);
        }

        // Takes one input frame, gives back the delayed wet and dry signals.
        void tick(const std::array<float, 2>& input, int channels, bool process, std::array<float, 2>& wet,
                  std::array<float, 2>& dry)
        {
            const auto at = position;
            for (int c = 0; c < channels; ++c)
                ch[static_cast<size_t>(c)].in[static_cast<size_t>(at & mask)] = input[static_cast<size_t>(c)];
            position = at + 1;
            if (process && position >= n && (position - n) % hop == 0)
            {
                for (int c = 0; c < channels; ++c)
                    frame(ch[static_cast<size_t>(c)], position - n, c == 0);
                capturePending = false;
            }
            const auto behind = at - n;
            if (behind >= 0)
                for (int c = 0; c < channels; ++c)
                {
                    auto& channel = ch[static_cast<size_t>(c)];
                    const auto slot = static_cast<size_t>(behind & mask);
                    wet[static_cast<size_t>(c)] = channel.out[slot];
                    dry[static_cast<size_t>(c)] = channel.in[slot];
                    channel.out[slot] = 0.0f;
                }
            else
            {
                wet = {};
                dry = {};
            }
        }

        float random()
        {
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            return static_cast<float>(rng & 0xffffff) / static_cast<float>(0x1000000);
        }

        static float wrap(float x) { return x - 2.0f * pi * std::round(x / (2.0f * pi)); }

        void frame(Channel& c, int64_t start, bool picture)
        {
            const auto bins = n / 2 + 1;
            for (int i = 0; i < n; ++i)
                c.time[static_cast<size_t>(i)] = c.in[static_cast<size_t>((start + i) & mask)] * win[i];
            std::fill(c.time.begin() + n, c.time.begin() + 2 * n, 0.0f);
            fft->performRealOnlyForwardTransform(c.time.data(), true);

            const auto mode = params->mode;
            const auto amount = juce::jlimit(0.0f, 1.0f, params->amount);
            const auto step = 2.0f * pi * static_cast<float>(hop) / static_cast<float>(n);
            for (int k = 0; k < bins; ++k)
            {
                const auto ks = static_cast<size_t>(k);
                const auto re = c.time[2 * ks], im = c.time[2 * ks + 1];
                c.mag[ks] = std::sqrt(re * re + im * im);
                c.ph[ks] = std::atan2(im, re);
                const auto expected = step * static_cast<float>(k);
                c.inst[ks] = expected + wrap(c.ph[ks] - c.prevPh[ks] - expected);
                c.prevPh[ks] = c.ph[ks];
            }

            const auto fresh = c.lastMode != mode;
            c.lastMode = mode;
            if (fresh)
            {
                c.held = c.mag;
                c.acc = c.ph;
                c.adv = c.inst;
                c.chase = c.mag;
                c.frozen = false;
                c.fade = 0;
            }
            c.outMag = c.mag;
            c.outPhase = c.ph;

            switch (static_cast<SpectralMode>(mode))
            {
                case SpectralMode::smear:
                {
                    const auto decay = .80f + .195f * amount;
                    for (int k = 0; k < bins; ++k)
                    {
                        const auto ks = static_cast<size_t>(k);
                        if (c.mag[ks] >= c.held[ks] * decay)
                        {
                            c.held[ks] = c.mag[ks];
                            c.acc[ks] = c.ph[ks];
                            c.adv[ks] = c.inst[ks];
                        }
                        else
                        {
                            c.held[ks] *= decay;
                            c.acc[ks] = wrap(c.acc[ks] + c.adv[ks]);
                        }
                        c.outMag[ks] = c.held[ks];
                        c.outPhase[ks] = c.acc[ks];
                    }
                    break;
                }
                case SpectralMode::drift:
                {
                    const auto rate = .15f * std::pow(.005f / .15f, amount);
                    auto before = 0.0, after = 0.0;
                    for (int k = 0; k < bins; ++k)
                    {
                        const auto ks = static_cast<size_t>(k);
                        c.chase[ks] = std::exp(std::log(c.chase[ks] + 1e-9f) * (1.0f - rate) + std::log(c.mag[ks] + 1e-9f) * rate);
                        before += static_cast<double>(c.mag[ks]) * c.mag[ks];
                        after += static_cast<double>(c.chase[ks]) * c.chase[ks];
                    }
                    const auto gain = after > 1e-12 ? static_cast<float>(std::sqrt(before / after)) : 1.0f;
                    for (int k = 0; k < bins; ++k)
                        c.outMag[static_cast<size_t>(k)] = c.chase[static_cast<size_t>(k)] * gain;
                    break;
                }
                case SpectralMode::freeze:
                {
                    if (capturePending)
                    {
                        c.frozenTarget = c.mag;
                        c.frozenPhase = c.ph;
                        c.adv = c.inst;
                        if (!c.frozen)
                            c.frozenCurrent = c.mag;
                        c.frozen = true;
                        c.fade = c.fade >= 1.0f ? 1.0f : 0.0f;
                    }
                    if (c.frozen)
                    {
                        c.fade = juce::jmin(1.0f, c.fade + .5f);
                        const auto jitter = (1.0f - amount) * .6f;
                        for (int k = 0; k < bins; ++k)
                        {
                            const auto ks = static_cast<size_t>(k);
                            c.frozenCurrent[ks] += (c.frozenTarget[ks] - c.frozenCurrent[ks]) * .5f;
                            c.frozenPhase[ks] = wrap(c.frozenPhase[ks] + c.adv[ks] + (random() * 2.0f - 1.0f) * jitter);
                            c.outMag[ks] = c.mag[ks] * (1.0f - c.fade) + c.frozenCurrent[ks] * c.fade;
                            c.outPhase[ks] = c.fade < .5f ? c.ph[ks] : c.frozenPhase[ks];
                        }
                    }
                    break;
                }
                case SpectralMode::warp:
                {
                    const auto ratio = warpRatio(amount);
                    std::fill(c.outMag.begin(), c.outMag.begin() + bins, 0.0f);
                    for (int k = 0; k < bins; ++k)
                    {
                        const auto target = static_cast<int>(std::lround(static_cast<float>(k) * ratio));
                        if (target >= 0 && target < bins && c.mag[static_cast<size_t>(k)] > c.outMag[static_cast<size_t>(target)])
                        {
                            c.outMag[static_cast<size_t>(target)] = c.mag[static_cast<size_t>(k)];
                            c.outPhase[static_cast<size_t>(target)] = c.ph[static_cast<size_t>(k)] * ratio;
                        }
                    }
                    break;
                }
                case SpectralMode::sparse:
                {
                    const auto keep = std::min(bins, sparseCount(amount));
                    std::copy(c.mag.begin(), c.mag.begin() + bins, c.sorted.begin());
                    std::nth_element(c.sorted.begin(), c.sorted.begin() + keep - 1, c.sorted.begin() + bins, std::greater<float>());
                    const auto threshold = c.sorted[static_cast<size_t>(keep - 1)];
                    for (int k = 0; k < bins; ++k)
                        if (c.mag[static_cast<size_t>(k)] < threshold)
                            c.outMag[static_cast<size_t>(k)] = 0.0f;
                    break;
                }
                case SpectralMode::phase:
                    for (int k = 0; k < bins; ++k)
                        c.outPhase[static_cast<size_t>(k)] = amount * 2.0f * pi * random();
                    break;
            }

            for (int k = 0; k < bins; ++k)
            {
                const auto ks = static_cast<size_t>(k);
                c.time[2 * ks] = c.outMag[ks] * std::cos(c.outPhase[ks]);
                c.time[2 * ks + 1] = c.outMag[ks] * std::sin(c.outPhase[ks]);
            }
            c.time[1] = 0.0f;
            c.time[static_cast<size_t>(n) + 1] = 0.0f;
            fft->performRealOnlyInverseTransform(c.time.data());
            const auto norm = fftScale / 1.5f;
            for (int i = 0; i < n; ++i)
                c.out[static_cast<size_t>((start + i) & mask)] += c.time[static_cast<size_t>(i)] * win[i] * norm;

            if (picture)
                publish(c, bins);
        }

        // 48 bars, log spaced from 40 Hz to 18 kHz, as decibels between -80 and 0 relative to a full scale tone.
        void publish(const Channel& c, int bins)
        {
            for (int b = 0; b < barCount; ++b)
            {
                const auto low = 40.0 * std::pow(450.0, static_cast<double>(b) / barCount);
                const auto high = 40.0 * std::pow(450.0, static_cast<double>(b + 1) / barCount);
                const auto first = juce::jlimit(1, bins - 1, static_cast<int>(low * n / sampleRateForBars));
                const auto last = juce::jlimit(first, bins - 1, static_cast<int>(high * n / sampleRateForBars));
                float peak = 0;
                for (int k = first; k <= last; ++k)
                    peak = std::max(peak, c.outMag[static_cast<size_t>(k)]);
                const auto db = 20.0f * std::log10(peak / (static_cast<float>(n) * .25f) + 1e-6f);
                display[static_cast<size_t>(b)].store(juce::jlimit(0.0f, 1.0f, (db + 80.0f) / 80.0f), std::memory_order_relaxed);
            }
        }

        std::array<Channel, 2> ch;
        std::array<std::atomic<float>, barCount> display {};
        juce::dsp::FFT* fft = nullptr;
        const float* win = nullptr;
        const SpectralControls* params = nullptr;
        double sampleRateForBars = 44100;
        float fftScale = 1.0f;
        int maxN = 0, n = 0, hop = 0;
        int64_t mask = 0, position = 0;
        bool capturePending = false;
        uint32_t rng = 0x9e3779b9u;
    };

    void startSwitch(int size)
    {
        active = 1 - active;
        auto& engine = engines[static_cast<size_t>(active)];
        engine.configure(sizes[index(size)], ffts[index(size)].get(), windows[index(size)].data(), scales[index(size)], &targets);
        engine.sampleRateForBars = sampleRate;
        switchElapsed = 0;
        switching = true;
    }

    double samplesPerBeat() const { return 60.0 / tempo * sampleRate; }
    double freezeInterval() const { return juce::jmax(1.0, GranularCloud::divisionBeats(targets.division) * samplesPerBeat()); }

    void publishTail()
    {
        const auto window = static_cast<double>(sizes[index(targets.size)]) / sampleRate;
        const auto long_ = targets.mode == static_cast<int>(SpectralMode::smear) || targets.mode == static_cast<int>(SpectralMode::freeze)
                        || targets.mode == static_cast<int>(SpectralMode::drift);
        tail.store(window + (long_ ? 4.0 : .1), std::memory_order_relaxed);
    }

    std::array<Engine, 2> engines;
    std::array<std::unique_ptr<juce::dsp::FFT>, sizeCount> ffts;
    std::array<std::vector<float>, sizeCount> windows;
    std::array<int, sizeCount> sizes {};
    std::array<float, sizeCount> scales {};
    SpectralControls targets;
    juce::SmoothedValue<float> mixValue, toneValue;
    std::array<float, 2> tone {};
    std::atomic<double> tail { 0.0 };
    double sampleRate = 44100, tempo = 120, freezeCountdown = 1;
    static constexpr float toneCoefficient = .25f;
    int active = 0, switchElapsed = 0, cooldown = 0, warmLeft = 0;
    bool switching = false, running = false;
};
}
