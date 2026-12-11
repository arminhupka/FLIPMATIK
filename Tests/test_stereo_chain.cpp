// Sway and Azimuth through the whole rack, not on their own.
//
// Both cards passed every one of their own tests and then did nothing at all once they were seated: the knobs
// moved, the host showed the values, and the sound came out unchanged. A card can be perfect as a class and
// still be wired to nothing, and no test of the class can see that. These run audio through the real processor
// with the card in the chain and ask the only question that matters -- did the sound change.
#include <juce_audio_processors/juce_audio_processors.h>

#include "EffectNames.h"

#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int blockSize = 256;

void check(bool ok, const std::string& complaint)
{
    if (!ok)
        throw std::runtime_error(complaint);
}

constexpr int moduleCount = static_cast<int>(rack::effectNames.size());
constexpr int moduleFor(const char* prefix)
{
    for (size_t i = 0; i < rack::effectNames.size(); ++i)
    {
        const auto* a = rack::effectNames[i].prefix;
        const auto* b = prefix;
        while (*a != 0 && *a == *b) { ++a; ++b; }
        if (*a == 0 && *b == 0)
            return static_cast<int>(i);
    }
    return -1;
}
constexpr int swayModule = moduleFor("sway"), azimuthModule = moduleFor("azimuth");
static_assert(swayModule >= 0 && azimuthModule >= 0, "Sway or Azimuth is no longer in the rack");

juce::RangedAudioParameter& parameter(juce::AudioProcessor& processor, const juce::String& id)
{
    for (auto* p : processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(p); ranged != nullptr && ranged->paramID == id)
            return *ranged;
    throw std::runtime_error("Missing parameter: " + id.toStdString());
}

void set(juce::AudioProcessor& processor, const juce::String& id, float plain)
{
    auto& p = parameter(processor, id);
    p.setValueNotifyingHost(p.convertTo0to1(plain));
}

void installRack(juce::AudioProcessor& processor, const std::vector<int>& instances)
{
    juce::MemoryBlock block;
    processor.getStateInformation(block);
    auto xml = juce::AudioProcessor::getXmlFromBinary(block.getData(), static_cast<int>(block.getSize()));
    check(xml != nullptr, "The processor gave no state to edit");
    juce::StringArray items;
    for (const auto instance : instances)
        items.add(juce::String(instance));
    xml->setAttribute("cartridges", items.joinIntoString(","));
    juce::MemoryBlock edited;
    juce::AudioProcessor::copyXmlToBinary(*xml, edited);
    processor.setStateInformation(edited.getData(), static_cast<int>(edited.getSize()));
}

struct Heard
{
    double left = 0, right = 0, mid = 0, side = 0;
};

// A stereo tone through the rack, and what came out the other end.
Heard through(juce::AudioProcessor& processor, double hertz, float leftGain, float rightGain, double seconds = 1.5)
{
    juce::AudioBuffer<float> audio(2, blockSize);
    juce::MidiBuffer midi;
    const auto blocks = static_cast<int>(seconds * sampleRate / blockSize);
    double l = 0, r = 0, m = 0, s = 0;
    auto counted = 0;
    int64_t sample = 0;
    for (int block = 0; block < blocks; ++block)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const auto tone = static_cast<float>(
                std::sin(juce::MathConstants<double>::twoPi * hertz * static_cast<double>(sample + i) / sampleRate));
            audio.setSample(0, i, tone * leftGain);
            audio.setSample(1, i, tone * rightGain);
        }
        processor.processBlock(audio, midi);
        sample += blockSize;
        // The first half is the rack settling: power ramps, smoothers, any crossfade.
        if (block < blocks / 2)
            continue;
        for (int i = 0; i < blockSize; ++i)
        {
            const auto left = audio.getSample(0, i), right = audio.getSample(1, i);
            l += static_cast<double>(left) * left;
            r += static_cast<double>(right) * right;
            const auto mono = .5f * (left + right), difference = .5f * (left - right);
            m += static_cast<double>(mono) * mono;
            s += static_cast<double>(difference) * difference;
            ++counted;
        }
    }
    const auto norm = [counted](double sum) { return std::sqrt(sum / juce::jmax(1, counted)); };
    return { norm(l), norm(r), norm(m), norm(s) };
}

