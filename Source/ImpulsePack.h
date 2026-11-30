#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

// The Convolution card's recorded impulse library, bundled in the plug-in as one scrambled pack
// (Resources/Impulses/impulses.pack, built by Tools/impulses/build_pack.py).
namespace rack::impulses
{
// The impulses' names, in pack order. Empty if the pack is missing or damaged.
const juce::StringArray& names();

// Decodes one impulse (stereo). Returns false if it cannot be read. Allocates: not for the audio thread.
bool read(int index, juce::AudioBuffer<float>& impulse, double& sampleRate);
}
