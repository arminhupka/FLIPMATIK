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
// APPEND ONLY. The host parameter is a choice built from this order and a session stores the index, so a mode
// inserted anywhere but the end would repoint every saved preset at a different sound.
enum class SpectralMode { freeze, smear, drift, warp, sparse, phase, mirror, sieve, shimmer, contrast };

struct SpectralControls
{
    int mode = 1;          // SpectralMode
    float amount = .5f;    // 0 to 1; what it means depends on the mode
    int size = 1;          // 0, 1, 2: a 1024, 2048 or 4096 sample window at 44.1 kHz
    float tone = .5f;      // 0 dark, .5 flat, 1 bright
    float mix = .5f;       // 0 to 1
    int division = 18;     // Freeze recapture, see GranularCloud::divisionNames (18 is one bar)
    // Smear only. Every one of the three is neutral at its default, so a preset saved before they existed
    // plays back exactly as it did.
    float smearTilt = 0;   // -1 lows hold longest, 0 the whole band alike, 1 highs hold longest
    float smearBlur = 0;   // 0 to 1; how far the held magnitudes spread across neighbouring bins
    float smearShimmer = 0;// 0 to 1; how much of an octave-up copy of the tail folds back into the tail
    // The band the card works in, in hertz. Outside it a bin comes out as it went in, whatever the mode, so the
    // card can hold or shatter the top of a mix while its bass plays through -- which no setting of Mix can do,
    // because Mix is the whole band at once. Wide open by default, which is the card as it was.
    float bandLow = 20;
    float bandHigh = 20000;
};

// What the card's screen shows: the output spectrum as log-spaced bars, and the window in use.
struct SpectrumPicture
{
    std::array<float, 48> bars {};
    float windowMs = 0;
    bool active = false;
};

