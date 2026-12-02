#pragma once

#include "RackPresets.h"
#include "Modulation.h"
#include "Granular.h"
#include "Spectral.h"
#include "Convolver.h"
#include "Resonator.h"
#include "Vocoder.h"
#include "PitchShifter.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>

namespace rack
{
inline constexpr size_t editorModuleCount = 17;
inline constexpr int cartridgeSlots = 30;

// Whether the plug-in opens with its sign-in window. Once it has been dismissed in a process it stays away until the
// host is restarted. Tests that are not about the window switch it off.
inline bool showLoginWindow = true;
inline constexpr int cartridgeCopies = 2;
inline constexpr int noCartridge = -2;
inline constexpr int emptyCartridge = -1;
using CartridgeOrder = std::array<int, cartridgeSlots>;

struct DelayPreview
{
    float milliseconds, feedback, mix;
    bool active;
    bool operator==(const DelayPreview&) const = default;
};

// The Stretch program as the map display draws it, plus where the audio thread currently is in it.
struct StretchPreview
{
    float ratio = 1, start = 0, land = 0, phase = 0, debtSeconds = 0, current = 1;
    int shape = 0;
    bool active = false, stretching = false;
    bool operator==(const StretchPreview&) const = default;
};

class EditorModel
{
public:
    virtual ~EditorModel() = default;
    virtual DelayPreview delayPreview(int instance) const = 0;
    virtual StretchPreview stretchPreview(int instance) const = 0;
    // Where the grains of a Grain card are now, for its screen.
    virtual GrainPicture grainPicture(int instance) const = 0;

    // The output spectrum of a Spectral card, for its screen.
    virtual SpectrumPicture spectralPicture(int instance) const = 0;

    // The outline of the impulse a Convolution card plays, for its screen.
    virtual ImpulsePicture convolutionPicture(int instance) const = 0;

    // How hard each note of a Resonator card rings, for its screen.
    virtual ResonatorPicture resonatorPicture(int instance) const = 0;

    // The band levels of a Vocoder card's voice, for its screen.
    virtual VocoderPicture vocoderPicture(int instance) const = 0;

    // The input's spectrum and the formant curves of a Shifty card, for its screen.
    virtual PitchPicture pitchPicture(int instance) const = 0;

    // A SHAPE modulation source's hand-drawn curve (index 0 is SHAPE, 1 is SHAPE 2). Setting it takes effect on the
    // next audio block and is saved with the session.
    virtual ShapeCurve shapeCurve(int index) const = 0;
    virtual void setShapeCurve(int index, const ShapeCurve& curve) = 0;
    virtual std::array<float, 2> takeOutputPeaks() = 0;
    virtual void loadPreset(int index) = 0;
    virtual bool loadPresetFile(const juce::File& file) = 0;
    // Saves the whole rack as a VST3 preset that loadPresetFile (and any host) can read back.
    virtual bool savePresetFile(const juce::File& file) = 0;
    // strength: 0 subtle, 1 normal, 2 wild.
    virtual void generate(int tag, uint32_t seed, int strength) = 0;
    virtual PresetIdentity presetIdentity() const = 0;
    // Changes when a preset or host state replaces the rack, including an identical saved rack.
    virtual uint64_t rackRevision() const = 0;
    virtual CartridgeOrder cartridges() const = 0;
    virtual bool insertCartridge(int type, int position) = 0;
    virtual void ejectCartridge(int position) = 0;
    // A cartridge is on its way out (or, with false, stays after all): its effect fades to silence meanwhile.
    virtual void fadeOutCartridge(int instance, bool leaving) = 0;
    virtual void moveCartridge(int source, int destination) = 0;
    virtual void clearCartridges() = 0;
    virtual void toggleCartridge(int position) = 0;
    // A hand on the tape reels: while `engaged` the tape follows `speed` (1 normal, 0 held, below 0 backwards);
    // letting go hands it back to the motor.
    virtual void scrubTape(bool engaged, float speed) = 0;
    // How fast the tape runs now: 1 normal, 0 stopped, negative while pulled backwards.
    virtual float tapeSpeed() const = 0;
    // The window size the user chose, as a multiple of the design size; kept across closing and reopening the editor.
    virtual float editorScale() const = 0;
    virtual void setEditorScale(float scale) = 0;
    // What the modulation sources are doing now, for the patch bay's lamps and the MOD drawer's screens.
    virtual ModulationActivity modulationActivity() const = 0;
};

juce::AudioProcessorEditor* makeCartridgeEditor(juce::AudioProcessor&, juce::AudioProcessorValueTreeState&, EditorModel&);
}
