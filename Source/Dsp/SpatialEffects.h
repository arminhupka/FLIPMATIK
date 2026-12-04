#pragma once

#include "Effects.h"

#include <vector>

namespace rack
{
constexpr auto twoPi = juce::MathConstants<double>::twoPi;

struct BiquadCoefficients
{
    static BiquadCoefficients pass(double k, double q, bool highPass = false)
    {
        const auto kSquared = k * k;
        const auto norm = 1.0 / (1.0 + k / q + kSquared);
        const auto b0 = (highPass ? 1.0 : kSquared) * norm;
        return { b0, (highPass ? -2.0 : 2.0) * b0, b0,
                 2.0 * (kSquared - 1.0) * norm, (1.0 - k / q + kSquared) * norm };
    }

    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
};

struct Biquad
{
    double process(double input, const BiquadCoefficients& c)
    {
        const auto output = input * c.b0 + first;
        first = input * c.b1 + second - output * c.a1;
        second = input * c.b2 - output * c.a2;
        return output;
    }

    double first = 0, second = 0;
};

inline float softDrive(float sample, float gain)
{
    return std::tanh(sample * gain) / std::sqrt(gain);
}

inline void mixFrames(std::array<float, 2>& frame, const std::array<float, 2>& effect, int channels, float mix)
{
    for (int i = 0; i < channels; ++i)
    {
        const auto channel = static_cast<size_t>(i);
        frame[channel] = std::lerp(frame[channel], effect[channel], mix);
    }
}

struct ResamplerControls
{
    float rate, drive, jitter;
    bool preFilter, postFilter, rateRouted;
    float bits = 24;    // depth each held sample is rounded to; 24 leaves it untouched
    int machine = 0;    // index into ResamplerMachine::profiles; 0 is Custom
    float starve = 0;   // -1..1: positive crumbles the quiet tail of each note, negative the loud hits
    float skew = 0;     // 0..1: the right channel samples faster than the left
    float stutter = 0;  // 0..1: how often the output catches on a short loop
};

// Classic samplers. Choosing one sets the Rate, Bits and Pre Filter knobs to its specs (see RackProcessor); while it
// stays chosen the converter also keeps its own character: mu-law companding and, for the phone, a narrow band.
struct ResamplerMachine
{
    const char* name;
    float rate, bits;
    bool preFilter, muLaw, phoneBand;

    static const std::array<ResamplerMachine, 6>& profiles()
    {
        static constexpr std::array<ResamplerMachine, 6> all {{
            { "Custom", 0, 0, false, false, false },
            { "SP-1200", 26040, 12, false, false, false },
            { "Emulator II", 27778, 8, true, true, false },
            { "Fairlight", 30200, 8, false, false, false },
            { "S900", 40000, 12, true, false, false },
            { "Phone", 8000, 8, true, true, true }
        }};
        return all;
    }

    static const ResamplerMachine& of(int index)
    {
        return profiles()[static_cast<size_t>(juce::jlimit(0, static_cast<int>(profiles().size()) - 1, index))];
    }
};

class Resampler
{
public:
    void prepare(double sampleRate, ResamplerControls controls)
    {
        rate = sampleRate;
        channels = {};
        clocks = {};
        random.setSeed(juce::Random::getSystemRandom().nextInt64());
        initial = true;
        filterRate = legacyRate = -1;
        routed = controls.rateRouted;
        envelope = 0;
        attack = static_cast<float>(1.0 - std::exp(-1.0 / (rate * .004)));
        release = static_cast<float>(1.0 - std::exp(-1.0 / (rate * .18)));
        const auto corner = [this](double hertz) { return std::tan(juce::MathConstants<double>::pi * hertz / rate); };
        phoneLow = BiquadCoefficients::pass(corner(300), .7071, true);
        phoneHigh = BiquadCoefficients::pass(corner(3400), .7071);
        history.assign(static_cast<size_t>(std::ceil(rate * historySeconds)) + 1, {});
        written = 0;
        loop = {};
        initialise(drive, rate, driveGain(controls.drive));
        initialise(preWet, rate, static_cast<float>(controls.preFilter));
        initialise(postWet, rate, static_cast<float>(controls.postFilter));
        initialise(jitter, rate, controls.jitter);
        initialise(depth, rate, controls.bits);
        initialise(starve, rate, controls.starve, .05);
        initialise(skew, rate, controls.skew, .05);
        initialise(stutter, rate, controls.stutter);
        const auto& machine = ResamplerMachine::of(controls.machine);
        initialise(muLaw, rate, static_cast<float>(machine.muLaw), .02);
        initialise(phone, rate, static_cast<float>(machine.phoneBand), .02);
        initialise(movingFilter, rate, static_cast<float>(routed), .006);
        setTargets(controls);
    }

