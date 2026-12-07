#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_graphics/juce_graphics.h>

#include "Effects.h"
#include "Granular.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>

namespace rack
{
// Twelve hue bins and thirty-two luminance columns: the whole of what Pigment keeps from a photograph.
inline constexpr int pigmentBands = 12;
inline constexpr int pigmentColumns = 32;

// A photograph reduced to the numbers that drive the sound. This, and not the file it came from, is what a session
// stores, so a session opened on another machine sounds right with nothing to find on disk.
struct PigmentDna
{
    // Hue histogram, bin 0 red and bin 11 magenta, each pixel weighted by its saturation and its luminance, then
    // scaled so the loudest bin is 1. Bin 0 drives the lowest band, bin 11 the highest: long wavelength to short.
    std::array<float, pigmentBands> hue {};
    // Mean luminance of each column of the picture, left to right, 0 to 1.
    std::array<float, pigmentColumns> scan {};
    float brightness = .5f;   // mean luminance
    float saturation = .5f;   // mean saturation
    float contrast = .5f;     // standard deviation of luminance, scaled so .5 is an ordinary photograph
    float edges = 0;          // share of neighbouring pixels whose luminance jumps sharply
    juce::uint32 accent = 0xff9aa3ad;  // the dominant saturated colour, for the card's screen
    bool loaded = false;

    // A thumbnail of the photograph, so the card can show what it is listening to. It is kept here, in the DNA,
    // for the same reason the numbers are: the file can be moved or deleted after a session is saved, and a card
    // that showed a picture it could no longer hear would be lying about where its sound comes from.
    //
    // The longer side is thumbBox and the shorter one keeps the picture's proportions, so nothing is ever squeezed
    // or stretched to fit -- the screen letterboxes whatever shape arrives. The audio thread never reads any of
    // this: PigmentDnaExchange carries only the numbers above.
    static constexpr int thumbBox = 32;
    juce::uint8 thumbWide = 0, thumbHigh = 0;
    std::array<juce::uint8, thumbBox * thumbBox * 3> thumb {};

    // Where pixel (x, y) of the thumbnail starts in `thumb`.
    size_t thumbIndex(int x, int y) const { return (static_cast<size_t>(y) * thumbWide + static_cast<size_t>(x)) * 3; }
    bool hasThumb() const { return thumbWide > 0 && thumbHigh > 0; }

    // A flat, even DNA: what the card holds before a picture is dropped on it. All twelve bands ring equally and
    // the scan sits in the middle, so the card is a plain twelve-band resonant filter until a photograph arrives.
    static PigmentDna neutral()
    {
        PigmentDna dna;
        dna.hue.fill(1.0f);
        dna.scan.fill(.5f);
        return dna;
    }

