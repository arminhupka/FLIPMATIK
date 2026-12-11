#pragma once

#include "SpatialEffects.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

namespace rack
{
// WHIPLASH -- Taffy's mechanism with the head running the other way.
//
// Taffy reads its history SLOWER than it is written, so the read head falls behind, the material lasts longer
// than it did, and the card lands back on live audio when the debt gets too big. That is half time.
//
// Reading FASTER cannot work the same way, because there is no future to read. A head already at the write
// head and moving faster than it has nowhere to go. So this card jumps BACKWARDS first: at the top of each
// program it drops the read head some way into the recent past, then rushes forward faster than real time and
// catches up with live exactly where the material runs out. What you hear is the last bar arriving in half a
// bar, in time, ending on the downbeat -- which is the thing a producer actually reaches for, and not merely
// "half time with the number inverted".
//
// The grain machinery below is Taffy's and is deliberately a copy rather than a shared base. The two cards
// differ only in how their heads move, but that difference runs through begin, land and the per-sample
// advance, and Grain, Molting and Ricochet each keep their own granular code for the same reason: a shared
// base here would couple two cards whose futures have no reason to agree.
struct WhiplashControls
{
    float rate = 2;        // 1 to 8; how much faster than real time the replay runs
    float reach = .6f;     // 0 to 1; how far back into the program it jumps before rushing
    // Where in the program the rush begins and where it has to be over, as Taffy marks out its stretch. Land at
    // 1 means "however long it takes to catch live", which is what the card did before these existed, so a
    // session saved without them opens unchanged.
    float start = 0;
    float land = 1;
    float cycle = 998;     // grain length, in samples at 44.1k, like Taffy's
    float overlap = .25f;
    float mix = 1;
    int length = 2;        // program length, indexing the same bar choices Taffy uses
    int shape = 0;         // how the rate moves across the program
    int engine = 0;
    int mode = 0;
};

class Whiplash
{
public:
    enum Shape { flat, windUp, windDown, surge, stairs };
    // Smooth and Snap keep the pitch where it was and differ in how hard the joins are. Tape does not: it
    // resamples, so the material comes back faster AND higher, which is the other thing people mean by
    // speeding something up and is the half of it Taffy can never do.
    enum Engine { smooth, snap, tape };
    // What happens at the moment the rush catches live. Catch stops there and hands back the real thing.
    // Loop drops back and runs again, which is a rolling double-time. Chase drops back half as far each time,
    // so the rushes get shorter and closer together and the card accelerates into the downbeat.
    enum Mode { catchUp, loop, chase };

    static constexpr double historySeconds = 20.0;
    static constexpr float maximumCycle = 4000;
    static constexpr float lowestRate = 1, highestRate = 8;

    void prepare(double rate, WhiplashControls controls)
    {
        sampleRate = rate;
        maxCycleSamples = static_cast<int>(std::ceil(maximumCycle * rate / 44100.0));
        const auto reserve = 4 * maxCycleSamples + static_cast<int>(rate * .05);
        size_t size = 1;
        while (size < static_cast<size_t>(rate * historySeconds) + static_cast<size_t>(reserve))
            size <<= 1;
        mask = static_cast<int64_t>(size) - 1;
        capacity = static_cast<double>(size) - reserve;
        for (auto& channel : history)
            channel.assign(size, 0.0f);
        written = 0;
        tempo = 120;
        beatsPerBar = 4;
        phase = 0;
        expectedPpq.reset();
        wasPlaying = false;
        landingLength = std::max(1, static_cast<int>(std::lround(rate * .005)));
        resetToLive();
        initialise(mix, rate, controls.mix);
        beginBlock(controls, nullptr, 0);
    }