    void setTargets(ResamplerControls controls)
    {
        const auto target = std::min(rate, static_cast<double>(controls.rate));
        tickStep = target / rate;
        drive.setTargetValue(driveGain(controls.drive));
        jitter.setTargetValue(controls.jitter);
        depth.setTargetValue(controls.bits);
        starve.setTargetValue(controls.starve);
        skew.setTargetValue(controls.skew);
        stutter.setTargetValue(controls.stutter);
        const auto& machine = ResamplerMachine::of(controls.machine);
        muLaw.setTargetValue(static_cast<float>(machine.muLaw));
        phone.setTargetValue(static_cast<float>(machine.phoneBand));
        preWet.setTargetValue(static_cast<float>(controls.preFilter));
        postWet.setTargetValue(static_cast<float>(controls.postFilter));
        if (routed != controls.rateRouted)
        {
            for (auto& channel : channels)
            {
                if (controls.rateRouted)
                    channel.preMoving = channel.postMoving = {};
                else
                    channel.pre = channel.post = {};
            }
            routed = controls.rateRouted;
        }
        movingFilter.setTargetValue(static_cast<float>(routed));
        const auto updateLegacy = (!routed || legacyRate < 0) && target != legacyRate;
        const auto updateMoving = (routed || movingFilter.getCurrentValue() != 0) && target != filterRate;
        if (!(updateLegacy || updateMoving))
            return;

        const auto warped = std::tan(twoPi * .5 * std::min(target * .5 / rate, .48));
        // Each pair is the measured, fitted pole frequency ratio and Q.
        constexpr std::array ratios { .3000, .3424, .5374, .7168, .8948, 1.1107 };
        constexpr std::array qs { .4713, 1.0595, 2.0954, 2.9386, 3.5302, 3.7063 };
        for (size_t i = 0; i < ratios.size(); ++i)
        {
            const auto pole = ratios[i] * warped;
            if (updateLegacy)
                filter[i] = BiquadCoefficients::pass(pole, qs[i]);
            if (updateMoving)
                variable[i] = IntegratorCoefficients::make(pole, qs[i]);
        }
        if (updateLegacy)
            legacyRate = target;
        if (updateMoving)
            filterRate = target;
    }

