// What the rack tells the host it is late by, and where its output actually lands.
//
// Shifty, Spectral, Convolution, SONIC CELL and Moodring answer a window late, so the rack tells the host how
// late it is and the host delays everything else to match. Switching one of those cards into or out of the chain
// changes the figure, and a host handed a new figure while the transport is rolling rebuilds its whole delay
// compensation: Logic stops and restarts playback, which from the user's chair is the song jumping back to where
// it started, and other hosts mute the track for a bar or two while they re-align. Either way the music stops.
//
// So the figure only moves while the transport is still, and while it is rolling the rack pads its own output to
// the figure the host already holds. These checks hold both halves of that: the figure does not move under a
// rolling transport, the output stays exactly where the host put it when a card leaves the chain, and nothing
// anywhere goes quiet.
#include <juce_audio_processors/juce_audio_processors.h>

#include "EffectNames.h"

#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <array>
#include <functional>
#include <string>
#include <vector>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int blockSize = 256;
constexpr double bpm = 120.0;

// Module indices, as RackProcessor numbers them, and the gap between one copy of a card and the next. Both are
// read out of the one list that defines them rather than written down here: an instance is copy * moduleCount +
// effect, so a card appended to the rack moves every copy after the first, and a number copied into this file
// quietly starts addressing the wrong card instead of failing. It has already happened once, when Sway took the
// count from 31 to 32 and eight copies of three wide cards turned into a rack of something else entirely.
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
constexpr int stretchModule = moduleFor("stretch"), spectralModule = moduleFor("spectral"),
              pitchModule = moduleFor("pitch"), cellModule = moduleFor("cell"),
              moodringModule = moduleFor("moodring");
static_assert(stretchModule >= 0 && spectralModule >= 0 && pitchModule >= 0 && cellModule >= 0
                  && moodringModule >= 0,
              "A card this test addresses by name is no longer in the rack under that parameter prefix.");

void check(bool ok, const std::string& complaint)
{
    if (!ok)
        throw std::runtime_error(complaint);
}

class PlayHead final : public juce::AudioPlayHead
{
public:
    juce::Optional<PositionInfo> getPosition() const override { return position; }

    void at(int64_t samples)
    {
        position.setBpm(bpm);
        position.setTimeInSamples(samples);
        position.setPpqPosition(static_cast<double>(samples) * bpm / (60.0 * sampleRate));
        position.setTimeSignature(TimeSignature { 4, 4 });
    }

    void setRolling(bool rolling) { position.setIsPlaying(rolling); }

private:
    PositionInfo position;
};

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

juce::String copyPrefix(int copy) { return copy <= 0 ? juce::String() : "cart" + juce::String(copy + 1) + "_"; }

// A custom rack can only be had through the editor or through a session, so this goes in through a session: read
// the state out, write the cartridge list into it, read it back.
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

// Silence through the rack, so the chain settles and any crossfade finishes.
void settle(juce::AudioProcessor& processor, PlayHead& playHead, int64_t& clock, double seconds)
{
    juce::AudioBuffer<float> audio(2, blockSize);
    juce::MidiBuffer midi;
    for (int block = 0; block < static_cast<int>(seconds * sampleRate / blockSize); ++block)
    {
        playHead.at(clock);
        audio.clear();
        processor.processBlock(audio, midi);
        clock += blockSize;
    }
}

// One impulse in, and where it comes out: the rack's real latency, measured rather than asked for.
int impulseDelay(juce::AudioProcessor& processor, PlayHead& playHead, int64_t& clock, int search)
{
    juce::AudioBuffer<float> audio(2, blockSize);
    juce::MidiBuffer midi;
    auto loudest = 0.0f;
    auto at = -1;
    for (int offset = 0; offset < search; offset += blockSize)
    {
        playHead.at(clock);
        audio.clear();
        if (offset == 0)
            for (int channel = 0; channel < 2; ++channel)
                audio.setSample(channel, 0, 1.0f);
        processor.processBlock(audio, midi);
        for (int i = 0; i < blockSize; ++i)
            if (const auto level = std::abs(audio.getSample(0, i)); level > loudest)
            {
                loudest = level;
                at = offset + i;
            }
        clock += blockSize;
    }
    check(loudest > .05f, "The impulse never came out of the rack at all");
    return at;
}