    void beginBlock(WhiplashControls controls, const juce::AudioPlayHead* playHead, int blockSize)
    {
        std::optional<double> ppq;
        bool playing = false;
        if (playHead != nullptr)
        {
            if (const auto host = playHead->getPosition())
            {
                if (const auto bpm = host->getBpm(); bpm && std::isfinite(*bpm) && *bpm > 0)
                    tempo = *bpm;
                if (const auto meter = host->getTimeSignature(); meter && meter->numerator > 0 && meter->denominator > 0)
                    beatsPerBar = meter->numerator * 4.0 / meter->denominator;
                playing = host->getIsPlaying();
                if (const auto p = host->getPpqPosition(); playing && p && std::isfinite(*p))
                    ppq = *p;
            }
        }

        setRoutedTargets(controls);
        targets.length = std::clamp(controls.length, 0, 4);
        targets.shape = std::clamp(controls.shape, 0, 4);
        targets.engine = std::clamp(controls.engine, 0, 2);
        targets.mode = std::clamp(controls.mode, 0, 2);
        const auto beats = programBeats();
        phaseStep = tempo / (60.0 * sampleRate * beats);

        // Stop, seek and loop jumps return to live audio; the program then follows the host position again.
        const auto tolerance = tempo / (60 * sampleRate) * 5 + 1e-6;
        const auto jumped = ppq && expectedPpq && std::abs(*ppq - *expectedPpq) > tolerance;
        if (jumped || (wasPlaying && !playing))
            requestLanding = true;
        if (ppq)
        {
            const auto cycles = *ppq / beats;
            phase = cycles - std::floor(cycles);
            expectedPpq = *ppq + blockSize * tempo / (60 * sampleRate);
        }
        else
            expectedPpq.reset();
        wasPlaying = playing;

        shownPhase.store(static_cast<float>(phase), std::memory_order_relaxed);
        shownLead.store(static_cast<float>(leadSamples() / sampleRate), std::memory_order_relaxed);
        shownRate.store(rushing ? lastRate : 1.0f, std::memory_order_relaxed);
        shownRushing.store(rushing, std::memory_order_relaxed);
    }

    float displayPhase() const { return shownPhase.load(std::memory_order_relaxed); }
    // How far behind live the head still is, in seconds. It starts at the reach and shrinks to nothing.
    float displayLeadSeconds() const { return shownLead.load(std::memory_order_relaxed); }
    float displayRate() const { return shownRate.load(std::memory_order_relaxed); }
    bool displayRushing() const { return shownRushing.load(std::memory_order_relaxed); }

    void setRoutedTargets(WhiplashControls controls)
    {
        targets.rate = std::clamp(controls.rate, lowestRate, highestRate);
        targets.reach = std::clamp(controls.reach, 0.0f, 1.0f);
        targets.start = std::clamp(controls.start, 0.0f, 1.0f);
        // Never before the start, or the deadline would already have passed when the rush begins.
        targets.land = std::clamp(controls.land, targets.start, 1.0f);
        targets.cycle = std::clamp(controls.cycle, 20.0f, maximumCycle);
        targets.overlap = std::clamp(controls.overlap, 0.0f, .5f);
        mix.setTargetValue(std::clamp(controls.mix, 0.0f, 1.0f));
    }

    double tailSeconds() const { return std::min(historySeconds, 60.0 / tempo * programBeats()); }
    bool isRushing() const { return rushing; }
    // Positive while the head is still behind live; zero once it has caught up.
    double leadSamples() const { return rushing ? static_cast<double>(written - 1) - readPosition : 0.0; }

    int latencySamples() const { return 0; }

    // The rate the program asks for at a point in its cycle. Flat holds it; the others move it, so an
    // accelerando or a run that eases off are both the same control at a different setting.
    static float rateAt(const WhiplashControls& c, double position)
    {
        const auto x = static_cast<float>(position - std::floor(position));
        float exponent = 1;
        switch (c.shape)
        {
            case windUp: exponent = x; break;
            case windDown: exponent = 1 - x; break;
            case surge: exponent = std::sin(juce::MathConstants<float>::pi * x); break;
            case stairs: exponent = (std::floor(x * 4) + 1) * .25f; break;
            default: break;
        }
        return std::pow(std::clamp(c.rate, lowestRate, highestRate), exponent);
    }