    void process(std::array<float, 2>& frame, int numChannels, float wet, float motion = 0)
    {
        const auto amount = jitter.getNextValue();
        const auto multiplier = drive.getNextValue();
        const auto pre = preWet.getNextValue();
        const auto post = postWet.getNextValue();
        const auto moving = movingFilter.getNextValue();
        const auto law = muLaw.getNextValue();
        const auto band = phone.getNextValue();
        const auto spread = skew.getNextValue();
        const auto catching = stutter.getNextValue();

        // Starve follows the input's level: positive starves the quiet tail of every note, negative the loud hits,
        // dropping the rate by up to six octaves and the depth by up to ten bits.
        const auto hunger = starve.getNextValue();
        auto peak = std::abs(frame[0]);
        if (numChannels > 1)
            peak = std::max(peak, std::abs(frame[1]));
        envelope += (peak > envelope ? attack : release) * (peak - envelope);
        auto starved = 0.0f;
        if (hunger != 0)
        {
            const auto loudness = juce::jlimit(0.0f, 1.0f, (juce::Decibels::gainToDecibels(envelope, -60.0f) + 60.0f) / 60.0f);
            starved = hunger > 0 ? hunger * (1.0f - loudness) : -hunger * loudness;
        }
        const auto bits = std::max(2.0f, depth.getNextValue() - 10.0f * starved);
        // Rounding to fewer bits: grit on loud parts, gated buzz on quiet ones, like an early sampler.
        const auto levels = bits < 24.0f ? std::exp2(bits - 1.0f) : 0.0f;
        const auto step = tickStep * (1.0 + motion) * (starved > 0 ? std::exp2(-6.0 * starved) : 1.0);

        // Each channel keeps its own sample clock; with no Skew the right one just follows the left.
        std::array<bool, 2> update {};
        for (size_t i = 0; i < 2; ++i)
        {
            auto& clock = clocks[i];
            if (i == 1 && spread == 0)
            {
                clock = clocks[0];
                update[1] = update[0];
                break;
            }
            update[i] = initial || clock.position >= clock.next;
            if (update[i])
            {
                if (!initial)
                    clock.position -= clock.next;
                clock.next = amount > 0 ? 1.0 + amount * .3 * (2 * random.nextFloat() - 1) : 1.0;
            }
            const auto lean = i == 0 ? 1.0 - .04 * spread : 1.0 + .04 * spread;
            clock.position += std::min(1.0, step * lean);
        }
        initial = false;

        std::array<float, 2> effect {};
        for (int i = 0; i < numChannels; ++i)
        {
            const auto index = static_cast<size_t>(i);
            auto& channel = channels[index];
            const auto driven = multiplier > 1 ? softDrive(frame[index], multiplier) : frame[index];
            const auto bandLimited = processFilter(channel.pre, channel.preMoving, driven, moving);
            if (update[index])
                channel.held = quantise(std::lerp(driven, bandLimited, pre), levels, law);
            const auto reconstructed = processFilter(channel.post, channel.postMoving, channel.held, moving);
            auto out = std::lerp(channel.held, reconstructed, post);
            if (band > 0)
            {
                const auto narrow = channel.phoneHigh.process(channel.phoneLow.process(out, phoneLow), phoneHigh);
                out = std::lerp(out, static_cast<float>(narrow), band);
            }
            else
                channel.phoneLow = channel.phoneHigh = {};
            effect[index] = out;
        }

        stutterFrame(effect, catching);
        for (int i = 0; i < numChannels; ++i)
        {
            const auto index = static_cast<size_t>(i);
            frame[index] = std::lerp(frame[index], effect[index], wet);
        }
    }

private:
    using FilterState = std::array<Biquad, 6>;
    struct IntegratorCoefficients
    {
        static IntegratorCoefficients make(double frequency, double q)
        {
            const auto a = 1.0 / (1.0 + frequency * (frequency + 1.0 / q));
            return { a, frequency * a, frequency * frequency * a };
        }
        double a = 1, b = 0, c = 0;
    };
    struct Integrator
    {
        double process(double sample, const IntegratorCoefficients& coefficients)
        {
            const auto difference = sample - second;
            const auto band = coefficients.a * first + coefficients.b * difference;
            const auto low = second + coefficients.b * first + coefficients.c * difference;
            first = 2 * band - first;
            second = 2 * low - second;
            return low;
        }
        double first = 0, second = 0;
    };
    using IntegratorState = std::array<Integrator, 6>;
    struct Channel { FilterState pre, post; IntegratorState preMoving, postMoving; Biquad phoneLow, phoneHigh; float held = 0; };
    struct Clock { double position = 0, next = 1; };
    struct Loop { size_t start = 0, length = 1, position = 0; int remaining = 0, elapsed = 0; };

    static float driveGain(float decibels) { return juce::Decibels::decibelsToGain(decibels); }

    // Rounds to the given number of levels, straight (linear) or along a mu-law curve, which keeps quiet passages
    // finely stepped and puts the coarse steps on loud ones, as the Emulator II and the phone network did.
    static float quantise(float sample, float levels, float law)
    {
        if (levels <= 0)
            return sample;
        const auto linear = std::round(sample * levels) / levels;
        if (law <= 0)
            return linear;
        constexpr auto mu = 255.0f;
        const auto range = std::log1p(mu);
        const auto compressed = std::copysign(std::log1p(mu * std::abs(sample)) / range, sample);
        const auto stepped = std::round(compressed * levels) / levels;
        const auto expanded = std::copysign(std::expm1(std::abs(stepped) * range) / mu, stepped);
        return std::lerp(linear, expanded, law);
    }

