#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "Effects.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <vector>

namespace rack
{
struct PitchControls
{
    float semitones = 0;    // -24..24
    float fine = 0;         // cents, -100..100
    float formant = 0;      // semitones, -12..12
    int formantMode = 0;    // 0 keeps the voice's own formants, 1 lets them follow the pitch
    float glideMs = 0;      // how long a change of pitch or formant takes
    float mix = 1.0f;       // 0..1
};

// What the card's screen shows: the input's spectrum, its formant curve, and where the formant curve went.
struct PitchPicture
{
    static constexpr size_t barCount = 48;
    std::array<float, barCount> input {}, formantIn {}, formantOut {};
    bool active = false;
};

// An FFT pitch shifter with its own control of the formants. Every window of the input is turned into magnitudes and
// phases; the spectral envelope (the formants) is measured by cepstral smoothing and divided out, the flattened
// spectrum is moved by the pitch ratio with its phases re-built from the shifted frequencies, and the envelope, warped
// by the formant ratio, is put back. Preserving the formants keeps a voice human while its pitch moves; letting them
// follow the pitch gives the classic chipmunk and monster.
//
// Like the Spectral card it has one fixed latency (a window) while it is `present`, so the rack can report it to the
// host and delay its own dry path to match.
class PitchShifter
{
public:
    static constexpr float pi = 3.14159265358979323846f;
    static constexpr int overlap = 4;

    static juce::StringArray formantModeNames() { return { "Preserve", "Follow" }; }

    void prepare(double rate, PitchControls controls)
    {
        sampleRate = rate;
        const auto wanted = 2048.0 * rate / 44100.0;
        const auto order = juce::jlimit(9, 13, static_cast<int>(std::lround(std::log2(wanted))));
        n = 1 << order;
        hop = n / overlap;
        bins = n / 2 + 1;
        fft = std::make_unique<juce::dsp::FFT>(order);
        window.assign(static_cast<size_t>(n), 0.0f);
        for (int i = 0; i < n; ++i)
            window[static_cast<size_t>(i)] = .5f - .5f * std::cos(2.0f * pi * static_cast<float>(i) / static_cast<float>(n));
        // Learn the transform's own scaling instead of assuming it: a unit impulse should come back as 1.
        std::vector<float> probe(static_cast<size_t>(n) * 2, 0.0f);
        probe[0] = 1.0f;
        fft->performRealOnlyForwardTransform(probe.data(), true);
        fft->performRealOnlyInverseTransform(probe.data());
        scale = std::abs(probe[0]) > 1e-9f ? 1.0f / probe[0] : 1.0f;

        fixedLatency = n;
        ringMask = 2 * static_cast<int64_t>(n) - 1;
        for (auto& ring : inputRings)
            ring.assign(static_cast<size_t>(2 * n), 0.0f);
        for (auto& channel : channels)
            channel.allocate(n, bins);
        lifter = juce::jlimit(8, n / 8, static_cast<int>(std::lround(rate / 1100.0)));

        position = 0;
        running = false;
        cooldown = 0;
        coolSamples = 2 * n;
        targets = sanitised(controls);
        initialise(mixValue, rate, targets.mix, .005);
        initialise(presentValue, rate, present ? 1.0f : 0.0f, .025);
        initialise(pitchValue, rate, targets.semitones + targets.fine * .01f, glideSeconds(targets));
        initialise(formantValue, rate, targets.formant, glideSeconds(targets));
        restart(0, true);
    }

    // Whether the card is in the signal path and adds its latency. A card that is not present passes the input
    // through untouched; the change crossfades over a few milliseconds.
    void setPresent(bool inPath, bool immediately = false)
    {
        present = inPath;
        if (immediately)
            presentValue.setCurrentAndTargetValue(inPath ? 1.0f : 0.0f);
        else
            presentValue.setTargetValue(inPath ? 1.0f : 0.0f);
    }