// A short-time Fourier transform card. Every window of the input is turned into magnitudes and phases, bent by the
// chosen mode (hold, smear, chase, warp, thin out or re-phase) and overlap-added back; a hop is a quarter window.
//
// The card has one fixed latency, the largest window, whatever the Size or power: while the card is `present` its
// output is always that far behind the input, so the rack can report it to the host and delay its own dry path to
// match. Size changes crossfade between two engines that share one input history, so they neither drop out nor dip.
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
            const auto order = juce::jlimit(8, 14, static_cast<int>(std::lround(std::log2(wanted))));
            const auto at = static_cast<size_t>(s);
            sizes[at] = 1 << order;
            ffts[at] = std::make_unique<juce::dsp::FFT>(order);
            windows[at].assign(static_cast<size_t>(1 << order), 0.0f);
            for (size_t i = 0; i < windows[at].size(); ++i)
                windows[at][i] = .5f - .5f * std::cos(2.0f * pi * static_cast<float>(i) / static_cast<float>(windows[at].size()));
            // Learn the transform's own scaling instead of assuming it: a unit impulse should come back as 1.
            std::vector<float> probe(windows[at].size() * 2, 0.0f);
            probe[0] = 1.0f;
            ffts[at]->performRealOnlyForwardTransform(probe.data(), true);
            ffts[at]->performRealOnlyInverseTransform(probe.data());
            scales[at] = std::abs(probe[0]) > 1e-9f ? 1.0f / probe[0] : 1.0f;
        }
        fixedLatency = sizes[sizeCount - 1];
        ringMask = 2 * static_cast<int64_t>(fixedLatency) - 1;
        for (auto& ring : inputRings)
            ring.assign(static_cast<size_t>(2 * fixedLatency), 0.0f);
        for (auto& engine : engines)
        {
            engine.allocate(fixedLatency, ringMask);
            engine.params = &targets;
            engine.sampleRateForBars = rate;
        }

        controls.size = juce::jlimit(0, sizeCount - 1, controls.size);
        targets = controls;
        position = 0;
        active = 0;
        switching = false;
        running = false;
        cooldown = 0;
        coolSamples = 2 * fixedLatency;
        tempo = 120;
        freezeCountdown = freezeInterval();
        tone = {};
        toneCoefficient = 1.0f - std::exp(-2.0f * pi * 2000.0f / static_cast<float>(rate));
        engines[0].restart(sizes[index(controls.size)], controls.size, ffts[index(controls.size)].get(),
                           windows[index(controls.size)].data(), scales[index(controls.size)], 0, gridQuarter, true);
        initialise(mixValue, rate, controls.mix, .005);
        initialise(toneValue, rate, controls.tone, .01);
        initialise(presentValue, rate, present ? 1.0f : 0.0f, .025);
        publishTail();
    }

    // Whether the card is in the signal path and adds its fixed latency. A card that is not present passes the
    // input through untouched; the change crossfades over a few milliseconds.
    void setPresent(bool inPath, bool immediately = false)
    {
        present = inPath;
        if (immediately)
            presentValue.setCurrentAndTargetValue(inPath ? 1.0f : 0.0f);
        else
            presentValue.setTargetValue(inPath ? 1.0f : 0.0f);
    }

    // Which quarter of a hop this card's frame grid is shifted by, so two cards never compute on the same sample.
    void setGridPhase(int quarter) { gridQuarter = juce::jlimit(0, 3, quarter); }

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
        controls.mode = juce::jlimit(0, static_cast<int>(SpectralMode::contrast), controls.mode);
        controls.size = juce::jlimit(0, sizeCount - 1, controls.size);
        targets = controls;
        mixValue.setTargetValue(controls.mix);
        toneValue.setTargetValue(controls.tone);
        publishTail();
    }

    // One frame in, one frame out. `wet` is the card's own power fade: at 0 the card passes its delayed input.
    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto channels = juce::jlimit(1, 2, channelCount);
        const auto mix = mixValue.getNextValue();
        const auto toneNow = toneValue.getNextValue();
        const auto presence = presentValue.getNextValue();
        const auto now = position++;
        for (int c = 0; c < channels; ++c)
            inputRings[static_cast<size_t>(c)][static_cast<size_t>(now & ringMask)] = samples[static_cast<size_t>(c)];

        if (--freezeCountdown <= 0)
        {
            freezeCountdown += freezeInterval();
            for (auto& engine : engines)
                for (auto& channel : engine.ch)
                    channel.capture = true;
        }

        const auto engaged = present || presence > 0.0f;
        if (wet > 0 && engaged)
            cooldown = coolSamples;
        const auto run = engaged && cooldown > 0;
        if (wet <= 0 && cooldown > 0)
            --cooldown;
        if (run && !running)
        {
            // Frames were not computed while idle: start afresh from the input history that is still there.
            switching = false;
            engines[static_cast<size_t>(active)].restart(sizes[index(targets.size)], targets.size, ffts[index(targets.size)].get(),
                                                        windows[index(targets.size)].data(), scales[index(targets.size)], now,
                                                        gridQuarter, false);
        }
        running = run;
        if (!engaged && presence <= 0.0f)
        {
            // Nothing to do but keep listening: the history above is all the card needs.
            tone = {};
        }

        if (run)
        {
            if (!switching && targets.size != engines[static_cast<size_t>(active)].sizeIndex)
                startSwitch(now);
            engines[static_cast<size_t>(active)].advance(inputRings, ringMask, now, channels, true);
            if (switching)
                engines[static_cast<size_t>(1 - active)].advance(inputRings, ringMask, now, channels, false);
        }

        const auto read = now - fixedLatency;
        std::array<float, 2> delayed {}, wetNow {}, wetOld {};
        auto gateNew = 1.0f, gateOld = 1.0f;
        if (read >= 0)
        {
            const auto slot = static_cast<size_t>(read & ringMask);
            for (int c = 0; c < channels; ++c)
                delayed[static_cast<size_t>(c)] = inputRings[static_cast<size_t>(c)][slot];
            if (run)
            {
                auto& live = engines[static_cast<size_t>(active)];
                for (int c = 0; c < channels; ++c)
                {
                    auto& out = live.ch[static_cast<size_t>(c)].out[slot];
                    wetNow[static_cast<size_t>(c)] = out;
                    out = 0.0f;
                }
                gateNew = live.ready(read);
                if (switching)
                {
                    auto& old = engines[static_cast<size_t>(1 - active)];
                    for (int c = 0; c < channels; ++c)
                    {
                        auto& out = old.ch[static_cast<size_t>(c)].out[slot];
                        wetOld[static_cast<size_t>(c)] = out;
                        out = 0.0f;
                    }
                    gateOld = old.ready(read);
                    if (read >= live.readyPos + live.hop && live.readyPos >= 0)
                        switching = false;
                }
            }
        }

        auto share = gateNew;
        if (switching)
            share = gateOld * (1.0f - gateNew) + gateNew;
        std::array<float, 2> out {};
        for (int c = 0; c < channels; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            auto signal = switching ? wetOld[cs] * gateOld * (1.0f - gateNew) + wetNow[cs] * gateNew : wetNow[cs] * gateNew;
            auto& state = tone[cs];
            state += (signal - state) * toneCoefficient;
            if (toneNow != .5f)
            {
                const auto highs = signal - state;
                signal += toneNow > .5f ? (toneNow - .5f) * 2.0f * highs : -(.5f - toneNow) * 1.8f * highs;
            }
            const auto mixed = delayed[cs] * (1.0f - mix * share) + softLimit(signal) * mix;
            auto result = std::lerp(delayed[cs], mixed, wet);
            result = std::lerp(samples[cs], result, presence);
            out[cs] = std::isfinite(result) ? result : 0.0f;
        }
        samples[0] = out[0];
        if (channels > 1)
            samples[1] = out[1];
    }

    // How far behind the input the card is while present, whatever its Size or power.
    int latencySamples() const { return fixedLatency; }

    // Published by the audio thread whenever the controls change; the host may ask from any thread.
    double tailSeconds() const { return tail.load(std::memory_order_relaxed); }

    SpectrumPicture picture() const
    {
        SpectrumPicture result;
        const auto& engine = engines[static_cast<size_t>(active)];
        for (size_t i = 0; i < result.bars.size(); ++i)
            result.bars[i] = engine.display[i].load(std::memory_order_relaxed);
        result.windowMs = static_cast<float>(1000.0 * sizes[index(targets.size)] / sampleRate);
        result.active = running.load(std::memory_order_relaxed);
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
            std::vector<float> out, time;
            std::vector<float> mag, ph, prevPh, inst, held, acc, adv, chase, frozenTarget, frozenCurrent, frozenPhase,
                outMag, outPhase, sorted, blurred, foldA, foldB, foldRe, foldIm;
            int64_t nextStart = 0;
            bool capture = false;
            int lastMode = -1;
            bool frozen = false;
            float fade = 0;
        };

        void allocate(int largest, int64_t mask)
        {
            ringMask = mask;
            const auto bins = static_cast<size_t>(largest / 2 + 1);
            for (auto& c : ch)
            {
                c.out.assign(static_cast<size_t>(2 * largest), 0.0f);
                c.time.assign(static_cast<size_t>(2 * largest), 0.0f);
                for (auto* v : { &c.mag, &c.ph, &c.prevPh, &c.inst, &c.held, &c.acc, &c.adv, &c.chase, &c.frozenTarget,
                                 &c.frozenCurrent, &c.frozenPhase, &c.outMag, &c.outPhase, &c.sorted, &c.blurred,
                                 &c.foldA, &c.foldB, &c.foldRe, &c.foldIm })
                    v->assign(bins, 0.0f);
            }
            logPos.assign(bins, 0.0f);
        }

        // Starts this engine over at `at` with a new window. Frames are computed from the shared input history, so
        // the first complete output position is known in advance (`readyPos`).
        void restart(int window, int size, juce::dsp::FFT* transform, const float* hann, float scale, int64_t at, int quarter,
                     bool cold)
        {
            n = window;
            hop = window / 4;
            sizeIndex = size;
            fft = transform;
            win = hann;
            fftScale = scale;
            readyPos = -1;
            // Where each bin sits on the log axis the card's screen draws, 40 Hz to 18 kHz. Computed here, once per
            // window, because Smear's tilt needs it on every bin of every frame.
            {
                const auto bins = n / 2 + 1;
                const auto span = std::log(18000.0f / 40.0f);
                for (int k = 0; k < bins; ++k)
                {
                    const auto hz = static_cast<float>(k) * static_cast<float>(sampleRateForBars) / static_cast<float>(n);
                    logPos[static_cast<size_t>(k)] = juce::jlimit(0.0f, 1.0f, std::log(juce::jmax(40.0f, hz) / 40.0f) / span);
                }
            }
            for (int c = 0; c < 2; ++c)
            {
                auto& channel = ch[static_cast<size_t>(c)];
                channel.capture = false;
                std::fill(channel.out.begin(), channel.out.end(), 0.0f);
                std::fill(channel.prevPh.begin(), channel.prevPh.end(), 0.0f);
                channel.lastMode = -1;
                channel.frozen = false;
                channel.fade = 0;
                // Each channel and each card has its own frame grid, so the heavy work never lands on one sample.
                const auto offset = static_cast<int64_t>((quarter * hop / 4 + c * hop / 2) % hop);
                if (at >= n)
                {
                    const auto last = at - n;
                    const auto behind = ((last - offset) % hop + hop) % hop;
                    channel.nextStart = last - behind;
                }
                else
                    channel.nextStart = offset;
                if (!cold)
                    readyPos = std::max(readyPos, channel.nextStart + 3 * static_cast<int64_t>(hop));
            }
            if (cold)
                readyPos = -1;
            for (auto& bar : display)
                bar.store(0.0f, std::memory_order_relaxed);
        }

        // 0 until every position has all four overlapping frames, then up to 1 over one hop.
        float ready(int64_t read) const
        {
            if (readyPos < 0)
                return 1.0f;
            return juce::jlimit(0.0f, 1.0f, static_cast<float>(read - readyPos) / static_cast<float>(hop));
        }

        // Computes every frame whose last sample has now arrived.
        void advance(const std::array<std::vector<float>, 2>& rings, int64_t mask, int64_t now, int channels, bool picture)
        {
            for (int c = 0; c < channels; ++c)
            {
                auto& channel = ch[static_cast<size_t>(c)];
                while (channel.nextStart + n <= now + 1)
                {
                    frame(channel, rings[static_cast<size_t>(c)].data(), mask, channel.nextStart, picture && c == 0);
                    channel.nextStart += hop;
                }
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

        // Spreads the held magnitudes sideways with repeated three-tap [a, 1-2a, a] passes. The phases are left
        // as they are: diffuse magnitudes over singing phases is what turns a held note into a band of cloud
        // instead of a chorus of itself. At blur 0 nothing runs at all, so the output is bit for bit the old one.
        void smear(Channel& c, int bins)
        {
            const auto blur = juce::jlimit(0.0f, 1.0f, params->smearBlur);
            if (blur <= 0.0f || bins < 3)
                return;
            const auto a = .25f * blur;
            const auto passes = 1 + static_cast<int>(blur * 3.0f);
            const auto top = static_cast<size_t>(bins - 1);
            for (int pass = 0; pass < passes; ++pass)
            {
                std::copy(c.outMag.begin(), c.outMag.begin() + bins, c.blurred.begin());
                for (size_t k = 1; k < top; ++k)
                    c.outMag[k] = c.blurred[k] * (1.0f - 2.0f * a) + (c.blurred[k - 1] + c.blurred[k + 1]) * a;
            }
        }

        // A raised-cosine edge a third of an octave wide: 0 on the wrong side of `hertz`, 1 a third of an octave
        // past it. `rising` is the low edge of a band, which lets the high side through.
        static float octaveEdge(float hz, float hertz, bool rising)
        {
            constexpr auto width = .3333f;   // of an octave
            const auto octaves = std::log2(hz / juce::jmax(1.0f, hertz)) * (rising ? 1.0f : -1.0f);
            if (octaves <= 0)
                return 0.0f;
            if (octaves >= width)
                return 1.0f;
            const auto u = octaves / width;
            return u * u * (3.0f - 2.0f * u);
        }

        void frame(Channel& c, const float* input, int64_t mask, int64_t start, bool picture)
        {
            const auto bins = n / 2 + 1;
            for (int i = 0; i < n; ++i)
                c.time[static_cast<size_t>(i)] = input[(start + i) & mask] * win[i];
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

            if (c.lastMode != mode)
            {
                c.lastMode = mode;
                c.held = c.mag;
                c.acc = c.ph;
                c.adv = c.inst;
                c.chase = c.mag;
                c.frozen = false;
                c.fade = 0;
                std::fill(c.foldA.begin(), c.foldA.end(), 0.0f);
                std::fill(c.foldB.begin(), c.foldB.end(), 0.0f);
            }
            c.outMag = c.mag;
            c.outPhase = c.ph;

            switch (static_cast<SpectralMode>(mode))
            {
                case SpectralMode::smear:
                {
                    const auto decay = .80f + .195f * amount;
                    const auto tilt = juce::jlimit(-1.0f, 1.0f, params->smearTilt);
                    const auto shimmer = juce::jlimit(0.0f, 1.0f, params->smearShimmer);
                    // The release is held *= decay, so its time constant is -1 / ln(decay) hops. Scaling the
                    // exponent per bin scales that time: 1 leaves the bin alone, 4 shortens it fourfold, .25
                    // lengthens it fourfold. At tilt 0 the scale is 1 across the band and this is the old loop.
                    const auto logDecay = std::log(decay);
                    for (int k = 0; k < bins; ++k)
                    {
                        const auto ks = static_cast<size_t>(k);
                        const auto bin = tilt == 0.0f
                                       ? decay
                                       : std::exp(logDecay * std::pow(4.0f, -tilt * (logPos[ks] - .5f) * 2.0f));
                        if (c.mag[ks] >= c.held[ks] * bin)
                        {
                            c.held[ks] = c.mag[ks];
                            c.acc[ks] = c.ph[ks];
                            c.adv[ks] = c.inst[ks];
                            c.outMag[ks] = c.held[ks];
                        }
                        else
                        {
                            c.held[ks] *= bin;
                            c.acc[ks] = wrap(c.acc[ks] + c.adv[ks]);
                            // Only a releasing bin takes the octave fold, so the hit itself stays clean and the
                            // shimmer grows in behind it.
                            c.outMag[ks] = c.held[ks] + (shimmer > 0.0f ? c.held[ks / 2] * shimmer * .7f : 0.0f);
                        }
                        c.outPhase[ks] = c.acc[ks];
                    }
                    smear(c, bins);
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
                    if (c.capture)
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

                // Mirror: the spectrum reflected about a bin Amount picks, so what was low comes out high and
                // what was high comes out low. Warp scales the spectrum and keeps its order; this turns it over,
                // which is a different sound entirely -- a voice comes back as its own negative.
                case SpectralMode::mirror:
                {
                    // Reflected in LOG frequency about an axis the knob sweeps from 150 Hz to 4 kHz, so a partial
                    // an octave below the axis comes back an octave above it. Reflecting in bin number instead
                    // puts everything an ear can hear up against Nyquist, where the mirror is a mute.
                    const auto perBinHz = static_cast<float>(sampleRateForBars) / static_cast<float>(n);
                    const auto axisHz = 150.0f * std::pow(4000.0f / 150.0f, amount);
                    const auto pivot = axisHz / perBinHz;
                    const auto squared = pivot * pivot;
                    std::fill(c.outMag.begin(), c.outMag.begin() + bins, 0.0f);
                    for (int k = 1; k < bins; ++k)
                    {
                        const auto target = static_cast<int>(std::lround(squared / static_cast<float>(k)));
                        if (target < 1 || target >= bins)
                            continue;
                        const auto ks = static_cast<size_t>(k), ts = static_cast<size_t>(target);
                        if (c.mag[ks] > c.outMag[ts])
                        {
                            c.outMag[ts] = c.mag[ks];
                            c.outPhase[ts] = c.ph[ks];
                        }
                    }
                    break;
                }

                // Sieve: the tonal part of the sound, or everything that is not the tonal part.
                //
                // A bin standing well above its neighbours is a partial; a bin sitting at the level of its
                // neighbours is noise, breath or the body of a transient. Comparing each bin against the local
                // average over a few bins either side separates the two, and the knob chooses which half
                // survives: below the middle it keeps the partials and takes the air out, above it keeps the air
                // and takes the notes out. The middle itself passes everything, so the control is neutral where
                // it starts and opposite at its two ends.
                case SpectralMode::sieve:
                {
                    // The local average, as three box passes over five bins -- cheap, and smooth enough that a
                    // partial's own skirt does not count as its neighbourhood.
                    std::copy(c.mag.begin(), c.mag.begin() + bins, c.blurred.begin());
                    for (int pass = 0; pass < 3; ++pass)
                    {
                        std::copy(c.blurred.begin(), c.blurred.begin() + bins, c.sorted.begin());
                        for (int k = 0; k < bins; ++k)
                        {
                            auto total = 0.0f;
                            auto counted = 0;
                            for (int j = k - 2; j <= k + 2; ++j)
                                if (j >= 0 && j < bins)
                                {
                                    total += c.sorted[static_cast<size_t>(j)];
                                    ++counted;
                                }
                            c.blurred[static_cast<size_t>(k)] = total / static_cast<float>(juce::jmax(1, counted));
                        }
                    }
                    const auto keepTonal = juce::jmax(0.0f, (.5f - amount) * 2.0f);
                    const auto keepAir = juce::jmax(0.0f, (amount - .5f) * 2.0f);
                    for (int k = 0; k < bins; ++k)
                    {
                        const auto ks = static_cast<size_t>(k);
                        const auto above = c.mag[ks] / (c.blurred[ks] + 1.0e-9f);
                        const auto tonal = juce::jlimit(0.0f, 1.0f, (above - 1.25f) / 1.75f);
                        const auto select = 1.0f - keepTonal * (1.0f - tonal) - keepAir * tonal;
                        c.outMag[ks] = c.mag[ks] * juce::jlimit(0.0f, 1.0f, select);
                    }
                    break;
                }

                // Shimmer: the spectrum with octave and fifth copies of itself folded in, added rather than
                // substituted. Warp moves the sound; this thickens it, which is the shimmering stack a reverb
                // gets from a pitch shifter in its tail, with no pitch shifter and no tail.
                case SpectralMode::shimmer:
                {
                    const auto up = juce::jmax(0.0f, (amount - .5f) * 2.0f);
                    const auto down = juce::jmax(0.0f, (.5f - amount) * 2.0f);
                    const auto fifth = juce::jmax(0.0f, (amount - .72f) / .28f);
                    const auto hold = 1.0f / (1.0f + .8f * up + .8f * down + .5f * fifth);
                    // Written as a deposit from each source bin into the bin that stands for its new frequency,
                    // not as a copy into each output bin from wherever its half lies. The difference matters: a
                    // copy reads from bin k/2, which for an odd k is not half of k, so the copy's phase advances
                    // at a frequency the bin it sits in does not stand for and the four overlapping frames cancel
                    // most of it. Depositing source k into bin 2k puts a component whose phase advances at twice
                    // k's rate into the bin that is at twice k's frequency, which is coherent by construction.
                    //
                    // Each fold carries its own phase accumulator, advanced at its own multiple of the source's
                    // instantaneous frequency, and the folds are summed as complex numbers, which is the only way
                    // two components landing in one bin add up correctly.
                    for (int k = 0; k < bins; ++k)
                    {
                        const auto ks = static_cast<size_t>(k);
                        c.foldRe[ks] = c.mag[ks] * std::cos(c.ph[ks]);
                        c.foldIm[ks] = c.mag[ks] * std::sin(c.ph[ks]);
                    }
                    const auto deposit = [&](int source, int target, float ratio, float gain, std::vector<float>& acc)
                    {
                        const auto ss = static_cast<size_t>(source);
                        acc[ss] = wrap(acc[ss] + ratio * c.inst[ss]);
                        if (target < 1 || target >= bins)
                            return;
                        const auto m = c.mag[ss] * gain;
                        c.foldRe[static_cast<size_t>(target)] += m * std::cos(acc[ss]);
                        c.foldIm[static_cast<size_t>(target)] += m * std::sin(acc[ss]);
                    };
                    if (up > 0)
                        for (int k = 1; k < bins; ++k)
                            deposit(k, 2 * k, 2.0f, up * .8f, c.foldA);
                    else if (down > 0)
                        for (int k = 2; k < bins; ++k)
                            deposit(k, k / 2, .5f, down * .8f, c.foldA);
                    if (fifth > 0)
                        for (int k = 1; k < bins; ++k)
                            deposit(k, 3 * k / 2, 1.5f, fifth * .5f, c.foldB);
                    for (int k = 0; k < bins; ++k)
                    {
                        const auto ks = static_cast<size_t>(k);
                        c.outMag[ks] = std::sqrt(c.foldRe[ks] * c.foldRe[ks] + c.foldIm[ks] * c.foldIm[ks]) * hold;
                        c.outPhase[ks] = std::atan2(c.foldIm[ks], c.foldRe[ks]);
                    }
                    break;
                }

                // Contrast: a compander across the spectrum rather than across time.
                //
                // Below the middle it expands -- the loud bins stay and the quiet ones fall away, so a full mix
                // comes back as its own skeleton. Above it, it compresses, until every bin is at the same level
                // and the sound is its own noise floor playing its own shape. The total energy is held either
                // way, so the knob is a decision about contrast and not about level.
                case SpectralMode::contrast:
                {
                    const auto power = amount < .5f ? 1.0f + (.5f - amount) * 5.0f
                                                    : 1.0f / (1.0f + (amount - .5f) * 2.6f);
                    auto peak = 1.0e-9f;
                    auto before = 0.0;
                    for (int k = 0; k < bins; ++k)
                    {
                        peak = juce::jmax(peak, c.mag[static_cast<size_t>(k)]);
                        before += static_cast<double>(c.mag[static_cast<size_t>(k)]) * c.mag[static_cast<size_t>(k)];
                    }
                    auto after = 0.0;
                    for (int k = 0; k < bins; ++k)
                    {
                        const auto ks = static_cast<size_t>(k);
                        // Taken against the frame's own peak, so the argument of the power is never above one and
                        // the curve cannot run away whatever the material.
                        c.outMag[ks] = peak * std::pow(c.mag[ks] / peak, power);
                        after += static_cast<double>(c.outMag[ks]) * c.outMag[ks];
                    }
                    const auto gain = after > 1.0e-12 ? static_cast<float>(std::sqrt(before / after)) : 1.0f;
                    for (int k = 0; k < bins; ++k)
                        c.outMag[static_cast<size_t>(k)] *= gain;
                    break;
                }
            }

            // The band the card works in. Outside it the bin comes back as it went in, whatever the mode, with a
            // third of an octave of raised cosine at each edge so nothing clicks as the edge is moved. Mixed as
            // complex numbers rather than as magnitude and phase, because half way between two phases is not a
            // phase and crossfading them rings.
            const auto lowEdge = juce::jmax(10.0f, params->bandLow), highEdge = juce::jmin(24000.0f, params->bandHigh);
            const auto banded = lowEdge > 25.0f || highEdge < 19000.0f;
            const auto perBin = static_cast<float>(sampleRateForBars) / static_cast<float>(n);
            for (int k = 0; k < bins; ++k)
            {
                const auto ks = static_cast<size_t>(k);
                auto re = c.outMag[ks] * std::cos(c.outPhase[ks]);
                auto im = c.outMag[ks] * std::sin(c.outPhase[ks]);
                if (banded)
                {
                    const auto hz = juce::jmax(1.0f, static_cast<float>(k) * perBin);
                    const auto rise = octaveEdge(hz, lowEdge, true), fall = octaveEdge(hz, highEdge, false);
                    if (const auto inside = rise * fall; inside < .9999f)
                    {
                        const auto keep = 1.0f - inside;
                        re = re * inside + c.mag[ks] * std::cos(c.ph[ks]) * keep;
                        im = im * inside + c.mag[ks] * std::sin(c.ph[ks]) * keep;
                    }
                }
                c.time[2 * ks] = re;
                c.time[2 * ks + 1] = im;
            }
            c.time[1] = 0.0f;
            c.time[static_cast<size_t>(n) + 1] = 0.0f;
            fft->performRealOnlyInverseTransform(c.time.data());
            const auto norm = fftScale / 1.5f;
            for (int i = 0; i < n; ++i)
                c.out[static_cast<size_t>((start + i) & ringMask)] += c.time[static_cast<size_t>(i)] * win[i] * norm;

            c.capture = false;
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
        std::vector<float> logPos;
        std::array<std::atomic<float>, barCount> display {};
        juce::dsp::FFT* fft = nullptr;
        const float* win = nullptr;
        const SpectralControls* params = nullptr;
        double sampleRateForBars = 44100;
        float fftScale = 1.0f;
        int n = 0, hop = 0, sizeIndex = 1;
        int64_t ringMask = 0, readyPos = -1;
        uint32_t rng = 0x9e3779b9u;
    };

    // Brings up the other engine at the new window while this one keeps playing; the output crossfades once the
    // newcomer has all four overlapping frames at every position.
    void startSwitch(int64_t now)
    {
        const auto next = 1 - active;
        engines[static_cast<size_t>(next)].restart(sizes[index(targets.size)], targets.size, ffts[index(targets.size)].get(),
                                                   windows[index(targets.size)].data(), scales[index(targets.size)], now,
                                                   gridQuarter, false);
        active = next;
        switching = true;
    }

    double samplesPerBeat() const { return 60.0 / tempo * sampleRate; }
    double freezeInterval() const { return juce::jmax(1.0, GranularCloud::divisionBeats(targets.division) * samplesPerBeat()); }

    void publishTail()
    {
        const auto window = static_cast<double>(fixedLatency) / sampleRate;
        const auto long_ = targets.mode == static_cast<int>(SpectralMode::smear) || targets.mode == static_cast<int>(SpectralMode::freeze)
                        || targets.mode == static_cast<int>(SpectralMode::drift);
        tail.store(window + (long_ ? 4.0 : .1), std::memory_order_relaxed);
    }

    std::array<Engine, 2> engines;
    std::array<std::vector<float>, 2> inputRings;
    std::array<std::unique_ptr<juce::dsp::FFT>, sizeCount> ffts;
    std::array<std::vector<float>, sizeCount> windows;
    std::array<int, sizeCount> sizes {};
    std::array<float, sizeCount> scales {};
    SpectralControls targets;
    juce::SmoothedValue<float> mixValue, toneValue, presentValue;
    std::array<float, 2> tone {};
    std::atomic<double> tail { 0.0 };
    std::atomic<bool> running { false };
    double sampleRate = 44100, tempo = 120, freezeCountdown = 1;
    float toneCoefficient = .25f;
    int fixedLatency = 4096, active = 0, cooldown = 0, coolSamples = 0, gridQuarter = 0;
    int64_t position = 0, ringMask = 0;
    bool switching = false, present = true;
};
}
