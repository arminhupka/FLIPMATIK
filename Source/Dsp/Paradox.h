#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "Effects.h"
#include "PitchFollower.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

// PARADOX. The card swaps the jobs of a sound's dimensions: its rhythm becomes a timbre and its tone becomes a
// rhythm.
//
// Two operators, running off one captured phrase:
//
//   A -- the rhythmic fingerprint becomes the waveform. Three level envelopes (low, mid, high) are measured
//        across one completed musical phrase and then traversed once per oscillator cycle instead of once per
//        bar. At a 110 Hz root the bar's contour is read 110 times a second, so what was a groove is now a
//        harmonic series. This is not the audio sped up: no source PCM is replayed. The envelope is DC-removed,
//        de-trended to make it periodic, transformed, and rendered into band-limited tables.
//
//   B -- the spectral fingerprint becomes the articulation. The phrase's smoothed energy profile is stored on a
//        log-frequency axis, sixteen snapshots deep, and then read ACROSS frequency at a musical rate, with
//        frequency position standing in for time position and energy for accent. Two separated spectral peaks
//        become two accents in the bar. This is an artistic mapping and not an extraction of the source's own
//        rhythm; moving a peak in the source moves an accent in the output.
//
// Coupling: the three waves share one pitch phase and keep their captured relative phases. Pulse decides how
// much of the spectral read reaches the output as one overall articulation; Weave decides how much it instead
// redistributes level BETWEEN the three lanes, so a spectral peak can expose the high lane's rhythm-wave for a
// moment and change tone and groove together. The two are separated deliberately: Pulse is the common term and
// Weave is the differential one, so neither squares the other.
//
// Causality: a phrase cannot be used before it has finished. The card runs Live Learn -- the LAST completed
// phrase supplies the waveform and the groove while the CURRENT input supplies loudness and, in Follow, pitch.
// So the card adds no latency at all, and before the first phrase is in it passes its input through untouched.
// Neither operator reads anything but immutable completed analysis, so there is no feedback path and no runaway.
namespace rack
{
inline constexpr int paradoxLanes = 3;        // low, mid, high
inline constexpr int paradoxCycle = 256;      // samples in a learned envelope cycle
inline constexpr int paradoxHarmonics = 128;  // paradoxCycle / 2
inline constexpr int paradoxDetail = 8;       // band-limited detail levels per lane
inline constexpr int paradoxTable = 1024;     // samples in one rendered wavetable
inline constexpr int paradoxBands = 64;       // log-frequency bands in the spectral profile
inline constexpr int paradoxSnapshots = 16;   // spectral snapshots across one phrase
inline constexpr int paradoxTrace = 64;       // points of each lane's envelope trace, for the screen
inline constexpr int paradoxWindow = 2048;    // analysis STFT window
inline constexpr int paradoxHop = 256;

struct ParadoxControls
{
    float recast = 1;       // 0 to 1; 0 is the card's input exactly, 1 is resynthesis only
    float fold = .7f;       // 0 to 1; how much of the rhythm's detail survives into the waveform
    float pulse = .5f;      // 0 to 1; how much spectrum-derived articulation reaches the output
    float weave = .35f;     // 0 to 1; how much it redistributes between the three lanes instead
    float mix = 1;
    int pitchMode = 0;      // 0 Root, 1 Follow
    float rootSemitones = 0;// semitones from C2
    int capture = 2;        // see captureNames(); 2 is one bar
    int envelopeMode = 0;   // 0 Follow, 1 Carry
    int scan = 0;           // see scanNames(); how many spectral reads per captured phrase
    bool hold = false;      // freeze the learned fingerprint and keep playing it
    float tilt = 0;         // -1 to 1; lane balance, low end to high end
    float trim = 1;         // 0 to 2; output trim
};

// What the card's screen shows: the three captured envelopes, the spectral profile at the snapshot being read,
// where the scan has reached, and whether a phrase has been learned yet.
struct ParadoxPicture
{
    std::array<std::array<float, paradoxTrace>, paradoxLanes> traces {};
    std::array<float, paradoxBands> profile {};
    float scan = 0;       // 0 to 1 across the spectral axis
    float phrase = 0;     // 0 to 1 through the phrase being captured
    float root = 0;       // hertz the oscillator is running at
    bool learned = false;
    bool active = false;
};

class Paradox
{
public:
    // APPEND ONLY: a saved session stores the index.
    static juce::StringArray captureNames() { return { "1 Beat", "2 Beats", "1 Bar", "2 Bars" }; }
    static juce::StringArray pitchNames() { return { "Root", "Follow" }; }
    static juce::StringArray envelopeNames() { return { "Follow", "Carry" }; }
    static juce::StringArray scanNames() { return { "1x", "2x", "4x", "1/2x" }; }