    void process(std::array<float, 2>& frame, int channels, float wet)
    {
        const auto now = written;
        for (int c = 0; c < 2; ++c)
            history[static_cast<size_t>(c)][static_cast<size_t>(now & mask)] = frame[static_cast<size_t>(c < channels ? c : 0)];
        ++written;

        const auto was = phase;
        phase += phaseStep;
        const auto wrapped = phase >= 1.0;
        phase -= std::floor(phase);

        // A powered-down cartridge keeps its history and its clock running, so switching it on needs no warm-up.
        if (wet <= 0.0f)
        {
            if (rushing || landing > 0)
                resetToLive();
            requestLanding = false;
            mix.skip(1);
            return;
        }

        const auto rate = rateAt(targets, was);
        lastRate = rate;

        // Whether a mark in the program was passed over this sample, counting the wrap. Both bars are positions
        // in the cycle, so both are read the same way.
        const auto crossed = [was, at = phase, wrapped](double mark)
        {
            return wrapped ? (mark >= was || mark < at) : (mark >= was && mark < at);
        };

        if (requestLanding && rushing)
            land();
        requestLanding = false;
        // Land is a deadline, not a destination: the head stops where it has got to. At 1 it never fires, since
        // no phase reaches it, and the rush runs until it catches live of its own accord.
        if (rushing && targets.land < 1 && crossed(targets.land))
            land();
        // Every program starts with a jump into the recent past. There is no future to read, so the lead the
        // head needs has to be bought before the rush, never during it.
        if (crossed(targets.start) || (!rushing && landing == 0 && firstProgram))
        {
            firstProgram = false;
            reachLeft = targets.reach;
            jumpBack(now);
        }

        const auto amount = wet * mix.getNextValue();
        if (!rushing && landing == 0)
            return;

        if (rushing)
        {
            readPosition += rate;
            const auto live = static_cast<double>(now);
            if (readPosition >= live)
            {
                readPosition = live;
                caughtUp(now);
            }
        }

        auto output = targets.engine == tape ? renderTape() : renderGrains(now);
        if (landing > 0)
        {
            const auto g = static_cast<float>(landing) / static_cast<float>(landingLength);
            const auto keep = std::sin(g * juce::MathConstants<float>::halfPi);
            const auto rejoin = std::cos(g * juce::MathConstants<float>::halfPi);
            for (int c = 0; c < channels; ++c)
                output[static_cast<size_t>(c)] = keep * output[static_cast<size_t>(c)] + rejoin * frame[static_cast<size_t>(c)];
            if (--landing == 0)
                resetToLive();
        }
        mixFrames(frame, output, channels, amount);
    }

private:
    struct Grain
    {
        int64_t start = 0;
        int age = 0, length = 0, fadeIn = 0, fadeOut = 0;
        bool active = false;
    };

    struct EngineSpec
    {
        bool equalPower;
        int minimumFadeSamples;
    };

    static EngineSpec spec(int engine)
    {
        switch (engine)
        {
            case snap: return { false, 4 };
            default: return { true, 48 };
        }
    }

    double programBeats() const
    {
        constexpr std::array bars { .25, .5, 1.0, 2.0, 4.0 };
        return bars[static_cast<size_t>(std::clamp(targets.length, 0, 4))] * beatsPerBar;
    }

    double windowSamples() const { return 60.0 / tempo * programBeats() * sampleRate; }

    float sample(size_t channel, int64_t index) const { return history[channel][static_cast<size_t>(index & mask)]; }

    void resetToLive()
    {
        rushing = false;
        landing = 0;
        grains = {};
        newest = -1;
        readPosition = 0;
        reachLeft = 0;
    }

    // Drop the head into the recent past and start the rush. The jump is bounded by the history that actually
    // exists: at the very start of playback there is nothing behind the head to jump into, and a card that read
    // the zeroes there would open with a bar of silence.
    void jumpBack(int64_t now)
    {
        const auto wanted = static_cast<double>(reachLeft) * windowSamples();
        const auto available = std::min(static_cast<double>(now), capacity - 2);
        const auto back = std::clamp(wanted, 0.0, std::max(0.0, available));
        if (back < 16)
        {
            // Nothing worth rushing through. Stay on live rather than stuttering a handful of samples.
            if (rushing)
                land();
            return;
        }
        rushing = true;
        landing = 0;
        grains = {};
        newest = -1;
        readPosition = static_cast<double>(now) - back;
        spawn(now, static_cast<int64_t>(readPosition), 0);
    }

