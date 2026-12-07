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
// Twelve hue bins and thirty-two luminance columns: what the Colour engine keeps from a photograph.
inline constexpr int pigmentBands = 12;
inline constexpr int pigmentColumns = 32;

// What the Material engine keeps: the picture itself, on a grid, so its shape survives and not only its palette.
//
// The Colour engine reduces a photograph to twelve hue weights and thirty-two column averages. That throws away
// everything vertical and almost all of the local texture, which is why two pictures with the same palette and
// completely different shapes come out sounding the same. A grid keeps where things are.
//
// Rows are frequency and columns are time. Row 0 is the TOP of the picture and the HIGHEST mode; the scan runs
// left to right across the columns. That convention is fixed here and nowhere else decides it.
inline constexpr int materialRows = 32;
inline constexpr int materialColumns = 32;
inline constexpr int materialCells = materialRows * materialColumns;

// One cell of the grid, quantised to a byte a field: a picture is an impression, and a part in 255 is far finer
// than anything the ear gets from it. Four fields is 4 KB a picture, which is small enough to live in a session.
struct MaterialGrid
{
    std::array<juce::uint8, materialCells> energy {};  // local brightness: how hard this cell is driven
    std::array<juce::uint8, materialCells> hue {};     // local colour: bounded detune and mode character
    std::array<juce::uint8, materialCells> colour {};  // local saturation: how sharply this cell rings
    std::array<juce::uint8, materialCells> grain {};   // local texture and edge: how noisy, how sudden

    static constexpr size_t at(int row, int column)
    {
        return static_cast<size_t>(row) * materialColumns + static_cast<size_t>(column);
    }
    float energyAt(int row, int column) const { return energy[at(row, column)] * (1.0f / 255.0f); }
    float hueAt(int row, int column) const { return hue[at(row, column)] * (1.0f / 255.0f); }
    float colourAt(int row, int column) const { return colour[at(row, column)] * (1.0f / 255.0f); }
    float grainAt(int row, int column) const { return grain[at(row, column)] * (1.0f / 255.0f); }

