#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace rack
{
// Shared phrase capture: it listens to the input, segments it into approximate events, and measures the
// descriptors a card may transform. FALSE MEMORY and MOLTING both need exactly this, and the detector was hard
// enough to get right that two copies of it would be a liability -- every comment below records a measurement
// that corrected a wrong version of it.
//
// Everything is measured CONTINUOUSLY as the audio goes past, into coarse grids, and the phrase boundary only
// reads those grids. The first version measured each event in a burst at the boundary -- a full normalised
// autocorrelation per event, for up to 32 events -- which is on the order of a billion multiply-adds inside ONE
// audio callback, about a second of CPU, at every bar line. Per-sample cost is now 8 biquads and two
// accumulators, with one decimated autocorrelation frame (~40 us) every 10.7 ms.
inline constexpr int captureEvents = 32;        // events heldSamples in one bank
inline constexpr int captureCurve = 32;         // points of a level or pitch curve
inline constexpr int captureBands = 8;          // log bands of a spectral profile
inline constexpr float captureMaxCents = 1200;  // bound on one event's pitch excursion
inline constexpr int captureDecimate = 8;       // the pitch tracker runs at sampleRate / 8
inline constexpr int captureGridHop = 64;       // input samples per descriptor grid bin
inline constexpr int capturePitchHop = 512;     // input samples between pitch frames
inline constexpr int capturePitchWindow = 512;  // decimated samples in one pitch frame
inline constexpr int captureShortestLag = 5;    // ~1200 Hz at sampleRate / 8
inline constexpr int captureLongestLag = 88;    // ~68 Hz

// A half-open span of the captured phrase, in samples. Always inside the bank's PCM.
struct CaptureSpan
{
    int from = 0, length = 0;
    int to() const { return from + length; }
    bool empty() const { return length <= 0; }
};

// One measured event of the captured phrase. Written at capture, never afterwards.
struct CapturedEvent
{
    int64_t id = 0;
    CaptureSpan full, attack, body, tail;
    float onsetSamples = 0;      // where it began in the phrase
    float levelDb = -100;        // its own loudness, for prominence bookkeeping
    float peak = 0;
    float onsetStrength = 0;
    float centroid = 0, flatness = 1;
    float tonalConfidence = 0;   // 0 to 1; below ~.35 the pitch curve is not used
    float anchorHz = 0;          // median F0 where there is one, else 0
    std::array<float, captureCurve> relativeCents {};   // against its own median
    std::array<float, captureCurve> pitchSure {};
    std::array<float, captureCurve> relativeLevel {};   // 0 to 1 against its own peak
    std::array<float, captureBands> shape {};
    bool valid = false;
};

inline float curveValue(const std::array<float, captureCurve>& curve, float u)
{
    const auto x = juce::jlimit(0.0f, 1.0f, u) * static_cast<float>(captureCurve - 1);
    const auto i = static_cast<size_t>(x);
    const auto j = juce::jmin(static_cast<size_t>(captureCurve - 1), i + 1);
    const auto f = x - static_cast<float>(i);
    return curve[i] * (1.0f - f) + curve[j] * f;
}

class EventCapture
{
public:
    void prepare(double rate, double maxSeconds)
    {
        sampleRate = juce::jmax(8000.0, rate);
        capacity = static_cast<int>(maxSeconds * sampleRate);
        for (auto& channel : pcm)
            channel.assign(static_cast<size_t>(capacity) + 8, 0.0f);
        for (auto& channel : staging)
            channel.assign(static_cast<size_t>(capacity) + 8, 0.0f);
        gridCount = capacity / captureGridHop + 2;
        grid.assign(static_cast<size_t>(gridCount), {});
        trackCount = capacity / capturePitchHop + 2;
        trackHz.assign(static_cast<size_t>(trackCount), 0.0f);
        trackSure.assign(static_cast<size_t>(trackCount), 0.0f);
        thin.assign(static_cast<size_t>(capacity / captureDecimate) + capturePitchWindow + 8, 0.0f);
        tuneBands();
        reset();
    }

    void reset()
    {
        heldSamples = 0;
        writing = 0;
        bank = 0;
        eventCount = 0;
        stagedCount = 0;
        nextEventId = 1;
        for (auto& event : events)
            event = {};
        thinWritten = 0;
        decimateCount = 0;
        decimateSum = 0;
        fast = slow = peakFast = 0;
        // 30 ms release on the peak follower, 250 ms on the slow average.
        fastPole = static_cast<float>(1.0 - std::exp(-1.0 / (.030 * sampleRate)));
        slowPole = static_cast<float>(1.0 - std::exp(-1.0 / (.250 * sampleRate)));
        sinceOnset = 0;
        armed = true;
        armedLevel = 0;
        inEvent = false;
        quietNow = true;
        eventFrom = 0;
        for (auto& band : analysis)
            band = { band.a1, band.a2, band.b0, 0.0f, 0.0f };
    }

    void setFrozen(bool value) { frozen = value; }
    bool isFrozen() const { return frozen; }
    int count() const { return eventCount; }
    const CapturedEvent& at(int index) const
    {
        static const CapturedEvent none {};
        return index >= 0 && index < eventCount ? events[static_cast<size_t>(index)] : none;
    }
    int64_t bankId() const { return bank; }
    int held() const { return heldSamples; }
    int capturing() const { return writing; }

    float read(size_t channel, double at) const
    {
        // Linear read inside the bank's guard samples: `at` is clamped to the written region, so a reversed or
        // stretched span can never walk off the buffer.
        const auto limit = static_cast<double>(juce::jmax(1, heldSamples) - 1);
        const auto x = juce::jlimit(0.0, limit, at);
        const auto i = static_cast<size_t>(x);
        const auto f = static_cast<float>(x - static_cast<double>(i));
        const auto& source = pcm[channel];
        return source[i] * (1.0f - f) + source[i + 1] * f;
    }

    // Returns true on the sample that completes a phrase, which is when the bank changes.
    bool write(float left, float right, int phraseSamples)
    {
        // The mean-channel RMS amplitude, shared across both channels. Every threshold below is tuned against
        // THIS quantity: it is deliberately not L+R (which cancels antiphase material) and not raw power (which
        // would put all of them on a different scale).
        const auto power = std::sqrt(.5f * (left * left + right * right));
        if (frozen && bank != 0)
            return false;

        // Two envelopes, one fast and one slow, and an onset is the fast one rising clear of the slow one.
        //
        // The first version of this took the flux between a 5 ms envelope and a 100 ms one. A 5 ms envelope of a
        // tone still oscillates at twice the tone's frequency, so the "flux" rang at audio rate and crossed its
        // threshold constantly: the detector fired once per refractory period for as long as anything was
        // sounding, and a four-event fixture came back as twenty-one events. Measured, not guessed -- 1.3 s of
        // audio at a 40 ms refractory is 21, which is exactly what it found. Both envelopes are now slow enough
        // to be envelopes, which is the same fast/slow ratio shape that fixed Paradox's follower.
        // The fast side is a PEAK follower -- instant attack, slow release -- not a one-pole tracker. A one-pole
        // on power ripples at twice the signal frequency, and at 220 Hz that ripple period (2.3 ms) is shorter
        // than any time constant short enough to catch a transient: measured, a 5 ms one-pole dipped below 40% of
        // its own peak every cycle, so the re-arm below fired every cycle and spans came back one refractory
        // long. Holding the peak and releasing over 30 ms removes the ripple without blunting the attack.
        fast = power > fast ? power : fast + (power - fast) * fastPole;
        slow += (power - slow) * slowPole;
        // Read the envelope, never the instantaneous power. The power of a sine passes through zero twice per
        // cycle, so testing `power` directly declared silence every few milliseconds in the middle of a sustained
        // note -- which both re-armed the onset detector and closed events early. Measured: the fixture's four
        // events came back as the full 32-event cap, every span one refractory long.
        quietNow = quietNow ? fast < 3.0e-3f : fast < 1.0e-3f;

        // Write into the staging phrase. The live bank is never written to while a recipe might be reading it.
        if (writing < capacity)
        {
            staging[0][static_cast<size_t>(writing)] = left;
            staging[1][static_cast<size_t>(writing)] = right;
            measureInto(left);
        }

        // A refractory period alone is not enough to stop one event being heard as several. The ratio of a 5 ms
        // envelope to a 120 ms one stays above any useful threshold for as long as the slow one is still catching
        // up: 60 ms into a sustained note the slow envelope has reached only 39% of the fast one, so the ratio is
        // still ~2.5 and the detector fires again the instant the refractory expires. Measured, not guessed --
        // every span in the fixture's bank came back exactly sampleRate * .06 long, and each of the three tonal
        // events was split in two. The ratio used here is the peak follower over the slow average.
        //
        // So the detector has to be ARMED by evidence as well as released by time. It re-arms when the ratio has
        // settled (the slow envelope has caught up, so whatever comes next is genuinely new) or when the fast
        // envelope has fallen well below its own post-onset peak (a note has decayed, so the next hit is a new
        // event even though the slow envelope is still high). That second clause is what keeps a fast roll from
        // collapsing into a single event.
        const auto ratio = fast / juce::jmax(1.0e-6f, slow);
        auto onset = false;
        const auto refractory = static_cast<int>(sampleRate * .03);
        if (sinceOnset < refractory)
            ++sinceOnset;
        // An onset also has to be a RISE, measured against the level the detector was armed at. Being armed and
        // loud is not enough: a note that decays 8 dB re-arms on the decay clause below, and because the slow
        // envelope is still catching up the ratio test is still satisfied, so a single decaying note fires an
        // onset every time it falls another 8 dB. Measured: a 180 ms plucked fixture came back as a 50 ms event,
        // and MOLTING then had 50 ms of material to stretch instead of the note.
        //
        // Comparing against the armed level distinguishes the two cases exactly. A decay only ever falls after
        // arming, so it never rises above the level it armed at. A real hit after a decay rises well clear of
        // it, which is what keeps a drum roll from collapsing into one event.
        else if (armed && ratio > 1.8f && fast > armedLevel * 1.6f && fast > 2.0e-4f && ! quietNow)
        {
            onset = true;
            sinceOnset = 0;
            armed = false;
            peakFast = fast;
        }
        peakFast = juce::jmax(peakFast, fast);
        if (! armed && (quietNow || ratio < 1.25f || fast < peakFast * .4f))
        {
            armed = true;
            armedLevel = fast;
        }
        if (armed)
            armedLevel = juce::jmin(armedLevel, fast);

        if (onset)
        {
            if (inEvent)
                closeEvent(writing);
            inEvent = true;
            eventFrom = writing;
            eventPeak = 0;
            eventEnergy = 0;
            eventStrength = fast / juce::jmax(1.0e-6f, slow);
        }
        if (inEvent)
        {
            eventPeak = juce::jmax(eventPeak, power);
            eventEnergy += power * power;
            // An event ends at the next onset, at silence, or at its own length bound.
            const auto longest = static_cast<int>(sampleRate * 1.2);
            if ((quietNow && writing - eventFrom > static_cast<int>(sampleRate * .05))
                || writing - eventFrom >= longest)
                closeEvent(writing), inEvent = false;
        }

        ++writing;

        // The phrase boundary: commit the staging buffer as the bank.
        if (writing >= juce::jmax(1, phraseSamples))
        {
            if (inEvent)
                closeEvent(writing), inEvent = false;
            const auto was = bank;
            commit(juce::jmax(1, phraseSamples));
            writing = 0;
            stagedCount = 0;
            // What the caller needs to know is whether the BANK CHANGED, which is not the same question as
            // whether it has events. It used to return `eventCount > 0`, which is true again on the next
            // boundary after an unchanged bank and would have the card re-plan material it had already planned.
            return bank != was;
        }
        return false;
    }

    // One sample of continuous analysis: the descriptor grid, the decimated signal, and a pitch frame every
    // capturePitchHop samples. Bounded work, no allocation, no search over the phrase.

private:
    struct Band { float a1 = 0, a2 = 0, b0 = 1, z1 = 0, z2 = 0; };
    std::array<Band, captureBands> analysis {};

    void tuneBands()
    {
        for (int b = 0; b < captureBands; ++b)
        {
            const auto hz = 90.0 * std::pow(11000.0 / 90.0, static_cast<double>(b) / (captureBands - 1));
            const auto w = 2.0 * juce::MathConstants<double>::pi * hz / sampleRate;
            const auto alpha = std::sin(w) / (2.0 * 2.0);
            const auto a0 = 1.0 + alpha;
            auto& band = analysis[static_cast<size_t>(b)];
            band.b0 = static_cast<float>(alpha / a0);
            band.a1 = static_cast<float>(-2.0 * std::cos(w) / a0);
            band.a2 = static_cast<float>((1.0 - alpha) / a0);
        }
    }

    void measureInto(float x)
    {
        const auto bin = static_cast<size_t>(juce::jlimit(0, gridCount - 1, writing / captureGridHop));
        if (writing % captureGridHop == 0)
            grid[bin] = {};
        auto& cell = grid[bin];
        cell.peak = juce::jmax(cell.peak, std::abs(x));
        cell.power += x * x;
        for (int b = 0; b < captureBands; ++b)
        {
            auto& band = analysis[static_cast<size_t>(b)];
            const auto y = band.b0 * (x - band.z2);
            band.z2 = band.z1;
            band.z1 = y - band.a1 * band.z1 - band.a2 * band.z2;
            cell.band[static_cast<size_t>(b)] += y * y;
        }

        // An 8-tap boxcar decimator: its first null sits at sampleRate / captureDecimate, which is enough
        // anti-aliasing for a tracker that only looks between 68 and 1200 Hz.
        decimateSum += x;
        if (++decimateCount >= captureDecimate)
        {
            if (thinWritten < static_cast<int>(thin.size()))
                thin[static_cast<size_t>(thinWritten++)] = decimateSum / static_cast<float>(captureDecimate);
            decimateCount = 0;
            decimateSum = 0;
        }
        if (writing % capturePitchHop == 0 && thinWritten >= capturePitchWindow)
            pitchFrame();
    }

    // One normalised-autocorrelation frame over the most recent capturePitchWindow decimated samples, attributed
    // to the CENTRE of that window.

    void pitchFrame()
    {
        const auto start = thinWritten - capturePitchWindow;
        auto zero = 1.0e-12f;
        for (int i = 0; i < capturePitchWindow; ++i)
        {
            const auto v = thin[static_cast<size_t>(start + i)];
            zero += v * v;
        }
        std::array<float, captureLongestLag + 2> score {};
        auto best = 0.0f;
        auto bestLag = 0;
        for (int lag = captureShortestLag; lag <= captureLongestLag; ++lag)
        {
            auto sum = 0.0f, energy = 1.0e-12f;
            for (int i = 0; i + lag < capturePitchWindow; ++i)
            {
                const auto a = thin[static_cast<size_t>(start + i)];
                const auto b = thin[static_cast<size_t>(start + i + lag)];
                sum += a * b;
                energy += b * b;
            }
            const auto value = sum / std::sqrt(zero * energy);
            score[static_cast<size_t>(lag)] = value;
            if (value > best)
            {
                best = value;
                bestLag = lag;
            }
        }
        // The octave guard. Normalised autocorrelation peaks almost as high at twice the true period as at the
        // period itself, so taking the argmax reports a note an octave low on some frames and not others: a
        // STEADY 220 Hz tone came back with a 730-cent contour, which would then be transferred onto other
        // events as if the source had really moved. Prefer the shortest lag that is both a local maximum and
        // within a tenth of the best -- the fundamental, not one of its subharmonics.
        auto chosen = bestLag;
        for (int lag = captureShortestLag + 1; lag < bestLag; ++lag)
            if (score[static_cast<size_t>(lag)] >= best * .9f
                && score[static_cast<size_t>(lag)] > score[static_cast<size_t>(lag - 1)]
                && score[static_cast<size_t>(lag)] >= score[static_cast<size_t>(lag + 1)])
            {
                chosen = lag;
                break;
            }

        // Sub-lag interpolation. At sampleRate / 8 one whole lag step is 46 cents at 440 Hz and 170 cents at
        // 1200 Hz, so an integer lag is useless for a card whose whole business is transferring pitch contours:
        // the fixture's two 440 Hz spans both read 428.57 Hz, a 45-cent error, and the riser's 400-cent rise
        // measured 435. Fitting a parabola through the chosen lag and its neighbours brings that down to a few
        // cents without another pass over the audio.
        auto refined = static_cast<float>(chosen);
        if (chosen > captureShortestLag && chosen < captureLongestLag)
        {
            const auto below = score[static_cast<size_t>(chosen - 1)];
            const auto here = score[static_cast<size_t>(chosen)];
            const auto above = score[static_cast<size_t>(chosen + 1)];
            if (const auto curve = below - 2.0f * here + above; std::abs(curve) > 1.0e-9f)
                refined += juce::jlimit(-.5f, .5f, .5f * (below - above) / curve);
        }

        const auto centre = writing - capturePitchWindow * captureDecimate / 2;
        const auto frame = static_cast<size_t>(juce::jlimit(0, trackCount - 1, centre / capturePitchHop));
        if (chosen > 0 && best > .3f)
        {
            trackHz[frame] = static_cast<float>(sampleRate / captureDecimate / refined);
            trackSure[frame] = juce::jlimit(0.0f, 1.0f, (best - .3f) / .5f);
        }
        else
        {
            trackHz[frame] = 0;
            trackSure[frame] = 0;
        }
    }

    void closeEvent(int at)
    {
        if (stagedCount >= captureEvents)
            return;
        if (eventPeak <= 2.0e-3f)
            return;      // never commit silence just to populate the bank

        // Trim trailing silence off the span. The quiet test is a peak follower with a 30 ms release, so it takes
        // about 140 ms to fall from a loud note to its absolute floor, and an event that simply stops carries all
        // of that silence into its span. Measured: the fixture's 340 ms tone came back 501 ms long, and the last
        // six points of its pitch curve had no pitch in them to find -- which then throttled every transfer that
        // read its confidence. The grid already holds an amplitude peak per 64 samples, so the real end can be
        // found exactly instead of waiting on an envelope.
        auto length = at - eventFrom;
        const auto firstBin = juce::jlimit(0, gridCount - 1, eventFrom / captureGridHop);
        auto lastBin = juce::jlimit(firstBin, gridCount - 1, (eventFrom + length - 1) / captureGridHop);
        auto loudest = 1.0e-6f;
        for (int g = firstBin; g <= lastBin; ++g)
            loudest = juce::jmax(loudest, grid[static_cast<size_t>(g)].peak);

        // Walk FORWARD and end the span at the first real gap, rather than trimming backwards from the end. The
        // span's end is set by the next onset, so its final bin already holds that next event's attack and a
        // backward walk stops on the first bin it looks at -- measured, the fixture's 340 ms tone kept all 140 ms
        // of the silence that followed it, because the silence was in the MIDDLE of the span and the last bin was
        // loud. An event's span is its own sound: it ends when that sound stops for long enough to be a gap.
        const auto gapBins = juce::jmax(4, static_cast<int>(sampleRate * .03) / captureGridHop);
        // A gap is where the sound has reached the floor, so the test is relative AND absolute: a percussive hit
        // that decays 40 dB in 20 ms is a short event, not a long one with a gap in it.
        const auto floorAt = juce::jmax(loudest * .01f, 2.0e-4f);
        auto quiet = 0;
        auto ends = lastBin;
        for (int g = firstBin; g <= lastBin; ++g)
        {
            if (grid[static_cast<size_t>(g)].peak < floorAt)
            {
                if (++quiet >= gapBins)
                {
                    ends = g - quiet;
                    break;
                }
            }
            else
                quiet = 0;
        }
        // And if it ran to the end of the span with a short quiet tail, drop that too.
        if (ends == lastBin)
            while (ends > firstBin && grid[static_cast<size_t>(ends)].peak < floorAt)
                --ends;
        lastBin = juce::jlimit(firstBin, lastBin, ends);
        length = juce::jlimit(1, length, (lastBin + 1) * captureGridHop - eventFrom);

        // 12 ms, not 30: a trimmed percussive hit is genuinely this short, and the fixture's noise burst (which
        // decays by 40 dB in 20 ms) was being measured correctly and then thrown away for being brief.
        if (length < static_cast<int>(sampleRate * .012))
            return;
        auto& event = staged[static_cast<size_t>(stagedCount++)];
        event = {};
        event.full = { eventFrom, length };
        event.onsetSamples = static_cast<float>(eventFrom);
        event.peak = eventPeak;
        event.onsetStrength = eventStrength;
        event.levelDb = juce::Decibels::gainToDecibels(
            std::sqrt(eventEnergy / static_cast<float>(juce::jmax(1, length))));
        event.valid = true;
    }

    // Promotes the staging phrase to the live bank. This is the only place a bank identity changes, and the
    // recipes that referred to the previous one go with it: a recipe is never silently re-pointed at different
    // audio.

    void describe(CapturedEvent& event)
    {
        const auto from = event.full.from, length = event.full.length;
        // Attack: up to 40 ms, or a fifth of the event, whichever is shorter.
        const auto attack = juce::jmin(static_cast<int>(sampleRate * .04), juce::jmax(1, length / 5));
        // Tail: the last third, where a decay usually lives.
        const auto tail = juce::jmax(1, length / 3);
        event.attack = { from, attack };
        event.body = { from + attack, juce::jmax(1, length - attack - tail / 2) };
        event.tail = { from + length - tail, tail };

        // Level curve, peak, loudness and band profile, all read out of the capture grid. None of this
        // re-reads the phrase: the measurements were taken as the audio went past.
        const auto firstBin = juce::jlimit(0, gridCount - 1, from / captureGridHop);
        const auto lastBin = juce::jlimit(firstBin, gridCount - 1, (from + length - 1) / captureGridHop);
        auto peak = 1.0e-6f, power = 0.0f;
        std::array<float, captureBands> bandSum {};
        for (int g = firstBin; g <= lastBin; ++g)
        {
            const auto& cell = grid[static_cast<size_t>(g)];
            peak = juce::jmax(peak, cell.peak);
            power += cell.power;
            for (int b = 0; b < captureBands; ++b)
                bandSum[static_cast<size_t>(b)] += cell.band[static_cast<size_t>(b)];
        }
        const auto counted = static_cast<float>(juce::jmax(1, (lastBin - firstBin + 1) * captureGridHop));
        event.peak = peak;
        event.levelDb = juce::Decibels::gainToDecibels(std::sqrt(power / counted));
        for (int k = 0; k < captureCurve; ++k)
        {
            const auto a = from + static_cast<int>(static_cast<double>(k) * length / captureCurve);
            const auto b = from + static_cast<int>(static_cast<double>(k + 1) * length / captureCurve);
            const auto one = juce::jlimit(0, gridCount - 1, a / captureGridHop);
            const auto two = juce::jlimit(one, gridCount - 1, juce::jmax(a, b - 1) / captureGridHop);
            auto slice = 0.0f;
            for (int g = one; g <= two; ++g)
                slice += grid[static_cast<size_t>(g)].power;
            const auto rms = std::sqrt(slice / static_cast<float>(juce::jmax(1, (two - one + 1) * captureGridHop)));
            event.relativeLevel[static_cast<size_t>(k)] = juce::jlimit(0.0f, 1.0f, rms / peak);
        }
        for (int b = 0; b < captureBands; ++b)
            event.shape[static_cast<size_t>(b)] = std::sqrt(bandSum[static_cast<size_t>(b)] / counted);

        auto shapeSum = 1.0e-9f, weighted = 0.0f, logSum = 0.0f;
        for (int b = 0; b < captureBands; ++b)
        {
            shapeSum += event.shape[static_cast<size_t>(b)];
            weighted += event.shape[static_cast<size_t>(b)] * static_cast<float>(b);
            logSum += std::log(event.shape[static_cast<size_t>(b)] + 1.0e-9f);
        }
        event.centroid = weighted / shapeSum;
        // Spectral flatness: the geometric mean over the arithmetic one. Near 1 for noise, near 0 for a tone.
        event.flatness = juce::jlimit(0.0f, 1.0f,
                                      std::exp(logSum / static_cast<float>(captureBands))
                                          / (shapeSum / static_cast<float>(captureBands)));

        measurePitch(event);
    }

    // The event's pitch curve, read out of the track the capture tracker has already filled in. Frames whose
    // periodicity was not worth the name carry zero confidence, and nothing downstream will transfer them.

    void measurePitch(CapturedEvent& event)
    {
        const auto firstFrame = juce::jlimit(0, trackCount - 1, event.full.from / capturePitchHop);
        const auto lastFrame = juce::jlimit(firstFrame, trackCount - 1,
                                           (event.full.from + event.full.length - 1) / capturePitchHop);
        // The tracker's window is 85 ms wide, so a frame within half of that of an event's edge has seen across
        // it -- part of the silence before, or of the next event. Those frames reported pitches hundreds of cents
        // away from the note actually sounding, and a STEADY 220 Hz tone came back with a 700-cent contour that
        // inheritance would then transfer to other events as real movement. Where the span is long enough to
        // spare them, the edge frames are left out.
        // Half the window, in frames, is how far the contamination reaches -- measured: trimming a single frame
        // left the last point of the steady 220 Hz event reading +715 cents, which is exactly the 330 Hz event
        // that starts where this one ends.
        constexpr auto reach = capturePitchWindow * captureDecimate / 2 / capturePitchHop;
        const auto span = lastFrame - firstFrame + 1;
        const auto trim = juce::jmin(span / 4, reach);
        const auto usableFrom = firstFrame + trim;
        const auto usableTo = lastFrame - trim;
        const auto frames = usableTo - usableFrom + 1;

        std::array<float, captureCurve> hz {}, sure {};
        for (int k = 0; k < captureCurve; ++k)
        {
            // Spread the curve's points over the event's frames. A short event covers few frames and several
            // points land on the same one, which is honest: a 30 ms event has one pitch, not thirty-two.
            const auto frame = static_cast<size_t>(
                juce::jlimit(usableFrom, usableTo,
                             usableFrom + static_cast<int>((static_cast<double>(k) + .5) * frames / captureCurve)));
            hz[static_cast<size_t>(k)] = trackHz[frame];
            sure[static_cast<size_t>(k)] = trackSure[frame];
        }

        // The median of the frames that found something is the anchor; everything else is relative to it.
        std::array<float, captureCurve> found {};
        auto count = 0;
        for (int k = 0; k < captureCurve; ++k)
            if (sure[static_cast<size_t>(k)] > .15f && hz[static_cast<size_t>(k)] > 0)
                found[static_cast<size_t>(count++)] = hz[static_cast<size_t>(k)];
        if (count < captureCurve / 4)
        {
            event.tonalConfidence = 0;
            event.anchorHz = 0;
            return;
        }
        std::sort(found.begin(), found.begin() + count);
        event.anchorHz = found[static_cast<size_t>(count / 2)];
        auto total = 0.0f;
        for (int k = 0; k < captureCurve; ++k)
        {
            const auto s = sure[static_cast<size_t>(k)];
            event.pitchSure[static_cast<size_t>(k)] = s;
            event.relativeCents[static_cast<size_t>(k)] = s > .15f && hz[static_cast<size_t>(k)] > 0
                ? juce::jlimit(-captureMaxCents, captureMaxCents,
                               1200.0f * std::log2(hz[static_cast<size_t>(k)] / event.anchorHz))
                : 0.0f;
            total += s;
        }
        event.tonalConfidence = total / static_cast<float>(captureCurve);
    }

    // Promotes the staging phrase to the bank. This is the only place the bank's identity changes: a span that
    // something is already reading is never re-pointed at different audio.
    void commit(int phrase)
    {
        const auto length = juce::jmin(capacity, phrase);
        // A phrase with nothing in it is not a bank, and this is where the last of Molting's clicks was.
        // The old version replaced the bank's AUDIO on every boundary whatever the phrase held, but only
        // changed the bank's IDENTITY when the phrase had events -- so a silent bar swapped a buffer of silence
        // in under every voice and fragment still reading the old one, and reported no change, so nothing was
        // told to fade. It measured as a step of 37x the local slope at -9.8 dB on the exact sample of the
        // boundary, and no amount of fading inside the cards could reach it. A bank is its audio, its events
        // and its identity together: all three change, or none of them do.
        auto keeping = 0;
        for (int i = 0; i < stagedCount; ++i)
        {
            const auto& event = staged[static_cast<size_t>(i)];
            if (event.valid && event.full.to() <= length)
                ++keeping;
        }
        if (keeping == 0)
            return;
        heldSamples = length;
        for (size_t c = 0; c < 2; ++c)
            std::copy(staging[c].begin(), staging[c].begin() + static_cast<ptrdiff_t>(heldSamples) + 1,
                      pcm[c].begin());
        eventCount = 0;
        for (int i = 0; i < stagedCount && eventCount < captureEvents; ++i)
        {
            auto event = staged[static_cast<size_t>(i)];
            if (! event.valid || event.full.to() > heldSamples)
                continue;
            event.id = nextEventId++;
            describe(event);
            events[static_cast<size_t>(eventCount++)] = event;
        }
        if (eventCount > 0)
            bank = nextEventId++;
    }

    double sampleRate = 48000;
    int capacity = 0, heldSamples = 0, writing = 0;
    std::array<std::vector<float>, 2> pcm {}, staging {};
    std::array<CapturedEvent, captureEvents> events {}, staged {};
    int eventCount = 0, stagedCount = 0;
    int64_t bank = 0, nextEventId = 1;

    struct GridBin
    {
        float peak = 0, power = 0;
        std::array<float, captureBands> band {};
    };
    std::vector<GridBin> grid {};
    std::vector<float> thin {}, trackHz {}, trackSure {};
    int gridCount = 0, trackCount = 0, thinWritten = 0;
    int decimateCount = 0;
    float decimateSum = 0;

    float fast = 0, slow = 0, fastPole = .004f, slowPole = .00017f, peakFast = 0, armedLevel = 0;
    int sinceOnset = 0, eventFrom = 0;
    float eventPeak = 0, eventEnergy = 0, eventStrength = 0;
    bool armed = true, inEvent = false, quietNow = true, frozen = false;
};
}   // namespace rack