    // Reads a dropped image. Samples a grid of at most 256 by 256 points rather than every pixel, so a 48 megapixel
    // photograph costs the same as a thumbnail; the grid is regular, so the same picture always gives the same DNA.
    static PigmentDna analyse(const juce::Image& image)
    {
        auto dna = neutral();
        if (! image.isValid() || image.getWidth() < 2 || image.getHeight() < 2)
            return dna;

        const juce::Image::BitmapData pixels(image, juce::Image::BitmapData::readOnly);
        const auto across = juce::jmin(256, image.getWidth());
        const auto down = juce::jmin(256, image.getHeight());
        std::array<double, pigmentBands> weights {};
        std::array<double, pigmentBands> reds {}, greens {}, blues {};
        std::array<double, pigmentColumns> columnSum {};
        std::array<int, pigmentColumns> columnCount {};
        // The thumbnail is averaged out of the same sampling grid, so a forty-megapixel photograph costs no more
        // to shrink than it does to analyse.
        const auto ratio = static_cast<double>(image.getWidth()) / juce::jmax(1, image.getHeight());
        const auto wide = ratio >= 1.0 ? thumbBox : juce::jmax(1, juce::roundToInt(thumbBox * ratio));
        const auto high = ratio >= 1.0 ? juce::jmax(1, juce::roundToInt(thumbBox / ratio)) : thumbBox;
        std::array<double, thumbBox * thumbBox> thumbRed {}, thumbGreen {}, thumbBlue {};
        std::array<int, thumbBox * thumbBox> thumbCount {};
        auto luminanceSum = 0.0, luminanceSquared = 0.0, saturationSum = 0.0;
        auto jumps = 0, comparisons = 0, samples = 0;

        for (int row = 0; row < down; ++row)
        {
            const auto y = image.getHeight() == 1 ? 0 : row * (image.getHeight() - 1) / juce::jmax(1, down - 1);
            auto previous = -1.0f;
            for (int column = 0; column < across; ++column)
            {
                const auto x = image.getWidth() == 1 ? 0 : column * (image.getWidth() - 1) / juce::jmax(1, across - 1);
                const auto colour = pixels.getPixelColour(x, y);
                const auto r = colour.getFloatRed(), g = colour.getFloatGreen(), b = colour.getFloatBlue();
                // Rec. 709 luminance: how bright the colour looks, not the average of its channels.
                const auto luminance = .2126f * r + .7152f * g + .0722f * b;
                const auto saturation = colour.getSaturation();
                ++samples;
                luminanceSum += luminance;
                luminanceSquared += static_cast<double>(luminance) * luminance;
                saturationSum += saturation;

                // A grey pixel has no hue worth trusting, so it is left out of the histogram rather than being
                // counted as red, which is what a bare hue reading would call it.
                const auto weight = static_cast<double>(saturation) * (.25f + .75f * luminance);
                const auto bin = static_cast<size_t>(juce::jlimit(0, pigmentBands - 1,
                                     static_cast<int>(colour.getHue() * pigmentBands)));
                weights[bin] += weight;
                reds[bin] += weight * r;
                greens[bin] += weight * g;
                blues[bin] += weight * b;

                const auto slot = static_cast<size_t>(juce::jlimit(0, pigmentColumns - 1,
                                      column * pigmentColumns / juce::jmax(1, across)));
                columnSum[slot] += luminance;
                ++columnCount[slot];

                const auto cell = static_cast<size_t>(juce::jlimit(0, high - 1, row * high / juce::jmax(1, down)))
                                      * static_cast<size_t>(wide)
                                + static_cast<size_t>(juce::jlimit(0, wide - 1, column * wide / juce::jmax(1, across)));
                thumbRed[cell] += r;
                thumbGreen[cell] += g;
                thumbBlue[cell] += b;
                ++thumbCount[cell];

                if (previous >= 0)
                {
                    ++comparisons;
                    if (std::abs(luminance - previous) > .12f)
                        ++jumps;
                }
                previous = luminance;
            }
        }

        if (samples == 0)
            return dna;

        const auto mean = luminanceSum / samples;
        dna.brightness = juce::jlimit(0.0f, 1.0f, static_cast<float>(mean));
        dna.saturation = juce::jlimit(0.0f, 1.0f, static_cast<float>(saturationSum / samples));
        // A standard deviation of .25 is already a strongly contrasted photograph, so that is where Contrast reads 1.
        dna.contrast = juce::jlimit(0.0f, 1.0f, static_cast<float>(std::sqrt(juce::jmax(0.0, luminanceSquared / samples - mean * mean)) * 4.0));
        dna.edges = comparisons == 0 ? 0.0f : juce::jlimit(0.0f, 1.0f, static_cast<float>(jumps) / static_cast<float>(comparisons) * 2.5f);

        const auto loudest = *std::max_element(weights.begin(), weights.end());
        if (loudest > 1.0e-6)
        {
            for (size_t k = 0; k < weights.size(); ++k)
                dna.hue[k] = juce::jlimit(0.0f, 1.0f, static_cast<float>(weights[k] / loudest));
            const auto dominant = static_cast<size_t>(std::max_element(weights.begin(), weights.end()) - weights.begin());
            const auto scale = juce::jmax(1.0e-9, weights[dominant]);
            dna.accent = juce::Colour::fromFloatRGBA(static_cast<float>(juce::jlimit(0.0, 1.0, reds[dominant] / scale)),
                                                     static_cast<float>(juce::jlimit(0.0, 1.0, greens[dominant] / scale)),
                                                     static_cast<float>(juce::jlimit(0.0, 1.0, blues[dominant] / scale)), 1.0f)
                             .getARGB();
        }
        else
        {
            // A black-and-white photograph. Its hue histogram says nothing, so the bands are shaped by brightness
            // instead: a dark picture rings low, a bright one rings high, and the scan still plays its shape.
            for (size_t k = 0; k < dna.hue.size(); ++k)
            {
                const auto position = static_cast<float>(k) / static_cast<float>(pigmentBands - 1);
                dna.hue[k] = juce::jlimit(.05f, 1.0f, 1.0f - std::abs(position - dna.brightness) * 1.6f);
            }
            dna.accent = juce::Colour::greyLevel(juce::jlimit(.2f, .9f, dna.brightness)).getARGB();
        }

        for (size_t c = 0; c < dna.scan.size(); ++c)
            if (columnCount[c] > 0)
                dna.scan[c] = juce::jlimit(0.0f, 1.0f, static_cast<float>(columnSum[c] / columnCount[c]));

        dna.thumbWide = static_cast<juce::uint8>(wide);
        dna.thumbHigh = static_cast<juce::uint8>(high);
        const auto byteOf = [](double value, int count)
        {
            return static_cast<juce::uint8>(juce::jlimit(0, 255, juce::roundToInt(value / juce::jmax(1, count) * 255.0)));
        };
        for (size_t cell = 0; cell < static_cast<size_t>(wide) * static_cast<size_t>(high); ++cell)
        {
            dna.thumb[cell * 3 + 0] = byteOf(thumbRed[cell], thumbCount[cell]);
            dna.thumb[cell * 3 + 1] = byteOf(thumbGreen[cell], thumbCount[cell]);
            dna.thumb[cell * 3 + 2] = byteOf(thumbBlue[cell], thumbCount[cell]);
        }

        dna.loaded = true;
        return dna;
    }