    bool operator==(const MaterialGrid&) const = default;
};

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

    // The picture on a grid, for the Material engine. Where the fields above are a palette, this is the shape.
    MaterialGrid grid;
    bool hasGrid = false;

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
        // The Material grid, accumulated from the same pass. Luminance and saturation average; hue averages as a
        // vector, because hue wraps and the mean of 5 degrees and 355 degrees is 0, not 180. Texture is the mean
        // absolute difference from a cell's neighbours, which is local variation at the grid's own scale.
        std::array<double, materialCells> cellLight {}, cellSat {}, cellHueX {}, cellHueY {}, cellRough {};
        std::array<int, materialCells> cellCount {};
        std::vector<float> previousRow(static_cast<size_t>(across), -1.0f);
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

                // The Material grid. Row 0 is the top of the picture and becomes the highest mode.
                const auto gridCell = MaterialGrid::at(
                    juce::jlimit(0, materialRows - 1, row * materialRows / juce::jmax(1, down)),
                    juce::jlimit(0, materialColumns - 1, column * materialColumns / juce::jmax(1, across)));
                cellLight[gridCell] += luminance;
                cellSat[gridCell] += saturation;
                const auto angle = colour.getHue() * juce::MathConstants<float>::twoPi;
                cellHueX[gridCell] += std::cos(angle) * saturation;
                cellHueY[gridCell] += std::sin(angle) * saturation;
                // Local roughness: how far this pixel is from its neighbour across and the one above. A smooth
                // gradient reads near zero; a checkerboard or a hard edge reads high.
                if (previous >= 0)
                    cellRough[gridCell] += std::abs(luminance - previous);
                if (const auto above = previousRow[static_cast<size_t>(column)]; above >= 0)
                    cellRough[gridCell] += std::abs(luminance - above);
                previousRow[static_cast<size_t>(column)] = luminance;
                ++cellCount[gridCell];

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

        // The grid, written out of the accumulators. Roughness is scaled so an ordinary photograph sits near the
        // middle rather than at zero, which is where a raw mean absolute difference would put nearly everything.
        for (size_t cell = 0; cell < static_cast<size_t>(materialCells); ++cell)
        {
            const auto n = juce::jmax(1, cellCount[cell]);
            const auto quantise = [](double value)
            {
                return static_cast<juce::uint8>(juce::jlimit(0, 255, juce::roundToInt(value * 255.0)));
            };
            dna.grid.energy[cell] = quantise(juce::jlimit(0.0, 1.0, cellLight[cell] / n));
            dna.grid.colour[cell] = quantise(juce::jlimit(0.0, 1.0, cellSat[cell] / n));
            const auto hx = cellHueX[cell], hy = cellHueY[cell];
            // A cell with no colour worth the name keeps the neutral half rather than an angle made of noise.
            dna.grid.hue[cell] = std::sqrt(hx * hx + hy * hy) < 1.0e-6
                ? juce::uint8 { 128 }
                : quantise(std::fmod(std::atan2(hy, hx) / juce::MathConstants<double>::twoPi + 1.0, 1.0));
            dna.grid.grain[cell] = quantise(juce::jlimit(0.0, 1.0, cellRough[cell] / n * 6.0));
        }
        dna.hasGrid = true;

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
        // The Material grid last, for the same reason: a session written before it still reads (see fromText).
        if (hasGrid)
        {
            juce::MemoryOutputStream fields;
            for (const auto* field : { &grid.energy, &grid.hue, &grid.colour, &grid.grain })
                fields.write(field->data(), field->size());
            juce::MemoryOutputStream packed;
            if (juce::Base64::convertToBase64(packed, fields.getData(), fields.getDataSize()))
                items.add(packed.toString());
        }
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
            // Stepped over whether or not it decodes, because whatever comes after it is counted from here.
            const auto packed = fields[at++];
            juce::MemoryOutputStream decoded;
            if (bytes > 0 && juce::Base64::convertFromBase64(decoded, packed)
                && decoded.getDataSize() >= bytes)
            {
                std::memcpy(dna.thumb.data(), decoded.getData(), bytes);
                dna.thumbWide = static_cast<juce::uint8>(wide);
                dna.thumbHigh = static_cast<juce::uint8>(high);
            }
        }
        // The Material grid, if this session has one. A session saved by a build that had only the Colour engine
        // has no grid and no Material to play it with, so there is nothing to reconstruct and nothing is lost.
        if (fields.size() > at)
        {
            juce::MemoryOutputStream unpacked;
            constexpr auto expectedBytes = static_cast<size_t>(materialCells) * 4;
            if (juce::Base64::convertFromBase64(unpacked, fields[at])
                && unpacked.getDataSize() >= expectedBytes)
            {
                const auto* bytes = static_cast<const juce::uint8*>(unpacked.getData());
                auto offset = size_t { 0 };
                for (auto* field : { &dna.grid.energy, &dna.grid.hue, &dna.grid.colour, &dna.grid.grain })
                {
                    std::memcpy(field->data(), bytes + offset, field->size());
                    offset += field->size();
                }
                dna.hasGrid = true;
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
        storeGrid(dna);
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

    // The Material grid is four kilobytes, far too much to read a block at a time through atomic floats, so it
    // travels on its own: the message thread writes it into one of four slots and bumps `generation`, and the
    // audio thread copies it out only when that number has moved. A picture arrives at human speed, so by the
    // time the writer comes back round to a slot the reader has long finished with it.
    //
    // `seen` is the caller's own, and is how it remembers which grid it already holds. A fresh card passes 0.
    bool tryLoadGrid(MaterialGrid& grid, unsigned& seen) const
    {
        const auto now = generation.load(std::memory_order_acquire);
        if (now == seen)
            return false;
        const auto slot = (now - 1) % gridSlots;
        grid = grids[slot];
        std::atomic_thread_fence(std::memory_order_acquire);
        // Lapped mid-copy, which would take four pictures dropped inside one audio block. Keep what we have and
        // pick the newest grid up next block rather than play half of one picture and half of another.
        if (generation.load(std::memory_order_relaxed) != now)
            return false;
        seen = now;
        return true;
    }

    bool hasGrid() const { return generation.load(std::memory_order_relaxed) != 0; }

private:
    void storeGrid(const PigmentDna& dna)
    {
        if (! dna.hasGrid)
            return;
        const auto next = generation.load(std::memory_order_relaxed) + 1;
        grids[(next - 1) % gridSlots] = dna.grid;
        generation.store(next, std::memory_order_release);
    }

    static constexpr size_t count = pigmentBands + pigmentColumns + 4;
    static constexpr size_t gridSlots = 4;
    std::array<std::atomic<float>, count> values {};
    std::atomic<unsigned> sequence { 0 };
    mutable std::array<MaterialGrid, gridSlots> grids {};
    std::atomic<unsigned> generation { 0 };
};

// A monophonic pitch follower, cheap enough to run beside the resonators it tunes.
//
// Pigment's Material body was a ladder of fixed frequencies: the picture chose them and the input only struck
// them, so whatever melody went in, the same notes came out. To sing the melody the body has to be tuned to it,
// which means knowing what note is playing.
//
// The signal is lowpassed and decimated to a sixteenth of the sample rate -- a one-pole at 1.2 kHz and then the
// mean of sixteen samples, whose nulls land exactly on the multiples of the decimated rate, so the decimation is
// anti-aliased for nothing. Over the last fifty milliseconds it runs YIN's cumulative mean normalised difference,
// which is an autocorrelation written so that twice the period reads as a worse match rather than an equally good
// one, and takes the FIRST lag that matches well: the first is the fundamental and a later one is a multiple of
// it. Anything that is not a note -- a drum, noise, a chord -- matches nothing well, so it reports no pitch and
// the body keeps the picture's own ladder, which is the right answer for percussion.
struct PitchFollower
{
    static constexpr int decimation = 16;
    static constexpr int window = 150;      // samples of the decimated signal: about 50 ms at 3 kHz
    static constexpr int shortestLag = 4;   // the highest note it will report
    static constexpr int longestLag = 75;   // the lowest
    static constexpr int capacity = window + longestLag;
    static constexpr int hop = 48;          // a fresh reading every sixteen milliseconds
    static constexpr double threshold = .16;

    void prepare(double rate)
    {
        decimatedRate = juce::jmax(1.0, rate) / decimation;
        history.fill(0.0f);
        write = 0;
        filled = 0;
        sinceHop = 0;
        lowpass = 0;
        boxcar = 0;
        inBox = 0;
        hertz = 0;
        strength = 0;
        pole = static_cast<float>(1.0 - std::exp(-juce::MathConstants<double>::twoPi * 1200.0 / juce::jmax(1.0, rate)));
    }

    // One input sample in. Costs three operations; the search itself runs once every `hop` decimated samples.
    void push(float x)
    {
        lowpass += (x - lowpass) * pole;
        boxcar += lowpass;
        if (++inBox < decimation)
            return;
        history[static_cast<size_t>(write)] = boxcar / static_cast<float>(decimation);
        boxcar = 0;
        inBox = 0;
        write = (write + 1) % capacity;
        if (filled < capacity)
            ++filled;
        if (++sinceHop < hop)
            return;
        sinceHop = 0;
        if (filled >= capacity)
            estimate();
    }

    // The note playing, in hertz, and how sure of it the follower is (0 to 1). A reading is held through the gaps
    // between notes and fades rather than dropping out, so the body glides between notes instead of snapping back
    // to the picture's ladder in every pause.
    float pitch() const { return hertz; }
    float confidence() const { return strength; }

private:
    // The i-th oldest sample held. `write` is where the next one goes, which is also the oldest one there is.
    float at(int i) const { return history[static_cast<size_t>((write + i) % capacity)]; }

    void estimate()
    {
        double energy = 0;
        for (int j = 0; j < window; ++j)
            energy += static_cast<double>(at(j)) * at(j);
        if (energy < 1.0e-8 * window)
        {
            // Silence says nothing about the note. Let the last reading fade instead of reporting a wrong one.
            strength *= .5f;
            return;
        }

        std::array<double, longestLag + 1> raw {}, normalised {};
        double running = 0;
        for (int lag = 1; lag <= longestLag; ++lag)
        {
            double total = 0;
            for (int j = 0; j < window; ++j)
            {
                const auto difference = static_cast<double>(at(j)) - static_cast<double>(at(j + lag));
                total += difference * difference;
            }
            raw[static_cast<size_t>(lag)] = total;
            running += total;
            normalised[static_cast<size_t>(lag)] = total * static_cast<double>(lag) / juce::jmax(1.0e-18, running);
        }

        // The first lag that matches well, carried forward to the bottom of its own dip. Taking the global
        // minimum instead is what makes a tracker jump an octave down on a strong second harmonic.
        auto chosen = -1;
        for (int lag = shortestLag; lag <= longestLag; ++lag)
            if (normalised[static_cast<size_t>(lag)] < threshold)
            {
                chosen = lag;
                while (chosen + 1 <= longestLag
                       && normalised[static_cast<size_t>(chosen + 1)] < normalised[static_cast<size_t>(chosen)])
                    ++chosen;
                break;
            }
        if (chosen < 0)
        {
            // Nothing in it was periodic: a drum, a chord, noise. Let go of the last note rather than hold it.
            strength *= .6f;
            return;
        }

        // Sub-sample period, from a parabola through the raw difference at the chosen lag and its neighbours.
        auto period = static_cast<double>(chosen);
        if (chosen > 1 && chosen < longestLag)
        {
            const auto a = raw[static_cast<size_t>(chosen - 1)], b = raw[static_cast<size_t>(chosen)],
                       c = raw[static_cast<size_t>(chosen + 1)];
            if (const auto curve = a + c - 2.0 * b; curve > 0)
                period += juce::jlimit(-.5, .5, .5 * (a - c) / curve);
        }
        const auto reading = static_cast<float>(decimatedRate / juce::jmax(1.0, period));
        const auto sure = static_cast<float>(juce::jlimit(0.0, 1.0, 1.0 - normalised[static_cast<size_t>(chosen)]));
        // A note arrives at once and a wrong reading should not: the pitch jumps to a confident reading and the
        // confidence itself rises over a few readings, so one stray frame cannot retune the whole body.
        hertz = hertz > 20.0f && std::abs(std::log2(reading / hertz)) < .08f ? hertz + (reading - hertz) * .4f : reading;
        strength += (sure - strength) * .5f;
    }

    std::array<float, capacity> history {};
    double decimatedRate = 3000;
    float lowpass = 0, boxcar = 0, pole = .1f, hertz = 0, strength = 0;
    int write = 0, filled = 0, sinceHop = 0, inBox = 0;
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
    int engine = 0;        // 0 Colour (the twelve-band bank), 1 Material (the picture as a struck body)
    float excite = .6f;    // 0 to 1; Material only. 0 the input pours through the body, 1 only its transients strike it
    float texture = .35f;  // 0 to 1; Material only. How much of the picture's grain comes through as breath and noise
    float track = 1;       // 0 to 1; Material only. How far the body is tuned to the note playing instead of to
                           // the picture's own fixed ladder. See PitchFollower.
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
        initialise(excite, rate, controls.excite, .05);
        initialise(texture, rate, controls.texture, .05);
        initialise(track, rate, controls.track, .05);
        follower.prepare(rate);
        for (auto& smoothed : bandGain)
            initialise(smoothed, rate, 0.0f, .03);
        phase = 0;
        countdown = 0;
        step = 1.0 / juce::jmax(1.0, GranularCloud::divisionBeats(juce::jlimit(0, 25, controls.division)) * .5 * rate);
        shown.fill(0.0f);
        for (auto& level : meters)
            level.store(0.0f, std::memory_order_relaxed);
        where.store(0.0f, std::memory_order_relaxed);

        // The Material body. A card with no picture in it still has to ring when it is struck, so the grid starts
        // flat: every mode driven the same, tuned to the even log spacing, and ringing for the same length. That
        // is a plain struck comb, which is the honest answer to "no photograph yet" — a card that sat silent until
        // a file was dropped on it would read as broken.
        grid = flatGrid();
        gridSeen = 0;
        bars.fill(0.0f);
        for (size_t i = 0; i < bodies.size(); ++i)
        {
            bodies[i].clear();
            bodies[i].noise.setSeed(0x50194d + static_cast<juce::int64>(i) * 977);
        }
        const auto coefficientFor = [rate](double seconds)
        { return static_cast<float>(1.0 - std::exp(-1.0 / juce::jmax(1.0, seconds * rate))); };
        fastRise = coefficientFor(.0012);
        fastFall = coefficientFor(.020);
        slowRise = coefficientFor(.030);
        slowFall = coefficientFor(.150);
        strikeGap = juce::jmax(8, static_cast<int>(rate * .012));
        glide = coefficientFor(.004);

        setTargets(controls);
        tune();
        shapeBody(controls.depth, controls.scanAmount, controls.focus, controls.tilt, controls.track);
    }

    void beginBlock(PigmentControls controls, const PigmentDnaExchange& exchange, const juce::AudioPlayHead* playHead)
    {
        exchange.tryLoad(dna);
        // Copied out only when a new picture has been published, so the ordinary block pays an atomic read.
        exchange.tryLoadGrid(grid, gridSeen);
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
        excite.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.excite));
        texture.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.texture));
        track.setTargetValue(juce::jlimit(0.0f, 1.0f, controls.track));
        division = juce::jlimit(0, 25, controls.division);
        resonance = juce::jlimit(0.0f, 1.0f, controls.resonance);
        // Both engines keep state that rings on after its input has stopped, so a card handed the other engine
        // mid-note has to be handed a silent one: left alone, the bank or the body would keep sounding a note the
        // new engine never played.
        if (const auto wanted = juce::jlimit(0, 1, controls.engine); wanted != engine)
        {
            engine = wanted;
            for (auto& channel : channels)
                channel.clear();
            for (auto& body : bodies)
                body.clear();
            shown.fill(0.0f);
            bars.fill(0.0f);
        }
    }

    void process(std::array<float, 2>& samples, int channelCount, float wet)
    {
        const auto shaping = depth.getNextValue();
        const auto sweeping = scanAmount.getNextValue();
        const auto sharpness = focus.getNextValue();
        const auto shift = tilt.getNextValue();
        const auto driving = drive.getNextValue();
        const auto blend = mix.getNextValue() * juce::jlimit(0.0f, 1.0f, wet);
        // Advanced whichever engine is running, so a card switched mid-note does not start from a stale value.
        const auto exciting = excite.getNextValue();
        const auto texturing = texture.getNextValue();
        const auto following = track.getNextValue();
        // The follower listens to the card's input, not to what the card made of it, or the body would be tuned
        // to its own ring. Only the Material engine uses it, so Colour pays nothing for it.
        if (engine == 1 && following > .001f)
            follower.push(channelCount > 1 ? .5f * (samples[0] + samples[1]) : samples[0]);

        // The window moves far more slowly than the audio, so its twelve exponentials are worked out once every
        // `windowStep` samples and the band levels glide between them. Full rate here would cost twelve exp() a
        // sample for a shape nobody can hear moving that fast.
        if (--countdown <= 0)
        {
            countdown = windowStep;
            if (engine == 1)
                shapeBody(shaping, sweeping, sharpness, shift, following);
            else
                aim(shaping, sweeping, sharpness, shift);
        }

        phase += step;
        if (phase >= 1.0)
            phase -= std::floor(phase);

        if (engine == 1)
        {
            ringBody(driving, exciting, texturing, blend, samples, channelCount);
            report();
            return;
        }

        const auto driven = 1.0f + 7.0f * driving * (.4f + .6f * dna.contrast);
        std::array<float, pigmentBands> levels {};
        auto summed = 0.0f;
        for (size_t k = 0; k < bandGain.size(); ++k)
        {
            levels[k] = bandGain[k].getNextValue();
            summed += levels[k];
        }
        // Normalised against the shape the photograph gives, not against the live total.
        //
        // It used to divide by `summed`, the sum of the band gains as the window was moving them. For a picture
        // whose weight sits in one band that is a division by the very number the scan had just multiplied in, so
        // the sweep cancelled itself exactly and Scan did nothing you could hear. The static profile is a constant
        // for a given picture and set of knobs, so dividing by it holds the card's level without touching the
        // movement. `profileSum` is recomputed only when `aim` runs.
        const auto normalise = 1.0f / juce::jmax(.35f, profileSum);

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

        report();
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

    // One resonator: a rotating phasor whose radius is its decay. z <- c * z + x with c = r * e^(i w) is a
    // two-pole resonator written so that its frequency and its decay are the two numbers it is made of, which is
    // what the picture actually gives us -- a biquad's a1 and a2 are not.
    struct Mode
    {
        float real = 0, imag = 0;
        float cr = 0, ci = 0;
        float decay = 0;
        float intake = 0;   // what scales a signal that keeps arriving; see ringBody
        float gain = 0, target = 0;
        float breath = 0;
    };

    struct Body
    {
        std::array<Mode, materialRows> modes {};
        float fast = 0, slow = 0;
        int refractory = 0;
        float strikeLevel = 0;
        int strikeLeft = 0;
        juce::Random noise { 0x50194d };

        void clear()
        {
            for (auto& mode : modes)
                mode.real = mode.imag = mode.gain = 0;
            fast = slow = 0;
            refractory = 0;
            strikeLevel = 0;
            strikeLeft = 0;
        }
    };

    static constexpr int windowStep = 32;
    static constexpr int materialModes = materialRows;
    // How far hue may detune a mode, either way, in octaves.
    static constexpr float detuneOctaves = .17f;
    // Brings a flat body at Mix 1 back to about the level of its input. Held to by a test, which is the only way
    // a number like this stays true.
    static constexpr float materialTrim = 1.35f;
    // How hard a strike hits, and how long the mallet is in contact with the body. The strike is a short shaped
    // pulse rather than one sample because a single sample is the same value in every mode at once, which arrives
    // as a click standing well above the ring it starts; a few samples of raised cosine let the modes come apart.
    // The contact time comes from the picture's own edges, so a photograph of hard-edged graphics is struck with
    // something hard and bright and a soft gradient with something soft.
    static constexpr float strikeGain = .5f;
    static constexpr int longestStrike = 24;

    static float materialHertz(int mode)
    {
        const auto position = static_cast<float>(juce::jlimit(0, materialModes - 1, mode))
                            / static_cast<float>(materialModes - 1);
        return 60.0f * std::pow(200.0f, position);
    }

    static constexpr size_t barOf(size_t mode)
    { return juce::jmin(static_cast<size_t>(pigmentBands) - 1, mode * pigmentBands / materialModes); }

    static MaterialGrid flatGrid()
    {
        MaterialGrid flat;
        flat.energy.fill(128);
        flat.hue.fill(128);
        flat.colour.fill(128);
        flat.grain.fill(40);
        return flat;
    }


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

    void report()
    {
        if (--reportCountdown > 0)
            return;
        reportCountdown = 256;
        if (engine == 1)
            for (size_t k = 0; k < meters.size(); ++k)
            {
                // Each bar is the mean ring of the modes behind it over the last 256 samples, so the card's
                // screen keeps meaning the same thing in both engines: twelve bars, low on the left.
                const auto level = bars[k] * (1.0f / 256.0f) * 3.0f;
                bars[k] = 0;
                shown[k] += (level - shown[k]) * .5f;
                meters[k].store(juce::jlimit(0.0f, 1.0f, shown[k]), std::memory_order_relaxed);
            }
        else
            for (size_t k = 0; k < meters.size(); ++k)
                meters[k].store(juce::jlimit(0.0f, 1.0f, shown[k] * 6.0f), std::memory_order_relaxed);
        where.store(static_cast<float>(phase), std::memory_order_relaxed);
    }

    // The picture's current column becomes the body's tuning, its loudness and its decay. Row 0 is the top of the
    // photograph and the highest mode, so the shape you see is the shape you hear, the right way up.
    //
    // Worked out once every `windowStep` samples, like the Colour window: thirty-two exponentials and sixty-four
    // trigonometric calls a sample would cost more than the resonators themselves, for a tuning that follows a
    // scan slow enough to be counted in bars.
    void shapeBody(float shaping, float sweeping, float sharpness, float shift, float following)
    {
        // How far the body is actually tuned to the note playing. Follow is the knob; the follower's confidence
        // only decides whether there is a note to follow at all, and it decides it as a gate rather than as a
        // fraction. Using the confidence as a fraction left the modes part-way between the note and the picture's
        // ladder, which at a very sure 0.97 is still half a semitone flat -- audibly out of tune, for no reason
        // anybody could hear a purpose in. Either there is a note, and the body plays it, or there is not, and
        // the picture's own ladder stands, as it should for a drum.
        const auto note = follower.pitch();
        const auto sure = juce::jlimit(0.0f, 1.0f, (follower.confidence() - .45f) / .3f);
        const auto gate = sure * sure * (3.0f - 2.0f * sure);
        const auto tuned = note > 20.0f ? juce::jlimit(0.0f, 1.0f, following) * gate : 0.0f;
        const auto x = juce::jlimit(0.0, .9999, phase) * materialColumns;
        const auto at = static_cast<int>(x);
        const auto next = (at + 1) % materialColumns;
        const auto fraction = static_cast<float>(x - static_cast<double>(at));
        // Focus and Scan mean here what they mean in Colour -- how much of the card rings at once, and how far the
        // window matters at all -- and Tilt slides the window up or down. One set of knobs, two engines.
        const auto centre = (.5f + shift * .5f) * static_cast<float>(materialModes - 1);
        const auto width = 2.0f + 26.0f * (1.0f - sharpness);
        const auto seconds = .02f * std::pow(100.0f, resonance);
        auto summed = 0.0f;
        for (int m = 0; m < materialModes; ++m)
        {
            const auto row = materialRows - 1 - m;
            const auto between = [fraction](float a, float b) { return a + (b - a) * fraction; };
            const auto energy = between(grid.energyAt(row, at), grid.energyAt(row, next));
            const auto hue = between(grid.hueAt(row, at), grid.hueAt(row, next));
            const auto colour = between(grid.colourAt(row, at), grid.colourAt(row, next));
            const auto grain = between(grid.grainAt(row, at), grid.grainAt(row, next));

            const auto distance = (static_cast<float>(m) - centre) / width;
            const auto window = std::exp(-distance * distance);
            const auto profile = juce::jmax(0.0f, 1.0f + (2.0f * energy - 1.0f) * shaping);
            const auto level = profile * (1.0f + (window - 1.0f) * sweeping);

            // Hue is a bounded detune, never a free pitch. A sixth of an octave either way is enough for a
            // photograph to sound like a struck object rather than a row of equal-tempered notes, and little
            // enough that the body stays in tune with the music around it. A body tuned to the note playing gets
            // a fifth of that: enough inharmonicity to sound struck rather than synthesised, and little enough
            // that it is still plainly the same note.
            const auto spread = detuneOctaves * (1.0f - .8f * tuned);
            const auto ladder = static_cast<double>(materialHertz(m)) * std::exp2(static_cast<double>(hue - .5f) * spread);
            // Tuned to the note, the modes are its harmonics: the picture still decides which of them ring, how
            // long for and how rough they are, but the pitch is the melody's. Interpolated in log frequency, so
            // Follow at nothing is the picture's ladder exactly and nothing in between jumps.
            const auto harmonic = static_cast<double>(note) * static_cast<double>(m + 1);
            const auto wanted = tuned > 0 ? std::exp2(std::lerp(std::log2(juce::jmax(20.0, ladder)),
                                                                std::log2(juce::jmax(20.0, harmonic)),
                                                                static_cast<double>(tuned)))
                                          : ladder;
            const auto hertz = juce::jlimit(20.0, sampleRate * .45, wanted);
            const auto ring = juce::jmax(.004f, seconds * (.35f + .65f * colour));
            const auto decay = juce::jlimit(0.0f, .99995f,
                                            std::exp(static_cast<float>(-6.907755 / (ring * sampleRate))));
            const auto w = juce::MathConstants<double>::twoPi * hertz / sampleRate;
            const auto cr = static_cast<float>(decay * std::cos(w));
            const auto ci = static_cast<float>(decay * std::sin(w));
            // A resonator's power gain for a signal that keeps arriving is 1 / (1 - r^2), so scaling what pours in
            // by sqrt(1 - r^2) makes every mode pass broadband material at the same level whatever its decay. That
            // is what keeps Decay a decision about time: without it a long ring is a narrow band, a narrow band
            // passes almost nothing, and the card goes quiet as the knob goes up.
            const auto intake = std::sqrt(juce::jmax(1.0e-9f, 1.0f - decay * decay));
            for (auto& body : bodies)
            {
                auto& mode = body.modes[static_cast<size_t>(m)];
                mode.decay = decay;
                mode.intake = intake;
                mode.cr = cr;
                mode.ci = ci;
                mode.target = level;
                mode.breath = grain;
            }
            summed += level;
        }
        gainSum = summed;
        // A hard-edged picture is struck with something hard: a shorter contact time reaches further up the body.
        strikeSamples = juce::jlimit(3, longestStrike,
                                     static_cast<int>(std::round(longestStrike * (1.0f - .75f * dna.edges))));
    }

    // One sample of the body.
    void ringBody(float driving, float exciting, float texturing, float blend,
                  std::array<float, 2>& samples, int channelCount)
    {
        const auto driven = 1.0f + 7.0f * driving * (.4f + .6f * dna.contrast);
        const auto normalise = materialTrim / std::sqrt(juce::jmax(1.0f, gainSum));
        for (int c = 0; c < juce::jlimit(1, 2, channelCount); ++c)
        {
            const auto index = static_cast<size_t>(c);
            auto& body = bodies[index];
            const auto input = samples[index];
            const auto pushed = driving > 0 ? std::tanh(input * driven) / std::tanh(driven) : input;

            // The strike detector. A body is interesting because it is hit, so the card has to know when the input
            // hits it: a fast envelope pulling away from a slow one is an attack, and the gap afterwards keeps one
            // drum hit from being counted as five.
            const auto rectified = std::abs(pushed);
            body.fast += (rectified - body.fast) * (rectified > body.fast ? fastRise : fastFall);
            body.slow += (rectified - body.slow) * (rectified > body.slow ? slowRise : slowFall);
            if (body.refractory > 0)
                --body.refractory;
            else if (body.fast > body.slow * 1.35f + 1.0e-5f)
            {
                // The strike's weight is the input's own level at the attack, not the envelope's reading of it:
                // the envelope has barely begun to rise one sample into a transient, so taking its value would
                // make a loud hit and a quiet one almost the same.
                body.strikeLevel = juce::jmin(1.0f, rectified);
                body.strikeLeft = strikeSamples;
                body.refractory = strikeGap;
            }

            auto pulse = 0.0f;
            if (body.strikeLeft > 0)
            {
                const auto through = static_cast<float>(strikeSamples - body.strikeLeft)
                                   / static_cast<float>(strikeSamples);
                pulse = body.strikeLevel * .5f
                      * (1.0f - std::cos(juce::MathConstants<float>::twoPi * through));
                --body.strikeLeft;
            }

            // Three ways in, and Excite trades the first for the second. At 0 the input pours through the body and
            // the card is a resonant filter, which is all the Colour engine could ever be. At 1 only the attacks
            // strike it, and what comes back is the body's own pitch rather than yours -- which is the whole point:
            // a bank of filters cannot put a partial where the input has none, and a struck body can.
            const auto flowing = pushed * (1.0f - exciting);
            const auto struck = pulse * exciting * strikeGain;
            const auto hiss = texturing > 0
                                ? (body.noise.nextFloat() * 2.0f - 1.0f) * body.slow * texturing * 3.0f
                                : 0.0f;

            auto rung = 0.0f;
            for (size_t m = 0; m < body.modes.size(); ++m)
            {
                auto& mode = body.modes[m];
                mode.gain += (mode.target - mode.gain) * glide;
                // The two ways in are scaled differently because they are different things. A signal that keeps
                // arriving is scaled for equal power whatever the decay, so Decay stays a decision about time. A
                // strike deposits its energy once and the ring is what is left of it, so it is not scaled by the
                // decay at all -- scaling it that way made a long ring inaudible, which is what it did until this
                // was split in two.
                const auto into = ((flowing + hiss * mode.breath) * mode.intake + struck) * mode.gain;
                const auto real = mode.cr * mode.real - mode.ci * mode.imag + into;
                const auto imaginary = mode.cr * mode.imag + mode.ci * mode.real;
                mode.real = real;
                mode.imag = imaginary;
                rung += imaginary;
                if (c == 0)
                    bars[barOf(m)] += std::abs(imaginary);
            }
            if (! std::isfinite(rung))
            {
                body.clear();
                rung = 0;
            }
            // Thirty-two high-Q modes will build a large peak if the music sits on one of them long enough, and
            // nothing downstream should have to cope with that. Below full scale this is a straight line and the
            // card is exactly what the modes produced; above it the curve bends and the body can never leave more
            // than twice full scale, however hard it is rung.
            auto rang = rung * normalise;
            if (const auto size = std::abs(rang); size > 1.0f)
                rang = std::copysign(1.0f + std::tanh(size - 1.0f), rang);
            samples[index] = input + (rang - input) * blend;
        }
    }

    void aim(float shaping, float sweeping, float sharpness, float shift)
    {
        const auto centre = juce::jlimit(-2.0f, static_cast<float>(pigmentBands) + 1.0f,
                                         scanValue() * (pigmentBands - 1) + shift * (pigmentBands - 1) * .5f);
        const auto width = 1.1f + 9.0f * (1.0f - sharpness);
        // Depth sharpens the picture's profile as well as fading it in. A hue histogram is scaled so its loudest
        // bin is 1, and most photographs spread their colour over most of the twelve bins, so the raw profile is
        // nearly flat and the card was a nearly flat filter bank: it did, audibly, almost nothing. Raising the
        // profile to a power pulls the picture's own colours clear of the rest, so Depth at the top means "only
        // what this photograph is made of rings" rather than "a slight tint".
        const auto sharpen = 1.0f + 3.0f * shaping;
        auto profiled = 0.0f;
        for (size_t k = 0; k < bandGain.size(); ++k)
        {
            const auto distance = (static_cast<float>(k) - centre) / width;
            const auto window = std::exp(-distance * distance);
            const auto picture = std::pow(juce::jlimit(0.0f, 1.0f, dna.hue[k]), sharpen);
            const auto profile = juce::jmax(0.0f, 1.0f + (picture - 1.0f) * shaping);
            profiled += profile;
            bandGain[k].setTargetValue(profile * (1.0f + (window - 1.0f) * sweeping));
        }
        // The level the bank is held to: the profile the photograph gives, with the scan taken out, so the sweep
        // moves the sound without changing how loud the card is. This was declared and read and never once
        // written, so the divisor stood at twelve whatever the picture: a photograph with its weight in two or
        // three bands came out five or six times too quiet, which is why the Colour engine sounded like nothing
        // was happening.
        profileSum = profiled;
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
    juce::SmoothedValue<float> depth, scanAmount, focus, tilt, drive, mix, excite, texture, track;
    PitchFollower follower;
    int engine = 0;
    MaterialGrid grid = flatGrid();
    unsigned gridSeen = 0;
    std::array<Body, 2> bodies {};
    std::array<float, pigmentBands> bars {};
    float gainSum = static_cast<float>(materialModes);
    float fastRise = 0, fastFall = 0, slowRise = 0, slowFall = 0, glide = .01f;
    int strikeGap = 512;
    int strikeSamples = longestStrike;
    std::array<juce::SmoothedValue<float>, pigmentBands> bandGain;
    // The sum of the band profile with the scan taken out, recomputed whenever `aim` runs. See process.
    float profileSum = static_cast<float>(pigmentBands);
    std::array<Coefficients, pigmentBands> coefficients {};
    std::array<Channel, 2> channels {};
    std::array<float, pigmentBands> shown {};
    std::array<std::atomic<float>, pigmentBands> meters {};
    std::atomic<float> where { 0.0f };
};
}