    // The rush has arrived at live. What happens next is the Mode control.
    void caughtUp(int64_t now)
    {
        switch (targets.mode)
        {
            case loop:
                jumpBack(now);
                break;
            case chase:
                // Half the ground each time, so the rushes shorten and crowd together: the card accelerates
                // into whatever comes next instead of simply repeating itself.
                reachLeft *= .5f;
                jumpBack(now);
                break;
            default:
                land();
                break;
        }
    }

    void land()
    {
        rushing = false;
        landing = landingLength;
    }

    int cycleSamples() const
    {
        return std::clamp(static_cast<int>(std::lround(targets.cycle * sampleRate / 44100.0)), 16, maxCycleSamples);
    }

    void spawn(int64_t now, int64_t sourceStart, int fadeIn)
    {
        const auto engine = spec(targets.engine);
        const auto length = cycleSamples();
        const auto fadeOut = std::clamp(std::max(static_cast<int>(std::lround(targets.overlap * length)),
                                                 engine.minimumFadeSamples), 1, length / 2);
        const auto start = std::min(sourceStart, now);
        for (size_t i = 0; i < grains.size(); ++i)
        {
            if (!grains[i].active)
            {
                grains[i] = { start, 0, std::max(length, fadeIn + fadeOut + 1), fadeIn, fadeOut, true };
                newest = static_cast<int>(i);
                return;
            }
        }
    }

    float windowAt(const Grain& grain, bool equalPower) const
    {
        float gain = 1;
        if (grain.age < grain.fadeIn)
            gain = static_cast<float>(grain.age) / static_cast<float>(grain.fadeIn);
        const auto remaining = grain.length - grain.age;
        if (remaining <= grain.fadeOut)
            gain = std::min(gain, static_cast<float>(remaining) / static_cast<float>(grain.fadeOut));
        return equalPower ? std::sin(gain * juce::MathConstants<float>::halfPi) : gain;
    }

    // Grains are laid down at the output rate and each plays at its own natural speed, so the compression comes
    // entirely from the head outrunning them: successive grains start further apart than they are played, and
    // the material between them is skipped. Pitch is untouched, which is what separates this from Tape.
    std::array<float, 2> renderGrains(int64_t now)
    {
        if (newest < 0 || !grains[static_cast<size_t>(newest)].active)
            spawn(now, static_cast<int64_t>(readPosition), 0);
        else if (const auto& last = grains[static_cast<size_t>(newest)]; last.age >= last.length - last.fadeOut)
            spawn(now, static_cast<int64_t>(readPosition), last.fadeOut);

        const auto equalPower = spec(targets.engine).equalPower;
        std::array<float, 2> sum {};
        for (auto& grain : grains)
        {
            if (!grain.active)
                continue;
            const auto gain = windowAt(grain, equalPower);
            const auto index = grain.start + grain.age;
            sum[0] += gain * sample(0, index);
            sum[1] += gain * sample(1, index);
            if (++grain.age >= grain.length)
                grain.active = false;
        }
        return sum;
    }

    // Tape: no grains at all, just the head reading faster, so the pitch goes up with the speed exactly as a
    // tape machine's would. Linear interpolation between the two samples the head lies between.
    std::array<float, 2> renderTape() const
    {
        const auto whole = static_cast<int64_t>(std::floor(readPosition));
        const auto fraction = static_cast<float>(readPosition - static_cast<double>(whole));
        std::array<float, 2> out {};
        for (size_t c = 0; c < 2; ++c)
            out[c] = sample(c, whole) + (sample(c, whole + 1) - sample(c, whole)) * fraction;
        return out;
    }

    std::array<std::vector<float>, 2> history;
    std::array<Grain, 3> grains {};
    WhiplashControls targets;
    juce::SmoothedValue<float> mix;
    std::optional<double> expectedPpq;
    std::atomic<float> shownPhase { 0 }, shownLead { 0 }, shownRate { 1 };
    std::atomic<bool> shownRushing { false };
    float lastRate = 1, reachLeft = 0;
    double sampleRate = 48000, tempo = 120, beatsPerBar = 4, phase = 0, phaseStep = 0, readPosition = 0, capacity = 0;
    int64_t written = 0, mask = 0;
    int maxCycleSamples = 4000, landingLength = 240, landing = 0, newest = -1;
    bool rushing = false, requestLanding = false, wasPlaying = false, firstProgram = true;
};
}