    // Stutter: now and then the output catches on its last 20-90 ms and repeats it two to six times, like a sampler
    // or CD player skipping. Recent output is kept in a short history, which stays frozen while a loop plays.
    void stutterFrame(std::array<float, 2>& effect, float amount)
    {
        if (history.empty())
            return;
        const auto size = history.size();
        if (loop.remaining <= 0)
        {
            history[written] = effect;
            written = (written + 1) % size;
            const auto chance = static_cast<float>(amount * amount * 5.0 / rate);
            if (amount > 0 && random.nextFloat() < chance)
            {
                const auto seconds = .02 + .07 * random.nextDouble();
                loop.length = std::clamp(static_cast<size_t>(seconds * rate), size_t { 1 }, size - 1);
                loop.start = (written + size - loop.length) % size;
                loop.position = 0;
                loop.remaining = static_cast<int>(loop.length) * (2 + random.nextInt(5));
                loop.elapsed = 0;
            }
            return;
        }
        constexpr auto fade = 64.0f;
        const auto& repeated = history[(loop.start + loop.position) % size];
        const auto blend = std::min({ 1.0f, static_cast<float>(loop.elapsed) / fade,
                                      static_cast<float>(loop.remaining) / fade });
        for (size_t i = 0; i < effect.size(); ++i)
            effect[i] = std::lerp(effect[i], repeated[i], blend);
        loop.position = (loop.position + 1) % loop.length;
        ++loop.elapsed;
        --loop.remaining;
    }

    float processFilter(FilterState& state, IntegratorState& movingState, float sample, float moving) const
    {
        auto current = static_cast<double>(sample);
        if (moving < 1)
            for (size_t i = 0; i < state.size(); ++i)
                current = state[i].process(current, filter[i]);
        if (moving == 0)
            return static_cast<float>(current);

        auto modulated = static_cast<double>(sample);
        for (size_t i = 0; i < movingState.size(); ++i)
            modulated = movingState[i].process(modulated, variable[i]);
        return std::lerp(static_cast<float>(current), static_cast<float>(modulated), moving);
    }

    static constexpr double historySeconds = .1;
    std::array<Channel, 2> channels;
    std::array<Clock, 2> clocks;
    std::array<BiquadCoefficients, 6> filter;
    std::array<IntegratorCoefficients, 6> variable;
    BiquadCoefficients phoneLow, phoneHigh;
    std::vector<std::array<float, 2>> history;
    size_t written = 0;
    Loop loop;
    juce::SmoothedValue<float> drive, jitter, depth, starve, skew, stutter, muLaw, phone, preWet, postWet, movingFilter;
    juce::Random random;
    double rate = 48000, tickStep = 1, filterRate = -1, legacyRate = -1;
    float envelope = 0, attack = 1, release = 1;
    bool initial = true, routed = false;
};

class DelayLine
{
public:
    void prepare(double rate, double maxSeconds)
    {
        capacity = static_cast<int>(std::ceil(rate * maxSeconds)) + 3;
        index = 0;
        for (auto& channel : lines)
            channel.assign(static_cast<size_t>(capacity), 0.0f);
    }

    float read(size_t channel, float samples) const
    {
        const auto delay = juce::jlimit(1.0f, static_cast<float>(capacity - 2), samples);
        const auto whole = static_cast<int>(delay);
        const auto recent = index >= whole ? index - whole : index - whole + capacity;
        const auto earlier = recent > 0 ? recent - 1 : capacity - 1;
        const auto& line = lines[channel];
        return std::lerp(line[static_cast<size_t>(recent)], line[static_cast<size_t>(earlier)],
                         delay - static_cast<float>(whole));
    }