    // Saved in sessions as text, in the order the fields are declared above.
    juce::String toText() const
    {
        if (! loaded)
            return {};
        juce::StringArray items;
        for (const auto value : hue)
            items.add(juce::String(value, 3));
        for (const auto value : scan)
            items.add(juce::String(value, 3));
        items.add(juce::String(brightness, 3));
        items.add(juce::String(saturation, 3));
        items.add(juce::String(contrast, 3));
        items.add(juce::String(edges, 3));
        items.add(juce::String::toHexString(static_cast<int>(accent)));
        // The thumbnail last, so a session written before the card carried one still reads (see fromText).
        items.add(juce::String(static_cast<int>(thumbWide)));
        items.add(juce::String(static_cast<int>(thumbHigh)));
        const auto bytes = static_cast<size_t>(thumbWide) * static_cast<size_t>(thumbHigh) * 3;
        juce::MemoryOutputStream encoded;
        if (bytes > 0 && juce::Base64::convertToBase64(encoded, thumb.data(), bytes))
            items.add(encoded.toString());
        else
            items.add("-");
        return items.joinIntoString(",");
    }

    static PigmentDna fromText(const juce::String& text)
    {
        auto dna = neutral();
        const auto fields = juce::StringArray::fromTokens(text, ",", {});
        constexpr auto expected = pigmentBands + pigmentColumns + 5;
        if (fields.size() < expected)
            return dna;
        const auto number = [&fields](int index)
        {
            const auto value = fields[index].getFloatValue();
            return std::isfinite(value) ? juce::jlimit(0.0f, 1.0f, value) : 0.0f;
        };
        auto at = 0;
        for (auto& value : dna.hue)
            value = number(at++);
        for (auto& value : dna.scan)
            value = number(at++);
        dna.brightness = number(at++);
        dna.saturation = number(at++);
        dna.contrast = number(at++);
        dna.edges = number(at++);
        dna.accent = static_cast<juce::uint32>(fields[at++].getHexValue64()) | 0xff000000u;
        // Everything below was added after the card shipped: a session without it simply has no picture to show,
        // and the sound, which comes from the numbers above, is unchanged.
        if (fields.size() >= at + 3)
        {
            const auto wide = juce::jlimit(0, thumbBox, fields[at++].getIntValue());
            const auto high = juce::jlimit(0, thumbBox, fields[at++].getIntValue());
            const auto bytes = static_cast<size_t>(wide) * static_cast<size_t>(high) * 3;
            juce::MemoryOutputStream decoded;
            if (bytes > 0 && juce::Base64::convertFromBase64(decoded, fields[at])
                && decoded.getDataSize() >= bytes)
            {
                std::memcpy(dna.thumb.data(), decoded.getData(), bytes);
                dna.thumbWide = static_cast<juce::uint8>(wide);
                dna.thumbHigh = static_cast<juce::uint8>(high);
            }
        }
        dna.loaded = true;
        return dna;
    }