// The quietest 256 samples of a steady tone through the rack while `change` happens part way through. A hole in
// the output -- the host muting, a card starting from nothing -- shows up here and nowhere else.
double quietestWhile(juce::AudioProcessor& processor, PlayHead& playHead, int64_t& clock, double seconds,
                     double at, const std::function<void()>& change)
{
    juce::AudioBuffer<float> audio(2, blockSize);
    juce::MidiBuffer midi;
    const auto blocks = static_cast<int>(seconds * sampleRate / blockSize);
    const auto changeBlock = static_cast<int>(at * sampleRate / blockSize);
    auto quietest = 1.0e9;
    for (int block = 0; block < blocks; ++block)
    {
        if (block == changeBlock)
            change();
        playHead.at(clock);
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < blockSize; ++i)
                audio.setSample(channel, i, .3f * std::sin(juce::MathConstants<float>::twoPi * 220.0f
                                                           * static_cast<float>(clock + i) / static_cast<float>(sampleRate)));
        processor.processBlock(audio, midi);
        double sum = 0;
        for (int i = 0; i < blockSize; ++i)
            sum += static_cast<double>(audio.getSample(0, i)) * audio.getSample(0, i);
        // The first two blocks are the rack filling its own delay lines, which is silence by design.
        if (block > 2)
            quietest = juce::jmin(quietest, std::sqrt(sum / blockSize));
        clock += blockSize;
    }
    return quietest;
}

std::unique_ptr<juce::AudioProcessor> plainRack(PlayHead& playHead)
{
    std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    processor->setPlayHead(&playHead);
    set(*processor, "tape_active", 0.0f);
    return processor;
}

// A card leaving the chain under a rolling transport must not move the figure the host holds, and must not move
// the output either: the rack pads itself by what the card was late by.
void verifyTheHostIsNotToldWhilePlaying()
{
    PlayHead playHead;
    playHead.setRolling(true);
    auto processor = plainRack(playHead);
    // One Shifty, passing its input straight through: Mix at nothing, so what comes out is the input and the only
    // thing being measured is when it comes out.
    installRack(*processor, { pitchModule });
    set(*processor, "pitch_active", 1.0f);
    set(*processor, "pitch_mix", 0.0f);
    processor->prepareToPlay(sampleRate, blockSize);

    const auto reported = processor->getLatencySamples();
    check(reported > 0, "A Shifty in the rack should make the rack report a latency");

    int64_t clock = 0;
    settle(*processor, playHead, clock, .5);
    const auto before = impulseDelay(*processor, playHead, clock, 4 * blockSize + reported);
    check(std::abs(before - reported) <= 8,
          "The rack came out " + std::to_string(before) + " samples late with a Shifty in it, having told the host "
          + std::to_string(reported));

    // Pull the Shifty out of the rack while the transport rolls.
    installRack(*processor, { stretchModule });
    settle(*processor, playHead, clock, .5);
    check(processor->getLatencySamples() == reported,
          "Pulling a Shifty out while the transport rolled changed the latency the host was told, from "
          + std::to_string(reported) + " to " + std::to_string(processor->getLatencySamples()));
    const auto during = impulseDelay(*processor, playHead, clock, 4 * blockSize + reported);
    check(std::abs(during - reported) <= 8,
          "With the Shifty gone the rack came out " + std::to_string(during)
          + " samples late instead of the " + std::to_string(reported) + " the host is still compensating for");

    // Stop the transport and the figure is free to move; the pad goes with it.
    playHead.setRolling(false);
    settle(*processor, playHead, clock, .5);
    check(processor->getLatencySamples() == 0,
          "With the transport stopped and no late card left, the rack should have told the host 0, not "
          + std::to_string(processor->getLatencySamples()));
    playHead.setRolling(true);
    const auto after = impulseDelay(*processor, playHead, clock, 4 * blockSize + reported);
    check(after <= 8, "Once the host had been told, the rack should come out on time, not "
                      + std::to_string(after) + " samples late");
}

// The same thing through the power switch rather than the cartridge slot: in a preset's fixed rack the power
// switch is what takes a card out of the chain.
void verifyThePowerSwitchInAFixedRack()
{
    PlayHead playHead;
    playHead.setRolling(true);
    auto processor = plainRack(playHead);
    set(*processor, "stretch_active", 1.0f);
    set(*processor, "pitch_active", 1.0f);
    processor->prepareToPlay(sampleRate, blockSize);
    const auto reported = processor->getLatencySamples();
    check(reported > 0, "A Shifty switched on in a fixed rack should make the rack report a latency");

    int64_t clock = 0;
    settle(*processor, playHead, clock, .5);
    set(*processor, "pitch_active", 0.0f);
    settle(*processor, playHead, clock, .5);
    check(processor->getLatencySamples() == reported,
          "Switching a Shifty off in a fixed rack while the transport rolled changed the latency the host was told");
}

