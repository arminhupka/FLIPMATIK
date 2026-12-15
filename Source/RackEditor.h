#pragma once

#include "CartridgeCopies.h"
#include "RackPresets.h"
#include "Modulation.h"
#include "Granular.h"
#include "Spectral.h"
#include "Convolver.h"
#include "Resonator.h"
#include "Vocoder.h"
#include "PitchShifter.h"
#include "Clutch.h"
#include "Pigment.h"
#include "SonicCell.h"
#include "Riptide.h"
#include "Paradox.h"
#include "Moodring.h"
#include "TimeDebt.h"
#include "Ricochet.h"
#include "FalseMemory.h"
#include "Molting.h"
#include "Feral.h"
#include "Alloy.h"

#include "licensing/LicenseManager.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>

namespace rack
{
inline constexpr size_t editorModuleCount = 34;
// The patch buses that run alongside the rack's main signal path; see
// docs/superpowers/specs/2026-12-07-patch-bus-routing-design.md.
inline constexpr int busCount = 2;

// A Tap selector reads "Off, A, B, A only, B only". The last two are the SAME two rails as A and B -- appended
// after them rather than inserted beside them, so a stored index never moves -- and what they add is only that
// the card comes off the main path. So every reader has to fold them back before asking which rail a card is on.
//
// Getting this wrong is quiet and specific: "A only" is 3, which is off the end of the two buses, and the
// obvious guard -- jlimit(0, busCount, ...) -- lands it on 2, which is B. The lamp on the card then lit sodium
// and said B, and the deck drew no lead at all, because it was looking for a card feeding from B while the
// audio went to A. Taking one definition of "which rail" is how that stays fixed.
inline int tappedBus(int tapChoice)
{
    const auto choice = juce::jlimit(0, 2 * busCount, tapChoice);
    return choice > busCount ? choice - busCount : choice;
}

// Whether the card also leaves the main path, which is the whole of the difference between "A" and "A only".
inline bool tapsOnlyToBus(int tapChoice) { return juce::jlimit(0, 2 * busCount, tapChoice) > busCount; }

// A Feed selector is "Main, A, B" and has no such pair, so it only ever needs the plain guard.
inline int fedBus(int feedChoice) { return juce::jlimit(0, busCount, feedChoice); }
// The rack holds every effect as many times as there are copies.
inline constexpr int cartridgeSlots = static_cast<int>(editorModuleCount) * cartridgeCopies;

// Whether the plug-in opens with its sign-in window. The window now shows for as long as the licence is not active,
// so dismissing it is activating it. Tests that are not about the window switch it off.
inline bool showLoginWindow = true;

// Test-only escape hatch for the licence gate: the native tests drive the real processor through processBlock and
// would otherwise read silence out of every one of them. It is only ever READ in a build configured with
// BUILD_TESTING=ON (which is what defines FLIPMATIK_LICENSE_TEST_HOOK); a shipping build is configured with
// -DBUILD_TESTING=OFF and never consults it, so there is no bypass in a release binary. Keep the two branches'
// initialisers in step with the CMake define or this inline variable is an ODR violation.
#if FLIPMATIK_LICENSE_TEST_HOOK
inline bool licenseGateBypassed = true;
#else
inline bool licenseGateBypassed = false;
#endif
inline constexpr int noCartridge = -2;
inline constexpr int emptyCartridge = -1;
using CartridgeOrder = std::array<int, cartridgeSlots>;

struct DelayPreview
{
    float milliseconds, feedback, mix;
    bool active;
    // The right channel's own repeat, drawn as a second trace when the sides are not linked.
    float millisecondsRight = 0, feedbackRight = 0;
    bool linked = true;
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

// WHIPLASH's program as its screen draws it, plus where the audio thread currently is in it. The card already
// published all of this; until now nothing read it.
struct WhiplashPreview
{
    float phase = 0;            // where the program has got to, 0 to 1
    float start = 0, land = 1;  // the two bars, as positions in that program
    float reach = 0;            // how far back the head is thrown, as a share of the program
    float leadSeconds = 0;      // how far behind live the head still is
    float rate = 1;
    bool active = false, rushing = false;
    bool operator==(const WhiplashPreview&) const = default;
};

class EditorModel
{
public:
    virtual ~EditorModel() = default;
    virtual DelayPreview delayPreview(int instance) const = 0;
    virtual StretchPreview stretchPreview(int instance) const = 0;
    virtual WhiplashPreview whiplashPreview(int instance) const = 0;
    // Where the grains of a Grain card are now, for its screen.
    virtual GrainPicture grainPicture(int instance) const = 0;

    // The output spectrum of a Spectral card, for its screen.
    virtual SpectrumPicture spectralPicture(int instance) const = 0;

    // The gain reduction a Clutch card is doing and the trace of it, for its screen.
    virtual ClutchPicture clutchPicture(int instance) const = 0;

    // The band levels and scan position of a Pigment card, for its screen.
    virtual PigmentPicture pigmentPicture(int instance) const = 0;

    // The cell memory and the gain field of a SONIC CELL card, for its screen.
    virtual SonicCellPicture cellPicture(int instance) const = 0;

    // Where each band's read head has drifted to on a Riptide card, for its screen.
    virtual RiptidePicture riptidePicture(int instance) const = 0;

    // The three captured envelopes and the spectral profile on a Paradox card, for its screen.
    virtual ParadoxPicture paradoxPicture(int instance) const = 0;

    // Which pitch classes are sounding on a Moodring card and where each is being sent, for its screen.
    virtual MoodringPicture moodringPicture(int instance) const = 0;
    // TIME DEBT's real schedule: the source-position curve, the debt under it, and where playback has reached.
    virtual TimeDebtPicture timeDebtPicture(int instance) const = 0;
    // RICOCHET's particles, where they are on the line and which stored event each one is playing.
    virtual RicochetPicture ricochetPicture(int instance) const = 0;
    virtual FalseMemoryPicture falseMemoryPicture(int instance) const = 0;
    virtual MoltingPicture moltingPicture(int instance) const = 0;
    // FERAL's network: where the three nodes are tuned, how far each is displaced, the pressure driving the
    // topology and how far through a transition it is.
    virtual FeralPicture feralPicture(int instance) const = 0;
    // ALLOY's graph: how much each band holds, which pairs are contributing and how strongly.
    virtual AlloyPicture alloyPicture(int instance) const = 0;

    // The photograph Pigment has been given, reduced to the numbers that drive the sound. One picture is shared by
    // every copy of the card, and it is the DNA rather than the file that the session saves.
    virtual PigmentDna pigmentDna() const = 0;
    virtual void setPigmentDna(const PigmentDna& dna) = 0;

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

    // The licence manager behind the sign-in window, or nullptr for a model that has none (the editor then leaves the
    // window cosmetic, which is what it was before activation was wired up).
    virtual LicenseManager* licenceManager() { return nullptr; }
};

juce::AudioProcessorEditor* makeCartridgeEditor(juce::AudioProcessor&, juce::AudioProcessorValueTreeState&, EditorModel&);
}
