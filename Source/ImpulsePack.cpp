#include "ImpulsePack.h"

#include "FlipmatikImpulses.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <cstring>
#include <vector>

namespace rack::impulses
{
namespace
{
constexpr juce::uint64 key = 0x4D454C5449524B31ull; // must match Tools/impulses/build_pack.py

struct Entry
{
    juce::String name;
    size_t offset = 0, size = 0;
};

struct Pack
{
    std::vector<juce::uint8> bytes;
    std::vector<Entry> entries;
    juce::StringArray names;
};

// Undoes the pack's scrambling: XOR with an xorshift64* keystream, eight bytes at a time.
std::vector<juce::uint8> unscramble(const void* data, size_t size)
{
    std::vector<juce::uint8> bytes(static_cast<const juce::uint8*>(data), static_cast<const juce::uint8*>(data) + size);
    auto state = key;
    for (size_t i = 0; i < size; i += 8)
    {
        state ^= state >> 12;
        state ^= state << 25;
        state ^= state >> 27;
        const auto word = state * 0x2545F4914F6CDD1Dull;
        for (size_t b = 0; b < 8 && i + b < size; ++b)
            bytes[i + b] ^= static_cast<juce::uint8>(word >> (8 * b));
    }
    return bytes;
}

template <typename T>
bool readValue(const std::vector<juce::uint8>& bytes, size_t& at, T& value)
{
    if (at + sizeof(T) > bytes.size())
        return false;
    std::memcpy(&value, bytes.data() + at, sizeof(T)); // the pack is little-endian, as are the supported platforms
    at += sizeof(T);
    return true;
}

Pack load()
{
    Pack pack;
    pack.bytes = unscramble(FlipmatikImpulses::impulses_pack, static_cast<size_t>(FlipmatikImpulses::impulses_packSize));
    const auto& bytes = pack.bytes;
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "MLIR", 4) != 0)
        return {};
    size_t at = 4;
    juce::uint32 version = 0, count = 0;
    if (!readValue(bytes, at, version) || !readValue(bytes, at, count) || version != 1)
        return {};
    for (juce::uint32 i = 0; i < count; ++i)
    {
        juce::uint16 length = 0;
        juce::uint32 offset = 0, size = 0;
        if (!readValue(bytes, at, length) || at + length > bytes.size())
            return {};
        Entry entry;
        entry.name = juce::String::fromUTF8(reinterpret_cast<const char*>(bytes.data() + at), length);
        at += length;
        if (!readValue(bytes, at, offset) || !readValue(bytes, at, size) || static_cast<size_t>(offset) + size > bytes.size())
            return {};
        entry.offset = offset;
        entry.size = size;
        pack.names.add(entry.name);
        pack.entries.push_back(std::move(entry));
    }
    return pack;
}

const Pack& pack()
{
    static const Pack loaded = load();
    return loaded;
}
}

const juce::StringArray& names() { return pack().names; }

bool read(int index, juce::AudioBuffer<float>& impulse, double& sampleRate)
{
    const auto& library = pack();
    if (index < 0 || index >= static_cast<int>(library.entries.size()))
        return false;
    const auto& entry = library.entries[static_cast<size_t>(index)];
    juce::FlacAudioFormat flac;
    std::unique_ptr<juce::AudioFormatReader> reader(flac.createReaderFor(
        new juce::MemoryInputStream(library.bytes.data() + entry.offset, entry.size, false), true));
    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels < 1)
        return false;
    const auto length = static_cast<int>(reader->lengthInSamples);
    impulse.setSize(2, length);
    if (!reader->read(&impulse, 0, length, 0, true, true))
        return false;
    if (reader->numChannels == 1)
        impulse.copyFrom(1, 0, impulse, 0, 0, length);
    sampleRate = reader->sampleRate;
    return true;
}
}