    void prepare(double rate, ParadoxControls controls)
    {
        sampleRate = juce::jmax(8000.0, rate);
        tempo = 120;
        beatsPerBar = 4;

        envelopeFft = std::make_unique<juce::dsp::FFT>(8);   // 256
        tableFft = std::make_unique<juce::dsp::FFT>(10);     // 1024
        analysisFft = std::make_unique<juce::dsp::FFT>(11);  // 2048

        envelopeWork.assign(2 * paradoxCycle, 0.0f);
        tableWork.assign(2 * paradoxTable, 0.0f);
        analysisWork.assign(2 * paradoxWindow, 0.0f);
        hann.assign(paradoxWindow, 0.0f);
        for (int i = 0; i < paradoxWindow; ++i)
            hann[static_cast<size_t>(i)] = .5f - .5f * std::cos(juce::MathConstants<float>::twoPi
                                                                * static_cast<float>(i) / static_cast<float>(paradoxWindow));
        monoRing.assign(2 * static_cast<size_t>(paradoxWindow), 0.0f);
        ringMask = 2 * static_cast<int64_t>(paradoxWindow) - 1;
        written = 0;
        sinceFrame = 0;

        // Where each of the sixty-four log bands sits, for this sample rate. 40 Hz to the lower of 16 kHz and
        // the usable top, so a 44.1 kHz session does not have empty bands at the end.
        {
            const auto lowest = 40.0, highest = juce::jmin(16000.0, sampleRate * .45);
            const auto span = std::log(highest / lowest);
            for (int b = 0; b <= paradoxBands; ++b)
            {
                const auto hz = lowest * std::exp(span * static_cast<double>(b) / paradoxBands);
                bandEdge[static_cast<size_t>(b)] =
                    juce::jlimit(1, paradoxWindow / 2, static_cast<int>(std::lround(hz * paradoxWindow / sampleRate)));
            }
            for (int b = 0; b < paradoxBands; ++b)
                if (bandEdge[static_cast<size_t>(b + 1)] <= bandEdge[static_cast<size_t>(b)])
                    bandEdge[static_cast<size_t>(b + 1)] = bandEdge[static_cast<size_t>(b)] + 1;
        }

        lowPole = onePole(250.0);
        highPole = onePole(2500.0);
        attackPole = onePole(1.0 / (2.0 * juce::MathConstants<double>::pi * .003));
        releasePole = onePole(1.0 / (2.0 * juce::MathConstants<double>::pi * .020));
        fastPole = onePole(1.0 / (2.0 * juce::MathConstants<double>::pi * .002));
        slowPole = onePole(1.0 / (2.0 * juce::MathConstants<double>::pi * .060));
        playAttack = onePole(1.0 / (2.0 * juce::MathConstants<double>::pi * .004));
        playRelease = onePole(1.0 / (2.0 * juce::MathConstants<double>::pi * .120));
        glidePole = onePole(1.0 / (2.0 * juce::MathConstants<double>::pi * .025));

        splitLow = splitHigh = 0;
        for (auto& e : laneEnv)
            e = 0;
        fast = slow = 0;
        since = 0;
        quiet = 0;
        play = 0;
        carryLeft = 0;
        carryLevel = 0;
        phase = 0;
        heldHertz = 0;
        sinceHeld = 0;
        glideLog = std::log2(65.40639f);
        follower.prepare(sampleRate);

        clearStaging();
        clearLearned();
        beats = 0;
        phraseIndex = 0;
        lastBeatsPerPhrase = beatsFor(controls.capture);

        initialise(recast, sampleRate, juce::jlimit(0.0f, 1.0f, controls.recast), .02);
        initialise(fold, sampleRate, juce::jlimit(0.0f, 1.0f, controls.fold), .05);
        initialise(pulse, sampleRate, juce::jlimit(0.0f, 1.0f, controls.pulse), .05);
        initialise(weave, sampleRate, juce::jlimit(0.0f, 1.0f, controls.weave), .05);
        initialise(mix, sampleRate, juce::jlimit(0.0f, 1.0f, controls.mix), .02);
        initialise(tilt, sampleRate, juce::jlimit(-1.0f, 1.0f, controls.tilt), .05);
        initialise(trim, sampleRate, juce::jlimit(0.0f, 2.0f, controls.trim), .02);
        // 0 until a phrase has been learned, so before then the card is its input exactly: no factory waveform
        // standing in for one the card has not measured. It fades in over thirty milliseconds when the first
        // fingerprint lands, which is what keeps that moment from being a click.
        initialise(ready, sampleRate, 0.0f, .03);
        ready.setCurrentAndTargetValue(0.0f);
        setTargets(controls);
        publish();
    }

    void beginBlock(ParadoxControls controls, const juce::AudioPlayHead* playHead)
    {
        setTargets(controls);
        if (playHead == nullptr)
            return;
        if (const auto position = playHead->getPosition())
        {
            if (const auto bpm = position->getBpm(); bpm.hasValue() && *bpm > 1.0)
                tempo = *bpm;
            if (const auto signature = position->getTimeSignature())
                beatsPerBar = juce::jlimit(1, 32, signature->numerator);
            // The host's own beat position, when it has one. A seek throws away the phrase under construction
            // but keeps the completed fingerprint: that is what is playing, and losing it on every loop would
            // make the card unusable in a loop.
            if (const auto ppq = position->getPpqPosition(); ppq.hasValue())
            {
                const auto host = *ppq;
                if (std::abs(host - beats) > .25)
                {
                    clearStaging();
                    beats = host;
                    phraseIndex = static_cast<int64_t>(std::floor(beats / juce::jmax(1e-6, lastBeatsPerPhrase)));
                }
                else
                    beats = host;
            }
        }
    }

