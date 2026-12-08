#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "Effects.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

// SONIC CELL. Implements the specification at
// /Users/lbandy/Documents/SONIC_CELL_DSP_Component_Specification.md, gates A to D: the streaming STFT and its
// exact reconstruction, cell memory, donor selection, static timbre transplantation (RECOMBINE), cross-event
// motion transplantation (MOTION) and the bounded generation chain (EVOLVE).
//
// Gate E, anchored spectral transport, is deliberately not here: the specification says not to expose it until an
// offline experiment shows it beats the gain engine, and the gain engine's whole defence is that it is
// phase-preserving, which is what keeps a chord a chord.
//
// What was chosen where the specification left a choice, and what was left out on purpose, is written up in
// docs/superpowers/specs/2026-12-07-sonic-cell-design.md.
namespace rack
{
inline constexpr int cellBands = 32;    // log-spaced bands, 40 Hz to just under Nyquist
inline constexpr int cellSteps = 16;    // positions along an event's normalised progress
inline constexpr int cellCapacity = 32; // cells allocated; Memory chooses how many of them may be used
// The longest event the card keeps, as frames at its quarter-window hop: 0.6 s at about 94 frames a second,
// whatever the sample rate, because the window scales with it. Rounded up, so `longest` always commits first.
inline constexpr int cellFrames = 72;
// Absolute silence in dBFS power, and the level a tail has to climb back to before the card calls it sound again.
inline constexpr double quietEnterDb = -64.0, quietLeaveDb = -58.0;

// How far the card is allowed to go. APPEND ONLY: the host parameter is a choice built from this list and a saved
// session stores the index.
// Recombine and Motion were removed at the user's request: all four modes were close enough together that
// they read as one. What is left are the two that differ in kind -- Evolve, which passes the attributes through
// a chain of donors and carries the broadband envelope with them, and Transport, which warps where the energy
// sits. Both now trade static shape for trajectory as the Motion knob comes up, which is what Motion mode used
// to be for; at Motion 0 either mode is the plain shape transfer Recombine was.
enum class SonicCellMode { evolve, transport };

struct SonicCellControls
{
    int mode = 0;              // SonicCellMode
    // These are the struct's own defaults, which the older DSP tests build against. What a new card in the rack
    // starts at is the host parameter's default in RackProcessor, and the processor writes every field here from
    // the parameters on every block, so the two never have to agree.
    float mutation = .5f;      // 0 to 1; scales every donor-derived delta. At 0 the card is exactly its input.
    float distance = .45f;     // 0 to 1; which quantile of the sorted donor distances this event takes
    float motion = .35f;       // 0 to 1; how much of the donor's spectral movement replaces the recipient's
    float evolve = 0;          // 0 to 1; how many generations of donor the attributes pass through
    float punch = .65f;        // 0 to 1; how far mutation is pulled back at an attack
    bool bassProtect = true;
    float bassHz = 120;        // 50 to 250
    int memory = 16;           // 4 to 32 usable cells
    bool freeze = false;
    int seed = 1;
    float mix = 1;
    // Transport mode only: how far the recipient's movable content is allowed to be moved toward where the
    // donor's sits. 0 is the corrected gain engine exactly; 1 is the full plan at the widest bound.
    float transport = 0;       // 0 to 1
};

// What the card's screen shows: a fixed-size snapshot the audio thread publishes, never its own memory.
struct SonicCellPicture
{
    std::array<float, 16> cells {};        // the usable cells, newest first: how loud each one was
    std::array<float, cellBands> field {}; // the gain field being applied right now, in dB
    float broadband = 0;                   // the envelope transfer's own move, in dB, applied to every band
    int donor = -1, motionDonor = -1;      // which of those bars this event is taking its attributes from
    int learned = 0;
    // Transport telemetry, so a mode that is quietly doing nothing cannot look like one that is working.
    float transportSemitones = 0;          // mean absolute displacement actually applied, in semitones
    float transportClipped = 0;            // 0 to 1: how much movable mass wanted to go further than the bound
    bool frozen = false, active = false;
};

class SonicCell
{
public:
    static constexpr float pi = 3.14159265358979323846f;

    static juce::StringArray modeNames() { return { "Evolve", "Transport" }; }

    void prepare(double rate, SonicCellControls controls)
    {
        sampleRate = rate;
        // The specification's 2048 at 48 kHz, scaled so the window lasts the same time at every rate.
        const auto wanted = 2048.0 * rate / 48000.0;
        const auto order = juce::jlimit(9, 13, static_cast<int>(std::lround(std::log2(wanted))));
        n = 1 << order;
        hop = n / 4;
        fixedLatency = n;
        ringMask = 2 * static_cast<int64_t>(n) - 1;
        fft = std::make_unique<juce::dsp::FFT>(order);
        window.assign(static_cast<size_t>(n), 0.0f);
        for (size_t i = 0; i < window.size(); ++i)
            window[i] = .5f - .5f * std::cos(2.0f * pi * static_cast<float>(i) / static_cast<float>(n));
        // Learn the transform's own scaling instead of assuming it: a unit impulse must come back as one.
        std::vector<float> probe(static_cast<size_t>(2 * n), 0.0f);
        probe[0] = 1.0f;
        fft->performRealOnlyForwardTransform(probe.data(), true);
        fft->performRealOnlyInverseTransform(probe.data());
        fftScale = std::abs(probe[0]) > 1e-9f ? 1.0f / probe[0] : 1.0f;
        // And what the summed band power reads for a signal of known level, also learned rather than assumed. An
        // unnormalised forward transform of a Hann-windowed frame reads tens of decibels above the signal's own
        // mean-square power, and the exact figure depends on the transform's convention and on how DC and Nyquist
        // are treated -- which is why it is measured here instead of written down. Without it the card compared a
        // number around +57 against a threshold of -75 dB, so nothing was ever quiet: it filled its memory with
        // room tone and reshaped music by it.
        levelOffset = calibrate();

        const auto bins = static_cast<size_t>(n / 2 + 1);
        for (auto& channel : channels)
        {
            channel.ring.assign(static_cast<size_t>(2 * n), 0.0f);
            channel.out.assign(static_cast<size_t>(2 * n), 0.0f);
            channel.time.assign(static_cast<size_t>(2 * n), 0.0f);
        }
        split.assign(bins, {});
        binGain.assign(bins, 1.0f);
        buildBands(bins);
        // Transport's working set, every byte of it taken here: the audio thread never allocates.
        for (auto& v : vocoders)
        {
            v.analysis.assign(bins, 0.0f);
            v.synthesis.assign(bins, 0.0f);
        }
        meanMagnitude.assign(bins, 0.0f);
        magnitude.assign(bins, 0.0f);
        phase.assign(bins, 0.0f);
        binRatio.assign(bins, 1.0f);
        warpReal.assign(bins, 0.0f);
        warpImag.assign(bins, 0.0f);
        peakOf.assign(bins, 0);
        peaks.assign(bins, 0);
        peakCount = 0;
        vocoderReady = false;
        movable.fill(0.0f);
        donorShape.fill(0.0f);
        transportSemitones = 0;
        transportClipped = 0;

        position = 0;
        nextFrame = 0;
        bank = {};
        staging = {};
        usable = 0;
        nextCell = 0;
        committed = 0;
        events = 0;
        inEvent = false;
        chooseIn = -1;
        donorIndex = motionIndex = -1;
        recipientShape.fill(0.0f);
        recipientMotion.fill(0.0f);
        recipientSupport.fill(0.0f);
        eligible.fill(0);
        eligibleCount = 0;
        envelopeDb = 0;
        lastRelative.fill(0.0f);
        field.fill(0.0f);
        std::fill(binGain.begin(), binGain.end(), 1.0f);
        fluxMean = 0;
        fluxDeviation = 0;
        meanLevel = -90;
        quietNow = true;
        bandFloorDb = -100;
        lastTransport = -1;
        wasPlaying = false;
        currentCentroid = 1000;
        currentFlatness = .5f;
        sinceOnset = 0;
        onsetHold = 0;
        protection = 1;
        held = 1;
        shapeFrames = 0;
        publishCountdown = 0;
        recentDurations.fill(static_cast<float>(.3 * rate));
        durationAt = 0;
        expectedLength = static_cast<float>(.3 * rate);
        initialise(transportAmount, rate, controls.transport, .05);
        initialise(mutation, rate, controls.mutation, .03);
        initialise(motionAmount, rate, controls.motion, .03);
        initialise(punchAmount, rate, controls.punch, .03);
        initialise(mixValue, rate, controls.mix, .02);
        initialise(presentValue, rate, present ? 1.0f : 0.0f, .025);
        setTargets(controls);
        publish();
    }

    // Whether the card is in the signal path and so adds its fixed latency. A card that is not present passes the
    // input through untouched: the same contract the Prism card uses, so the rack's latency sum already knows it.
    void setPresent(bool inPath, bool immediately = false)
    {
        present = inPath;
        if (immediately)
            presentValue.setCurrentAndTargetValue(inPath ? 1.0f : 0.0f);
        else
            presentValue.setTargetValue(inPath ? 1.0f : 0.0f);
    }