    void setTargets(PitchControls controls)
    {
        const auto previousGlide = targets.glideMs;
        targets = sanitised(controls);
        mixValue.setTargetValue(targets.mix);
        if (targets.glideMs != previousGlide)
        {
            pitchValue.reset(sampleRate, glideSeconds(targets));
            formantValue.reset(sampleRate, glideSeconds(targets));
        }
        pitchValue.setTargetValue(targets.semitones + targets.fine * .01f);
        formantValue.setTargetValue(targets.formant);
    }

    // One frame in, one frame out. `wet` is the card's own power fade: at 0 the card passes its delayed input.
    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto count = juce::jlimit(1, 2, channelCount);
        const auto mix = mixValue.getNextValue();
        const auto presence = presentValue.getNextValue();
        pitchNow = pitchValue.getNextValue();
        formantNow = formantValue.getNextValue();
        const auto now = position++;
        for (int c = 0; c < count; ++c)
            inputRings[static_cast<size_t>(c)][static_cast<size_t>(now & ringMask)] = samples[static_cast<size_t>(c)];

        const auto engaged = present || presence > 0.0f;
        if (wet > 0 && engaged)
            cooldown = coolSamples;
        const auto run = engaged && cooldown > 0;
        if (wet <= 0 && cooldown > 0)
            --cooldown;
        if (run && !running)
            restart(now, false);
        running = run;

        if (run)
            for (int c = 0; c < count; ++c)
            {
                auto& channel = channels[static_cast<size_t>(c)];
                while (channel.nextStart + n <= now + 1)
                {
                    frame(channel, inputRings[static_cast<size_t>(c)].data(), channel.nextStart, c == 0);
                    channel.nextStart += hop;
                }
            }

        const auto read = now - fixedLatency;
        std::array<float, 2> delayed {}, shifted {};
        auto gate = 1.0f;
        if (read >= 0)
        {
            const auto slot = static_cast<size_t>(read & ringMask);
            for (int c = 0; c < count; ++c)
                delayed[static_cast<size_t>(c)] = inputRings[static_cast<size_t>(c)][slot];
            if (run)
            {
                for (int c = 0; c < count; ++c)
                {
                    auto& out = channels[static_cast<size_t>(c)].out[slot];
                    shifted[static_cast<size_t>(c)] = out;
                    out = 0.0f;
                }
                gate = ready(read);
            }
        }

        for (int c = 0; c < count; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            const auto mixed = delayed[cs] * (1.0f - mix * gate) + softLimit(shifted[cs]) * gate * mix;
            auto result = std::lerp(delayed[cs], mixed, wet);
            result = std::lerp(samples[cs], result, presence);
            samples[cs] = std::isfinite(result) ? result : 0.0f;
        }
    }

    // How far behind the input the card is while present.
    int latencySamples() const { return fixedLatency; }

    double tailSeconds() const { return static_cast<double>(fixedLatency) / sampleRate + .1; }

    PitchPicture picture() const
    {
        PitchPicture result;
        for (size_t i = 0; i < PitchPicture::barCount; ++i)
        {
            result.input[i] = display[0][i].load(std::memory_order_relaxed);
            result.formantIn[i] = display[1][i].load(std::memory_order_relaxed);
            result.formantOut[i] = display[2][i].load(std::memory_order_relaxed);
        }
        result.active = running.load(std::memory_order_relaxed);
        return result;
    }

private:
    struct Channel
    {
        std::vector<float> out, time, cepstrum, mag, lastPhase, sumPhase, trueBin, logEnvelope, synthMag, synthBin;
        int64_t nextStart = 0;

        void allocate(int window, int binCount)
        {
            out.assign(static_cast<size_t>(2 * window), 0.0f);
            time.assign(static_cast<size_t>(2 * window), 0.0f);
            cepstrum.assign(static_cast<size_t>(2 * window), 0.0f);
            for (auto* v : { &mag, &lastPhase, &sumPhase, &trueBin, &logEnvelope, &synthMag, &synthBin })
                v->assign(static_cast<size_t>(binCount), 0.0f);
        }
    };