    bool operator==(const PigmentDna&) const = default;
};

// Hands the DNA from the message thread, where the picture is read, to the audio thread. The same sequence lock as
// ShapeTableExchange: the audio thread never waits, and if it catches a write in progress it keeps what it has.
class PigmentDnaExchange
{
public:
    PigmentDnaExchange() { store(PigmentDna::neutral()); }

    void store(const PigmentDna& dna)
    {
        sequence.fetch_add(1, std::memory_order_acq_rel);
        auto at = size_t { 0 };
        for (const auto value : dna.hue)
            values[at++].store(value, std::memory_order_relaxed);
        for (const auto value : dna.scan)
            values[at++].store(value, std::memory_order_relaxed);
        values[at++].store(dna.brightness, std::memory_order_relaxed);
        values[at++].store(dna.saturation, std::memory_order_relaxed);
        values[at++].store(dna.contrast, std::memory_order_relaxed);
        values[at++].store(dna.edges, std::memory_order_relaxed);
        sequence.fetch_add(1, std::memory_order_release);
    }

    bool tryLoad(PigmentDna& dna) const
    {
        const auto before = sequence.load(std::memory_order_acquire);
        if ((before & 1u) != 0)
            return false;
        PigmentDna read;
        auto at = size_t { 0 };
        for (auto& value : read.hue)
            value = values[at++].load(std::memory_order_relaxed);
        for (auto& value : read.scan)
            value = values[at++].load(std::memory_order_relaxed);
        read.brightness = values[at++].load(std::memory_order_relaxed);
        read.saturation = values[at++].load(std::memory_order_relaxed);
        read.contrast = values[at++].load(std::memory_order_relaxed);
        read.edges = values[at++].load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (sequence.load(std::memory_order_relaxed) != before)
            return false;
        read.loaded = true;
        dna = read;
        return true;
    }

private:
    static constexpr size_t count = pigmentBands + pigmentColumns + 4;
    std::array<std::atomic<float>, count> values {};
    std::atomic<unsigned> sequence { 0 };
};

struct PigmentControls
{
    float depth = 1;       // 0 to 1; how far the bands are shaped by the picture rather than left flat
    float scanAmount = .7f;// 0 the whole hue profile rings at once, 1 only the column's band rings
    float focus = .5f;     // 0 to 1; how narrow the scanning window is
    int division = 18;     // see GranularCloud::divisionNames (18 is one bar)
    float resonance = .5f; // 0 to 1; how sharply the bands ring
    float drive = 0;       // 0 to 1; saturation into the bank
    float tilt = 0;        // -1 to 1; moves the whole window down or up the bands
    float mix = 1;         // 0 to 1
};

// What the card's screen shows: the level each band is ringing at right now and where the scan has reached.
struct PigmentPicture
{
    std::array<float, pigmentBands> bands {};
    float position = 0;
    bool active = false;
};

// Twelve resonant bands, log spaced from 80 Hz to 10 kHz, whose levels come from a photograph's hue histogram, and
// a window that sweeps them in time with the picture's own brightness read left to right.
//
// Red, the longest wavelength of light, drives the lowest band and magenta the highest, so a warm photograph rings
// low and thick and a cold one rings high and glassy. That is the whole reason the card is predictable: a listener
// who has heard it once can look at a picture and guess what it will do.
class Pigment
{
public:
    void prepare(double rate, PigmentControls controls)
    {
        sampleRate = rate;
        tempo = 120;
        for (auto& channel : channels)
            channel.clear();
        initialise(depth, rate, controls.depth, .05);
        initialise(scanAmount, rate, controls.scanAmount, .05);
        initialise(focus, rate, controls.focus, .05);
        initialise(tilt, rate, controls.tilt, .05);
        initialise(drive, rate, controls.drive, .02);
        initialise(mix, rate, controls.mix, .02);
        for (auto& smoothed : bandGain)
            initialise(smoothed, rate, 0.0f, .03);
        phase = 0;
        countdown = 0;
        step = 1.0 / juce::jmax(1.0, GranularCloud::divisionBeats(juce::jlimit(0, 25, controls.division)) * .5 * rate);
        shown.fill(0.0f);
        for (auto& level : meters)
            level.store(0.0f, std::memory_order_relaxed);
        where.store(0.0f, std::memory_order_relaxed);
        setTargets(controls);
        tune();
    }