    void beginBlock(SonicCellControls controls, const juce::AudioPlayHead* playHead)
    {
        setTargets(controls);
        // reset() was written and documented and then nothing ever called it, so the card never actually did the
        // thing the comment on it claims: it carried a donor bank full of the last take straight into the next
        // one. It watches the transport itself rather than waiting to be told, because beginBlock is already
        // handed the playhead.
        if (playHead == nullptr)
            return;
        if (const auto place = playHead->getPosition())
        {
            const auto playing = place->getIsPlaying();
            const auto samples = place->getTimeInSamples();
            const auto now = samples.hasValue() ? *samples : int64_t { -1 };
            // Backwards at all, or forwards by more than a quarter of a second, is a jump and not a block: the
            // largest buffer a host is likely to hand us is a small fraction of that.
            const auto jumped = now >= 0 && lastTransport >= 0
                              && (now < lastTransport
                                  || now - lastTransport > static_cast<int64_t>(sampleRate * .25));
            // Stopping is not a discontinuity -- somebody pausing to listen should not lose what the card has
            // learned -- but starting is: that is where the next take begins.
            if (jumped || (playing && ! wasPlaying))
                reset();
            lastTransport = now;
            wasPlaying = playing;
        }
    }

    void setTargets(SonicCellControls controls)
    {
        mode = juce::jlimit(0, 3, controls.mode);
        transportAmount.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.transport));
        mutation.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.mutation));
        motionAmount.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.motion));
        punchAmount.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.punch));
        mixValue.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.mix));
        // Distance, Evolve, Memory, Freeze and Seed are read when an event starts, not every frame: a donor
        // decision that moved under the event would be a different card on every hop.
        distance = juce::jlimit(0.0f, 1.0f, controls.distance);
        evolve = juce::jlimit(0.0f, 1.0f, controls.evolve);
        memory = juce::jlimit(4, cellCapacity, controls.memory);
        frozen = controls.freeze;
        seed = static_cast<uint32_t>(juce::jmax(1, controls.seed));
        protectBass = controls.bassProtect;
        bassHz = juce::jlimit(50.0f, 250.0f, controls.bassHz);
    }

    // What a transport jump costs the card. It is NOT a restart: the host moving its playhead says nothing
    // about the audio, which goes on arriving at the speakers one sample after the last. This used to wipe the
    // signal path too -- the input ring, the overlap-add tail that was already due to be played, the frame
    // clock and the vocoder's phase -- and the result was a hole: measured through the whole plugin at a loop
    // point, the card's level fell from .165 to .0016, a drop of forty decibels, and took four tenths of a
    // second to climb back. That is the "reload" at the top of every loop.
    //
    // So this now forgets only what the card had DECIDED -- its donor bank, the event it was in the middle of,
    // its duration and loudness estimates, its chosen donor -- which is the whole of what the comment below
    // was written to say. The ring, the output tail, `position`, `nextFrame` and the vocoder's phase history
    // all belong to the audio, and the audio has not jumped anywhere. They are wiped in prepare() and nowhere
    // else.
    void reset()
    {
        inEvent = false;
        onsetHold = 0;
        protection = 1;
        held = 1;
        // Everything the card has inferred from the audio goes with the audio, whether or not the bank does:
        // a duration estimate, a flux threshold or a half-chosen donor carried across a jump is a decision made
        // about material the card is no longer listening to.
        staging.clear();
        events = 0;
        chooseIn = -1;
        shapeFrames = 0;
        sinceOnset = 0;
        fluxMean = 0;
        fluxDeviation = 0;
        meanLevel = -90;
        quietNow = true;
        bandFloorDb = -100;
        currentCentroid = 1000;
        currentFlatness = .5f;
        envelopeDb = 0;
        recipientShape.fill(0.0f);
        recipientMotion.fill(0.0f);
        recipientSupport.fill(0.0f);
        lastRelative.fill(0.0f);
        donorShape.fill(0.0f);
        transportSemitones = 0;
        transportClipped = 0;
        recentDurations.fill(static_cast<float>(.3 * sampleRate));
        durationAt = 0;
        expectedLength = static_cast<float>(.3 * sampleRate);
        // Freeze keeps what it has learned across a transport jump. Otherwise the memory goes with the audio: a
        // donor bank full of the last take is not what the next take should be reshaped by.
        if (! frozen)
        {
            bank = {};
            usable = 0;
            nextCell = 0;
            donorIndex = motionIndex = -1;
            field.fill(0.0f);
            std::fill(binGain.begin(), binGain.end(), 1.0f);
        }
        publish();
    }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto presence = presentValue.getNextValue();
        const auto mix = mixValue.getNextValue() * juce::jlimit(0.0f, 1.0f, wet);
        const auto strength = mutation.getNextValue();
        const auto moving = motionAmount.getNextValue();
        const auto punching = punchAmount.getNextValue();
        const auto transporting = transportAmount.getNextValue();
        const auto count = juce::jlimit(1, 2, channelCount);
        const auto now = position++;
        const auto run = presence > .0005f || present;
        running.store(run, std::memory_order_relaxed);

        const auto slot = static_cast<size_t>(now & ringMask);
        channels[0].ring[slot] = samples[0];
        channels[1].ring[slot] = count > 1 ? samples[1] : samples[0];

        if (run)
        {
            // A card that has been out of the rack for a while must not catch up on every frame position it
            // missed the moment it is put back: that is an unbounded number of transforms inside one audio
            // callback. It starts again from the latest frame the ring can actually serve, and the same guard
            // catches any other cause of falling behind.
            if (now - nextFrame > 4 * static_cast<int64_t>(n))
                nextFrame = juce::jmax<int64_t>(0, now + 1 - n);
            while (nextFrame + n <= now + 1)
            {
                frame(nextFrame, count, strength, moving, punching, transporting);
                nextFrame += hop;
            }
        }

        const auto read = now - fixedLatency;
        for (int c = 0; c < count; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            if (read < 0)
            {
                samples[cs] = samples[cs] * (1.0f - presence);
                continue;
            }
            auto& channel = channels[cs];
            const auto at = static_cast<size_t>(read & ringMask);
            const auto delayed = channel.ring[at];
            auto signal = delayed;
            if (run)
            {
                signal = channel.out[at];
                channel.out[at] = 0.0f;
            }
            auto result = delayed + (signal - delayed) * mix;
            result = samples[cs] + (result - samples[cs]) * presence;
            samples[cs] = std::isfinite(result) ? result : 0.0f;
        }
        if (count == 1)
            samples[1] = samples[0];
    }

    // How far behind the input the card is while it is present.
    int latencySamples() const { return fixedLatency; }

    SonicCellPicture picture() const
    {
        SonicCellPicture result;
        for (size_t i = 0; i < result.cells.size(); ++i)
            result.cells[i] = shownCells[i].load(std::memory_order_relaxed);
        for (size_t b = 0; b < result.field.size(); ++b)
            result.field[b] = shownField[b].load(std::memory_order_relaxed);
        result.broadband = shownBroadband.load(std::memory_order_relaxed);
        result.donor = shownDonor.load(std::memory_order_relaxed);
        result.motionDonor = shownMotionDonor.load(std::memory_order_relaxed);
        result.learned = shownLearned.load(std::memory_order_relaxed);
        result.transportSemitones = shownSemitones.load(std::memory_order_relaxed);
        result.transportClipped = shownClipped.load(std::memory_order_relaxed);
        result.frozen = shownFrozen.load(std::memory_order_relaxed);
        result.active = running.load(std::memory_order_relaxed);
        return result;
    }

    // The centre of a band, so the card's screen can label its bars.
    float bandHertz(int band) const
    {
        const auto u = static_cast<float>(juce::jlimit(0, cellBands - 1, band) + 1) / static_cast<float>(cellBands + 1);
        return 40.0f * std::pow(static_cast<float>(sampleRate) * .47f / 40.0f, u);
    }

    // For the tests: how many events the card has learned, and which cells this event is drawing on.
    int learnedCells() const { return usable; }

    // For the tests: the last frame's level in real dBFS power, now that the measurement is calibrated.
    float levelDb() const { return lastLevelDb; }

    // For the tests: how many cells the current event was allowed to choose among, which is the one eligible list
    // the donor choice and the Evolve chain both draw on.
    int eligibleCells() const { return eligibleCount; }

    // For the tests: the newest completed cell's level trajectory, in dB about its own mean, across its sixteen
    // steps. False if nothing has been committed yet.
    bool newestTrajectory(std::array<float, cellSteps>& levels) const
    {
        const auto at = ((nextCell - 1) % cellCapacity + cellCapacity) % cellCapacity;
        if (! bank[static_cast<size_t>(at)].valid)
            return false;
        levels = bank[static_cast<size_t>(at)].levelDb;
        return true;
    }