std::unique_ptr<juce::AudioProcessor> rackWith(int module, const char* prefix)
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    set(*processor, "tape_active", 0.0f);
    set(*processor, juce::String(prefix) + "_active", 1.0f);
    installRack(*processor, { module });
    processor->prepareToPlay(sampleRate, blockSize);
    return processor;
}

// Width at nothing has to reach the audio. It is the bluntest control either card has: if this does not come
// out mono, the card is not in the signal path whatever its own tests say.
void verifyTheCardsAreActuallyInTheChain()
{
    for (const auto& card : { std::pair { swayModule, "sway" }, std::pair { azimuthModule, "azimuth" } })
    {
        const auto module = card.first;
        const auto* prefix = card.second;
        auto processor = rackWith(module, prefix);
        const auto before = through(*processor, 440, 1.0f, -1.0f);
        check(before.side > .05, juce::String(juce::String(prefix) + " was handed no stereo signal at all")
                                     .toStdString());

        set(*processor, juce::String(prefix) + "_width", 0.0f);
        const auto after = through(*processor, 440, 1.0f, -1.0f);
        check(after.side < .05 * before.side,
              juce::String(juce::String(prefix) + " was seated and powered, Width was set to nothing, and the "
                           "output is still " + juce::String(after.side) + " wide against the "
                           + juce::String(before.side) + " that went in. The card is not in the signal path.")
                  .toStdString());
    }
}

// Azimuth's rotation has to move the image. Width proves the card is wired in at all; this proves its own
// controls reach it.
void verifyAzimuthsControlsReachTheAudio()
{
    auto processor = rackWith(azimuthModule, "azimuth");
    const auto centred = through(*processor, 440, 1.0f, 1.0f);
    check(std::abs(centred.left - centred.right) < .02 * centred.left,
          "A centred sound did not arrive centred before Azimuth was touched");

    set(*processor, "azimuth_rotation", 100.0f);
    const auto turned = through(*processor, 440, 1.0f, 1.0f);
    check(turned.left < .05 * turned.right,
          "Rotation at 100 should send a centred sound to the right, and left "
          + std::to_string(turned.left) + " on the left against " + std::to_string(turned.right));

    set(*processor, "azimuth_rotation", 0.0f);
    set(*processor, "azimuth_asymmetry", 100.0f);
    const auto leaned = through(*processor, 440, 1.0f, 1.0f);
    check(leaned.left < .05 * leaned.right,
          "Asymmetry at 100 should empty the left side of a centred sound, and left "
          + std::to_string(leaned.left));
}

// Sway's pan has to move the sound, and its anchor has to hold the bottom while its width spreads the top.
void verifySwaysControlsReachTheAudio()
{
    auto processor = rackWith(swayModule, "sway");
    set(*processor, "sway_pan", -100.0f);
    const auto left = through(*processor, 440, 1.0f, 1.0f);
    check(left.right < .05 * left.left,
          "Pan at -100 should empty the right side, and left " + std::to_string(left.right));

    set(*processor, "sway_pan", 0.0f);
    set(*processor, "sway_width", 100.0f);
    const auto wide = through(*processor, 5000, 1.0f, -.5f);
    set(*processor, "sway_width", 50.0f);
    const auto plain = through(*processor, 5000, 1.0f, -.5f);
    check(wide.side > 1.8 * plain.side,
          "Width at the top should roughly double a 5 kHz difference, and gave " + std::to_string(wide.side)
          + " against " + std::to_string(plain.side));
}
}

int main()
{
    try
    {
        verifyTheCardsAreActuallyInTheChain();
        verifyAzimuthsControlsReachTheAudio();
        verifySwaysControlsReachTheAudio();
        std::cout << "Sway and Azimuth are in the signal path and their controls reach it.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