    void setTargets(ParadoxControls controls)
    {
        recast.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.recast));
        fold.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.fold));
        pulse.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.pulse));
        weave.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.weave));
        mix.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.mix));
        tilt.setTargetValue(juce::jlimit(-1.0f, 1.0f, controls.tilt));
        trim.setTargetValue(juce::jlimit(0.0f, 2.0f, controls.trim));
        pitchMode = juce::jlimit(0, 1, controls.pitchMode);
        rootSemitones = juce::jlimit(-36.0f, 36.0f, controls.rootSemitones);
        envelopeMode = juce::jlimit(0, 1, controls.envelopeMode);
        scanMultiple = scanFor(controls.scan);
        holding = controls.hold;
        // Changing the capture length cannot reinterpret half-measured data as if it had been taken at the new
        // length: the phrase under construction is thrown away and the next complete one is used.
        if (const auto wanted = beatsFor(controls.capture); wanted != lastBeatsPerPhrase)
        {
            lastBeatsPerPhrase = wanted;
            clearStaging();
            phraseIndex = static_cast<int64_t>(std::floor(beats / juce::jmax(1e-6, wanted)));
        }
    }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto count = juce::jlimit(1, 2, channelCount);
        ready.setTargetValue(learned ? 1.0f : 0.0f);
        const auto recasting = recast.getNextValue() * ready.getNextValue();
        const auto folding = fold.getNextValue();
        const auto pulsing = pulse.getNextValue();
        const auto weaving = weave.getNextValue();
        const auto tilting = tilt.getNextValue();
        const auto trimming = trim.getNextValue();
        const auto blend = mix.getNextValue() * juce::jlimit(0.0f, 1.0f, wet);

        // Mean channel power, not the sum: an antiphase stereo source must not analyse as silence.
        const auto mono = count > 1 ? .5f * (samples[0] + samples[1]) : samples[0];

        // ---- capture ------------------------------------------------------------------------------------
        const auto beatsPerSample = tempo / 60.0 / sampleRate;
        beats += beatsPerSample;
        const auto perPhrase = juce::jmax(1.0e-6, lastBeatsPerPhrase);
        const auto absolute = beats / perPhrase;
        const auto index = static_cast<int64_t>(std::floor(absolute));
        auto position = static_cast<float>(absolute - std::floor(absolute));
        if (index != phraseIndex)
        {
            phraseIndex = index;
            finishPhrase();
            position = 0;
        }

        // Three complementary one-poles, so low + mid + high is the input exactly.
        splitLow += (mono - splitLow) * lowPole;
        const auto aboveLow = mono - splitLow;
        splitHigh += (aboveLow - splitHigh) * highPole;
        const std::array<float, paradoxLanes> lane { splitLow, splitHigh, aboveLow - splitHigh };

        const auto bin = juce::jlimit(0, paradoxCycle - 1, static_cast<int>(position * paradoxCycle));
        for (int l = 0; l < paradoxLanes; ++l)
        {
            const auto ls = static_cast<size_t>(l);
            const auto level = std::abs(lane[ls]);
            laneEnv[ls] += (level - laneEnv[ls]) * (level > laneEnv[ls] ? attackPole : releasePole);
            stageSum[ls][static_cast<size_t>(bin)] += laneEnv[ls];
        }
        ++stageCount[static_cast<size_t>(bin)];

        monoRing[static_cast<size_t>(written & ringMask)] = mono;
        ++written;
        if (++sinceFrame >= paradoxHop && written >= paradoxWindow)
        {
            sinceFrame = 0;
            analyse(juce::jlimit(0, paradoxSnapshots - 1, static_cast<int>(position * paradoxSnapshots)));
        }

        // ---- the performance envelope -------------------------------------------------------------------
        const auto level = std::abs(mono);
        fast += (level - fast) * fastPole;
        slow += (level - slow) * slowPole;
        ++since;
        const auto onset = fast > slow * 1.8f + 1.0e-5f && since > static_cast<int>(.01 * sampleRate);
        if (onset)
            since = 0;
        quiet = level > 2.0e-4f ? 0 : quiet + 1;
        const auto silent = quiet > static_cast<int>(.5 * sampleRate);

        if (envelopeMode == 0)
        {
            play += (fast - play) * (fast > play ? playAttack : playRelease);
        }
        else
        {
            // Carry. An onset hands the envelope a level and a bounded musical interval to hold it for, so the
            // spectral groove can articulate in the gaps between the source's own hits. Synthesized sustain,
            // triggered by the input -- never audio held over from it, and never anything out of silence.
            if (onset)
            {
                carryLevel = juce::jmax(carryLevel, fast);
                carryLeft = static_cast<int>(60.0 / juce::jmax(20.0, tempo) * sampleRate);
            }
            if (carryLeft > 0)
            {
                --carryLeft;
                play += (carryLevel - play) * playAttack;
            }
            else
            {
                carryLevel = 0;
                play += (0.0f - play) * playRelease;
            }
        }
        if (silent)
        {
            play += (0.0f - play) * playRelease * 4.0f;
            carryLeft = 0;
        }

        // ---- pitch --------------------------------------------------------------------------------------
        const auto rootHertz = 65.40639f * std::exp2(rootSemitones / 12.0f);
        auto wanted = rootHertz;
        if (pitchMode == 1)
        {
            follower.push(mono);
            const auto heard = follower.pitch();
            if (follower.confidence() > .5f && heard > 20.0f)
            {
                heldHertz = heard;
                sinceHeld = 0;
            }
            else
                ++sinceHeld;
            // Low confidence holds the last reliable note briefly, then falls back on the chosen Root. The
            // fallback is smooth because the glide below is on log frequency, so it is a musical slide.
            wanted = heldHertz > 20.0f && sinceHeld < static_cast<int>(.25 * sampleRate) ? heldHertz : rootHertz;
        }
        const auto wantedLog = std::log2(juce::jlimit(15.0f, 4000.0f, wanted));
        // A portamento between neighbouring notes is musical; across a leap it is just lateness. The card used to
        // glide over 25 ms from wherever it was to wherever the melody had gone, and with the follower's own
        // window and hop in front of that a note was not at its own pitch until about 90 ms in -- measured, on a
        // harmonic melody of 300 ms notes. On sixteenth notes at 120 bpm that is most of every note, so the line
        // came out smeared and, averaged over a note, the better part of a semitone away from itself: it followed
        // the melody's shape without ever arriving on its notes.
        //
        // So a jump of more than a whole tone is read as a new note and the oscillator is retuned at once. The
        // glide still smooths everything smaller, vibrato and the fade back to Root included, which is what it
        // was there for.
        if (std::abs(wantedLog - glideLog) > 2.0f / 12.0f)
            glideLog = wantedLog;
        else
            glideLog += (wantedLog - glideLog) * glidePole;
        const auto hertz = std::exp2(glideLog);

        // ---- synthesis ----------------------------------------------------------------------------------
        auto synth = 0.0f;
        if (learned)
        {
            phase += hertz / static_cast<float>(sampleRate);
            phase -= std::floor(phase);

            // Where the spectral read has reached. Frequency position standing in for time position: psi runs
            // along the band axis at a musical rate, while the snapshot index walks the phrase, so the groove
            // evolves with the source's tone instead of repeating one average.
            const auto psi = static_cast<float>(absolute * scanMultiple - std::floor(absolute * scanMultiple));
            const auto snapshot = position * (paradoxSnapshots - 1);
            const auto q0 = juce::jlimit(0, paradoxSnapshots - 1, static_cast<int>(snapshot));
            const auto q1 = juce::jmin(paradoxSnapshots - 1, q0 + 1);
            const auto qf = snapshot - static_cast<float>(q0);

            const auto gamma = .7f + 1.3f * pulsing;
            std::array<float, paradoxLanes> g {}, base {};
            auto sumBase = 0.0f, sumG = 0.0f;
            for (int l = 0; l < paradoxLanes; ++l)
            {
                const auto ls = static_cast<size_t>(l);
                // Lane balance: Tilt walks the weight from the low lane to the high one.
                const auto place = static_cast<float>(l) / (paradoxLanes - 1) * 2.0f - 1.0f;
                base[ls] = laneGain[ls] * juce::jlimit(0.0f, 2.0f, 1.0f + tilting * place);
                // Weave gives each lane its own place on the spectral axis; at Weave 0 they read as one.
                const auto at = psi + weaving * static_cast<float>(l) / paradoxLanes;
                const auto x = (at - std::floor(at)) * (paradoxBands - 1);
                const auto b0 = juce::jlimit(0, paradoxBands - 1, static_cast<int>(x));
                const auto b1 = juce::jmin(paradoxBands - 1, b0 + 1);
                const auto bf = x - static_cast<float>(b0);
                const auto lower = std::lerp(profile[static_cast<size_t>(q0)][static_cast<size_t>(b0)],
                                             profile[static_cast<size_t>(q0)][static_cast<size_t>(b1)], bf);
                const auto upper = std::lerp(profile[static_cast<size_t>(q1)][static_cast<size_t>(b0)],
                                             profile[static_cast<size_t>(q1)][static_cast<size_t>(b1)], bf);
                const auto read = juce::jlimit(0.0f, 1.0f, std::lerp(lower, upper, qf));
                g[ls] = 1.0f + (std::pow(read, gamma) - 1.0f) * pulsing;
                sumBase += base[ls];
                sumG += base[ls] * g[ls];
            }
            // Pulse is the common term and Weave the differential one. The overall articulation is the
            // base-weighted mean of the lane reads; each lane's weight is then pushed by its OWN read relative
            // to that mean, bounded to two octaves of swing. Dividing the lane weights by the mean cannot
            // cancel the groove, because the groove is carried by `articulation` and not by the weights.
            const auto articulation = sumBase > 1.0e-6f ? sumG / sumBase : 1.0f;
            const auto detail = level_(folding, hertz);
            auto stack = 0.0f;
            for (int l = 0; l < paradoxLanes; ++l)
            {
                const auto ls = static_cast<size_t>(l);
                if (base[ls] <= 0.0f)
                    continue;
                const auto ratio = juce::jlimit(.25f, 4.0f, g[ls] / juce::jmax(1.0e-4f, articulation));
                stack += base[ls] * (1.0f + (ratio - 1.0f) * weaving) * wave(l, detail, phase);
            }
            synth = play * articulation * stack / juce::jmax(.2f, sumBase) * trimming;
            synth = std::tanh(synth);
        }

        for (int c = 0; c < count; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            const auto input = samples[cs];
            // Recast 0 is the card's input exactly, whatever else is set; Mix is the rack's own blend on top.
            const auto result = input + (synth - input) * recasting * blend;
            samples[cs] = std::isfinite(result) ? result : input;
        }

        if (--publishIn <= 0)
        {
            publishIn = static_cast<int>(sampleRate / 60.0);
            shownScan.store(static_cast<float>(absolute * scanMultiple - std::floor(absolute * scanMultiple)),
                            std::memory_order_relaxed);
            shownPhrase.store(position, std::memory_order_relaxed);
            shownRoot.store(hertz, std::memory_order_relaxed);
            const auto q = juce::jlimit(0, paradoxSnapshots - 1, static_cast<int>(position * paradoxSnapshots));
            for (int b = 0; b < paradoxBands; ++b)
                shownProfile[static_cast<size_t>(b)].store(profile[static_cast<size_t>(q)][static_cast<size_t>(b)],
                                                           std::memory_order_relaxed);
        }
    }

    int latencySamples() const { return 0; }

    bool hasLearned() const { return learned; }

    ParadoxPicture picture() const
    {
        ParadoxPicture result;
        for (int l = 0; l < paradoxLanes; ++l)
            for (int i = 0; i < paradoxTrace; ++i)
                result.traces[static_cast<size_t>(l)][static_cast<size_t>(i)] =
                    shownTraces[static_cast<size_t>(l)][static_cast<size_t>(i)].load(std::memory_order_relaxed);
        for (int b = 0; b < paradoxBands; ++b)
            result.profile[static_cast<size_t>(b)] = shownProfile[static_cast<size_t>(b)].load(std::memory_order_relaxed);
        result.scan = shownScan.load(std::memory_order_relaxed);
        result.phrase = shownPhrase.load(std::memory_order_relaxed);
        result.root = shownRoot.load(std::memory_order_relaxed);
        result.learned = shownLearned.load(std::memory_order_relaxed);
        return result;
    }

    // For the offline harness and the tests: everything the card learned from the last complete phrase.
    struct Fingerprint
    {
        std::array<std::array<float, paradoxCycle>, paradoxLanes> envelopes {};
        std::array<std::array<float, paradoxHarmonics + 1>, paradoxLanes> magnitude {};
        std::array<float, paradoxLanes> gain {};
        std::array<std::array<float, paradoxBands>, paradoxSnapshots> profile {};
        bool learned = false;
    };

    Fingerprint fingerprint() const
    {
        Fingerprint out;
        out.envelopes = learnedEnvelope;
        out.magnitude = learnedMagnitude;
        out.gain = laneGain;
        out.profile = profile;
        out.learned = learned;
        return out;
    }

    // Replaces the learned fingerprint wholesale, which is how Demo 4 swaps the instrument while holding the
    // performance, and how a held fingerprint is restored from a session.
    void adopt(const Fingerprint& given)
    {
        learnedEnvelope = given.envelopes;
        learnedMagnitude = given.magnitude;
        laneGain = given.gain;
        profile = given.profile;
        for (int l = 0; l < paradoxLanes; ++l)
            buildTables(l);
        learned = given.learned;
        shownLearned.store(learned, std::memory_order_relaxed);
        publish();
    }

    // One table read, for the tests and the offline harness: lane `l` at detail level `d` (0 to
    // paradoxDetail - 1), phase 0 to 1.
    float readWave(int l, float detail, float at) const { return wave(l, detail, at - std::floor(at)); }

    // The detail level the card would read at this Fold and this pitch. Exposed so the anti-aliasing limit can
    // be tested as the card actually applies it rather than as it is written down here.
    float detailFor(float folding, float hertz) const { return level_(folding, hertz); }