    static PitchControls sanitised(PitchControls controls)
    {
        controls.semitones = juce::jlimit(-24.0f, 24.0f, controls.semitones);
        controls.fine = juce::jlimit(-100.0f, 100.0f, controls.fine);
        controls.formant = juce::jlimit(-12.0f, 12.0f, controls.formant);
        controls.formantMode = juce::jlimit(0, 1, controls.formantMode);
        controls.glideMs = juce::jlimit(0.0f, 2000.0f, controls.glideMs);
        controls.mix = juce::jlimit(0.0f, 1.0f, controls.mix);
        return controls;
    }

    static double glideSeconds(const PitchControls& controls) { return juce::jmax(.005, controls.glideMs * .001); }

    // Quiet and loud inputs both stay inside a bounded range: linear up to 4, then a soft knee that tops out at 6.
    static float softLimit(float x)
    {
        const auto a = std::abs(x);
        if (a <= 4.0f)
            return x;
        return std::copysign(4.0f + 2.0f * std::tanh((a - 4.0f) * .5f), x);
    }

    static float wrap(float x) { return x - 2.0f * pi * std::round(x / (2.0f * pi)); }

    // Starts over at `at`: frames are computed from the input history that is still there, so the first complete
    // output position is known in advance (`readyPos`).
    void restart(int64_t at, bool cold)
    {
        readyPos = -1;
        for (size_t c = 0; c < channels.size(); ++c)
        {
            auto& channel = channels[c];
            std::fill(channel.out.begin(), channel.out.end(), 0.0f);
            std::fill(channel.lastPhase.begin(), channel.lastPhase.end(), 0.0f);
            std::fill(channel.sumPhase.begin(), channel.sumPhase.end(), 0.0f);
            // Each channel has its own frame grid, so the heavy work never lands on one sample.
            const auto offset = static_cast<int64_t>((static_cast<int>(c) * hop / 2) % hop);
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
        for (auto& row : display)
            for (auto& bar : row)
                bar.store(0.0f, std::memory_order_relaxed);
    }

    // 0 until every position has all four overlapping frames, then up to 1 over one hop.
    float ready(int64_t read) const
    {
        if (readyPos < 0)
            return 1.0f;
        return juce::jlimit(0.0f, 1.0f, static_cast<float>(read - readyPos) / static_cast<float>(hop));
    }

    // The log envelope at a fractional bin, held flat past either end.
    static float envelopeAt(const std::vector<float>& logEnvelope, float bin, int bins)
    {
        if (bin <= 0)
            return logEnvelope[0];
        if (bin >= static_cast<float>(bins - 1))
            return logEnvelope[static_cast<size_t>(bins - 1)];
        const auto low = static_cast<int>(bin);
        const auto fraction = bin - static_cast<float>(low);
        return std::lerp(logEnvelope[static_cast<size_t>(low)], logEnvelope[static_cast<size_t>(low + 1)], fraction);
    }

    void frame(Channel& c, const float* input, int64_t start, bool picture)
    {
        for (int i = 0; i < n; ++i)
            c.time[static_cast<size_t>(i)] = input[(start + i) & ringMask] * window[static_cast<size_t>(i)];
        std::fill(c.time.begin() + n, c.time.begin() + 2 * n, 0.0f);
        fft->performRealOnlyForwardTransform(c.time.data(), true);

        // Magnitudes, and the true frequency of each bin (in bins) from how far its phase moved since the last frame.
        const auto expected = 2.0f * pi / static_cast<float>(overlap);
        for (int k = 0; k < bins; ++k)
        {
            const auto ks = static_cast<size_t>(k);
            const auto re = c.time[2 * ks], im = c.time[2 * ks + 1];
            c.mag[ks] = std::sqrt(re * re + im * im);
            const auto phase = std::atan2(im, re);
            const auto deviation = wrap(phase - c.lastPhase[ks] - expected * static_cast<float>(k));
            c.lastPhase[ks] = phase;
            c.trueBin[ks] = static_cast<float>(k) + deviation * static_cast<float>(overlap) / (2.0f * pi);
        }

        // Spectral envelope: the low quefrencies of the log magnitudes. The log spectrum is real and even, so the
        // same transform measures and rebuilds it.
        for (int i = 0; i < n; ++i)
            c.cepstrum[static_cast<size_t>(i)] = std::log(c.mag[static_cast<size_t>(i < bins ? i : n - i)] + 1e-6f);
        std::fill(c.cepstrum.begin() + n, c.cepstrum.begin() + 2 * n, 0.0f);
        fft->performRealOnlyForwardTransform(c.cepstrum.data(), true);
        for (int q = 0; q < bins; ++q)
        {
            const auto qs = static_cast<size_t>(q);
            // A raised-cosine lifter keeps the envelope smooth.
            const auto keep = q <= lifter ? .5f + .5f * std::cos(pi * static_cast<float>(q) / static_cast<float>(lifter + 1)) : 0.0f;
            c.cepstrum[2 * qs] *= keep;
            c.cepstrum[2 * qs + 1] = 0.0f;
        }
        fft->performRealOnlyInverseTransform(c.cepstrum.data());
        for (int k = 0; k < bins; ++k)
            c.logEnvelope[static_cast<size_t>(k)] = c.cepstrum[static_cast<size_t>(k)] * scale;

        const auto ratio = std::exp2(pitchNow / 12.0f);
        // The Formant knob's own warp, and the warp the card actually applies: the knob's, times the pitch
        // ratio when the mode carries the formants along with the pitch. Written as a product because the two
        // are answerable for different things -- see the level correction below.
        const auto knobRatio = std::exp2(formantNow / 12.0f);
        const auto formantRatio = knobRatio * (targets.formantMode == 1 ? ratio : 1.0f);

        // Move the flattened spectrum by the pitch ratio.
        std::fill(c.synthMag.begin(), c.synthMag.end(), 0.0f);
        std::fill(c.synthBin.begin(), c.synthBin.end(), 0.0f);
        for (int k = 0; k < bins; ++k)
        {
            const auto ks = static_cast<size_t>(k);
            const auto target = static_cast<int>(std::lround(static_cast<float>(k) * ratio));
            if (target < 0 || target >= bins)
                continue;
            const auto flat = c.mag[ks] * std::exp(-c.logEnvelope[ks]);
            c.synthMag[static_cast<size_t>(target)] += flat;
            c.synthBin[static_cast<size_t>(target)] = c.trueBin[ks] * ratio;
        }

        // Put the envelope back, warped by the formant ratio -- and alongside it, what the same frame would
        // weigh if the formants were carried along with the pitch instead.
        //
        // Each bin is flattened by dividing out the envelope at the bin it came FROM and re-enveloped by
        // multiplying in the envelope at the bin it moved TO. Carrying the formants along is the one choice of
        // mode where those are the same bin, so it is the only one that is a guaranteed round trip; every other
        // setting of the mode re-reads the curve somewhere else, and the two only cancel where the curve is
        // flat. On sparse material it is not remotely flat and it is not an envelope either -- a cepstral
        // envelope of a few partials follows the partials themselves -- so a note shifted up reads the curve
        // where there was no sound at all and arrives gutted. Measured on a tone an octave up: 18 dB down.
        // Down an octave it reads the skirt of its own bump and arrives 11 dB too loud on a voice.
        //
        // So the mode's re-colouring is held to the level the carried round trip would have given. The Formant
        // KNOB is deliberately left out of the correction: tilting the spectrum is what that knob is for, and
        // the loudness that comes with the tilt is part of it. Because both sums are taken through the knob's
        // own warp, the correction is identically 1 whenever the pitch is not moving, whatever the knob is set
        // to -- the knob keeps its full range and its level, and only the pitch move is held to account.
        const auto carried = knobRatio * ratio;
        auto built = 0.0f, carriedLevel = 0.0f;
        for (int j = 0; j < bins; ++j)
        {
            const auto js = static_cast<size_t>(j);
            const auto flat = c.synthMag[js];
            c.synthMag[js] = flat * std::exp(envelopeAt(c.logEnvelope, static_cast<float>(j) / formantRatio, bins));
            built += c.synthMag[js];
            carriedLevel += flat * std::exp(envelopeAt(c.logEnvelope, static_cast<float>(j) / carried, bins));
        }

        // The clamp is for the frames where `built` is almost nothing: a bounded correction cannot turn the
        // quantisation floor under a near-silent frame into a click.
        const auto levelGain = juce::jlimit(.03125f, 32.0f, built > 1e-9f ? carriedLevel / built : 1.0f);

        // Rebuild each bin's phase from its frequency.
        for (int j = 0; j < bins; ++j)
        {
            const auto js = static_cast<size_t>(j);
            const auto magnitude = c.synthMag[js] * levelGain;
            const auto advance = 2.0f * pi * (c.synthBin[js] - static_cast<float>(j)) / static_cast<float>(overlap)
                               + expected * static_cast<float>(j);
            c.sumPhase[js] = wrap(c.sumPhase[js] + advance);
            c.time[2 * js] = magnitude * std::cos(c.sumPhase[js]);
            c.time[2 * js + 1] = magnitude * std::sin(c.sumPhase[js]);
        }
        c.time[1] = 0.0f;
        c.time[static_cast<size_t>(n) + 1] = 0.0f;
        fft->performRealOnlyInverseTransform(c.time.data());
        const auto norm = scale / 1.5f;
        for (int i = 0; i < n; ++i)
            c.out[static_cast<size_t>((start + i) & ringMask)] += c.time[static_cast<size_t>(i)] * window[static_cast<size_t>(i)] * norm;

        if (picture)
            publish(c, formantRatio);
    }

    // 48 bars, log spaced from 40 Hz to 18 kHz, as decibels between -80 and 0 relative to a full scale tone: the
    // input's spectrum, its formant curve, and the formant curve after the warp.
    void publish(const Channel& c, float formantRatio)
    {
        for (int b = 0; b < static_cast<int>(PitchPicture::barCount); ++b)
        {
            const auto low = 40.0 * std::pow(450.0, static_cast<double>(b) / PitchPicture::barCount);
            const auto high = 40.0 * std::pow(450.0, static_cast<double>(b + 1) / PitchPicture::barCount);
            const auto first = juce::jlimit(1, bins - 1, static_cast<int>(low * n / sampleRate));
            const auto last = juce::jlimit(first, bins - 1, static_cast<int>(high * n / sampleRate));
            float peak = 0;
            for (int k = first; k <= last; ++k)
                peak = std::max(peak, c.mag[static_cast<size_t>(k)]);
            const auto centre = .5f * static_cast<float>(first + last);
            const auto reference = static_cast<float>(n) * .25f;
            const auto level = [reference](float magnitude)
            {
                return juce::jlimit(0.0f, 1.0f, (20.0f * std::log10(magnitude / reference + 1e-6f) + 80.0f) / 80.0f);
            };
            const auto bar = static_cast<size_t>(b);
            display[0][bar].store(level(peak), std::memory_order_relaxed);
            display[1][bar].store(level(std::exp(envelopeAt(c.logEnvelope, centre, bins))), std::memory_order_relaxed);
            display[2][bar].store(level(std::exp(envelopeAt(c.logEnvelope, centre / formantRatio, bins))), std::memory_order_relaxed);
        }
    }

    std::array<Channel, 2> channels;
    std::array<std::vector<float>, 2> inputRings;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> window;
    std::array<std::array<std::atomic<float>, PitchPicture::barCount>, 3> display {};
    PitchControls targets;
    juce::SmoothedValue<float> mixValue, presentValue, pitchValue, formantValue;
    std::atomic<bool> running { false };
    double sampleRate = 44100;
    float scale = 1.0f, pitchNow = 0, formantNow = 0;
    int n = 2048, hop = 512, bins = 1025, lifter = 40, fixedLatency = 2048, cooldown = 0, coolSamples = 0;
    int64_t position = 0, ringMask = 0, readyPos = -1;
    bool present = true;
};
}