private:
    // A completed event. Everything in it is relative: the broadband level is taken out of the band profile and
    // the static profile is taken out of the motion, so transplanting one onto another cannot move the level —
    // however many generations it passes through.
    struct Cell
    {
        std::array<float, cellBands> shapeDb {};     // the normalised descriptor: Sraw with its weighted mean out
        std::array<float, cellBands> rawShapeDb {};  // Sraw: the temporal mean in the coordinates the frames are in
        std::array<float, cellSteps> levelDb {};
        std::array<float, cellSteps * cellBands> motionDb {};
        std::array<float, cellBands> confidence {};
        std::array<float, cellSteps> stepSupport {}; // how near a real observation each step actually was
        float rmsDb = -90, centroid = 0, flatness = 0, lengthSeconds = 0;
        uint64_t id = 0;
        bool valid = false;
    };

    // An event while it is still being heard. Frames are summarised as they arrive into a fixed-capacity buffer
    // that carries the sample position each one was taken at, so when the event ends its permanent time axis can
    // be its own measured duration. Folding frames straight into the sixteen steps as they arrived meant the axis
    // was the duration the card *guessed* before the event started: a long event piled up in the last step and a
    // short one left a neighbour's value repeated. The buffer is bounded, and the card commits an event at 0.6 s
    // whatever happens, so it cannot fill.
    struct Staging
    {
        std::array<float, cellBands> shapeSum {}, confidenceSum {};
        std::array<float, cellFrames * cellBands> frameDb {};
        std::array<float, cellFrames> frameLevel {};
        std::array<int64_t, cellFrames> frameAt {};
        double levelTotal = 0, centroidTotal = 0, flatnessTotal = 0;
        int64_t start = 0;
        int frames = 0; // stored, so never more than cellFrames
        int seen = 0;   // arrived, which is what the event's means and its length are taken over

        // Only the running sums are cleared. The frame buffer is nine kilobytes and `frames` bounds every read of
        // it, so zeroing it would be a memset in the audio callback for no gain.
        void clear()
        {
            shapeSum.fill(0.0f);
            confidenceSum.fill(0.0f);
            levelTotal = centroidTotal = flatnessTotal = 0;
            start = 0;
            frames = 0;
            seen = 0;
        }
    };

    struct Channel
    {
        std::vector<float> ring, out, time;
    };

    // Which two bands a bin belongs to, and how much of it each one gets. Overlapping triangular bands meet two at
    // a time, so two is all a bin ever needs, and the same pair is used to read the field back out.
    struct BinSplit
    {
        int lower = 0, upper = 0;
        float lowerWeight = 0, upperWeight = 0;
    };

    // How far each band can be trusted as a gain reference, which is not the same thing as how loud it is.
    //
    // It used to be the band's share of the frame's total power, which rewards whichever band is loudest and
    // suppresses every useful weak harmonic -- a band holding a real partial 30 dB down read as unsupported, so
    // the card could only ever reshape the fundamental. Measured instead against the frame's own noise floor,
    // taken as a low percentile of its band levels: a band standing clear of the quietest bands in the same frame
    // holds something, whether it is the loudest thing there or not.
    void bandSupport(const std::array<float, cellBands>& relative, std::array<float, cellBands>& support)
    {
        std::array<float, cellBands> sorted = relative;
        constexpr auto percentile = static_cast<size_t>(cellBands / 5); // the quietest fifth
        std::nth_element(sorted.begin(), sorted.begin() + percentile, sorted.end());
        const auto floorNow = sorted[percentile];
        // Followed rather than taken frame by frame, so one transient cannot declare the whole spectrum supported.
        bandFloorDb += (floorNow - bandFloorDb) * .15f;
        for (int b = 0; b < cellBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            support[bs] = juce::jlimit(0.0f, 1.0f, (relative[bs] - bandFloorDb) / 15.0f);
        }
    }

    // Runs frames of noise of exactly unit RMS through the same window and transform the analysis uses, and
    // returns the offset that makes `level` read 0 dB for it. With it applied, `level` is true dBFS power: a
    // full-scale sine reads -3, digital silence reads the floor, and a threshold in dBFS means what it says.
    float calibrate()
    {
        std::vector<float> probe(static_cast<size_t>(2 * n), 0.0f);
        uint32_t state = 0x13579bdfu;
        auto total = 0.0;
        constexpr int frames = 8;
        for (int f = 0; f < frames; ++f)
        {
            auto square = 0.0;
            for (int i = 0; i < n; ++i)
            {
                // A deterministic uniform draw scaled to unit variance.
                const auto draw = (static_cast<float>(nextRandom(state) >> 8) * (1.0f / 8388608.0f) - 1.0f)
                                * 1.7320508f;
                square += static_cast<double>(draw) * draw;
                probe[static_cast<size_t>(i)] = draw * window[static_cast<size_t>(i)];
            }
            std::fill(probe.begin() + n, probe.end(), 0.0f);
            fft->performRealOnlyForwardTransform(probe.data(), true);
            auto summed = 0.0;
            for (int k = 1; k <= n / 2; ++k)
            {
                const auto re = static_cast<double>(probe[static_cast<size_t>(2 * k)]);
                const auto im = static_cast<double>(probe[static_cast<size_t>(2 * k + 1)]);
                summed += re * re + im * im;
            }
            // Divided by the draw's own measured power, so its exact variance cannot bias the result.
            total += summed / juce::jmax(1.0e-12, square / n);
        }
        const auto mean = total / frames;
        return mean > 0 ? static_cast<float>(-10.0 * std::log10(mean)) : 0.0f;
    }

    // Overlapping triangular log-frequency bands whose weights sum to one at every bin. DC and the first bin are
    // left out: they carry no usable spectral shape and would drag band 0 around.
    void buildBands(size_t bins)
    {
        const auto top = sampleRate * .47;
        const auto edges = cellBands + 2;
        std::vector<double> centre(static_cast<size_t>(edges));
        for (int e = 0; e < edges; ++e)
            centre[static_cast<size_t>(e)] = 40.0 * std::pow(top / 40.0, static_cast<double>(e) / (edges - 1));
        for (size_t k = 1; k < bins; ++k)
        {
            const auto hz = static_cast<double>(k) * sampleRate / n;
            auto& s = split[k];
            s = {};
            for (int b = 0; b < cellBands; ++b)
            {
                const auto low = centre[static_cast<size_t>(b)];
                const auto mid = centre[static_cast<size_t>(b + 1)];
                const auto high = centre[static_cast<size_t>(b + 2)];
                if (hz <= low || hz >= high)
                    continue;
                const auto weight = static_cast<float>(hz <= mid ? (hz - low) / juce::jmax(1.0, mid - low)
                                                                 : (high - hz) / juce::jmax(1.0, high - mid));
                if (s.lowerWeight <= 0)
                {
                    s.lower = s.upper = b;
                    s.lowerWeight = weight;
                }
                else
                {
                    s.upper = b;
                    s.upperWeight = weight;
                }
            }
            // Below the lowest band's centre and above the highest, one band takes the bin whole, so no energy is
            // read through a half-weighted band and no bin is left without a home.
            const auto total = s.lowerWeight + s.upperWeight;
            if (total <= 1.0e-6f)
            {
                s.lower = s.upper = hz <= centre[1] ? 0 : cellBands - 1;
                s.lowerWeight = 1.0f;
                s.upperWeight = 0.0f;
            }
            else
            {
                s.lowerWeight /= total;
                s.upperWeight /= total;
            }
        }
    }

    // One analysis and synthesis frame. Both channels are transformed before anything is decided, because the gain
    // field is shared: deciding it per channel would let the two sides pick different donors and the stereo image
    // would wobble. That shared decision is why this card cannot stagger its channels the way Prism does.
    void frame(int64_t start, int channelCount, float strength, float moving, float punching, float transporting)
    {
        const auto bins = binGain.size();
        for (int c = 0; c < channelCount; ++c)
        {
            auto& channel = channels[static_cast<size_t>(c)];
            for (int i = 0; i < n; ++i)
                channel.time[static_cast<size_t>(i)] =
                    channel.ring[static_cast<size_t>((start + i) & ringMask)] * window[static_cast<size_t>(i)];
            std::fill(channel.time.begin() + n, channel.time.begin() + 2 * n, 0.0f);
            fft->performRealOnlyForwardTransform(channel.time.data(), true);
        }

        // Band powers from the mean power across channels, never from L+R summed: antiphase material cancels in a
        // sum, and the card would read a wide stereo pad as silence.
        std::array<double, cellBands> power {};
        auto total = 0.0, weightedHz = 0.0, logSum = 0.0, linearSum = 0.0;
        auto counted = 0;
        for (size_t k = 1; k < bins; ++k)
        {
            auto mean = 0.0;
            for (int c = 0; c < channelCount; ++c)
            {
                const auto& t = channels[static_cast<size_t>(c)].time;
                const auto re = static_cast<double>(t[2 * k]), im = static_cast<double>(t[2 * k + 1]);
                mean += re * re + im * im;
            }
            mean /= channelCount;
            const auto& s = split[k];
            power[static_cast<size_t>(s.lower)] += s.lowerWeight * mean;
            if (s.upper != s.lower)
                power[static_cast<size_t>(s.upper)] += s.upperWeight * mean;
            const auto hz = static_cast<double>(k) * sampleRate / n;
            weightedHz += hz * mean;
            linearSum += mean;
            logSum += std::log(mean + 1.0e-20);
            ++counted;
            total += mean;
        }

        constexpr auto floorPower = 1.0e-20;
        const auto level = 10.0 * std::log10(juce::jmax(total, floorPower)) + levelOffset;
        std::array<float, cellBands> relative {}, support {};
        for (int b = 0; b < cellBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            const auto db = 10.0 * std::log10(juce::jmax(power[bs], floorPower)) + levelOffset;
            // Bounded 80 dB below the frame's own level: further down than that a band holds nothing, and letting
            // it read -200 would put a 160 dB step into the flux detector the moment anything arrived in it.
            relative[bs] = static_cast<float>(juce::jmax(-80.0, db - level));
        }
        bandSupport(relative, support);
        currentCentroid = linearSum > 0 ? static_cast<float>(weightedHz / linearSum) : currentCentroid;
        currentFlatness = counted > 0 && linearSum > 0
                            ? static_cast<float>(std::exp(logSum / counted) / (linearSum / counted)) : currentFlatness;

        lastLevelDb = static_cast<float>(level);
        detect(start, relative, level, punching);
        trackRecipient(relative, support);
        gainField(level, strength, moving);
        // Transport rewrites the spectrum itself; the field above still multiplies whatever comes out of it, so
        // at Transport zero -- where every ratio is one and the vocoder is the identity -- what is left is the
        // corrected gain engine exactly.
        if (mode == static_cast<int>(SonicCellMode::transport))
            warpSpectrum(channelCount, power, support, transporting * strength * held);
        else
        {
            vocoderReady = false;
            transportSemitones = 0;
            transportClipped = 0;
        }

        for (int c = 0; c < channelCount; ++c)
        {
            auto& channel = channels[static_cast<size_t>(c)];
            for (size_t k = 0; k < bins; ++k)
            {
                channel.time[2 * k] *= binGain[k];
                channel.time[2 * k + 1] *= binGain[k];
            }
            channel.time[1] = 0.0f;
            channel.time[static_cast<size_t>(n) + 1] = 0.0f;
            fft->performRealOnlyInverseTransform(channel.time.data());
            // Hann analysis and synthesis at a quarter-window hop overlap-add to 1.5.
            const auto norm = fftScale / 1.5f;
            for (int i = 0; i < n; ++i)
                channel.out[static_cast<size_t>((start + i) & ringMask)] +=
                    channel.time[static_cast<size_t>(i)] * window[static_cast<size_t>(i)] * norm;
        }

        stage(start, relative, support, level);
        if (--publishCountdown <= 0)
        {
            publishCountdown = 4;
            publish();
        }
    }

    // Spectral flux with an adaptive threshold, hysteresis and a refractory interval, and the attack protection
    // that rides on it. Both are causal: nothing here may look at a frame that has not arrived.
    void detect(int64_t start, const std::array<float, cellBands>& relative, double level, float punching)
    {
        auto flux = 0.0f;
        for (int b = 0; b < cellBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            if (const auto rise = relative[bs] - lastRelative[bs]; rise > 0)
                flux += rise;
            lastRelative[bs] = relative[bs];
        }
        flux += juce::jmax(0.0f, static_cast<float>(level - meanLevel)) * 2.0f;
        meanLevel += (level - meanLevel) * .08;

        // A bounded running mean and deviation rather than a fixed number, so one setting works on a quiet piano
        // and on a loud drum loop.
        fluxDeviation += (std::abs(flux - fluxMean) - fluxDeviation) * .05f;
        fluxMean += (flux - fluxMean) * .05f;
        const auto threshold = fluxMean + 2.2f * fluxDeviation + 1.0f;

        const auto perFrame = static_cast<double>(hop);
        const auto refractory = static_cast<int>(sampleRate * .05 / perFrame);
        const auto shortest = static_cast<int64_t>(sampleRate * .06);
        const auto longest = static_cast<int64_t>(sampleRate * .6);
        // Absolute silence, in real dBFS now that the measurement is calibrated, with hysteresis so a decaying
        // tail does not flutter in and out of it and split one note into a dozen cells.
        if (quietNow)
            quietNow = level < quietLeaveDb;
        else
            quietNow = level < quietEnterDb;
        const auto quiet = quietNow;
        const auto elapsed = inEvent ? start - staging.start : 0;

        auto onset = false;
        if (sinceOnset < refractory)
            ++sinceOnset;
        else if (flux > threshold && ! quiet)
        {
            onset = true;
            sinceOnset = 0;
        }

        if (onset)
        {
            // An attack is where the card has to stand back: a transplanted profile applied across an onset is
            // what smears a drum. Held, then released, rather than switched.
            onsetHold = static_cast<int>(sampleRate * .02 / perFrame) + 1;
            if (! inEvent)
                begin(start);
            else if (elapsed >= shortest)
            {
                commit();
                begin(start);
            }
            // Otherwise the onset is merged into the event already running. It is too soon to be a cell of its
            // own, and starting a new one would throw away every frame staged so far -- which, on a fast roll,
            // meant the card threw away nearly everything it heard and learned almost nothing. A roll becomes
            // one cell with several attacks in it, which is what it is. The attack protection above still
            // applies to each of them.
        }
        else if (inEvent && (elapsed >= longest || (quiet && elapsed >= shortest)))
        {
            // A long sustain is split at a bounded length rather than held forever, so it keeps donating.
            commit();
            if (quiet)
                inEvent = false;
            else
                begin(start);
        }
        else if (! inEvent && ! quiet)
            begin(start);

        if (onsetHold > 0)
        {
            --onsetHold;
            protection = 0.0f;
        }
        else
            protection = juce::jmin(1.0f, protection + static_cast<float>(perFrame / juce::jmax(1.0, sampleRate * .06)));
        // Punch at 0 leaves attacks to be mutated like everything else; at 1 mutation is held right off until the
        // attack has passed.
        held = 1.0f - punching * (1.0f - protection);
    }

    void begin(int64_t start)
    {
        staging.clear();
        staging.start = start;
        inEvent = true;
        ++events;
        expectedLength = estimatedLength();
        // The recipient's own shape is measured again from here, with a soft start, so the first frames of a new
        // note are not read through the average of the last one.
        shapeFrames = 0;
        // The donors are chosen from the first few frames of the event, not from its first sample, so the
        // descriptor they are matched against is this event's and not the previous one's. Until then the event
        // keeps whatever donors were already in use, which is what the specification asks for; with nothing in
        // use yet there is nothing to keep, so the choice is made at once.
        chooseIn = donorIndex >= 0 ? 3 : 0;
    }

    // The recipient's stable profile and its motion away from it. A causal moving average of about 60 ms,
    // soft-started on a new event so it reaches its reach rather than crawling up from zero.
    void trackRecipient(const std::array<float, cellBands>& relative, const std::array<float, cellBands>& support)
    {
        const auto reach = juce::jmin(++shapeFrames, 6);
        const auto rate = 1.0f / static_cast<float>(reach);
        for (int b = 0; b < cellBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            recipientShape[bs] += (relative[bs] - recipientShape[bs]) * rate;
            recipientMotion[bs] = relative[bs] - recipientShape[bs];
            // The recipient's own support, tracked the same way. A band the recipient holds nothing in must not
            // be filled from a donor: that is manufacturing energy where there was none, which is the one thing
            // a gain field should never be asked to do.
            recipientSupport[bs] += (support[bs] - recipientSupport[bs]) * rate;
        }
        if (chooseIn >= 0 && --chooseIn < 0)
            choose();
    }

    void stage(int64_t start, const std::array<float, cellBands>& relative, const std::array<float, cellBands>& support,
               double level)
    {
        if (! inEvent || frozen)
            return;
        ++staging.seen;
        for (int b = 0; b < cellBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            staging.shapeSum[bs] += relative[bs] * support[bs];
            staging.confidenceSum[bs] += support[bs];
        }
        staging.levelTotal += level;
        staging.centroidTotal += currentCentroid;
        staging.flatnessTotal += currentFlatness;
        if (staging.frames < cellFrames)
        {
            const auto at = static_cast<size_t>(staging.frames);
            staging.frameAt[at] = start;
            staging.frameLevel[at] = static_cast<float>(level);
            for (int b = 0; b < cellBands; ++b)
                staging.frameDb[at * cellBands + static_cast<size_t>(b)] = relative[static_cast<size_t>(b)];
            ++staging.frames;
        }
    }

    // Turns the event that has just ended into a cell. Nothing undersized, silent or unsupported is committed, and
    // Freeze stops commits without stopping analysis.
    void commit()
    {
        inEvent = false;
        if (frozen || staging.seen < 3 || staging.frames < 2)
            return;
        Cell cell;
        cell.lengthSeconds = static_cast<float>(staging.seen) * static_cast<float>(hop) / static_cast<float>(sampleRate);
        cell.rmsDb = static_cast<float>(staging.levelTotal / staging.seen);
        cell.centroid = static_cast<float>(staging.centroidTotal / staging.seen);
        cell.flatness = static_cast<float>(staging.flatnessTotal / staging.seen);
        // Nothing at or below the noise floor becomes a donor, however short of cells the memory is: a bank full
        // of room tone is a bank that can only make music quieter and duller.
        if (cell.rmsDb < quietEnterDb - 6.0)
            return;
        cell.id = ++committed;

        for (int b = 0; b < cellBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            const auto support = staging.confidenceSum[bs];
            cell.confidence[bs] = juce::jlimit(0.0f, 1.0f, support / static_cast<float>(staging.seen));
            // Sraw: the confidence-weighted temporal mean, in the same relative-band-power coordinates every
            // frame measurement is in. The motion residual below is taken from this and not from the centred
            // descriptor, because subtracting a centred mean from uncentred frames leaves the removed mean behind
            // as a constant offset inside the motion -- a frequency-independent gain pretending to be movement.
            cell.rawShapeDb[bs] = support > 1.0e-4f ? staging.shapeSum[bs] / support : 0.0f;
        }
        // The descriptor used for ranking and for the transplant carries no broadband level of its own, so
        // transplanting it cannot move the level. The recipient is centred the same way before either is used.
        cell.shapeDb = cell.rawShapeDb;
        removeWeightedMean(cell.shapeDb, cell.confidence);

        // The event's time axis is its own measured duration, read off the sample positions the frames were taken
        // at. Every step between the first frame and the last is bracketed by two real observations, so there is
        // no nearest-neighbour filling left to do -- but a three-frame event still has sixteen steps and three
        // observations, and `stepSupport` is how far each step had to reach for one.
        const auto first = staging.frameAt[0];
        const auto span = static_cast<double>(staging.frameAt[static_cast<size_t>(staging.frames - 1)] - first);
        const auto stepSamples = span / juce::jmax(1, cellSteps - 1);
        auto reading = 0;
        for (int t = 0; t < cellSteps; ++t)
        {
            const auto ts = static_cast<size_t>(t);
            const auto want = static_cast<double>(first) + stepSamples * t;
            while (reading + 2 < staging.frames
                   && static_cast<double>(staging.frameAt[static_cast<size_t>(reading + 1)]) <= want)
                ++reading;
            const auto below = static_cast<size_t>(reading);
            const auto above = static_cast<size_t>(juce::jmin(reading + 1, staging.frames - 1));
            const auto gap = static_cast<double>(staging.frameAt[above] - staging.frameAt[below]);
            const auto blend = static_cast<float>(gap > 0
                ? juce::jlimit(0.0, 1.0, (want - static_cast<double>(staging.frameAt[below])) / gap) : 0.0);
            cell.levelDb[ts] = staging.frameLevel[below]
                             + (staging.frameLevel[above] - staging.frameLevel[below]) * blend - cell.rmsDb;
            for (int b = 0; b < cellBands; ++b)
            {
                const auto bs = static_cast<size_t>(b);
                const auto low = staging.frameDb[below * cellBands + bs];
                const auto high = staging.frameDb[above * cellBands + bs];
                cell.motionDb[ts * cellBands + bs] = low + (high - low) * blend - cell.rawShapeDb[bs];
            }
            const auto reach = juce::jmin(std::abs(want - static_cast<double>(staging.frameAt[below])),
                                          std::abs(static_cast<double>(staging.frameAt[above]) - want));
            cell.stepSupport[ts] = static_cast<float>(
                juce::jlimit(0.0, 1.0, 1.0 - reach / juce::jmax(1.0, stepSamples)));
        }
        cell.valid = true;

        // A cell this event is still drawing on is not written over: the card would be transplanting one event's
        // first half and another's second, inside the same note.
        for (int tries = 0; tries < cellCapacity && (nextCell == donorIndex || nextCell == motionIndex); ++tries)
            nextCell = (nextCell + 1) % cellCapacity;
        bank[static_cast<size_t>(nextCell)] = cell;
        nextCell = (nextCell + 1) % cellCapacity;
        // Counted rather than incremented, because skipping a slot in use would otherwise let the count run ahead
        // of the cells that are really there.
        usable = 0;
        for (const auto& held : bank)
            if (held.valid)
                ++usable;
        recentDurations[static_cast<size_t>(durationAt)] = cell.lengthSeconds * static_cast<float>(sampleRate);
        durationAt = (durationAt + 1) % static_cast<int>(recentDurations.size());
    }

    // A causal guess at how long the event now starting will last: the median of the last few, clamped to the
    // allowed range. Progress is clamped at one rather than wrapped, so a long note holds the donor's end instead
    // of looping through it.
    float estimatedLength() const
    {
        auto sorted = recentDurations;
        std::sort(sorted.begin(), sorted.end());
        return juce::jlimit(static_cast<float>(sampleRate * .06), static_cast<float>(sampleRate * .6),
                            sorted[sorted.size() / 2]);
    }

    static void removeWeightedMean(std::array<float, cellBands>& values, const std::array<float, cellBands>& weight)
    {
        auto sum = 0.0f, total = 0.0f;
        for (int b = 0; b < cellBands; ++b)
        {
            sum += values[static_cast<size_t>(b)] * weight[static_cast<size_t>(b)];
            total += weight[static_cast<size_t>(b)];
        }
        if (total <= 1.0e-4f)
            return;
        const auto mean = sum / total;
        for (auto& value : values)
            value -= mean;
    }

    // A bounded, standardised distance between the event being heard and a completed cell. Every term is divided
    // by a fixed scale, so no one of them — least of all loudness — can swamp the rest.
    float descriptorDistance(const Cell& cell) const
    {
        const auto levelTerm = (static_cast<float>(meanLevel) - cell.rmsDb) / 24.0f;
        const auto centroidTerm = std::log((currentCentroid + 20.0f) / (cell.centroid + 20.0f)) / 1.4f;
        const auto flatnessTerm = (currentFlatness - cell.flatness) * 3.0f;
        auto shapeTerm = 0.0f;
        // Both shapes are centred against the same weights before they are compared. The cell's descriptor is
        // centred and the recipient's running shape is not, and comparing one against the other charged every
        // cell with the recipient's own broadband offset whatever its spectrum, so the ranking moved with the
        // input level instead of with the timbre.
        auto mine = recipientShape;
        removeWeightedMean(mine, cell.confidence);
        for (int b = 0; b < cellBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            const auto difference = (mine[bs] - cell.shapeDb[bs]) / 12.0f;
            shapeTerm += difference * difference * cell.confidence[bs];
        }
        shapeTerm = std::sqrt(shapeTerm / cellBands);
        return std::abs(levelTerm) * .4f + std::abs(centroidTerm) + std::abs(flatnessTerm) * .5f + shapeTerm * 1.6f;
    }

    static uint32_t nextRandom(uint32_t& state)
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }

    // One decision per event, latched: rank every usable cell by distance, take the quantile Distance asks for,
    // and pick inside a small neighbourhood of it with a generator seeded by the preset's seed and the event
    // number. Two histories with the same input choose different donors; the same history chooses the same ones.
    void choose()
    {
        std::array<int, cellCapacity> order {};
        auto count = 0;
        const auto allowed = juce::jmin(usable, memory);
        for (int i = 0; i < allowed; ++i)
        {
            // Newest first, so Memory shortens the history from its far end.
            const auto at = ((nextCell - 1 - i) % cellCapacity + cellCapacity) % cellCapacity;
            if (bank[static_cast<size_t>(at)].valid)
                order[static_cast<size_t>(count++)] = at;
        }
        // The one eligible list, which every later decision inside this event uses -- the donors here, and the
        // generation chain in Evolve, which used to reach into the whole bank and so could evolve through cells
        // that Memory had already excluded.
        eligible = order;
        eligibleCount = count;
        if (count == 0)
        {
            donorIndex = motionIndex = -1;
            return;
        }
        std::sort(order.begin(), order.begin() + count, [this](int a, int b)
        {
            return descriptorDistance(bank[static_cast<size_t>(a)]) < descriptorDistance(bank[static_cast<size_t>(b)]);
        });

        const auto base = seed * 2654435761u + static_cast<uint32_t>(events) * 40503u + 1u;
        const auto pick = [&](uint32_t salt)
        {
            auto local = base + salt;
            const auto quantile = static_cast<int>(std::lround(distance * (count - 1)));
            const auto reach = juce::jmax(1, count / 8);
            const auto low = juce::jlimit(0, count - 1, quantile - reach);
            const auto high = juce::jlimit(0, count - 1, quantile + reach);
            const auto span = static_cast<uint32_t>(high - low + 1);
            return order[static_cast<size_t>(low + static_cast<int>(nextRandom(local) % span))];
        };
        donorIndex = pick(0u);
        // The motion donor is chosen on its own: what a sound is and how it moves are different attributes, and
        // taking them from two different events is the whole point of the card.
        //
        // Two attempts to make the two donors differ more -- drawing the motion donor from the whole bank, and
        // keeping it inside Distance's window but never on the timbre donor's own cell -- were both MEASURED to
        // make Motion mode sound LESS different from Recombine, not more (.0527 before, .0421 and .0447 after),
        // because a motion donor further from the recipient carries a trajectory the recipient has less support
        // for and the correction is trusted less. The near-coincidence of the two donors is not what makes these
        // two modes alike; see docs/superpowers/specs/2026-12-08-sonic-cell-modes.md.
        // The motion donor is always chosen independently of the timbre donor. Recombine was the mode that
        // tied them together, and it is gone; the Motion knob at zero is the way to ask for no trajectory.
        motionIndex = pick(0x9e37u);
    }

    // The gain field: what this frame multiplies the spectrum by. Everything is additive in dB, bounded, gated by
    // band support, tapered in the bass and pulled back at an attack, and only then turned into bin gains.
    void gainField(double level, float strength, float moving)
    {
        const auto amount = strength * held;
        if (amount <= 1.0e-5f || donorIndex < 0)
        {
            // Mutation at zero, or nothing learned yet, is the input itself: no gain at all, so the wet path
            // reconstructs the input exactly at the measured delay. That identity is what the whole card rests on.
            //
            // Eased down to it rather than dropped onto it. Clearing a field that was 6 dB deep the frame before
            // is a step in the spectrum, and a knob turned down through zero should arrive at the input, not jump
            // to it. The field is still applied while it decays, which is what makes the arrival smooth.
            auto settled = true;
            for (auto& value : field)
            {
                value += (0.0f - value) * .4f;
                if (std::abs(value) > 1.0e-3f)
                    settled = false;
                else
                    value = 0.0f;
            }
            envelopeDb += (0.0f - envelopeDb) * .4f;
            if (std::abs(envelopeDb) <= 1.0e-3f)
                envelopeDb = 0.0f;
            for (auto& value : donorShape)
                value *= .6f;
            if (settled && envelopeDb == 0.0f)
            {
                std::fill(binGain.begin(), binGain.end(), 1.0f);
                donorShape.fill(0.0f);
                return;
            }
            applyField(0.0f);
            return;
        }

        const auto& donor = bank[static_cast<size_t>(donorIndex)];
        const auto& mover = bank[static_cast<size_t>(motionIndex >= 0 ? motionIndex : donorIndex)];
        const auto progress = inEvent
            ? juce::jlimit(0.0f, 1.0f, static_cast<float>(nextFrame - staging.start) / juce::jmax(1.0f, expectedLength))
            : 0.0f;
        const auto u = progress * (cellSteps - 1);
        const auto step = static_cast<size_t>(juce::jlimit(0, cellSteps - 1, static_cast<int>(u)));
        const auto nextStep = juce::jmin(static_cast<size_t>(cellSteps - 1), step + 1);
        const auto fraction = u - static_cast<float>(step);
        const auto at = [&](const std::array<float, cellSteps * cellBands>& values, size_t b)
        {
            return values[step * cellBands + b] * (1.0f - fraction) + values[nextStep * cellBands + b] * fraction;
        };

        std::array<float, cellBands> shape = donor.shapeDb, motion {};
        for (int b = 0; b < cellBands; ++b)
            motion[static_cast<size_t>(b)] = at(mover.motionDb, static_cast<size_t>(b));

        // The recipient's own shape in the donor descriptor's coordinates, so every difference taken below is a
        // shape difference and nothing else. Taken here rather than after the Evolve chain because the chain
        // needs it: how far the attributes have drifted is measured from where they started.
        auto mine = recipientShape;
        removeWeightedMean(mine, donor.confidence);

        // EVOLVE: the attributes pass through a deterministic chain of donors in feature space. The waveform never
        // goes round a loop, the learned cells are never written to, and every generation is renormalised, so the
        // chain cannot grow in level however deep it runs.
        if (mode == static_cast<int>(SonicCellMode::evolve) && evolve > 0 && eligibleCount > 1)
        {
            const auto whole = static_cast<int>(evolve * 4.0f);
            const auto partial = evolve * 4.0f - static_cast<float>(whole);
            auto state = seed * 2246822519u + static_cast<uint32_t>(events) * 2654435761u + 7u;
            auto passedThrough = 0;
            for (int g = 0; g <= whole; ++g)
            {
                const auto reach = .65f * (g < whole ? 1.0f : partial);
                if (reach <= 0)
                    break;
                const auto slot = eligible[static_cast<size_t>(nextRandom(state) % static_cast<uint32_t>(eligibleCount))];
                const auto& next = bank[static_cast<size_t>(slot)];
                if (! next.valid)
                    continue;
                for (int b = 0; b < cellBands; ++b)
                {
                    const auto bs = static_cast<size_t>(b);
                    shape[bs] += (next.shapeDb[bs] - shape[bs]) * reach;
                    motion[bs] += (at(next.motionDb, bs) - motion[bs]) * reach;
                }
                removeWeightedMean(shape, next.confidence);
                ++passedThrough;
            }
            // Each generation has to carry the attributes FURTHER from where the recipient started, not re-roll
            // them. A chain that only lerps toward another random cell at each step converges on "some other
            // cell", which is exactly what one generation already gives: measured, the Evolve knob moved the
            // output spectrum by under a decibel across its whole range, and most of that was noise. The drift
            // is now measured from the recipient and stretched by how many hands it has been through, which is
            // what a generation chain is supposed to mean and is what makes Evolve a different mode rather than
            // a differently seeded Motion. Everything downstream is still clamped, so the stretch is bounded.
            const auto stretch = 1.0f + .55f * static_cast<float>(passedThrough);
            for (int b = 0; b < cellBands; ++b)
            {
                const auto bs = static_cast<size_t>(b);
                shape[bs] = mine[bs] + (shape[bs] - mine[bs]) * stretch;
            }
        }

        // Kept for the transport plan, which needs where the donor's energy sits rather than how far the
        // recipient is from it. Taken after the Evolve chain, so a transported frame inherits the same lineage
        // the gain field does.
        donorShape = shape;

        const auto evolving = mode == static_cast<int>(SonicCellMode::evolve);
        const auto motionWeight = moving;
        // The Motion knob lets the trajectory lead and pulls the static shape transfer back behind it, in both
        // modes.
        //
        // Measured when there were four modes: with the same material and seed, their output spectra sat 0.4 dB
        // apart (Recombine against Motion) and about 1 dB apart (either against Evolve), and the Motion knob
        // moved the spectrum by 0.6 dB across its whole range. That is "the modes don't change anything", and
        // the reason was structural -- each mode was the one before it with an extra term added at a small
        // weight, so they differed in degree and never in kind. The trade-off below is what makes the knob
        // worth turning; removing Recombine and Motion is what makes the remaining switch worth throwing.
        const auto shapeWeight = 1.0f - .75f * moving;
        // Transplanting the broadband envelope as well costs groove, which this music cannot spare, so it rides
        // on the Evolve knob rather than on the mode. That also keeps the relationship
        // `cellTransportZeroIsTheBaseline` holds the card to: with the warp at identity and the chain not
        // running, Transport and Evolve are the same engine, so the test has something real to compare against
        // now that Motion -- the mode it used to be anchored to -- is gone.
        const auto levelWeight = evolving ? .5f * moving * evolve : 0.0f;
        const auto donorLevel = mover.levelDb[step] * (1.0f - fraction) + mover.levelDb[nextStep] * fraction;
        const auto recipientLevel = static_cast<float>(level - meanLevel);

        // How near a real observation the motion donor's own trajectory was at this point in its progress.
        const auto moverSupport = mover.stepSupport[step] * (1.0f - fraction)
                                + mover.stepSupport[nextStep] * fraction;

        std::array<float, cellBands> delta {};
        for (int b = 0; b < cellBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            // Three confidences, not one. The shape correction can be trusted only where the timbre donor held
            // something *and* the recipient does; the motion correction only where the motion donor held
            // something -- and the motion donor is chosen independently, so using the timbre donor's confidence
            // for it was reading one cell's support for another cell's numbers.
            //
            // Each gate is as open as its NARROWEST condition, not as the product of all of them. Multiplying
            // independent confidences together is what buried the motion transfer: three numbers that each sit
            // around a half come to an eighth, so the term that makes Motion mode a different mode arrived at a
            // fraction of a decibel. A gate's job is to shut where a condition fails, and the minimum does that
            // exactly, without three conditions that all half-hold adding up to a veto.
            const auto shapeTrust = juce::jmin(donor.confidence[bs], recipientSupport[bs]);
            const auto motionTrust = juce::jmin(juce::jmin(mover.confidence[bs], recipientSupport[bs]), moverSupport);
            delta[bs] = shapeWeight * shapeTrust * (shape[bs] - mine[bs])
                      + motionWeight * motionTrust * (motion[bs] - recipientMotion[bs]);
        }
        // The spectral correction carries no broadband level of its own.
        removeWeightedMean(delta, donor.confidence);
        for (auto& value : delta)
            value = juce::jlimit(-18.0f, 12.0f, value);

        // The broadband envelope, worked out and applied *after* the spectral centring above. It used to be added
        // to every band before it, and for any non-zero total weight centring a constant removes that constant
        // exactly -- so the envelope transfer the card advertised had no effect at all beyond rounding error.
        //
        // With Bass Protect on it used to be switched off entirely, on the argument that a broadband move is the
        // same in every band while Bass Protect promises the low bands do not move, so tapering it would honour
        // neither promise. That purity cost Evolve its third ingredient at the card's own defaults -- Bass Protect
        // is on out of the box -- which is a worse outcome than a tapered envelope. It now goes through the same
        // taper every other move goes through: the bass is held and the rest of the spectrum gets the envelope.
        const auto envelopeWanted = juce::jlimit(-9.0f, 9.0f, levelWeight * (donorLevel - recipientLevel));
        envelopeDb += (envelopeWanted - envelopeDb) * .18f;

        for (int b = 0; b < cellBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            auto value = juce::jlimit(-18.0f, 12.0f, amount * (delta[bs] + envelopeDb));
            if (protectBass)
            {
                // Unity below the anchor, full mutation an octave above it, smooth in between.
                const auto taper = juce::jlimit(0.0f, 1.0f, std::log2(bandHertz(b) / bassHz));
                value *= taper * taper * (3.0f - 2.0f * taper);
            }
            // Smoothed over time, which is also what crossfades the field when an event picks new donors: about
            // two and a half frames, so roughly 25 ms at the default window.
            field[bs] += (value - field[bs]) * .4f;
        }
        // The envelope now rides inside the field, where the taper can reach it, so nothing is added flat on top.
        // The screen is still told what the envelope's own move came to, after applyField, which would otherwise
        // overwrite it with the nothing that is now added on top.
        applyField(0.0f);
        appliedBroadband = envelopeDb * amount;
    }

    // The field, smoothed across its neighbours and turned into bin gains, plus whatever broadband move the
    // envelope transfer asked for. Shared by both paths through gainField, so a field on its way down to nothing
    // is still applied while it gets there.
    // ---------------------------------------------------------------------------------------------------
    // Transport. The recipient's movable content is moved to where the donor's sits, instead of being
    // reweighted where it already is -- which is the one thing a gain field can never do.
    //
    // There is no protected branch and no moved branch. Protection is a frequency ratio of exactly one over the
    // protected region, so the whole frame goes through a single phase model: nothing has to be recombined,
    // and because every source bin is deposited exactly once no energy can be counted twice.
    void warpSpectrum(int channelCount, const std::array<double, cellBands>& power,
                      const std::array<float, cellBands>& support, float amount)
    {
        const auto bins = static_cast<int>(binGain.size());
        const auto lastBin = bins - 1;
        if (lastBin < 8)
            return;
        amount = juce::jlimit(0.0f, 1.0f, amount);

        // One band is a fixed frequency ratio, because buildBands spaces the centres geometrically. So a
        // displacement measured in bands is a displacement measured in semitones, and the whole plan can be made
        // in band coordinates and read back out as a ratio.
        const auto octavesPerBand = std::log2(static_cast<float>(sampleRate) * .47f / 40.0f)
                                  / static_cast<float>(cellBands + 1);
        const auto semitonesPerBand = 12.0f * octavesPerBand;

        // ---- what may move -------------------------------------------------------------------------------
        // The fundamental region: the *lowest* band down there that still holds something real, not the loudest
        // one. On a sound whose second or third partial is the strongest -- which is most of them -- the loudest
        // band is not the note, and protecting it instead would leave the note free to move. A card that moves
        // the note is a pitch shifter wearing this one's name.
        auto loudest = 0.0;
        for (int b = 0; b < cellBands; ++b)
            if (bandHertz(b) < 1000.0f)
                loudest = juce::jmax(loudest, power[static_cast<size_t>(b)]);
        auto anchor = -1;
        for (int b = 0; b < cellBands && anchor < 0; ++b)
            if (bandHertz(b) < 1000.0f && power[static_cast<size_t>(b)] > loudest * .06) // within 12 dB of it
                anchor = b;
        for (int b = 0; b < cellBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            auto m = juce::jlimit(0.0f, 1.0f, support[bs]);
            if (protectBass)
            {
                const auto taper = juce::jlimit(0.0f, 1.0f, std::log2(juce::jmax(1.0f, bandHertz(b) / bassHz)) * 3.0f);
                m *= taper * taper * (3.0f - 2.0f * taper);
            }
            if (anchor >= 0)
            {
                // Held still at the anchor and everywhere below it, free a couple of bands above: the low
                // anchors stay where they are and the upper partials are what moves.
                const auto away = juce::jlimit(0.0f, 1.0f, (static_cast<float>(b - anchor) - .5f) / 2.0f);
                m *= away * away * (3.0f - 2.0f * away);
            }
            movable[bs] = m;
        }

        // ---- the plan ------------------------------------------------------------------------------------
        std::array<double, cellBands> fromMass {}, toMass {};
        auto fromSum = 0.0, toSum = 0.0;
        for (int b = 0; b < cellBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            fromMass[bs] = power[bs] * static_cast<double>(movable[bs]);
            toMass[bs] = std::pow(10.0, juce::jlimit(-40.0f, 20.0f, donorShape[bs]) / 10.0)
                       * static_cast<double>(movable[bs]);
            fromSum += fromMass[bs];
            toSum += toMass[bs];
        }

        std::array<float, cellBands> shift {};
        auto clippedMass = 0.0, movedMass = 0.0, displacement = 0.0;
        if (amount > 1.0e-4f && fromSum > 1.0e-18 && toSum > 1.0e-18)
        {
            std::array<double, cellBands + 1> fromCdf {}, toCdf {};
            for (int b = 0; b < cellBands; ++b)
            {
                const auto bs = static_cast<size_t>(b);
                fromCdf[bs + 1] = fromCdf[bs] + fromMass[bs] / fromSum;
                toCdf[bs + 1] = toCdf[bs] + toMass[bs] / toSum;
            }
            // Conservative at the bottom of the control, creative at the top, as the brief's audition ranges ask.
            const auto maxBands = (2.0f + 5.0f * amount) / juce::jmax(.001f, semitonesPerBand);
            // A single monotone sweep: both cumulative distributions are walked once, in step. Monotone by
            // construction, which is precisely why two moved components can never cross and collide.
            auto pointer = 0;
            for (int b = 0; b < cellBands; ++b)
            {
                const auto bs = static_cast<size_t>(b);
                const auto quantile = (fromCdf[bs] + fromCdf[bs + 1]) * .5;
                while (pointer < cellBands - 1 && toCdf[static_cast<size_t>(pointer) + 1] < quantile)
                    ++pointer;
                const auto ps = static_cast<size_t>(pointer);
                const auto span = toCdf[ps + 1] - toCdf[ps];
                const auto inside = span > 1.0e-12 ? juce::jlimit(0.0, 1.0, (quantile - toCdf[ps]) / span) : .5;
                const auto wanted = static_cast<float>(pointer) + static_cast<float>(inside)
                                  - (static_cast<float>(b) + .5f);
                const auto bounded = juce::jlimit(-maxBands, maxBands, wanted);
                // Clipped mapping is not an exact match to the target distribution, so the card measures how
                // much of the mass hit the bound rather than implying the plan was carried out in full.
                if (std::abs(wanted) > maxBands + 1.0e-4f)
                    clippedMass += fromMass[bs];
                shift[bs] = bounded * amount * movable[bs];
                movedMass += fromMass[bs];
                displacement += fromMass[bs] * std::abs(static_cast<double>(shift[bs]) * semitonesPerBand);
            }
        }
        // Held through the gaps rather than dropped on every silent frame. A reading taken between two notes
        // would otherwise say the mode had done nothing, which is the one thing this number exists to rule out.
        if (movedMass > 1.0e-18)
        {
            transportSemitones = static_cast<float>(displacement / movedMass);
            transportClipped = static_cast<float>(clippedMass / juce::jmax(1.0e-18, fromSum));
        }
        else
        {
            transportSemitones *= .96f;
            transportClipped *= .96f;
        }

        // ---- the plan, read back out as a ratio for every bin ---------------------------------------------
        const auto span = std::log(static_cast<double>(sampleRate) * .47 / 40.0);
        binRatio[0] = 1.0f;
        for (int k = 1; k <= lastBin; ++k)
        {
            const auto hz = static_cast<double>(k) * sampleRate / n;
            // The inverse of bandHertz: where this bin sits on the band axis, as a continuous position.
            const auto place = juce::jlimit(0.0, static_cast<double>(cellBands - 1),
                                            std::log(juce::jmax(1.0, hz) / 40.0) / juce::jmax(1.0e-9, span)
                                                * (cellBands + 1) - 1.0);
            const auto lower = static_cast<int>(place);
            const auto upper = juce::jmin(cellBands - 1, lower + 1);
            const auto blend = static_cast<float>(place - lower);
            const auto bands = shift[static_cast<size_t>(lower)] * (1.0f - blend)
                             + shift[static_cast<size_t>(upper)] * blend;
            binRatio[static_cast<size_t>(k)] = std::exp2(bands * octavesPerBand);
        }

        // ---- resynthesis ---------------------------------------------------------------------------------
        // Peaks are picked once, from the mean magnitude across the channels, so both sides get the same peak
        // structure and the same ratio and the stereo image cannot split down the middle.
        for (int k = 0; k <= lastBin; ++k)
        {
            auto mean = 0.0f;
            for (int c = 0; c < channelCount; ++c)
            {
                const auto& t = channels[static_cast<size_t>(c)].time;
                const auto re = t[static_cast<size_t>(2 * k)], im = t[static_cast<size_t>(2 * k + 1)];
                mean += re * re + im * im;
            }
            meanMagnitude[static_cast<size_t>(k)] = std::sqrt(mean / static_cast<float>(juce::jmax(1, channelCount)));
        }
        peakCount = 0;
        for (int k = 2; k < lastBin - 1; ++k)
        {
            const auto ks = static_cast<size_t>(k);
            if (meanMagnitude[ks] > meanMagnitude[ks - 1] && meanMagnitude[ks] >= meanMagnitude[ks + 1]
                && meanMagnitude[ks] > meanMagnitude[ks - 2] && meanMagnitude[ks] >= meanMagnitude[ks + 2])
                peaks[static_cast<size_t>(peakCount++)] = k;
        }
        if (peakCount == 0)
        {
            // A flat or silent frame has no maximum to lock to. Every bin becomes its own peak rather than
            // nothing being a peak, because the branch that advances no phase at all leaves the whole
            // accumulator a frame stale, and a stale phase is heard the moment the sound comes back.
            for (int k = 0; k <= lastBin; ++k)
            {
                peaks[static_cast<size_t>(k)] = k;
                peakOf[static_cast<size_t>(k)] = k;
            }
            peakCount = lastBin + 1;
        }
        else
        {
            auto p = 0;
            for (int k = 0; k <= lastBin; ++k)
            {
                while (p + 1 < peakCount
                       && std::abs(k - peaks[static_cast<size_t>(p) + 1]) < std::abs(k - peaks[static_cast<size_t>(p)]))
                    ++p;
                peakOf[static_cast<size_t>(k)] = peaks[static_cast<size_t>(p)];
            }
        }

        const auto perBin = 2.0f * pi * static_cast<float>(hop) / static_cast<float>(n);
        const auto wrap = [](float x) { return x - 2.0f * pi * std::round(x / (2.0f * pi)); };
        for (int c = 0; c < channelCount; ++c)
        {
            auto& v = vocoders[static_cast<size_t>(c)];
            auto& t = channels[static_cast<size_t>(c)].time;
            for (int k = 0; k <= lastBin; ++k)
            {
                const auto ks = static_cast<size_t>(k);
                const auto re = t[2 * ks], im = t[2 * ks + 1];
                magnitude[ks] = std::sqrt(re * re + im * im);
                phase[ks] = std::atan2(im, re);
            }
            if (! vocoderReady)
            {
                std::copy(phase.begin(), phase.begin() + bins, v.synthesis.begin());
            }
            else
            {
                // Each peak advances at the frequency it is being moved to, estimated from its own phase
                // advance since the last frame rather than from its bin centre.
                for (int i = 0; i < peakCount; ++i)
                {
                    const auto ks = static_cast<size_t>(peaks[static_cast<size_t>(i)]);
                    const auto centre = perBin * static_cast<float>(ks);
                    const auto omega = centre + wrap(phase[ks] - v.analysis[ks] - centre);
                    // Wrapped, never simply accumulated. At the top of the spectrum one frame advances a phase
                    // by some 1600 radians; a few seconds of that and a float's step is a thirtieth of a radian,
                    // which overlap-add turns into a few per cent of the signal quietly cancelling itself.
                    v.synthesis[ks] = wrap(v.synthesis[ks] + omega * binRatio[ks]);
                }
                // Inside a peak's region of influence the bins keep their phase relative to the peak: the local
                // waveform shape survives the move, which is what stops a warped frame sounding like a chorus.
                for (int k = 0; k <= lastBin; ++k)
                {
                    const auto ks = static_cast<size_t>(k);
                    const auto ps = static_cast<size_t>(peakOf[ks]);
                    if (ps != ks)
                        v.synthesis[ks] = wrap(v.synthesis[ps] + (phase[ks] - phase[ps]));
                }
            }
            std::fill(warpReal.begin(), warpReal.end(), 0.0f);
            std::fill(warpImag.begin(), warpImag.end(), 0.0f);
            warpReal[0] = t[0];
            for (int k = 1; k <= lastBin; ++k)
            {
                const auto ks = static_cast<size_t>(k);
                const auto target = static_cast<float>(k) * binRatio[ks];
                if (target < 1.0f || target > static_cast<float>(lastBin))
                    continue;
                const auto lower = static_cast<size_t>(target);
                const auto blend = target - static_cast<float>(lower);
                const auto re = magnitude[ks] * std::cos(v.synthesis[ks]);
                const auto im = magnitude[ks] * std::sin(v.synthesis[ks]);
                warpReal[lower] += re * (1.0f - blend);
                warpImag[lower] += im * (1.0f - blend);
                if (lower + 1 < static_cast<size_t>(bins))
                {
                    warpReal[lower + 1] += re * blend;
                    warpImag[lower + 1] += im * blend;
                }
            }
            for (int k = 0; k <= lastBin; ++k)
            {
                const auto ks = static_cast<size_t>(k);
                t[2 * ks] = warpReal[ks];
                t[2 * ks + 1] = warpImag[ks];
            }
            std::copy(phase.begin(), phase.begin() + bins, v.analysis.begin());
        }
        vocoderReady = true;

        // ---- bounded energy control ----------------------------------------------------------------------
        // Two source bins landing in one target bin can cancel. What each band was *meant* to receive is known
        // from the plan, so the realised band powers are measured and corrected toward it -- bounded, so this
        // can never quietly become a gain stage of its own.
        std::array<double, cellBands> planned {}, realised {};
        for (int b = 0; b < cellBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            planned[bs] += power[bs] * (1.0 - static_cast<double>(movable[bs]));
            const auto to = juce::jlimit(0.0f, static_cast<float>(cellBands - 1),
                                         static_cast<float>(b) + shift[bs]);
            const auto lower = static_cast<size_t>(to);
            const auto upper = juce::jmin(static_cast<size_t>(cellBands - 1), lower + 1);
            const auto blend = static_cast<double>(to - static_cast<float>(lower));
            planned[lower] += fromMass[bs] * (1.0 - blend);
            planned[upper] += fromMass[bs] * blend;
        }
        for (int k = 1; k <= lastBin; ++k)
        {
            const auto ks = static_cast<size_t>(k);
            auto mean = 0.0;
            for (int c = 0; c < channelCount; ++c)
            {
                const auto& t = channels[static_cast<size_t>(c)].time;
                const auto re = static_cast<double>(t[2 * ks]), im = static_cast<double>(t[2 * ks + 1]);
                mean += re * re + im * im;
            }
            mean /= juce::jmax(1, channelCount);
            const auto& sp = split[ks];
            realised[static_cast<size_t>(sp.lower)] += sp.lowerWeight * mean;
            if (sp.upper != sp.lower)
                realised[static_cast<size_t>(sp.upper)] += sp.upperWeight * mean;
        }
        std::array<float, cellBands> correction {};
        for (int b = 0; b < cellBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            const auto want = juce::jmax(1.0e-20, planned[bs]), got = juce::jmax(1.0e-20, realised[bs]);
            correction[bs] = juce::jlimit(-12.0f, 12.0f, 10.0f * static_cast<float>(std::log10(want / got)));
        }
        for (int k = 1; k <= lastBin; ++k)
        {
            const auto ks = static_cast<size_t>(k);
            const auto& sp = split[ks];
            const auto db = correction[static_cast<size_t>(sp.lower)] * sp.lowerWeight
                          + (sp.upper != sp.lower ? correction[static_cast<size_t>(sp.upper)] * sp.upperWeight : 0.0f);
            const auto gain = std::pow(10.0f, db / 20.0f);
            if (std::isfinite(gain))
                binGain[ks] *= gain;
        }
    }

    void applyField(float broadband)
    {
        appliedBroadband = broadband;
        // Smoothed across its neighbours, so no single band can stand up on its own.
        std::array<float, cellBands> smoothed = field;
        for (int b = 1; b < cellBands - 1; ++b)
            smoothed[static_cast<size_t>(b)] = field[static_cast<size_t>(b)] * .5f
                + (field[static_cast<size_t>(b - 1)] + field[static_cast<size_t>(b + 1)]) * .25f;

        // Band gains to bin gains, read back out through the same weights the analysis read in through.
        binGain[0] = 1.0f;
        for (size_t k = 1; k < binGain.size(); ++k)
        {
            const auto& s = split[k];
            const auto db = smoothed[static_cast<size_t>(s.lower)] * s.lowerWeight
                          + (s.upper != s.lower ? smoothed[static_cast<size_t>(s.upper)] * s.upperWeight : 0.0f)
                          + broadband;
            const auto gain = std::pow(10.0f, juce::jlimit(-18.0f, 12.0f, db) / 20.0f);
            binGain[k] = std::isfinite(gain) ? gain : 1.0f;
        }
    }

    // Where a bank slot sits on the screen's strip: 0 is the newest cell.
    int shownSlot(int index) const
    {
        if (index < 0)
            return -1;
        const auto back = ((nextCell - 1 - index) % cellCapacity + cellCapacity) % cellCapacity;
        return back < static_cast<int>(shownCells.size()) ? back : -1;
    }

    void publish()
    {
        for (int i = 0; i < static_cast<int>(shownCells.size()); ++i)
        {
            const auto at = ((nextCell - 1 - i) % cellCapacity + cellCapacity) % cellCapacity;
            const auto& cell = bank[static_cast<size_t>(at)];
            shownCells[static_cast<size_t>(i)].store(
                cell.valid ? juce::jlimit(0.0f, 1.0f, (cell.rmsDb + 70.0f) / 60.0f) : 0.0f, std::memory_order_relaxed);
        }
        for (size_t b = 0; b < shownField.size(); ++b)
            shownField[b].store(field[b], std::memory_order_relaxed);
        shownBroadband.store(appliedBroadband, std::memory_order_relaxed);
        shownDonor.store(shownSlot(donorIndex), std::memory_order_relaxed);
        shownMotionDonor.store(shownSlot(motionIndex), std::memory_order_relaxed);
        shownLearned.store(usable, std::memory_order_relaxed);
        shownSemitones.store(transportSemitones, std::memory_order_relaxed);
        shownClipped.store(transportClipped, std::memory_order_relaxed);
        shownFrozen.store(frozen, std::memory_order_relaxed);
    }

    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> window, binGain;
    std::vector<BinSplit> split;
    std::array<Channel, 2> channels {};
    double sampleRate = 48000;
    int n = 2048, hop = 512, fixedLatency = 2048;
    int64_t ringMask = 4095, position = 0, nextFrame = 0;
    float fftScale = 1;

    std::array<Cell, cellCapacity> bank {};
    Staging staging {};
    int usable = 0, nextCell = 0, memory = 16;
    uint64_t committed = 0, events = 0;
    bool inEvent = false, frozen = false, present = false, protectBass = true;
    int donorIndex = -1, motionIndex = -1, mode = 1;
    int shapeFrames = 0, sinceOnset = 0, onsetHold = 0, publishCountdown = 0, chooseIn = -1, durationAt = 0;
    uint32_t seed = 1;
    float distance = .45f, evolve = 0, bassHz = 120, held = 1, protection = 1;
    float currentCentroid = 1000, currentFlatness = .5f, fluxMean = 0, fluxDeviation = 0, expectedLength = 14400;
    double meanLevel = -90;
    float levelOffset = 0, bandFloorDb = -100;
    bool quietNow = true, wasPlaying = false;
    int64_t lastTransport = -1;
    std::array<float, cellBands> recipientShape {}, recipientMotion {}, recipientSupport {}, field {}, lastRelative {};
    std::array<int, cellCapacity> eligible {};
    int eligibleCount = 0;
    float envelopeDb = 0, appliedBroadband = 0, lastLevelDb = -120;
    std::array<float, 8> recentDurations {};
    juce::SmoothedValue<float> mutation, motionAmount, punchAmount, mixValue, presentValue, transportAmount;

    // Transport's own state. Every buffer here is sized in prepare and only ever read or written on the audio
    // thread; nothing in this block allocates, decodes, locks or logs once the card is running.
    struct Vocoder
    {
        std::vector<float> analysis, synthesis; // last frame's analysis phase, and the running synthesis phase
    };
    std::array<Vocoder, 2> vocoders {};
    std::vector<float> meanMagnitude, magnitude, phase, binRatio, warpReal, warpImag;
    std::vector<int> peakOf, peaks;
    int peakCount = 0;
    bool vocoderReady = false;
    std::array<float, cellBands> movable {}, donorShape {};
    float transportSemitones = 0, transportClipped = 0;
    std::array<std::atomic<float>, 16> shownCells {};
    std::array<std::atomic<float>, cellBands> shownField {};
    std::atomic<float> shownBroadband { 0.0f };
    std::atomic<int> shownDonor { -1 }, shownMotionDonor { -1 }, shownLearned { 0 };
    std::atomic<float> shownSemitones { 0.0f }, shownClipped { 0.0f };
    std::atomic<bool> shownFrozen { false }, running { false };
};
}