    void beginBlock(PigmentControls controls, const PigmentDnaExchange& exchange, const juce::AudioPlayHead* playHead)
    {
        exchange.tryLoad(dna);
        setTargets(controls);
        if (playHead != nullptr)
            if (const auto position = playHead->getPosition())
                if (const auto bpm = position->getBpm(); bpm.hasValue() && *bpm > 1.0)
                    tempo = *bpm;
        const auto beats = GranularCloud::divisionBeats(juce::jlimit(0, 25, division));
        step = 1.0 / juce::jmax(1.0, beats * 60.0 / juce::jmax(20.0, tempo) * sampleRate);
        tune();
    }

    void setTargets(PigmentControls controls)
    {
        depth.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.depth));
        scanAmount.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.scanAmount));
        focus.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.focus));
        tilt.setTargetValue(juce::jlimit(-1.0f, 1.0f, controls.tilt));
        drive.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.drive));
        mix.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.mix));
        division = juce::jlimit(0, 25, controls.division);
        resonance = juce::jlimit(0.0f, 1.0f, controls.resonance);
    }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto shaping = depth.getNextValue();
        const auto sweeping = scanAmount.getNextValue();
        const auto sharpness = focus.getNextValue();
        const auto shift = tilt.getNextValue();
        const auto driving = drive.getNextValue();
        const auto blend = mix.getNextValue() * juce::jlimit(0.0f, 1.0f, wet);

        // The window moves far more slowly than the audio, so its twelve exponentials are worked out once every
        // `windowStep` samples and the band levels glide between them. Full rate here would cost twelve exp() a
        // sample for a shape nobody can hear moving that fast.
        if (--countdown <= 0)
        {
            countdown = windowStep;
            aim(shaping, sweeping, sharpness, shift);
        }

        phase += step;
        if (phase >= 1.0)
            phase -= std::floor(phase);

        const auto driven = 1.0f + 7.0f * driving * (.4f + .6f * dna.contrast);
        std::array<float, pigmentBands> levels {};
        auto summed = 0.0f;
        for (size_t k = 0; k < bandGain.size(); ++k)
        {
            levels[k] = bandGain[k].getNextValue();
            summed += levels[k];
        }
        // Keeping the total constant is what stops the card jumping in level as the window sweeps past a loud bin.
        const auto normalise = 1.0f / juce::jmax(.35f, summed);

        for (int c = 0; c < juce::jlimit(1, 2, channelCount); ++c)
        {
            const auto index = static_cast<size_t>(c);
            auto& channel = channels[index];
            const auto input = samples[index];
            const auto pushed = driving > 0 ? std::tanh(input * driven) / std::tanh(driven) : input;

            auto rung = 0.0f;
            for (size_t k = 0; k < bandGain.size(); ++k)
            {
                auto& band = channel.bands[k];
                // Two-pole band-pass, direct form 1. Its peak gain is one whatever the Q, so turning Resonance up
                // narrows the band without the card getting louder.
                const auto out = coefficients[k].b * (pushed - band.x2) - coefficients[k].a1 * band.y1 - coefficients[k].a2 * band.y2;
                band.x2 = band.x1;
                band.x1 = pushed;
                band.y2 = band.y1;
                band.y1 = out;
                rung += out * levels[k];
                if (c == 0)
                    shown[k] += (std::abs(out) * levels[k] - shown[k]) * .002f;
            }
            if (! std::isfinite(rung))
            {
                channel.clear();
                rung = 0;
            }
            // The bank throws away whatever falls between the bands, so it is quieter than its input by about the
            // same amount whatever the picture; 2.4 brings a flat DNA back to unity.
            samples[index] = input + (rung * normalise * 2.4f - input) * blend;
        }

        if (--reportCountdown <= 0)
        {
            reportCountdown = 256;
            for (size_t k = 0; k < meters.size(); ++k)
                meters[k].store(juce::jlimit(0.0f, 1.0f, shown[k] * 6.0f), std::memory_order_relaxed);
            where.store(static_cast<float>(phase), std::memory_order_relaxed);
        }
    }

    PigmentPicture picture() const
    {
        PigmentPicture result;
        for (size_t k = 0; k < result.bands.size(); ++k)
            result.bands[k] = meters[k].load(std::memory_order_relaxed);
        result.position = where.load(std::memory_order_relaxed);
        result.active = true;
        return result;
    }

    // The band centres, so the card's screen can label its bars in hertz.
    static float centreHertz(int band)
    {
        const auto position = static_cast<float>(juce::jlimit(0, pigmentBands - 1, band)) / static_cast<float>(pigmentBands - 1);
        return 80.0f * std::pow(10000.0f / 80.0f, position);
    }