    void write(size_t channel, float sample) { lines[channel][static_cast<size_t>(index)] = sample; }
    void advance() { if (++index == capacity) index = 0; }

private:
    std::array<std::vector<float>, 2> lines;
    int capacity = 0, index = 0;
};

struct ChorusControls
{
    float depth, rate, saturation, analog, width, mix;
    bool sine, stereo;
};

class Chorus
{
public:
    void prepare(double rate, ChorusControls controls)
    {
        sampleRate = rate;
        phase = 0;
        analogPhase = 0;
        line.prepare(rate, .035);
        filtered = {};
        lowpass = static_cast<float>(1.0 - std::exp(-twoPi * 5300.0 / rate));
        initialise(depth, rate, controls.depth);
        initialise(lfoRate, rate, controls.rate);
        initialise(saturation, rate, controls.saturation);
        initialise(analog, rate, controls.analog);
        initialise(width, rate, controls.width);
        initialise(mix, rate, controls.mix);
        initialise(sine, rate, static_cast<float>(controls.sine));
        initialise(stereo, rate, static_cast<float>(controls.stereo));
    }

    void setTargets(ChorusControls controls)
    {
        depth.setTargetValue(controls.depth);
        lfoRate.setTargetValue(controls.rate);
        saturation.setTargetValue(controls.saturation);
        analog.setTargetValue(controls.analog);
        width.setTargetValue(controls.width);
        mix.setTargetValue(controls.mix);
        sine.setTargetValue(static_cast<float>(controls.sine));
        stereo.setTargetValue(static_cast<float>(controls.stereo));
    }

    void process(std::array<float, 2>& frame, int channels, float wet)
    {
        const auto amount = depth.getNextValue();
        const auto analogAmount = analog.getNextValue();
        const auto waveform = sine.getNextValue();
        const auto sideMix = width.getNextValue();
        const auto right = stereo.getNextValue();
        const auto saturationLevel = saturation.getNextValue();
        const auto gain = juce::Decibels::decibelsToGain(saturationLevel);
        std::array<float, 2> chorus {};
        const auto waveformAt = [waveform](double p)
        {
            p -= std::floor(p);
            const auto triangle = 1.0 - std::abs(2 * p - 1.0);
            const auto sinusoid = .5 - .5 * std::cos(twoPi * p);
            // COMPAT (older Apple clang): std::lerp(double, double, float) is valid C++20, but Apple
            // clang 13's libc++ ships only the three same-type lerp overloads and no promoting
            // template, so it rejects the mix as ambiguous. Current Xcode compiles it fine without
            // the cast; widening the blend to double is exact, so this cast is safe on both. There
            // are two of these in this file - drop them if you set a minimum Xcode that has the
            // promoting overload.
            return static_cast<float>(std::lerp(triangle, sinusoid, static_cast<double>(waveform)));
        };
        const auto leftLfo = waveformAt(phase);
        const auto rightLfo = std::lerp(leftLfo, waveformAt(phase + .5), right);
        for (int i = 0; i < channels; ++i)
        {
            const auto channel = static_cast<size_t>(i);
            const auto delay = static_cast<float>(sampleRate * (.00015 + .03 * amount * (i == 0 ? leftLfo : rightLfo)));
            const auto sample = line.read(channel, delay);
            line.write(channel, frame[channel]);
            filtered[channel] += lowpass * (sample - filtered[channel]);
            chorus[channel] = saturationLevel > 0 ? softDrive(filtered[channel], gain) : filtered[channel];
        }
        if (channels == 2)
        {
            const auto mid = .5f * (chorus[0] + chorus[1]);
            const auto side = .5f * (chorus[0] - chorus[1]) * std::lerp(.55f, 1.65f, sideMix);
            chorus = { mid + side, mid - side };
        }
        line.advance();
        mixFrames(frame, chorus, channels, wet * mix.getNextValue());
        phase += lfoRate.getNextValue() * (1 + .035 * analogAmount * std::sin(twoPi * analogPhase)) / sampleRate;
        phase -= std::floor(phase);
        analogPhase += .17 / sampleRate;
        analogPhase -= std::floor(analogPhase);
    }

private:
    DelayLine line;
    std::array<float, 2> filtered {};
    juce::SmoothedValue<float> depth, lfoRate, saturation, analog, width, mix, sine, stereo;
    double sampleRate = 48000, phase = 0, analogPhase = 0;
    float lowpass = 0;
};

struct DelayControls
{
    float warp, milliseconds, feedback, saturation, analog, highpass, lowpass, modRate, modDepth, mix;
    int note, timing;
    bool pingPong, sync, steep, freeze;
    // The right channel's own time and feedback. With the channels linked the processor fills these with the left
    // channel's values, so a linked Delay behaves exactly as it did before the sides were separate.
    float millisecondsRight = 0, feedbackRight = 0;
    int noteRight = 0, timingRight = 0;
};

class Delay
{
public:
    static constexpr float maximumFeedback = .98f;

