#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <cmath>
#include <vector>

// Shared by the cards that play notes (Resonator, Vocoder): keys, chords and a loudness match.
namespace rack
{
struct Harmony
{
    static juce::StringArray keyNames()
    {
        return { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    }

    static juce::StringArray octaveNames() { return { "-2", "-1", "0", "+1", "+2" }; }

    static juce::StringArray chordNames()
    {
        return { "Minor 7", "Major 7", "Minor 9", "Major 9", "Sus 2", "Fifths", "Octaves", "Pentatonic",
                 "Minor Scale", "Major Scale", "Whole Tone", "Single Note" };
    }

    // The notes of a chord or scale, in semitones above its root, voiced over about two octaves.
    static const std::vector<int>& intervals(int chord)
    {
        static const std::array<std::vector<int>, 12> all {{
            { 0, 7, 12, 15, 19, 22 },
            { 0, 7, 12, 16, 19, 23 },
            { 0, 7, 10, 14, 15, 19 },
            { 0, 7, 11, 14, 16, 19 },
            { 0, 7, 12, 14, 19 },
            { 0, 7, 12, 19, 24 },
            { 0, 12, 24, 36 },
            { 0, 3, 5, 7, 10, 12, 15, 17, 19, 22, 24 },
            { 0, 2, 3, 5, 7, 8, 10, 12, 14, 15, 17, 19 },
            { 0, 2, 4, 5, 7, 9, 11, 12, 14, 16, 17, 19 },
            { 0, 2, 4, 6, 8, 10, 12, 14, 16, 18 },
            { 0 }
        }};
        return all[static_cast<size_t>(juce::jlimit(0, 11, chord))];
    }

    // The root as a MIDI note: key 0..11 (C..B), octave -2..+2 around the second octave (A of octave 0 is A2).
    static int root(int key, int octave) { return 36 + juce::jlimit(0, 11, key) + 12 * juce::jlimit(-2, 2, octave); }

    static double hertz(double midiNote) { return 440.0 * std::pow(2.0, (midiNote - 69.0) / 12.0); }
};

// Brings a tuned card's output up or down to the loudness of its input. It only listens while there is input, so a
// ringing tail after the input stops keeps its natural decay instead of being pumped up.
class LoudnessMatch
{
public:
    void prepare(double rate)
    {
        follow = static_cast<float>(1.0 - std::exp(-1.0 / (rate * .3)));
        adapt = static_cast<float>(1.0 - std::exp(-1.0 / (rate * .4)));
        inputPower = outputPower = 0;
        gain = 1;
    }

    float next(float inputLevel, float outputLevel)
    {
        inputPower += follow * (inputLevel * inputLevel - inputPower);
        outputPower += follow * (outputLevel * outputLevel - outputPower);
        if (inputPower > 1.0e-6f && outputPower > 1.0e-10f)
        {
            const auto target = juce::jlimit(.03f, 40.0f, .9f * std::sqrt(inputPower / outputPower));
            gain += adapt * (target - gain);
        }
        return gain;
    }

private:
    float follow = 1, adapt = 1, inputPower = 0, outputPower = 0, gain = 1;
};
}