// Whatever is switched on or off, the rack keeps making sound. This is the user's own rack: two Taffy cards and
// a Shifty, with each of the three switched off and back on in turn.
void verifyNothingGoesQuiet()
{
    PlayHead playHead;
    playHead.setRolling(true);
    auto processor = plainRack(playHead);
    installRack(*processor, { stretchModule, moduleCount + stretchModule, pitchModule });
    for (int copy = 0; copy < 2; ++copy)
    {
        const auto prefix = copyPrefix(copy);
        set(*processor, prefix + "stretch_active", 1.0f);
        set(*processor, prefix + "stretch_mix", 100.0f);
    }
    set(*processor, "pitch_active", 1.0f);
    set(*processor, "pitch_mix", 100.0f);
    processor->prepareToPlay(sampleRate, blockSize);

    int64_t clock = 0;
    // Tone, not silence, and for longer than the stretch can fall behind: a Taffy plays back what it heard a
    // bar or so ago, so priming the rack with silence would show up here as a hole that the user never hears.
    quietestWhile(*processor, playHead, clock, 5.0, 99.0, [] {});
    // A tone at .3 full scale: a tenth of that is already far quieter than anything these cards do to it, and a
    // host-sized hole is three or four orders below it.
    constexpr double floorLevel = .02;
    const std::array<std::pair<const char*, juce::String>, 3> cards {{
        { "Taffy", "stretch_active" }, { "Taffy 2", "cart2_stretch_active" }, { "Shifty", "pitch_active" } }};
    for (const auto& card : cards)
    {
        const auto name = card.first;
        const auto id = card.second;
        const auto off = quietestWhile(*processor, playHead, clock, 2.0, .5,
                                       [&] { set(*processor, id, 0.0f); });
        check(off > floorLevel, juce::String("Switching " + juce::String(name) + " off left a hole in the output: "
                                             + juce::String(off)).toStdString());
        const auto on = quietestWhile(*processor, playHead, clock, 2.0, .5,
                                      [&] { set(*processor, id, 1.0f); });
        check(on > floorLevel, juce::String("Switching " + juce::String(name) + " back on left a hole in the output: "
                                            + juce::String(on)).toStdString());
    }
}

// The dry path of Global Mix and the output pad both read from a ring. A rack full of cards that answer late asks
// for a longer delay than a ring sized for one copy of each can give, and a ring read past its end hands back
// audio from a ring's length ago -- which is what the dry half of Global Mix was getting.
void verifyTheRingsHoldAFullRack()
{
    PlayHead playHead;
    playHead.setRolling(false);
    auto processor = plainRack(playHead);
    // Eight copies each of the three widest-windowed cards: eighty thousand samples of latency at 48k, against
    // the sixty-five thousand a ring sized for one copy of each used to hold. Every Mix at nothing, so each card
    // passes its input through and the only thing under test is where that input comes out.
    const std::array<std::pair<int, juce::String>, 3> wide {{
        { spectralModule, "spectral" }, { moodringModule, "moodring" }, { cellModule, "cell" } }};
    std::vector<int> full;
    for (const auto& card : wide)
        for (int copy = 0; copy < 8; ++copy)
        {
            full.push_back(copy * moduleCount + card.first);
            set(*processor, copyPrefix(copy) + card.second + "_active", 1.0f);
            set(*processor, copyPrefix(copy) + card.second + "_mix", 0.0f);
        }
    installRack(*processor, full);
    processor->prepareToPlay(sampleRate, blockSize);
    const auto reported = processor->getLatencySamples();
    check(reported > 70000, "Eight each of Spectral, Moodring and SONIC CELL should report some eighty thousand "
                            "samples of latency, not " + std::to_string(reported));

    // Global Mix half way: the output is half the chain and half the dry path, and the dry path has to be delayed
    // by the whole chain's latency for the two to land on top of each other rather than a ring's length apart.
    set(*processor, "global_mix", 50.0f);
    int64_t clock = 0;
    settle(*processor, playHead, clock, 1.0);
    const auto at = impulseDelay(*processor, playHead, clock, 8 * blockSize + 2 * reported);
    check(std::abs(at - reported) <= 16,
          "With eight late cards and Global Mix half way, the impulse came out " + std::to_string(at)
          + " samples late against the " + std::to_string(reported) + " the rack reports");
}
}

int main()
{
    try
    {
        juce::ScopedJuceInitialiser_GUI runtime;
        verifyTheHostIsNotToldWhilePlaying();
        verifyThePowerSwitchInAFixedRack();
        verifyNothingGoesQuiet();
        verifyTheRingsHoldAFullRack();
        std::cout << "Latency held under a rolling transport, output padded to it, nothing went quiet, "
                     "and the delay rings hold a full rack.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