private:
    struct Band { float x1 = 0, x2 = 0, y1 = 0, y2 = 0; };
    struct Coefficients { float b = 0, a1 = 0, a2 = 0; };
    struct Channel
    {
        std::array<Band, pigmentBands> bands {};
        void clear() { bands = {}; }
    };

    static constexpr int windowStep = 32;

    // Where the scan has reached, and how hard an edge it lands on. A picture of hard-edged graphics steps between
    // its columns and plays as a sequence; a soft gradient glides and plays as a sweep.
    float scanValue() const
    {
        const auto x = juce::jlimit(0.0, .9999, phase) * pigmentColumns;
        const auto at = static_cast<size_t>(x);
        const auto next = (at + 1) % pigmentColumns;
        const auto fraction = static_cast<float>(x - static_cast<double>(at));
        const auto glided = dna.scan[at] + (dna.scan[next] - dna.scan[at]) * fraction;
        return glided + (dna.scan[at] - glided) * dna.edges;
    }

    void aim(float shaping, float sweeping, float sharpness, float shift)
    {
        const auto centre = juce::jlimit(-2.0f, static_cast<float>(pigmentBands) + 1.0f,
                                         scanValue() * (pigmentBands - 1) + shift * (pigmentBands - 1) * .5f);
        const auto width = 1.1f + 9.0f * (1.0f - sharpness);
        for (size_t k = 0; k < bandGain.size(); ++k)
        {
            const auto distance = (static_cast<float>(k) - centre) / width;
            const auto window = std::exp(-distance * distance);
            const auto profile = 1.0f + (dna.hue[k] - 1.0f) * shaping;
            bandGain[k].setTargetValue(juce::jmax(0.0f, profile * (1.0f + (window - 1.0f) * sweeping)));
        }
    }

    void tune()
    {
        // Resonance and the picture's own colourfulness both narrow the bands: a vivid photograph rings more
        // sharply than a washed-out one at the same knob setting.
        const auto q = 1.0f + 13.0f * juce::jlimit(0.0f, 1.0f, resonance * .65f + dna.saturation * .35f);
        if (std::abs(q - builtQ) < .01f && sampleRate == builtRate)
            return;
        builtQ = q;
        builtRate = sampleRate;
        for (size_t k = 0; k < coefficients.size(); ++k)
        {
            const auto hertz = std::min(static_cast<double>(centreHertz(static_cast<int>(k))), sampleRate * .45);
            const auto w = juce::MathConstants<double>::twoPi * hertz / sampleRate;
            const auto alpha = std::sin(w) / (2.0 * q);
            const auto a0 = 1.0 + alpha;
            coefficients[k].b = static_cast<float>(alpha / a0);
            coefficients[k].a1 = static_cast<float>(-2.0 * std::cos(w) / a0);
            coefficients[k].a2 = static_cast<float>((1.0 - alpha) / a0);
        }
    }

    PigmentDna dna = PigmentDna::neutral();
    double sampleRate = 48000, tempo = 120, phase = 0, step = 0;
    int division = 18, countdown = 0, reportCountdown = 0;
    float resonance = .5f, builtQ = -1;
    double builtRate = 0;
    juce::SmoothedValue<float> depth, scanAmount, focus, tilt, drive, mix;
    std::array<juce::SmoothedValue<float>, pigmentBands> bandGain;
    std::array<Coefficients, pigmentBands> coefficients {};
    std::array<Channel, 2> channels {};
    std::array<float, pigmentBands> shown {};
    std::array<std::atomic<float>, pigmentBands> meters {};
    std::atomic<float> where { 0.0f };
};
}