    // How long one repeat takes on a channel (0 left, 1 right).
    static double repeatSeconds(DelayControls controls, double bpm, size_t channel = 0)
    {
        const auto right = channel == 1;
        const auto note = right ? controls.noteRight : controls.note;
        const auto timing = right ? controls.timingRight : controls.timing;
        const auto milliseconds = right ? controls.millisecondsRight : controls.milliseconds;
        const auto seconds = controls.sync ? 60.0 / bpm * beatsForDivision(note, timing) : milliseconds * .001;
        return std::min(15.9, controls.warp * seconds);
    }

    double currentTempo() const { return tempo; }

    void prepare(double rate, DelayControls controls)
    {
        sampleRate = rate;
        tempo = 120;
        phase = 0;
        frozenDelay = {};
        line.prepare(rate, maximumSeconds);
        filters = {};
        high = low = -1;
        for (size_t c = 0; c < 2; ++c)
        {
            initialise(time[c], rate, delaySamples(controls, c), .035);
            initialise(feedback[c], rate, c == 0 ? controls.feedback : controls.feedbackRight);
        }
        initialise(saturation, rate, juce::Decibels::decibelsToGain(controls.saturation));
        initialise(modulationRate, rate, controls.modRate);
        initialise(modulationDepth, rate, amount(controls));
        initialise(mix, rate, controls.mix);
        initialise(freeze, rate, static_cast<float>(controls.freeze));
        initialise(pingPong, rate, static_cast<float>(controls.pingPong));
        initialise(steep, rate, static_cast<float>(controls.steep));
        beginBlock(controls, nullptr);
    }

    void beginBlock(DelayControls controls, const juce::AudioPlayHead* playHead)
    {
        if (controls.sync && playHead != nullptr)
            if (const auto position = playHead->getPosition())
                if (const auto bpm = position->getBpm(); bpm && std::isfinite(*bpm) && *bpm > 0)
                    tempo = *bpm;
        for (size_t c = 0; c < 2; ++c)
            time[c].setTargetValue(delaySamples(controls, c));
        setRoutedTargets(controls);
        modulationRate.setTargetValue(controls.modRate);
        modulationDepth.setTargetValue(amount(controls));
        freeze.setTargetValue(static_cast<float>(controls.freeze));
        pingPong.setTargetValue(static_cast<float>(controls.pingPong));
        steep.setTargetValue(static_cast<float>(controls.steep));
        if (controls.highpass != high || controls.lowpass != low)
        {
            high = controls.highpass;
            low = controls.lowpass;
            const auto hp = std::tan(twoPi * .5 * std::min(high / sampleRate, .48));
            const auto lp = std::tan(twoPi * .5 * std::min(low / sampleRate, .48));
            highCoefficients = BiquadCoefficients::pass(hp, .7071, true);
            lowCoefficients = BiquadCoefficients::pass(lp, .7071);
            steepCoefficients = { BiquadCoefficients::pass(lp, .541196), BiquadCoefficients::pass(lp, 1.30656) };
        }
    }

    void setRoutedTargets(DelayControls controls)
    {
        feedback[0].setTargetValue(controls.feedback);
        feedback[1].setTargetValue(controls.feedbackRight);
        saturation.setTargetValue(juce::Decibels::decibelsToGain(controls.saturation));
        mix.setTargetValue(controls.mix);
    }