private:
    float onePole(double hertz) const
    {
        return static_cast<float>(1.0 - std::exp(-juce::MathConstants<double>::twoPi * hertz / sampleRate));
    }

    double beatsFor(int capture) const
    {
        switch (juce::jlimit(0, 3, capture))
        {
            case 0: return 1.0;
            case 1: return 2.0;
            case 3: return 2.0 * beatsPerBar;
            default: return static_cast<double>(beatsPerBar);
        }
    }

    static float scanFor(int scan)
    {
        switch (juce::jlimit(0, 3, scan))
        {
            case 1: return 2.0f;
            case 2: return 4.0f;
            case 3: return .5f;
            default: return 1.0f;
        }
    }

    void clearStaging()
    {
        for (auto& lane : stageSum)
            lane.fill(0.0);
        stageCount.fill(0);
        for (auto& snapshot : stageBand)
            snapshot.fill(0.0);
        stageBandCount.fill(0);
    }

    void clearLearned()
    {
        for (auto& lane : tables)
            for (auto& table : lane)
                table.fill(0.0f);
        for (auto& lane : learnedEnvelope)
            lane.fill(0.0f);
        for (auto& lane : learnedMagnitude)
            lane.fill(0.0f);
        for (auto& snapshot : profile)
            snapshot.fill(.5f);
        laneGain.fill(0.0f);
        learned = false;
        shownLearned.store(false, std::memory_order_relaxed);
    }

    // One analysis frame. The STFT measures features only: nothing is reconstructed from it, so there is no
    // overlap-add and no window-sum to calibrate.
    void analyse(int snapshot)
    {
        for (int i = 0; i < paradoxWindow; ++i)
            analysisWork[static_cast<size_t>(i)] =
                monoRing[static_cast<size_t>((written - paradoxWindow + i) & ringMask)] * hann[static_cast<size_t>(i)];
        std::fill(analysisWork.begin() + paradoxWindow, analysisWork.end(), 0.0f);
        analysisFft->performRealOnlyForwardTransform(analysisWork.data(), true);
        const auto ss = static_cast<size_t>(snapshot);
        for (int b = 0; b < paradoxBands; ++b)
        {
            auto power = 0.0;
            for (int k = bandEdge[static_cast<size_t>(b)]; k < bandEdge[static_cast<size_t>(b + 1)]; ++k)
            {
                const auto re = analysisWork[static_cast<size_t>(2 * k)], im = analysisWork[static_cast<size_t>(2 * k) + 1];
                power += static_cast<double>(re) * re + static_cast<double>(im) * im;
            }
            // Per bin, so a wide band at the top is not louder than a narrow one at the bottom purely for
            // having more bins in it.
            const auto bins = bandEdge[static_cast<size_t>(b + 1)] - bandEdge[static_cast<size_t>(b)];
            stageBand[ss][static_cast<size_t>(b)] += power / juce::jmax(1, bins);
        }
        ++stageBandCount[ss];
    }

    // A phrase has just completed. Everything measured during it becomes the fingerprint the next phrase plays
    // with, and the staging is cleared for the phrase that is starting.
    void finishPhrase()
    {
        if (holding && learned)
        {
            clearStaging();
            return;
        }
        auto measured = 0;
        for (const auto n : stageCount)
            measured += n > 0 ? 1 : 0;
        // Not enough of the phrase was seen to be a fingerprint -- the transport started in the middle of one,
        // or the block size is huge relative to the capture length. Keep whatever is already learned.
        if (measured < paradoxCycle / 2)
        {
            clearStaging();
            return;
        }

        std::array<float, paradoxLanes> raw {};
        for (int l = 0; l < paradoxLanes; ++l)
        {
            const auto ls = static_cast<size_t>(l);
            auto& envelope = learnedEnvelope[ls];

            // Bins nobody landed in hold the last measured value; a leading gap takes the first one, so the
            // cycle never has a hole in it and nothing is invented beyond holding a level.
            auto first = -1;
            for (int j = 0; j < paradoxCycle; ++j)
                if (stageCount[static_cast<size_t>(j)] > 0)
                {
                    first = j;
                    break;
                }
            auto last = first >= 0 ? static_cast<float>(stageSum[ls][static_cast<size_t>(first)]
                                                        / stageCount[static_cast<size_t>(first)])
                                   : 0.0f;
            for (int j = 0; j < paradoxCycle; ++j)
            {
                const auto js = static_cast<size_t>(j);
                if (stageCount[js] > 0)
                    last = static_cast<float>(stageSum[ls][js] / stageCount[js]);
                envelope[js] = last;
            }

            auto mean = 0.0;
            for (const auto v : envelope)
                mean += v;
            mean /= paradoxCycle;
            if (mean < 1.0e-6)
            {
                raw[ls] = 0;
                learnedMagnitude[ls].fill(0.0f);
                for (auto& table : tables[ls])
                    table.fill(0.0f);
                continue;
            }

            // A bounded compression curve above the lane's own activity level. Taken against the lane's mean,
            // so a global change of input level leaves the shape alone -- scale the input and the fingerprint
            // comes back the same.
            std::array<float, paradoxCycle> shape {};
            auto shapeMean = 0.0;
            for (int j = 0; j < paradoxCycle; ++j)
            {
                shape[static_cast<size_t>(j)] = std::log1p(static_cast<float>(envelope[static_cast<size_t>(j)] / mean));
                shapeMean += shape[static_cast<size_t>(j)];
            }
            shapeMean /= paradoxCycle;

            // Periodic boundary repair by de-trending, not by windowing. Removing the straight line between the
            // two ends makes the cycle join itself exactly while leaving every internal feature where it was;
            // a Hann window over the whole phrase would stamp its own broad envelope on every capture and that
            // invented shape would dominate the rhythm's own.
            const auto drop = (shape[paradoxCycle - 1] - shape[0]) / (paradoxCycle - 1);
            auto variance = 0.0;
            for (int j = 0; j < paradoxCycle; ++j)
            {
                const auto js = static_cast<size_t>(j);
                shape[js] -= static_cast<float>(shapeMean) + drop * static_cast<float>(j);
                variance += static_cast<double>(shape[js]) * shape[js];
            }
            variance /= paradoxCycle;
            raw[ls] = static_cast<float>(std::sqrt(variance));

            std::copy(shape.begin(), shape.end(), envelopeWork.begin());
            std::fill(envelopeWork.begin() + paradoxCycle, envelopeWork.end(), 0.0f);
            envelopeFft->performRealOnlyForwardTransform(envelopeWork.data(), true);
            // The measured phases are kept. Rotating each lane to its own peak would line the three lanes up
            // and throw away the relative timing that makes a swung pattern different from a straight one.
            envelopeWork[0] = envelopeWork[1] = 0.0f;   // no DC in a waveform
            auto scale = 0.0f;
            for (int h = 1; h <= paradoxHarmonics; ++h)
            {
                const auto re = envelopeWork[static_cast<size_t>(2 * h)], im = envelopeWork[static_cast<size_t>(2 * h) + 1];
                const auto magnitude = std::sqrt(re * re + im * im);
                learnedMagnitude[ls][static_cast<size_t>(h)] = magnitude;
                scale = juce::jmax(scale, magnitude);
            }
            learnedMagnitude[ls][0] = 0.0f;
            if (scale > 1.0e-9f)
                for (int h = 0; h <= paradoxHarmonics; ++h)
                    learnedMagnitude[ls][static_cast<size_t>(h)] /= scale;
            learnedPhase[ls].fill(0.0f);
            for (int h = 1; h <= paradoxHarmonics; ++h)
                learnedPhase[ls][static_cast<size_t>(h)] =
                    std::atan2(envelopeWork[static_cast<size_t>(2 * h) + 1], envelopeWork[static_cast<size_t>(2 * h)]);
            buildTables(l);
        }

        // Which lane was busiest, kept as a ratio so the three lanes hold their measured relationship. Two
        // gates, and a lane has to pass both. The relative one drops a lane that did almost nothing next to its
        // neighbours. The absolute one is what stops a sustained tone becoming an instrument: its envelope is
        // flat, so all that is left to measure is the ripple of its own rectification, and normalising that up
        // to full scale would turn a held note into a loud oscillator built out of nothing. `activityFloor` is
        // in the units of the log-compressed shape, where a percussive bar reads about 0.5 and the ripple on a
        // steady sine reads a few hundredths.
        constexpr auto activityFloor = .08f;
        const auto loudest = juce::jmax(raw[0], juce::jmax(raw[1], raw[2]));
        for (int l = 0; l < paradoxLanes; ++l)
        {
            const auto ls = static_cast<size_t>(l);
            laneGain[ls] = loudest > 1.0e-4f && raw[ls] > activityFloor && raw[ls] > .08f * loudest
                               ? raw[ls] / loudest
                               : 0.0f;
        }

        buildProfile();
        learned = laneGain[0] + laneGain[1] + laneGain[2] > 0.0f;
        shownLearned.store(learned, std::memory_order_relaxed);
        publish();
        clearStaging();
    }

    // The detail levels of one lane. Level d keeps harmonics up to 2^(d+1), flat to half of that and then a
    // raised cosine to nothing, so a level is a real band limit and not a soft tilt with energy above it. The
    // same axis serves Fold and the anti-aliasing limit, which is why a glide up never steps in brightness:
    // the level the pitch allows and the level Fold asks for are the same number, and the lower one wins.
    void buildTables(int l)
    {
        const auto ls = static_cast<size_t>(l);
        for (int d = 0; d < paradoxDetail; ++d)
        {
            std::fill(tableWork.begin(), tableWork.end(), 0.0f);
            const auto ceiling = static_cast<float>(1 << (d + 1));
            for (int h = 1; h <= paradoxHarmonics; ++h)
            {
                const auto hf = static_cast<float>(h);
                if (hf >= ceiling)
                    break;
                auto weight = 1.0f;
                if (hf > ceiling * .5f)
                {
                    const auto u = (hf - ceiling * .5f) / (ceiling * .5f);
                    weight = .5f + .5f * std::cos(juce::MathConstants<float>::pi * u);
                }
                const auto magnitude = learnedMagnitude[ls][static_cast<size_t>(h)] * weight;
                tableWork[static_cast<size_t>(2 * h)] = magnitude * std::cos(learnedPhase[ls][static_cast<size_t>(h)]);
                tableWork[static_cast<size_t>(2 * h) + 1] = magnitude * std::sin(learnedPhase[ls][static_cast<size_t>(h)]);
            }
            tableWork[0] = tableWork[1] = 0.0f;
            tableFft->performRealOnlyInverseTransform(tableWork.data());
            // Every level is normalised to the same power, so Fold changes the tone and never the level, and a
            // crossfade between two levels during a glide cannot be heard as a jump.
            auto power = 0.0;
            for (int i = 0; i < paradoxTable; ++i)
                power += static_cast<double>(tableWork[static_cast<size_t>(i)]) * tableWork[static_cast<size_t>(i)];
            const auto rms = std::sqrt(power / paradoxTable);
            const auto gain = rms > 1.0e-9 ? static_cast<float>(.5 / rms) : 0.0f;
            for (int i = 0; i < paradoxTable; ++i)
                tables[ls][static_cast<size_t>(d)][static_cast<size_t>(i)] = tableWork[static_cast<size_t>(i)] * gain;
        }
    }

    // The spectral profile, normalised once for the whole phrase. One set of parameters for every snapshot, so
    // a quiet or noisy frame is not independently maximised into a pattern of its own; and a minimum span, so a
    // source whose spectrum really is flat comes out flat instead of having a groove manufactured for it.
    void buildProfile()
    {
        std::array<std::array<float, paradoxBands>, paradoxSnapshots> logged {};
        auto reference = 0.0;
        auto seen = 0;
        for (int q = 0; q < paradoxSnapshots; ++q)
            if (stageBandCount[static_cast<size_t>(q)] > 0)
            {
                for (int b = 0; b < paradoxBands; ++b)
                    reference += stageBand[static_cast<size_t>(q)][static_cast<size_t>(b)]
                               / stageBandCount[static_cast<size_t>(q)];
                ++seen;
            }
        if (seen == 0)
        {
            for (auto& snapshot : profile)
                snapshot.fill(.5f);
            return;
        }
        reference = juce::jmax(1.0e-12, reference / (seen * paradoxBands));

        auto lowest = 1.0e9f, highest = -1.0e9f;
        auto lastGood = -1;
        for (int q = 0; q < paradoxSnapshots; ++q)
        {
            const auto qs = static_cast<size_t>(q);
            if (stageBandCount[qs] == 0)
                continue;
            for (int b = 0; b < paradoxBands; ++b)
            {
                const auto value = static_cast<float>(std::log1p(stageBand[qs][static_cast<size_t>(b)]
                                                                 / stageBandCount[qs] / reference));
                logged[qs][static_cast<size_t>(b)] = value;
                lowest = juce::jmin(lowest, value);
                highest = juce::jmax(highest, value);
            }
            lastGood = q;
        }
        // Snapshots the transport never reached hold the last one that was measured.
        for (int q = 0; q < paradoxSnapshots; ++q)
            if (stageBandCount[static_cast<size_t>(q)] == 0 && lastGood >= 0)
                logged[static_cast<size_t>(q)] = logged[static_cast<size_t>(lastGood)];

        constexpr auto minimumSpan = 1.2f;
        const auto span = juce::jmax(minimumSpan, highest - lowest);
        for (int q = 0; q < paradoxSnapshots; ++q)
            for (int b = 0; b < paradoxBands; ++b)
                profile[static_cast<size_t>(q)][static_cast<size_t>(b)] =
                    juce::jlimit(0.0f, 1.0f, (logged[static_cast<size_t>(q)][static_cast<size_t>(b)] - lowest) / span);
    }

    // Which detail level to read. Fold asks for one; the pitch allows at most another; the lower wins, so a
    // harmonic above the usable Nyquist margin is never in the table that gets read.
    float level_(float folding, float hertz) const
    {
        const auto allowed = juce::jmax(2.0f, static_cast<float>(sampleRate * .45) / juce::jmax(20.0f, hertz));
        const auto byPitch = std::log2(allowed) - 1.0f;
        const auto byFold = folding * (paradoxDetail - 1);
        return juce::jlimit(0.0f, static_cast<float>(paradoxDetail - 1), juce::jmin(byFold, byPitch));
    }

    // Four-point Hermite on an already band-limited table, crossfaded between the two detail levels either side
    // of `detail`. The band limit is the table's, not the interpolator's.
    float wave(int l, float detail, float at) const
    {
        const auto ls = static_cast<size_t>(l);
        const auto d0 = juce::jlimit(0, paradoxDetail - 1, static_cast<int>(detail));
        const auto d1 = juce::jmin(paradoxDetail - 1, d0 + 1);
        const auto df = juce::jlimit(0.0f, 1.0f, detail - static_cast<float>(d0));
        const auto x = at * paradoxTable;
        const auto i = static_cast<int>(x);
        const auto f = x - static_cast<float>(i);
        const auto pick = [&](size_t d)
        {
            const auto& table = tables[ls][d];
            const auto a = table[static_cast<size_t>((i - 1 + paradoxTable) % paradoxTable)];
            const auto b = table[static_cast<size_t>(i % paradoxTable)];
            const auto c = table[static_cast<size_t>((i + 1) % paradoxTable)];
            const auto e = table[static_cast<size_t>((i + 2) % paradoxTable)];
            const auto c0 = b;
            const auto c1 = .5f * (c - a);
            const auto c2 = a - 2.5f * b + 2.0f * c - .5f * e;
            const auto c3 = .5f * (e - a) + 1.5f * (b - c);
            return ((c3 * f + c2) * f + c1) * f + c0;
        };
        return std::lerp(pick(static_cast<size_t>(d0)), pick(static_cast<size_t>(d1)), df);
    }

    void publish()
    {
        for (int l = 0; l < paradoxLanes; ++l)
        {
            const auto ls = static_cast<size_t>(l);
            auto peak = 1.0e-9f;
            for (const auto v : learnedEnvelope[ls])
                peak = juce::jmax(peak, v);
            for (int i = 0; i < paradoxTrace; ++i)
            {
                const auto from = i * paradoxCycle / paradoxTrace;
                auto highest = 0.0f;
                for (int j = from; j < (i + 1) * paradoxCycle / paradoxTrace; ++j)
                    highest = juce::jmax(highest, learnedEnvelope[ls][static_cast<size_t>(j)]);
                shownTraces[ls][static_cast<size_t>(i)].store(highest / peak, std::memory_order_relaxed);
            }
        }
    }

    double sampleRate = 48000, tempo = 120, beats = 0, lastBeatsPerPhrase = 4;
    int beatsPerBar = 4;
    int64_t phraseIndex = 0, written = 0, ringMask = 0;

    std::unique_ptr<juce::dsp::FFT> envelopeFft, tableFft, analysisFft;
    std::vector<float> envelopeWork, tableWork, analysisWork, hann, monoRing;
    std::array<int, paradoxBands + 1> bandEdge {};
    int sinceFrame = 0, publishIn = 0;

    // The phrase under construction.
    std::array<std::array<double, paradoxCycle>, paradoxLanes> stageSum {};
    std::array<int, paradoxCycle> stageCount {};
    std::array<std::array<double, paradoxBands>, paradoxSnapshots> stageBand {};
    std::array<int, paradoxSnapshots> stageBandCount {};

    // The completed fingerprint, and what is rendered from it. Both are only ever written at a phrase boundary.
    std::array<std::array<float, paradoxCycle>, paradoxLanes> learnedEnvelope {};
    std::array<std::array<float, paradoxHarmonics + 1>, paradoxLanes> learnedMagnitude {}, learnedPhase {};
    std::array<std::array<std::array<float, paradoxTable>, paradoxDetail>, paradoxLanes> tables {};
    std::array<std::array<float, paradoxBands>, paradoxSnapshots> profile {};
    std::array<float, paradoxLanes> laneGain {};
    bool learned = false, holding = false;

    float splitLow = 0, splitHigh = 0, fast = 0, slow = 0, play = 0, carryLevel = 0, phase = 0;
    float heldHertz = 0, glideLog = 6;
    std::array<float, paradoxLanes> laneEnv {};
    int since = 0, quiet = 0, carryLeft = 0, sinceHeld = 0;
    int pitchMode = 0, envelopeMode = 0;
    float rootSemitones = 0, scanMultiple = 1;
    float lowPole = .05f, highPole = .3f, attackPole = .5f, releasePole = .1f, fastPole = .5f, slowPole = .05f,
          playAttack = .4f, playRelease = .05f, glidePole = .1f;

    PitchFollower follower;
    juce::SmoothedValue<float> recast, fold, pulse, weave, mix, tilt, trim, ready;

    std::array<std::array<std::atomic<float>, paradoxTrace>, paradoxLanes> shownTraces {};
    std::array<std::atomic<float>, paradoxBands> shownProfile {};
    std::atomic<float> shownScan { 0 }, shownPhrase { 0 }, shownRoot { 0 };
    std::atomic<bool> shownLearned { false };
};
}