    void process(std::array<float, 2>& frame, int channels, float wet, float motionSeconds = 0)
    {
        // Both sides' smoothers advance every sample, so a mono pass never leaves the right side behind.
        const auto lfo = static_cast<float>(std::sin(twoPi * phase)) * modulationDepth.getNextValue();
        std::array<float, 2> delay {}, loopGain {};
        for (size_t c = 0; c < 2; ++c)
        {
            delay[c] = time[c].getNextValue() + lfo + static_cast<float>(sampleRate) * motionSeconds;
            loopGain[c] = std::min(feedback[c].getNextValue(), maximumFeedback);
        }
        phase += modulationRate.getNextValue() / sampleRate;
        phase -= std::floor(phase);
        const auto hold = freeze.getNextValue();
        for (size_t c = 0; c < 2; ++c)
        {
            if (hold > 0)
            {
                // Fractional interpolation would attenuate the stored loop on each pass.
                if (frozenDelay[c] == 0)
                    frozenDelay[c] = std::max(1.0f, std::round(delay[c]));
                delay[c] = std::lerp(delay[c], frozenDelay[c], hold);
            }
            else
            {
                frozenDelay[c] = 0;
            }
        }
        const auto ping = channels == 2 ? pingPong.getNextValue() : 0.0f;
        const auto slope = steep.getNextValue();
        const auto inputDrive = saturation.getNextValue();
        std::array<float, 2> filtered {}, taps {}, audible {};
        for (int i = 0; i < channels; ++i)
        {
            const auto channel = static_cast<size_t>(i);
            auto& f = filters[channel];
            const auto tap = line.read(channel, delay[channel]);
            taps[channel] = tap;
            const auto cleaned = f.high.process(tap, highCoefficients);
            const auto shallow = f.low.process(cleaned, lowCoefficients);
            const auto steepened = f.steep[1].process(f.steep[0].process(cleaned, steepCoefficients[0]), steepCoefficients[1]);
            // COMPAT (older Apple clang): std::lerp(double, double, float) is valid C++20, but Apple
            // clang 13's libc++ ships only the three same-type lerp overloads and no promoting
            // template, so it rejects the mix as ambiguous. Current Xcode compiles it fine without
            // the cast; widening the blend to double is exact, so this cast is safe on both. There
            // are two of these in this file - drop them if you set a minimum Xcode that has the
            // promoting overload.
            filtered[channel] = static_cast<float>(std::lerp(shallow, steepened, static_cast<double>(slope)));
        }
        for (int i = 0; i < channels; ++i)
        {
            const auto channel = static_cast<size_t>(i);
            const auto other = 1U - channel;
            const auto effect = std::lerp(filtered[channel], filtered[other], ping);
            const auto frozen = std::lerp(taps[channel], taps[other], ping);
            audible[channel] = effect;
            // Drive only new audio so Feedback sets the same decay at every Saturation setting.
            const auto driven = inputDrive > 1 ? std::tanh(frame[channel] * inputDrive) : frame[channel];
            const auto input = driven * (1.0f - hold) * std::lerp(1.0f, .5f, ping);
            const auto recirculated = std::lerp(loopGain[channel] * effect, frozen, hold);
            line.write(channel, juce::jlimit(-2.0f, 2.0f, input + recirculated));
        }
        line.advance();
        mixFrames(frame, audible, channels, wet * mix.getNextValue());
    }

private:
    float delaySamples(DelayControls controls, size_t channel) const
    {
        return static_cast<float>(repeatSeconds(controls, tempo, channel) * sampleRate);
    }

    float amount(DelayControls controls) const
    {
        return static_cast<float>(sampleRate * (.0196f * controls.modDepth * controls.modDepth
                                                + .002f * controls.analog));
    }

    struct Filters { Biquad high, low; std::array<Biquad, 2> steep; };
    static constexpr double maximumSeconds = 16;
    DelayLine line;
    std::array<Filters, 2> filters;
    BiquadCoefficients highCoefficients, lowCoefficients;
    std::array<BiquadCoefficients, 2> steepCoefficients;
    std::array<juce::SmoothedValue<float>, 2> time, feedback;
    juce::SmoothedValue<float> saturation, modulationRate, modulationDepth, mix, freeze, pingPong, steep;
    double sampleRate = 48000, tempo = 120, phase = 0;
    float high = -1, low = -1;
    std::array<float, 2> frozenDelay {};
};
}
