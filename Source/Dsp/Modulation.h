#pragma once

#include "../CartridgeCopies.h"
#include "../EffectNames.h"
#include "Effects.h"
#include "MorphPath.h"
#include "ShapeCurve.h"

#include <cstdint>
#include <optional>

namespace rack
{
enum ModTarget
{
    noTarget, tapeDepthTarget, tapeWowTarget, tremoloDepthTarget, tremoloRateTarget,
    saturationDriveTarget, saturationMixTarget, resamplerDriveTarget, resamplerRateTarget,
    chorusDepthTarget, chorusSaturationTarget, chorusMixTarget, delayFeedbackTarget,
    delaySaturationTarget, delayMixTarget, reverseForwardTarget, reversePitchTarget, reverseMixTarget,
    reverbDecayTarget, reverbMixTarget, stretchRatioTarget, stretchCycleTarget, stretchMixTarget,
    vhsWearTarget, vhsTrackingTarget, vhsWobbleTarget, vhsMixTarget,
    // Every other knob on the cards, added later; new targets always go at the end so saved routes keep pointing
    // at the same knobs.
    tapeFlutterRateTarget, tapeFlutterAmountTarget, tremoloShapeTarget, saturationFrequencyTarget,
    saturationToneTarget, resamplerJitterTarget, chorusRateTarget, chorusWidthTarget, delayAnalogTarget,
    reverseHighpassTarget, reverbSizeTarget, reverbPreDelayTarget,
    grainSizeTarget, grainDensityTarget, grainPitchTarget, grainMixTarget,
    grainPositionTarget, grainFeedbackTarget, grainWindowTarget, grainPitchRandomTarget, grainSizeRandomTarget,
    grainDensityRandomTarget, grainWidthTarget, grainOffsetTarget, grainVoicesTarget, grainStretchSpeedTarget,
    grainToneLowpassTarget, grainToneHighpassTarget,
    spectralAmountTarget, spectralToneTarget, spectralMixTarget,
    convolutionWidthTarget, convolutionMixTarget,
    resonatorDecayTarget, resonatorToneTarget, resonatorMixTarget, vocoderFormantTarget, vocoderMixTarget,
    convolutionDryTarget, pitchSemitonesTarget, pitchFormantTarget, pitchMixTarget,
    destructorDriveTarget, destructorToneTarget, destructorMixTarget,
    tonewheelLowGainTarget, tonewheelMid1GainTarget, tonewheelMid2GainTarget, tonewheelHighGainTarget,
    tonewheelMid1FreqTarget, tonewheelMid2FreqTarget, slurryCutoffTarget, slurryResonanceTarget, slurryDriveTarget,
    delayFeedbackRightTarget,
    // The remaining continuous knobs of the cartridges. The Postcard impulse knobs (size, decay, pre delay, cuts) are
    // left out: they rebuild the impulse response, which is far too heavy to do every block.
    tapeAgedColorTarget, tapeNoiseGainTarget, tapeDropoutRateTarget, tapeDropoutDepthTarget, chorusAnalogTarget,
    delayWarpTarget, delayTimeTarget, delayTimeRightTarget, delayHighpassTarget, delayLowpassTarget,
    delayModRateTarget, delayModDepthTarget, reverseLowpassTarget,
    reverbEarlyLateTarget, reverbHighpassTarget, reverbLowpassTarget, reverbModRateTarget, reverbModDepthTarget,
    reverbSaturationTarget, stretchStartTarget, stretchLandTarget, stretchOverlapTarget,
    grainHighpassTarget, grainLowpassTarget, resamplerBitsTarget, resamplerStarveTarget, resamplerSkewTarget,
    resamplerStutterTarget, resonatorSpreadTarget, resonatorWidthTarget, vocoderResponseTarget,
    vocoderSibilanceTarget, pitchFineTarget, pitchGlideTarget, distortionLevelTarget, distortionBiasTarget,
    distortionTightTarget, distortionGateTarget, tonewheelLowFreqTarget, tonewheelMid1QTarget,
    tonewheelMid2QTarget, tonewheelHighFreqTarget, tonewheelOutputTarget, slurryMixTarget,
    resonatorGainTarget,
    spectralSmearTiltTarget, spectralSmearBlurTarget, spectralSmearShimmerTarget,
    compressorThresholdTarget, compressorRatioTarget, compressorAttackTarget, compressorReleaseTarget,
    compressorMakeupTarget, compressorLeanTarget, compressorBloomTarget, compressorSplitTarget,
    compressorCrossoverTarget, compressorGhostTarget, compressorDriveTarget, compressorMixTarget,
    pigmentDepthTarget, pigmentScanTarget, pigmentFocusTarget, pigmentTiltTarget, pigmentDriveTarget,
    pigmentMixTarget,
    cellMutationTarget, cellDistanceTarget, cellMotionTarget, cellEvolveTarget, cellPunchTarget, cellMixTarget,
    riptideSpreadTarget, riptideTiltTarget, riptideReverseTarget, riptideSpanTarget, riptideGripTarget,
    riptideMixTarget,
    // The two dots on each card's face: the level of the sound as it arrived and the level of what the card put
    // on top of it. One pair per module, Dry then Wet, in Module order, so dryDotTarget and wetDotTarget below can
    // find a card's pair by index. Appended like every other target, so saved routes keep pointing where they did.
    tapeDryDotTarget, tapeWetDotTarget, tremoloDryDotTarget, tremoloWetDotTarget, saturationDryDotTarget, saturationWetDotTarget,
    resamplerDryDotTarget, resamplerWetDotTarget, chorusDryDotTarget, chorusWetDotTarget, delayDryDotTarget, delayWetDotTarget,
    reverseDryDotTarget, reverseWetDotTarget, reverbDryDotTarget, reverbWetDotTarget, stretchDryDotTarget, stretchWetDotTarget,
    vhsDryDotTarget, vhsWetDotTarget, grainDryDotTarget, grainWetDotTarget, spectralDryDotTarget, spectralWetDotTarget,
    convolutionDryDotTarget, convolutionWetDotTarget, resonatorDryDotTarget, resonatorWetDotTarget, vocoderDryDotTarget, vocoderWetDotTarget,
    pitchDryDotTarget, pitchWetDotTarget, distortionDryDotTarget, distortionWetDotTarget, tonewheelDryDotTarget, tonewheelWetDotTarget,
    slurryDryDotTarget, slurryWetDotTarget, compressorDryDotTarget, compressorWetDotTarget, pigmentDryDotTarget, pigmentWetDotTarget,
    cellDryDotTarget, cellWetDotTarget, riptideDryDotTarget, riptideWetDotTarget,
    // Pigment's Material engine. Appended after the dots, so the pair-per-module arithmetic above is untouched.
    pigmentExciteTarget, pigmentTextureTarget,
    // SONIC CELL's transport amount. Appended last for the same reason everything above it was: a saved cable
    // stores the target's index, so a target inserted anywhere but the end re-points somebody's finished patch.
    cellTransportTarget,
    // How far Pigment's body is tuned to the note playing. Last, for the same reason.
    pigmentTrackTarget,
    // Prism's working band. Last, for the same reason.
    spectralLowTarget, spectralHighTarget,
    // Paradox and Moodring. Appended like everything else; their knobs first, then their four dots together,
    // because dryDotTarget() below finds a late card's pair by counting on from paradoxDryDotTarget.
    paradoxRecastTarget, paradoxFoldTarget, paradoxPulseTarget, paradoxWeaveTarget, paradoxMixTarget,
    paradoxRootTarget, paradoxTiltTarget, paradoxTrimTarget,
    moodringFlipTarget, moodringGripTarget, moodringBodyTarget, moodringSiftTarget, moodringMixTarget,
    paradoxDryDotTarget, paradoxWetDotTarget, moodringDryDotTarget, moodringWetDotTarget,
    // TIME DEBT and RICOCHET. Their dot pairs come FIRST, continuing the late-card run that dryDotTarget()
    // counts along, and their knobs after. Appending the knobs first would put them where modules 25 and 26
    // expect to find their dots.
    timeDebtDryDotTarget, timeDebtWetDotTarget, ricochetDryDotTarget, ricochetWetDotTarget,
    timeDebtBorrowTarget, timeDebtPressureTarget, timeDebtRepayTarget, timeDebtLandingTarget,
    timeDebtTextureTarget, timeDebtMixTarget,
    ricochetPopulationTarget, ricochetSpeedTarget, ricochetCollisionTarget, ricochetInstabilityTarget,
    ricochetLifetimeTarget, ricochetMixTarget,
    // FALSE MEMORY and MOLTING open a THIRD run of dot pairs. The second run ends at ricochetWetDotTarget and
    // is closed by the knob targets appended after it, so there is nowhere to put these two pairs that keeps
    // that run contiguous -- and inserting a target anywhere but the end re-points every cable a user has
    // already drawn. A new run costs one more branch in dryDotTarget() and nothing else, so each pair of cards
    // added from here starts one.
    falseMemoryDryDotTarget, falseMemoryWetDotTarget, moltingDryDotTarget, moltingWetDotTarget,
    falseMemoryForgetTarget, falseMemoryRearrangeTarget, falseMemoryInheritTarget, falseMemoryMixTarget,
    moltingMutationTarget, moltingStagesTarget, moltingLifetimeTarget, moltingScatterTarget, moltingMixTarget,
    // FALSE MEMORY's voicing controls, appended after the card's first audition. Range and Interval are choices
    // and take no modulation, so only these three are here.
    falseMemoryTextureTarget, falseMemoryToneTarget, falseMemoryReverseTarget,
    // FERAL and ALLOY open a FOURTH run of dot pairs, for exactly the reason the third one exists: the third
    // run was closed the moment the knob targets were appended after it. Dots first, then knobs.
    feralDryDotTarget, feralWetDotTarget, alloyDryDotTarget, alloyWetDotTarget,
    feralObedienceTarget, feralTensionTarget, feralFractureTarget, feralBodyTarget, feralMixTarget,
    feralSenseTarget,
    alloyReactionTarget, alloyConnectionsTarget, alloyPurityTarget, alloyWeightTarget, alloyMixTarget,
    alloyAsymmetryTarget,
    // FALSE MEMORY's Space, appended after its second audition.
    falseMemorySpaceTarget,
    // Fourteen continuous card controls that had no cable. Found by auditing every parameter the rack
    // registers as a number against the target list: a knob the user can see and turn, with no port beside it,
    // is a knob the modulation system cannot reach, and there was no check that the two lists agreed. There is
    // one now, in the editor suite. Seeds, the generation index and the event count stay off the list on
    // purpose -- they pick a thing rather than set an amount, and a cable would smear between two of them.
    convolutionSizeTarget, convolutionDecayTarget, convolutionPreDelayTarget, convolutionLowCutTarget,
    convolutionHighCutTarget,
    compressorKneeTarget,
    pigmentResonanceTarget,
    cellBassFreqTarget,
    moltingProtectTarget,
    feralInTrimTarget, feralOutTrimTarget,
    alloyInTrimTarget, alloyOutTrimTarget,
    // Sway opens a FIFTH run of dot pairs, for the same reason the fourth exists: the fourth was closed the
    // moment the knob targets above were appended after it. Dots first, then knobs.
    swayDryDotTarget, swayWetDotTarget,
    swayPanTarget, swayWidthTarget, swayAnchorTarget, swayMixTarget,
    // Azimuth opens a SIXTH run, and will not be the last: every card added from here starts its own, because
    // appending its knob targets closes the run its dots opened. The alternative is inserting a pair earlier in
    // the enum, which re-points every cable every user has already drawn. One more branch is the cheaper price.
    azimuthDryDotTarget, azimuthWetDotTarget,
    azimuthRotationTarget, azimuthWidthTarget, azimuthAsymmetryTarget, azimuthShuffleTarget,
    azimuthShuffleHzTarget, azimuthMixTarget,
    // Ricochet's two new knobs. They go at the end like everything else, not back beside Ricochet's own block:
    // a cable is stored as a target index, so inserting one there would move every cable drawn since.
    ricochetSpreadTarget, ricochetDensityTarget,
    // WHIPLASH opens a SEVENTH run of dot pairs, exactly as the note on Azimuth's said the next card would.
    whiplashDryDotTarget, whiplashWetDotTarget,
    whiplashRateTarget, whiplashReachTarget, whiplashCycleTarget, whiplashOverlapTarget, whiplashMixTarget,
    // The two bars on WHIPLASH's screen. They arrived after the rest of its knobs, so they go here rather than
    // beside them: a target inserted mid-list re-points every cable in every session already saved.
    whiplashStartTarget, whiplashLandTarget,
    modTargetCount
};
// A card's two dots, by module index. The pairs sit together at the end of ModTarget in Module order.
// The twenty-three cards that existed when the dots were added hold one contiguous run of pairs. A card added
// since then cannot join that run -- inserting a target anywhere but the end re-points every cable already
// drawn -- so its pair is appended at the end instead and found by counting on from the first of them.
inline constexpr size_t dottedInRun = 23;
// Where the second run of pairs gives way to the third. Modules 0 to 22 count along tapeDryDotTarget, 23 to 26
// along paradoxDryDotTarget, and 27 and up along falseMemoryDryDotTarget.
inline constexpr size_t dottedInSecondRun = 27;
// And where the third gives way to the fourth. Modules 0 to 22 count along tapeDryDotTarget, 23 to 26 along
// paradoxDryDotTarget, 27 and 28 along falseMemoryDryDotTarget, and 29 and up along feralDryDotTarget.
inline constexpr size_t dottedInThirdRun = 29;
// And where the fourth gives way to the fifth: 29 and 30 count along feralDryDotTarget, 31 and up along
// swayDryDotTarget.
inline constexpr size_t dottedInFourthRun = 31;
inline constexpr size_t dottedInFifthRun = 32;
// And the sixth to the seventh: 32 counts along azimuthDryDotTarget, 33 and up along whiplashDryDotTarget.
inline constexpr size_t dottedInSixthRun = 33;
inline constexpr ModTarget dryDotTarget(size_t module)
{
    if (module < dottedInRun)
        return static_cast<ModTarget>(static_cast<int>(tapeDryDotTarget) + 2 * static_cast<int>(module));
    if (module < dottedInSecondRun)
        return static_cast<ModTarget>(static_cast<int>(paradoxDryDotTarget)
                                      + 2 * static_cast<int>(module - dottedInRun));
    if (module < dottedInThirdRun)
        return static_cast<ModTarget>(static_cast<int>(falseMemoryDryDotTarget)
                                      + 2 * static_cast<int>(module - dottedInSecondRun));
    if (module < dottedInFourthRun)
        return static_cast<ModTarget>(static_cast<int>(feralDryDotTarget)
                                      + 2 * static_cast<int>(module - dottedInThirdRun));
    if (module < dottedInFifthRun)
        return static_cast<ModTarget>(static_cast<int>(swayDryDotTarget)
                                      + 2 * static_cast<int>(module - dottedInFourthRun));
    if (module < dottedInSixthRun)
        return static_cast<ModTarget>(static_cast<int>(azimuthDryDotTarget)
                                      + 2 * static_cast<int>(module - dottedInFifthRun));
    return static_cast<ModTarget>(static_cast<int>(whiplashDryDotTarget)
                                  + 2 * static_cast<int>(module - dottedInSixthRun));
}
inline constexpr ModTarget wetDotTarget(size_t module)
{
    return static_cast<ModTarget>(static_cast<int>(dryDotTarget(module)) + 1);
}
static_assert(static_cast<int>(riptideWetDotTarget) - static_cast<int>(tapeDryDotTarget) == 45,
              "The Dry and Wet dot targets must stay one contiguous pair per module, in Module order.");
static_assert(static_cast<int>(ricochetWetDotTarget) - static_cast<int>(paradoxDryDotTarget) == 7,
              "The dot pairs of the cards added after the run must stay contiguous and in Module order.");
// What the assert above is really protecting: every late card's pair has to be where the counting lands. A new
// card's knob targets appended before its dot pair would still satisfy the span, but would send these dots to
// the wrong parameter, so each one is named here.
static_assert(dryDotTarget(22) == riptideDryDotTarget && wetDotTarget(22) == riptideWetDotTarget);
static_assert(dryDotTarget(23) == paradoxDryDotTarget && wetDotTarget(23) == paradoxWetDotTarget);
static_assert(dryDotTarget(24) == moodringDryDotTarget && wetDotTarget(24) == moodringWetDotTarget);
static_assert(dryDotTarget(25) == timeDebtDryDotTarget && wetDotTarget(25) == timeDebtWetDotTarget);
static_assert(dryDotTarget(26) == ricochetDryDotTarget && wetDotTarget(26) == ricochetWetDotTarget);
static_assert(dryDotTarget(27) == falseMemoryDryDotTarget && wetDotTarget(27) == falseMemoryWetDotTarget);
static_assert(dryDotTarget(28) == moltingDryDotTarget && wetDotTarget(28) == moltingWetDotTarget);
static_assert(static_cast<int>(moltingWetDotTarget) - static_cast<int>(falseMemoryDryDotTarget) == 3,
              "The third run of dot pairs is no longer contiguous: a target was appended between them, and the "
              "two newest cards' dots now land on whatever was inserted.");
static_assert(dryDotTarget(29) == feralDryDotTarget && wetDotTarget(29) == feralWetDotTarget);
static_assert(dryDotTarget(30) == alloyDryDotTarget && wetDotTarget(30) == alloyWetDotTarget);
static_assert(static_cast<int>(alloyWetDotTarget) - static_cast<int>(feralDryDotTarget) == 3,
              "The fourth run of dot pairs is no longer contiguous: a target was appended between them, and "
              "FERAL's and ALLOY's dots now land on whatever was inserted.");
static_assert(dryDotTarget(31) == swayDryDotTarget && wetDotTarget(31) == swayWetDotTarget);
static_assert(dryDotTarget(32) == azimuthDryDotTarget && wetDotTarget(32) == azimuthWetDotTarget);

using ModOffsets = std::array<float, modTargetCount>;
// A cable drives one copy of an effect (the first, second, ... cartridge of its type in the rack), so offsets are kept per copy.
using ModLayers = std::array<ModOffsets, cartridgeCopies>;

enum MotionPedal { motionTape, motionTremolo, motionSaturation, motionResampler, motionDelay, motionReverb, motionPedalCount };
struct MotionAmount { float drift = 0, unstable = 0; };
using MotionSettings = std::array<MotionAmount, motionPedalCount>;

// How a route uses its source. Bipolar swings both ways around the knob's setting; Positive only pushes up from it
// (the source rescaled to 0..1) and Negative only pulls down (0..-1). The depth's sign flips either.
enum class Polarity { bipolar, positive, negative };
struct Route { int target = noTarget; float depth = 0; int polarity = 0; int copy = 0; };

// How the sequencer counts a step. Percent plays whatever is drawn; Semitones and Octaves hold every step to a whole
// number of them on the pitch knob the sequencer's routes drive.
enum class StepUnit { percent, semitones, octaves };

// How many semitones a pitch knob spans from end to end; zero for a knob that is not a pitch.
constexpr float pitchSpan(int target)
{
    switch (target)
    {
        case pitchSemitonesTarget: case grainPitchTarget: return 48.f;
        case reversePitchTarget: case pitchFormantTarget: case vocoderFormantTarget: return 24.f;
        default: return 0.f;
    }
}

// What one whole unit of a step (-1..1) is worth in semitones through the first of `routes` that reaches a pitch
// knob. A route's depth is the share of half the knob's span a full step moves it, and Positive and Negative use
// half the swing of Bipolar. With no pitch route patched it reads as Pitch at full depth: 24 semitones.
inline float semitonesPerStep(const std::array<Route, 4>& routes)
{
    for (const auto& route : routes)
        if (route.target != noTarget && route.depth != 0.f)
            if (const auto span = pitchSpan(route.target); span > 0.f)
                return std::abs(route.depth) * span * (route.polarity == static_cast<int>(Polarity::bipolar) ? 1.f : .5f);
    return 24.f;
}

// The grid steps fall on, in step value (-1..1); zero when they are free (Percent).
inline float stepQuantum(int unit, const std::array<Route, 4>& routes)
{
    if (unit == static_cast<int>(StepUnit::percent))
        return 0.f;
    return (unit == static_cast<int>(StepUnit::octaves) ? 12.f : 1.f) / semitonesPerStep(routes);
}

// A step value moved to the nearest line of the grid, never past the last whole line inside -1..1.
inline float snapStep(float value, float quantum)
{
    if (quantum <= 0.f)
        return value;
    const auto last = std::floor(1.f / quantum + 1.0e-4f);
    return juce::jlimit(-last, last, std::round(value / quantum)) * quantum;
}

// What a source contributes to a route: `value` is the source as it plays (-1..1, or 0..1 for the envelope follower
// and SHAPE, which only ever go up), `unipolar` says which. Positive on a 0..1 source is the source itself.
inline float polarised(float value, int polarity, bool unipolar)
{
    const auto centred = unipolar ? value * 2.0f - 1.0f : value;
    switch (polarity)
    {
        case static_cast<int>(Polarity::positive): return (centred + 1.0f) * .5f;
        case static_cast<int>(Polarity::negative): return -(centred + 1.0f) * .5f;
        default: return centred;
    }
}
struct LfoSettings
{
    float rate = .5f;
    int shape = 0, division = 5;
    bool active = true, sync = true;
    std::array<Route, 4> routes;
};
// Envelope follower: follows the level of the plugin's input or its sidechain.
struct EnvSettings
{
    float attack = 10, release = 150, gain = 6; // ms, ms, dB
    bool sidechain = false;
    std::array<Route, 4> routes;
};

// Step sequencer: up to sixteen steps from -1 to 1, synced to the tempo.
struct SeqSettings
{
    int division = 1, length = 16;
    float glide = .1f, swing = 0;
    // The grid every step is held to (see stepQuantum); zero plays them as drawn.
    float quantum = 0;
    std::array<float, 16> steps {};
    std::array<Route, 4> routes;
};

// SHAPE: a hand-drawn envelope (see ShapeCurve.h), played over a tempo-synced length. Loop runs it round with the
// transport; Bar starts it at every bar and holds its end; Transient starts it when the ENV follower jumps (the input
// hits) and holds its end until the next hit.
struct ShapeSettings
{
    int length = 4, trigger = 0;
    ShapeTable table = bake(ShapeCurve {});
    std::array<Route, 4> routes;
};

// The XY pad's travelling path (see MorphPath.h): a Lissajous figure orbiting wherever the handle was left,
// at its own rate or locked to the transport like an LFO.
struct MorphSettings
{
    bool active = false, sync = false;
    morph::Path path;
    float rate = .5f;
    int division = 5;
};

struct ModulationSettings
{
    std::array<LfoSettings, 2> lfos;
    std::array<Route, 4> macroRoutes;
    float macro = 0;
    // The XY pad: two more macros, moved together by dragging on the pad.
    std::array<Route, 4> xRoutes, yRoutes;
    float x = 0, y = 0;
    // The travelling path the pad's handle takes when it is running. The pad's own position stays the centre it
    // orbits, so a path at rest changes nothing about how X and Y behaved before this was added.
    MorphSettings morph;
    EnvSettings env;
    SeqSettings seq;
    // Two independent SHAPE sources; the first keeps the original `shape_` parameter ids.
    std::array<ShapeSettings, 2> shapes;
};

// What the sources are doing now, for the lamps and screens in the editor.
struct ModulationActivity
{
    float lfo1 = 0, lfo2 = 0, macro = 0, envelope = 0, sequence = 0, x = 0, y = 0;
    int step = 0;
    float shape = 0, shapePhase = 0;
    float shape2 = 0, shape2Phase = 0;
};

class ModulationParameters
{
    using Value = std::atomic<float>;
    static constexpr std::array<const char*, motionPedalCount> motionNames
        { "Warbler", "Shiver", "Ember", "Bitrot", "Echolot", "Halo" };
    static constexpr std::array<const char*, motionPedalCount> motionIds
        { "tape", "tremolo", "saturation", "resampler", "delay", "reverb" };

public:
    explicit ModulationParameters(juce::AudioProcessorValueTreeState& state)
    {
        for (size_t i = 0; i < lfoParameters.size(); ++i)
        {
            const auto prefix = lfoId(i);
            auto& lfo = lfoParameters[i];
            lfo.active = state.getRawParameterValue(prefix + "active");
            lfo.shape = state.getRawParameterValue(prefix + "shape");
            lfo.rate = state.getRawParameterValue(prefix + "rate");
            lfo.sync = state.getRawParameterValue(prefix + "sync");
            lfo.division = state.getRawParameterValue(prefix + "division");
            bindRoutes(state, prefix, lfo.routes, false);
        }
        macro = state.getRawParameterValue("macro_amount");
        bindRoutes(state, "macro_", macroRoutes, true);
        padX = state.getRawParameterValue("xy_x_amount");
        padY = state.getRawParameterValue("xy_y_amount");
        bindRoutes(state, "xy_x_", xRoutes, true);
        bindRoutes(state, "xy_y_", yRoutes, true);
        pathParameters = { state.getRawParameterValue("xy_path"),
                           state.getRawParameterValue("xy_size"), state.getRawParameterValue("xy_rotation"),
                           state.getRawParameterValue("xy_x_freq"), state.getRawParameterValue("xy_y_freq"),
                           state.getRawParameterValue("xy_phase"), state.getRawParameterValue("xy_rate"),
                           state.getRawParameterValue("xy_sync"), state.getRawParameterValue("xy_division") };
        env = { state.getRawParameterValue("env_source"), state.getRawParameterValue("env_attack"),
                state.getRawParameterValue("env_release"), state.getRawParameterValue("env_gain") };
        bindRoutes(state, "env_", envRoutes, false);
        seq.division = state.getRawParameterValue("seq_division");
        seq.length = state.getRawParameterValue("seq_length");
        seq.glide = state.getRawParameterValue("seq_glide");
        seq.swing = state.getRawParameterValue("seq_swing");
        seq.unit = state.getRawParameterValue("seq_unit");
        for (size_t i = 0; i < seq.steps.size(); ++i)
            seq.steps[i] = state.getRawParameterValue("seq_step_" + slotId(i));
        bindRoutes(state, "seq_", seqRoutes, false);
        for (size_t i = 0; i < shape.size(); ++i)
        {
            shape[i] = { state.getRawParameterValue(shapeId(i) + "length"), state.getRawParameterValue(shapeId(i) + "trigger") };
            bindRoutes(state, shapeId(i), shapeRoutes[i], false);
        }
        globalMotion = bindMotion(state, "global");
        for (size_t i = 0; i < motionPedalCount; ++i)
        {
            for (int copy = 0; copy < cartridgeCopies; ++copy)
                copyMotion[static_cast<size_t>(copy)][i] = bindMotion(state, copyPrefix(copy) + juce::String(motionIds[i]));
        }
    }

    static void add(juce::AudioProcessorValueTreeState::ParameterLayout& layout)
    {
        // Starts on, because every source that existed when this was written does. A later one that must start
        // off says so rather than arriving switched on in sessions that predate it.
        const auto toggle = [&layout](const juce::String& id, const juce::String& name, bool startsOn = true)
        {
            layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { id, 1 }, name, startsOn));
        };
        const auto choice = [&layout](const juce::String& id, const juce::String& name,
                                      juce::StringArray choices, int defaultIndex)
        {
            layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { id, 1 }, name,
                                                                  std::move(choices), defaultIndex));
        };
        const auto number = [&layout](const juce::String& id, const juce::String& name, juce::NormalisableRange<float> range,
                                      float defaultValue, const char* unit = "%")
        {
            auto attributes = juce::AudioParameterFloatAttributes().withLabel(unit);
            // Percentages and milliseconds read as whole numbers everywhere (knobs, readouts, host).
            if (juce::String(unit) == "%" || juce::String(unit) == "ms")
                attributes = attributes.withStringFromValueFunction([](float v, int) { return juce::String(juce::roundToInt(v)); });
            layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { id, 1 }, name, range,
                defaultValue, attributes));
        };
        const auto addRoutes = [&](const juce::String& prefix, const juce::String& name, bool perRouteToggle, int polarity = 0)
        {
            for (size_t slot = 0; slot < 4; ++slot)
            {
                const auto suffix = slotId(slot);
                if (perRouteToggle)
                    toggle(prefix + "active_" + suffix, name + "Active " + suffix);
                choice(prefix + "target_" + suffix, name + "Target " + suffix, destinations(), noTarget);
                {
                    // Which copy of the effect the route drives. It was an on/off switch (first or second copy) before;
                    // saved sessions keep their 0 and 1.
                    juce::StringArray copies;
                    for (int copy = 1; copy <= cartridgeCopies; ++copy)
                        copies.add(juce::String(copy));
                    choice(prefix + "copy_" + suffix, name + "Copy " + suffix, copies, 0);
                }
                number(prefix + "depth_" + suffix, name + "Depth " + suffix, { -100, 100, .1f }, 0);
                // New in a later version: sessions saved without it keep each source's old behaviour (the default).
                choice(prefix + "polarity_" + suffix, name + "Polarity " + suffix, { "Bipolar", "Positive", "Negative" }, polarity);
            }
        };
        const auto addMotion = [&](const juce::String& id, const juce::String& name, float defaultValue)
        {
            number(id + "_drift", name + " Drift", { 0, 100, .1f }, defaultValue);
            number(id + "_unstable", name + " Unstable", { 0, 100, .1f }, defaultValue);
        };

        addMotion("global", "Global", 50);
        for (size_t i = 0; i < motionNames.size(); ++i)
        {
            for (int copy = 0; copy < cartridgeCopies; ++copy)
                addMotion(copyPrefix(copy) + juce::String(motionIds[i]), juce::String(motionNames[i]) + copySuffix(copy), 0);
        }

        for (size_t i = 0; i < 2; ++i)
        {
            const auto prefix = lfoId(i);
            const auto name = "LFO " + slotId(i) + " ";
            toggle(prefix + "active", name + "Active");
            choice(prefix + "shape", name + "Shape", { "Sine", "Triangle", "Square", "Random 1", "Random 2", "Random 3" }, 0);
            juce::NormalisableRange<float> rate { .1f, 20, .001f };
            rate.setSkewForCentre(2.59f);
            number(prefix + "rate", name + "Rate", rate, .5f, "Hz");
            toggle(prefix + "sync", name + "Sync");
            choice(prefix + "division", name + "Division", { "1/64", "1/32", "1/16", "1/8", "1/4", "1/2",
                    "1 Bar", "2 Bars", "4 Bars", "8 Bars" }, 5);
            addRoutes(prefix, name, false);
        }
        number("macro_amount", "Macro Amount", { 0, 100, .1f }, 50);
        addRoutes("macro_", "Macro ", true);
        // The pad starts in the middle, where it changes nothing.
        number("xy_x_amount", "XY X", { 0, 100, .1f }, 50);
        addRoutes("xy_x_", "XY X ", true);
        number("xy_y_amount", "XY Y", { 0, 100, .1f }, 50);
        addRoutes("xy_y_", "XY Y ", true);

        choice("env_source", "ENV Source", { "Input", "Sidechain" }, 0);
        juce::NormalisableRange<float> attack { .1f, 500, .1f };
        attack.setSkewForCentre(30);
        number("env_attack", "ENV Attack", attack, 10, "ms");
        juce::NormalisableRange<float> release { 5, 2000, 1 };
        release.setSkewForCentre(200);
        number("env_release", "ENV Release", release, 150, "ms");
        number("env_gain", "ENV Gain", { -12, 36, .1f }, 6, "dB");
        addRoutes("env_", "ENV ", false, 1);

        choice("seq_division", "SEQ Division", { "1/32", "1/16", "1/8", "1/4", "1/2", "1 Bar" }, 1);
        number("seq_length", "SEQ Length", { 1, 16, 1 }, 16, "steps");
        number("seq_glide", "SEQ Glide", { 0, 100, .1f }, 10);
        number("seq_swing", "SEQ Swing", { 0, 75, .1f }, 0);
        for (size_t i = 0; i < 16; ++i)
            number("seq_step_" + slotId(i), "SEQ Step " + slotId(i), { -100, 100, .1f }, 0);
        addRoutes("seq_", "SEQ ", false);

        for (size_t i = 0; i < 2; ++i)
        {
            const auto name = i == 0 ? juce::String("SHAPE ") : juce::String("SHAPE 2 ");
            choice(shapeId(i) + "length", name + "Length", { "1/16", "1/8", "1/4", "1/2", "1 Bar", "2 Bars", "4 Bars", "8 Bars" }, 4);
            choice(shapeId(i) + "trigger", name + "Trigger", { "Loop", "Bar", "Transient" }, 0);
            addRoutes(shapeId(i), name, false, 1);
        }
        // Added after the rest so no earlier parameter moves: how the sequencer counts its steps.
        choice("seq_unit", "SEQ Unit", { "%", "Semitones", "Octaves" }, 0);

        // Added after that, for the same reason: the XY pad's travelling path.
        //
        // On by default, by request. Note what that costs: a session saved before this parameter existed has no
        // stored value for it and so takes the default, which means the path starts travelling in sessions that
        // were built without one. Wherever the X or Y jack is patched, those sessions will not sound as they did
        // -- Size defaults to 45%, so the pad's output orbits rather than sitting where it was left. Switching
        // this back to false restores them.
        toggle("xy_path", "XY Path", true);
        number("xy_size", "XY Size", { 0, 100, .1f }, 45);
        // No unit. The readout double-encodes a degree sign -- it comes out "A\xc2\xb0" -- which is why the
        // imager's own rotation is unitless too; see the note on it in RackProcessor.
        number("xy_rotation", "XY Rotation", { -180, 180, .1f }, 0, "");
        number("xy_x_freq", "XY X Freq", { 1, 8, 1 }, 1);
        number("xy_y_freq", "XY Y Freq", { 1, 8, 1 }, 1);
        number("xy_phase", "XY Phase", { 0, 100, .1f }, 25);
        juce::NormalisableRange<float> pathRate { .01f, 20, .001f };
        pathRate.setSkewForCentre(1.0f);
        number("xy_rate", "XY Rate", pathRate, .25f, "Hz");
        toggle("xy_sync", "XY Sync", true);
        choice("xy_division", "XY Division", { "1/64", "1/32", "1/16", "1/8", "1/4", "1/2",
                "1 Bar", "2 Bars", "4 Bars", "8 Bars" }, 6);
    }

    // Where the processor publishes each SHAPE curve the user drew.
    void setShapeSource(size_t index, const ShapeTableExchange* source) { shapeSource[index] = source; }

    ModulationSettings settings() const
    {
        ModulationSettings output;
        for (size_t i = 0; i < lfoParameters.size(); ++i)
        {
            const auto& lfo = lfoParameters[i];
            output.lfos[i] = { raw(lfo.rate), bounded(lfo.shape, 5), bounded(lfo.division, 9),
                               raw(lfo.active) > .5f, raw(lfo.sync) > .5f, readRoutes(lfo.routes) };
        }
        output.macro = raw(macro) * .02f - 1;
        output.macroRoutes = readRoutes(macroRoutes);
        output.x = raw(padX) * .02f - 1;
        output.y = raw(padY) * .02f - 1;
        output.xRoutes = readRoutes(xRoutes);
        output.yRoutes = readRoutes(yRoutes);
        output.morph.active = raw(pathParameters.active) > .5f;
        output.morph.sync = raw(pathParameters.sync) > .5f;
        output.morph.rate = raw(pathParameters.rate);
        output.morph.division = bounded(pathParameters.division, 9);
        // There is no parameter for the chosen figure. Pressing one in the picker writes the two frequencies and
        // the phase, exactly as pressing a ready-made shape writes a curve, and the picker reads back which
        // figure the knobs are sitting on. That keeps one source of truth and leaves the knobs free of a mode.
        {
            output.morph.path.xFreq = juce::jlimit(1, 8, static_cast<int>(std::lround(raw(pathParameters.xFreq))));
            output.morph.path.yFreq = juce::jlimit(1, 8, static_cast<int>(std::lround(raw(pathParameters.yFreq))));
            output.morph.path.phase = raw(pathParameters.phase) * .01f;
            output.morph.path.size = raw(pathParameters.size) * .01f;
            output.morph.path.rotation = raw(pathParameters.rotation);
        }
        output.env = { raw(env.attack), raw(env.release), raw(env.gain), raw(env.source) > .5f, readRoutes(envRoutes) };
        output.seq.division = bounded(seq.division, 5);
        output.seq.length = juce::jlimit(1, 16, static_cast<int>(std::lround(raw(seq.length))));
        output.seq.glide = raw(seq.glide) * .01f;
        output.seq.swing = raw(seq.swing) * .01f;
        for (size_t i = 0; i < seq.steps.size(); ++i)
            output.seq.steps[i] = raw(seq.steps[i]) * .01f;
        output.seq.routes = readRoutes(seqRoutes);
        output.seq.quantum = stepQuantum(bounded(seq.unit, 2), output.seq.routes);
        for (size_t i = 0; i < shape.size(); ++i)
        {
            output.shapes[i].length = bounded(shape[i].length, 7);
            output.shapes[i].trigger = bounded(shape[i].trigger, 2);
            output.shapes[i].routes = readRoutes(shapeRoutes[i]);
            if (shapeSource[i] != nullptr)
                shapeSource[i]->tryLoad(shapeTable[i]);
            output.shapes[i].table = shapeTable[i];
        }
        return output;
    }

    MotionSettings motion(int layer = 0) const
    {
        MotionSettings result;
        const auto globalDrift = raw(globalMotion.drift) * .0002f;
        const auto globalUnstable = raw(globalMotion.unstable) * .0002f;
        const auto& bank = copyMotion[static_cast<size_t>(juce::jlimit(0, cartridgeCopies - 1, layer))];
        for (size_t i = 0; i < bank.size(); ++i)
            result[i] = { raw(bank[i].drift) * globalDrift, raw(bank[i].unstable) * globalUnstable };
        return result;
    }

private:
    struct MotionValues { const Value* drift; const Value* unstable; };
    struct RouteValues { const Value* target; const Value* depth; const Value* active; const Value* polarity; const Value* copy; };
    struct LfoValues
    {
        const Value* active;
        const Value* shape;
        const Value* rate;
        const Value* sync;
        const Value* division;
        std::array<RouteValues, 4> routes;
    };

    static juce::String slotId(size_t index) { return juce::String(static_cast<int>(index + 1)); }
    static juce::String lfoId(size_t index) { return "lfo_" + slotId(index) + "_"; }
    // The first SHAPE keeps its original ids so earlier sessions and automation still find it.
    static juce::String shapeId(size_t index) { return index == 0 ? "shape_" : "shape2_"; }
    static juce::StringArray destinations()
    {
        juce::StringArray names { "None", "Warbler Depth", "Warbler Wow Rate", "Shiver Depth", "Shiver Rate", "Ember Drive",
                 "Ember Mix", "Bitrot Drive", "Bitrot Rate", "Mirage Depth", "Mirage Saturation", "Mirage Mix",
                 "Echolot Feedback", "Echolot Saturation", "Echolot Mix", "Rewind Forward", "Rewind Pitch", "Rewind Mix",
                 "Halo Decay", "Halo Mix", "Taffy Ratio", "Taffy Cycle", "Taffy Mix",
                 "Camcorder Wear", "Camcorder Tracking", "Camcorder Wobble", "Camcorder Mix",
                 "Warbler Flutter Rate", "Warbler Flutter Amount", "Shiver Shape", "Ember Frequency",
                 "Ember Tone", "Bitrot Jitter", "Mirage Rate", "Mirage Width", "Echolot Analog",
                 "Rewind HPF", "Halo Size", "Halo Pre Delay",
                 "Swarm Size", "Swarm Density", "Swarm Pitch", "Swarm Mix",
                 "Swarm Position", "Swarm Feedback", "Swarm Window", "Swarm Pitch Random", "Swarm Size Random",
                 "Swarm Density Random", "Swarm Width", "Swarm Offset", "Swarm Voices", "Swarm Stretch Speed",
                 "Swarm Tone LPF", "Swarm Tone HPF",
                 "Prism Amount", "Prism Tone", "Prism Mix",
                 "Postcard Width", "Postcard Mix",
                 "Windharp Decay", "Windharp Tone", "Windharp Mix", "Choirbot Formant", "Choirbot Mix",
                 "Postcard Dry", "Shifty Pitch", "Shifty Formant", "Shifty Mix",
                 "Destructor Drive", "Destructor Tone", "Destructor Mix",
                 "Tonewheel Low Gain", "Tonewheel Mid 1 Gain", "Tonewheel Mid 2 Gain", "Tonewheel High Gain",
                 "Tonewheel Mid 1 Freq", "Tonewheel Mid 2 Freq", "Slurry Cutoff", "Slurry Resonance", "Slurry Drive",
                 "Echolot Feedback R",
                 "Warbler Aged Color", "Warbler Noise Gain", "Warbler Dropout Rate", "Warbler Dropout Depth",
                 "Mirage Analog", "Echolot Warp", "Echolot Time", "Echolot Time R", "Echolot HPF", "Echolot LPF",
                 "Echolot Mod Rate", "Echolot Mod Depth", "Rewind LPF",
                 "Halo Early Late", "Halo HPF", "Halo LPF", "Halo Mod Rate", "Halo Mod Depth", "Halo Saturation",
                 "Taffy Start", "Taffy Land", "Taffy Overlap", "Swarm HPF", "Swarm LPF",
                 "Bitrot Bits", "Bitrot Starve", "Bitrot Skew", "Bitrot Stutter",
                 "Windharp Spread", "Windharp Width", "Choirbot Response", "Choirbot Sibilance",
                 "Shifty Fine", "Shifty Glide", "Destructor Level", "Destructor Bias", "Destructor Tight",
                 "Destructor Gate", "Tonewheel Low Freq", "Tonewheel Mid 1 Q", "Tonewheel Mid 2 Q",
                 "Tonewheel High Freq", "Tonewheel Output", "Slurry Mix",
                 "Windharp Gain",
                 // Everything below was appended to ModTarget after Windharp Gain and never named here, so the
                 // choice list was shorter than the enum: a cable dropped on any of these knobs set an index the
                 // choice parameter could not hold and clamped to the last name in the list, patching Windharp
                 // Gain instead. That took in all of Prism's Smear, the whole of Clutch, Pigment, SONIC CELL and
                 // Riptide, and both dots on every card -- every knob of the last five cards was unpatchable.
                 "Prism Smear Tilt", "Prism Smear Blur", "Prism Smear Shimmer",
                 "Clutch Threshold", "Clutch Ratio", "Clutch Attack", "Clutch Release", "Clutch Makeup",
                 "Clutch Lean", "Clutch Bloom", "Clutch Split", "Clutch Crossover", "Clutch Ghost",
                 "Clutch Drive", "Clutch Mix",
                 "Pigment Depth", "Pigment Scan", "Pigment Focus", "Pigment Tilt", "Pigment Drive", "Pigment Mix",
                 "Sonic Cell Mutation", "Sonic Cell Distance", "Sonic Cell Motion", "Sonic Cell Evolve",
                 "Sonic Cell Punch", "Sonic Cell Mix",
                 "Riptide Spread", "Riptide Tilt", "Riptide Reverse", "Riptide Span", "Riptide Grip",
                 "Riptide Mix" };
        // The two dots on every card, Dry then Wet in Module order, named from the cards themselves so a card
        // that is ever renamed cannot leave a stale name behind in this list. Only the cards whose dots form the
        // contiguous target run: a card added since then has its pair appended at the end of this list, with its
        // targets appended at the end of the enum, so neither run can be extended without re-pointing cables a
        // user has already patched.
        for (size_t module = 0; module < dottedInRun; ++module)
        {
            names.add(juce::String(effectNames[module].name) + " Dry Level");
            names.add(juce::String(effectNames[module].name) + " Wet Level");
        }
        names.add("Pigment Excite");
        names.add("Pigment Texture");
        names.add("Sonic Cell Transport");
        names.add("Pigment Follow");
        names.add("Prism Low");
        names.add("Prism High");
        for (const auto* knob : { "Recast", "Fold", "Pulse", "Weave", "Mix", "Root", "Tilt", "Trim" })
            names.add(juce::String("Paradox ") + knob);
        for (const auto* knob : { "Flip", "Grip", "Body", "Sift", "Mix" })
            names.add(juce::String("Moodring ") + knob);
        // The two late cards' dots, in the same order their targets are declared in.
        names.add("Paradox Dry Level");
        names.add("Paradox Wet Level");
        names.add("Moodring Dry Level");
        names.add("Moodring Wet Level");
        names.add("Time Debt Dry Level");
        names.add("Time Debt Wet Level");
        names.add("Ricochet Dry Level");
        names.add("Ricochet Wet Level");
        for (const auto* knob : { "Borrow", "Pressure", "Repay", "Landing", "Texture", "Mix" })
            names.add(juce::String("Time Debt ") + knob);
        for (const auto* knob : { "Population", "Speed", "Collision", "Instability", "Lifetime", "Mix" })
            names.add(juce::String("Ricochet ") + knob);
        // The third run of dots, then their knobs, in the order the targets are declared in.
        names.add("False Memory Dry Level");
        names.add("False Memory Wet Level");
        names.add("Molting Dry Level");
        names.add("Molting Wet Level");
        for (const auto* knob : { "Forget", "Rearrange", "Inherit", "Mix" })
            names.add(juce::String("False Memory ") + knob);
        for (const auto* knob : { "Mutation", "Stages", "Lifetime", "Scatter", "Mix" })
            names.add(juce::String("Molting ") + knob);
        // FALSE MEMORY's voicing controls, appended after the card's first audition.
        for (const auto* knob : { "Texture", "Tone", "Reverse" })
            names.add(juce::String("False Memory ") + knob);
        // The fourth run of dots, then their knobs, in the order the targets are declared in.
        names.add("Feral Dry Level");
        names.add("Feral Wet Level");
        names.add("Alloy Dry Level");
        names.add("Alloy Wet Level");
        for (const auto* knob : { "Obedience", "Tension", "Fracture", "Body", "Mix", "Sensitivity" })
            names.add(juce::String("Feral ") + knob);
        for (const auto* knob : { "Reaction", "Connections", "Purity", "Weight", "Mix", "Asymmetry" })
            names.add(juce::String("Alloy ") + knob);
        names.add("False Memory Space");
        for (const auto* knob : { "Size", "Decay", "Pre Delay", "Low Cut", "High Cut" })
            names.add(juce::String("Postcard ") + knob);
        names.add("Clutch Knee");
        names.add("Pigment Resonance");
        names.add("Sonic Cell Bass Anchor");
        names.add("Molting Protect");
        names.add("Feral In Trim");
        names.add("Feral Out Trim");
        names.add("Alloy In Trim");
        names.add("Alloy Out Trim");
        names.add("Sway Dry Level");
        names.add("Sway Wet Level");
        for (const auto* knob : { "Pan", "Width", "Anchor", "Mix" })
            names.add(juce::String("Sway ") + knob);
        names.add("Azimuth Dry Level");
        names.add("Azimuth Wet Level");
        for (const auto* knob : { "Rotation", "Width", "Asymmetry", "Shuffle", "Shuffle Freq", "Mix" })
            names.add(juce::String("Azimuth ") + knob);
        names.add("Ricochet Spread");
        names.add("Ricochet Density");
        names.add("Whiplash Dry Level");
        names.add("Whiplash Wet Level");
        for (const auto* knob : { "Rate", "Reach", "Cycle", "Overlap", "Mix", "Start", "Land" })
            names.add(juce::String("Whiplash ") + knob);
        // One name per target, or a cable lands on the wrong knob. The editor's own test walks every target and
        // checks each name against the parameter it is meant to drive; this catches the count on the spot.
        jassert(names.size() == static_cast<int>(modTargetCount));
        return names;
    }

    static float raw(const Value* p) { return p->load(std::memory_order_relaxed); }
    static int bounded(const Value* p, int maximum) { return juce::jlimit(0, maximum, static_cast<int>(std::lround(raw(p)))); }
    static MotionValues bindMotion(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
    {
        return { state.getRawParameterValue(prefix + "_drift"), state.getRawParameterValue(prefix + "_unstable") };
    }

    static void bindRoutes(juce::AudioProcessorValueTreeState& state, const juce::String& prefix,
                           std::array<RouteValues, 4>& routes, bool perRouteToggle)
    {
        for (size_t slot = 0; slot < routes.size(); ++slot)
        {
            const auto suffix = slotId(slot);
            routes[slot] = { state.getRawParameterValue(prefix + "target_" + suffix),
                             state.getRawParameterValue(prefix + "depth_" + suffix),
                             perRouteToggle ? state.getRawParameterValue(prefix + "active_" + suffix) : nullptr,
                             state.getRawParameterValue(prefix + "polarity_" + suffix),
                             state.getRawParameterValue(prefix + "copy_" + suffix) };
        }
    }

    static std::array<Route, 4> readRoutes(const std::array<RouteValues, 4>& routes)
    {
        std::array<Route, 4> result;
        for (size_t i = 0; i < routes.size(); ++i)
        {
            const auto& r = routes[i];
            if (r.active == nullptr || raw(r.active) > .5f)
                result[i] = { bounded(r.target, modTargetCount - 1), raw(r.depth) * .005f, bounded(r.polarity, 2),
                            r.copy != nullptr ? bounded(r.copy, cartridgeCopies - 1) : 0 };
        }
        return result;
    }

    struct EnvValues { const Value* source; const Value* attack; const Value* release; const Value* gain; };
    struct SeqValues
    {
        const Value* division = nullptr;
        const Value* length = nullptr;
        const Value* glide = nullptr;
        const Value* swing = nullptr;
        const Value* unit = nullptr;
        std::array<const Value*, 16> steps {};
    };

    std::array<LfoValues, 2> lfoParameters {};
    std::array<RouteValues, 4> macroRoutes {}, envRoutes {}, seqRoutes {}, xRoutes {}, yRoutes {};
    std::array<std::array<RouteValues, 4>, 2> shapeRoutes {};
    struct ShapeValues { const Value* length = nullptr; const Value* trigger = nullptr; };
    std::array<ShapeValues, 2> shape {};
    std::array<const ShapeTableExchange*, 2> shapeSource {};
    // The last tables read whole; kept when a read catches the editor mid-write.
    mutable std::array<ShapeTable, 2> shapeTable { bake(ShapeCurve {}), bake(ShapeCurve {}) };
    const Value* macro = nullptr;
    const Value* padX = nullptr;
    const Value* padY = nullptr;
    struct PathValues
    {
        const Value* active = nullptr; const Value* size = nullptr;
        const Value* rotation = nullptr; const Value* xFreq = nullptr; const Value* yFreq = nullptr;
        const Value* phase = nullptr; const Value* rate = nullptr; const Value* sync = nullptr;
        const Value* division = nullptr;
    };
    PathValues pathParameters;
    EnvValues env {};
    SeqValues seq {};
    MotionValues globalMotion {};
    std::array<std::array<MotionValues, motionPedalCount>, cartridgeCopies> copyMotion {};
};

class Modulation
{
public:
    void prepare(double rate, ModulationSettings controls)
    {
        sampleRate = rate;
        tempo = 120;
        clocks = {};
        pathClock = {};
        sequencer = {};
        shapers = {};
        for (auto& shaper : shapers)
            shaper.cycles = 1;
        shaperArmed = { true, true };
        envelope = 0;
        remaining = 0;
        beginBlock(controls, nullptr);
        current = evaluate(0);
    }

    void beginBlock(ModulationSettings config, const juce::AudioPlayHead* playHead)
    {
        controls = config;
        std::optional<double> ppq, barStart;
        double beatsPerBar = 4;
        if (playHead != nullptr)
        {
            if (const auto position = playHead->getPosition())
            {
                if (const auto bpm = position->getBpm(); bpm && std::isfinite(*bpm) && *bpm > 0)
                    tempo = *bpm;
                if (const auto time = position->getTimeSignature(); time && time->numerator > 0 && time->denominator > 0)
                    beatsPerBar = 4.0 * time->numerator / time->denominator;
                if (const auto p = position->getPpqPosition(); position->getIsPlaying() && p && std::isfinite(*p))
                {
                    ppq = *p;
                    if (const auto bar = position->getPpqPositionOfLastBarStart(); bar && std::isfinite(*bar))
                        barStart = *bar;
                }
            }
        }
        bool clockRoutes = false;
        for (size_t i = 0; i < clocks.size(); ++i)
        {
            auto& clock = clocks[i];
            const auto& lfo = controls.lfos[i];
            constexpr std::array barMultipliers { 1.0, 2.0, 4.0, 8.0 };
            const auto beats = lfo.division < 6 ? beatsForDivision(lfo.division, 0)
                                               : beatsPerBar * barMultipliers[static_cast<size_t>(lfo.division - 6)];
            clock.step = lfo.sync ? tempo / (60.0 * beats * sampleRate) : lfo.rate / sampleRate;
            if (lfo.sync && ppq)
                clock.cycles = *ppq / beats;
            clock.routed = lfo.active && hasValidRoute(lfo.routes);
            clockRoutes = clockRoutes || clock.routed;
        }
        {
            // The pad's path counts turns the way an LFO counts cycles, synced or free, so a figure locked to
            // 1 Bar closes exactly on the bar.
            const auto& morphing = config.morph;
            constexpr std::array barMultipliers { 1.0, 2.0, 4.0, 8.0 };
            const auto beats = morphing.division < 6 ? beatsForDivision(morphing.division, 0)
                                                     : beatsPerBar * barMultipliers[static_cast<size_t>(morphing.division - 6)];
            pathClock.step = morphing.sync ? tempo / (60.0 * beats * sampleRate) : morphing.rate / sampleRate;
            if (morphing.sync && ppq)
                pathClock.cycles = *ppq / beats;
            // The path only has to run when it is on and the pad feeds something; its reach being zero leaves it
            // sitting on the centre, which is what the pad alone already does.
            pathClock.routed = morphing.active && morphing.path.size > 0
                            && (hasValidRoute(config.xRoutes) || hasValidRoute(config.yRoutes));
            clockRoutes = clockRoutes || pathClock.routed;
        }
        {
            constexpr std::array stepBeats { .125, .25, .5, 1.0, 2.0 };
            const auto beats = config.seq.division < 5 ? stepBeats[static_cast<size_t>(config.seq.division)] : beatsPerBar;
            sequencer.step = tempo / (60.0 * beats * sampleRate);
            if (ppq)
                sequencer.cycles = *ppq / beats;
            sequencer.routed = hasValidRoute(config.seq.routes);
        }
        {
            constexpr std::array lengthBeats { .25, .5, 1.0, 2.0 };
            constexpr std::array lengthBars { 1.0, 2.0, 4.0, 8.0 };
            for (size_t i = 0; i < shapers.size(); ++i)
            {
                auto& shaper = shapers[i];
                const auto& shape = config.shapes[i];
                const auto length = juce::jlimit(0, 7, shape.length);
                const auto beats = length < 4 ? lengthBeats[static_cast<size_t>(length)]
                                              : beatsPerBar * lengthBars[static_cast<size_t>(length - 4)];
                shaper.step = tempo / (60.0 * beats * sampleRate);
                shaper.routed = hasValidRoute(shape.routes);
                if (shape.trigger == 0 && ppq)
                    shaper.cycles = *ppq / beats;
                else if (shape.trigger == 1 && ppq)
                    shaper.cycles = (*ppq - barStart.value_or(0.0)) / beats;
            }
        }
        const auto toCoefficient = [this](float milliseconds)
        {
            return static_cast<float>(std::exp(-1.0 / (sampleRate * juce::jmax(.05f, milliseconds) * .001)));
        };
        attackCoefficient = toCoefficient(config.env.attack);
        releaseCoefficient = toCoefficient(config.env.release);
        envelopeGain = juce::Decibels::decibelsToGain(config.env.gain);
        routed = clockRoutes || (restless(config.macro, config.macroRoutes) && hasValidRoute(config.macroRoutes))
              || sequencer.routed || shapers[0].routed || shapers[1].routed
              // A running path moves both axes even with the handle parked dead centre, where `restless` reads
              // the pad as still. Without this the engine sleeps and the path never turns.
              || (pathClock.routed && (hasValidRoute(config.xRoutes) || hasValidRoute(config.yRoutes)))
              || (restless(config.x, config.xRoutes) && hasValidRoute(config.xRoutes))
              || (restless(config.y, config.yRoutes) && hasValidRoute(config.yRoutes))
              || hasValidRoute(config.env.routes);
        if (!routed)
        {
            current = {};
            remaining = 0;
        }
    }

    bool update(int offset)
    {
        if (!routed || remaining-- > 0)
            return false;
        // Transient trigger: the ENV follower jumping over half way starts the curve again; it re-arms once the
        // level has fallen back under a fifth.
        for (size_t i = 0; i < shapers.size(); ++i)
            if (controls.shapes[i].trigger == 2)
            {
                if (shaperArmed[i] && envelope > .5f)
                {
                    shapers[i].cycles = -shapers[i].step * offset;
                    shaperArmed[i] = false;
                }
                else if (envelope < .2f)
                    shaperArmed[i] = true;
            }
        remaining = controlInterval - 1;
        const auto values = evaluate(offset);
        if (values == current)
            return false;
        current = values;
        return true;
    }

    // Feeds the envelope follower one sample's level (the louder channel, before any gain).
    void feed(float level)
    {
        const auto target = juce::jmin(1.0f, std::abs(level) * envelopeGain);
        const auto coefficient = target > envelope ? attackCoefficient : releaseCoefficient;
        envelope = target + coefficient * (envelope - target);
    }

    void endBlock(int samples)
    {
        // Publish what each source is doing at the end of the block for the editor's lamps and screens.
        for (size_t i = 0; i < clocks.size(); ++i)
            published[i].store(controls.lfos[i].active ? waveform(controls.lfos[i].shape, clocks[i].cycles, i) : 0.0f,
                               std::memory_order_relaxed);
        published[2].store(controls.macro, std::memory_order_relaxed);
        {
            // The pad draws its handle from these, so they carry where the path has actually reached rather than
            // where the handle was dragged to.
            const auto travelled = pathAt(pathClock.cycles);
            published[5].store(juce::jlimit(-1.f, 1.f, controls.x + travelled.x), std::memory_order_relaxed);
            published[6].store(juce::jlimit(-1.f, 1.f, controls.y + travelled.y), std::memory_order_relaxed);
        }
        published[3].store(envelope, std::memory_order_relaxed);
        const auto [step, value] = sequence(sequencer.cycles);
        published[4].store(value, std::memory_order_relaxed);
        publishedStep.store(step, std::memory_order_relaxed);
        for (size_t i = 0; i < shapers.size(); ++i)
        {
            publishedShapePhase[i].store(static_cast<float>(shapePhase(i, shapers[i].cycles)), std::memory_order_relaxed);
            published[i == 0 ? 7 : 8].store(shapeValue(i, shapers[i].cycles), std::memory_order_relaxed);
            shapers[i].cycles += shapers[i].step * samples;
        }
        for (auto& clock : clocks)
            clock.cycles += clock.step * samples;
        pathClock.cycles += pathClock.step * samples;
        sequencer.cycles += sequencer.step * samples;
    }

    ModulationActivity activity() const
    {
        return { published[0].load(std::memory_order_relaxed), published[1].load(std::memory_order_relaxed),
                 published[2].load(std::memory_order_relaxed), published[3].load(std::memory_order_relaxed),
                 published[4].load(std::memory_order_relaxed), published[5].load(std::memory_order_relaxed),
                 published[6].load(std::memory_order_relaxed), publishedStep.load(std::memory_order_relaxed),
                 published[7].load(std::memory_order_relaxed), publishedShapePhase[0].load(std::memory_order_relaxed),
                 published[8].load(std::memory_order_relaxed), publishedShapePhase[1].load(std::memory_order_relaxed) };
    }

    const ModOffsets& offsets(int layer = 0) const { return current[static_cast<size_t>(layer)]; }

    bool changes(ModTarget target, int layer = 0) const
    {
        const auto matches = [target, layer](const Route& route)
        { return route.target == target && route.depth != 0 && route.copy == layer; };
        for (size_t i = 0; i < clocks.size(); ++i)
            if (clocks[i].routed && std::any_of(controls.lfos[i].routes.begin(), controls.lfos[i].routes.end(), matches))
                return true;
        return (restless(controls.macro, controls.macroRoutes) && std::any_of(controls.macroRoutes.begin(), controls.macroRoutes.end(), matches))
            || (pathClock.routed && (std::any_of(controls.xRoutes.begin(), controls.xRoutes.end(), matches)
                                  || std::any_of(controls.yRoutes.begin(), controls.yRoutes.end(), matches)))
            || (restless(controls.x, controls.xRoutes) && std::any_of(controls.xRoutes.begin(), controls.xRoutes.end(), matches))
            || (restless(controls.y, controls.yRoutes) && std::any_of(controls.yRoutes.begin(), controls.yRoutes.end(), matches))
            || std::any_of(controls.env.routes.begin(), controls.env.routes.end(), matches)
            || std::any_of(controls.seq.routes.begin(), controls.seq.routes.end(), matches)
            || std::any_of(controls.shapes[0].routes.begin(), controls.shapes[0].routes.end(), matches)
            || std::any_of(controls.shapes[1].routes.begin(), controls.shapes[1].routes.end(), matches);
    }

private:
    struct Clock { double cycles = 0, step = 0; bool routed = false; };
    static constexpr int controlInterval = 32;

    // A manual source at its centre adds nothing to a bipolar route, but a Positive or Negative one still sits at
    // half of its range there.
    static bool restless(float source, const std::array<Route, 4>& routes)
    {
        return source != 0 || std::any_of(routes.begin(), routes.end(), [](const Route& r) { return r.polarity != 0; });
    }

    static bool hasValidRoute(const std::array<Route, 4>& routes)
    {
        return std::any_of(routes.begin(), routes.end(), [](const Route& r) { return r.target != noTarget && r.depth != 0; });
    }

    static float random(std::int64_t cycle, size_t source)
    {
        auto value = static_cast<std::uint64_t>(cycle) ^ ((source + 1) * UINT64_C(0x9e3779b97f4a7c15));
        value = (value ^ (value >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
        value = (value ^ (value >> 27)) * UINT64_C(0x94d049bb133111eb);
        return static_cast<float>((value ^ (value >> 31)) >> 40) / 8388608.0f - 1.0f;
    }

    static float waveform(int shape, double cycles, size_t source)
    {
        const auto cycle = std::floor(cycles);
        const auto phase = static_cast<float>(cycles - cycle);
        switch (shape)
        {
            case 1: return 1.0f - 4.0f * std::abs(phase - .5f);
            case 2: return phase < .5f ? 1.0f : -1.0f;
            case 3: return random(static_cast<std::int64_t>(cycle), source);
            case 4:
            case 5:
            {
                const auto index = static_cast<std::int64_t>(cycle);
                const auto weight = shape == 4 ? phase : phase*phase*(3-2*phase);
                return std::lerp(random(index, source), random(index + 1, source), weight);
            }
            default: return static_cast<float>(std::sin(juce::MathConstants<double>::twoPi * phase));
        }
    }

    // Where the path has reached, or the centre when it is not running.
    morph::Point pathAt(double turns) const
    {
        return pathClock.routed ? morph::at(controls.morph.path, turns) : morph::Point {};
    }

    ModLayers evaluate(int offset) const
    {
        ModLayers result {};
        const auto add = [&result](const std::array<Route, 4>& routes, float source, bool unipolar = false)
        {
            for (const auto& route : routes)
                if (route.target != noTarget)
                    result[static_cast<size_t>(route.copy)][static_cast<size_t>(route.target)] += route.depth * polarised(source, route.polarity, unipolar);
        };
        for (size_t i = 0; i < clocks.size(); ++i)
            if (clocks[i].routed)
                add(controls.lfos[i].routes, waveform(controls.lfos[i].shape, clocks[i].cycles + clocks[i].step * offset, i));
        add(controls.macroRoutes, controls.macro);
        // The handle is the centre and the path orbits it, so the two add. Clamped because a handle parked in a
        // corner with a wide path would otherwise drive past what dragging alone can reach.
        const auto travelled = pathAt(pathClock.cycles + pathClock.step * offset);
        add(controls.xRoutes, juce::jlimit(-1.f, 1.f, controls.x + travelled.x));
        add(controls.yRoutes, juce::jlimit(-1.f, 1.f, controls.y + travelled.y));
        add(controls.env.routes, envelope, true);
        if (sequencer.routed)
            add(controls.seq.routes, sequence(sequencer.cycles + sequencer.step * offset).second);
        for (size_t i = 0; i < shapers.size(); ++i)
            if (shapers[i].routed)
                add(controls.shapes[i].routes, shapeValue(i, shapers[i].cycles + shapers[i].step * offset), true);
        return result;
    }

    // The step playing at `position` (counted in steps) and the sequencer's value there. Swing delays every second
    // step; glide slides from the previous step's value over that share of the step.
    std::pair<int, float> sequence(double position) const
    {
        const auto& seq = controls.seq;
        const auto length = juce::jlimit(1, 16, seq.length);
        const auto late = static_cast<double>(juce::jlimit(0.0f, .75f, seq.swing)) * .5;
        const auto pair = std::floor(position / 2.0);
        const auto within = position - pair * 2.0;
        const auto second = within >= 1.0 + late;
        const auto u = static_cast<float>(second ? (within - 1.0 - late) / (1.0 - late) : within / (1.0 + late));
        const auto count = static_cast<std::int64_t>(pair) * 2 + (second ? 1 : 0);
        const auto index = static_cast<int>(((count % length) + length) % length);
        const auto current = snapStep(seq.steps[static_cast<size_t>(index)], seq.quantum);
        if (seq.glide <= .001f)
            return { index, current };
        const auto previous = snapStep(seq.steps[static_cast<size_t>((index + length - 1) % length)], seq.quantum);
        const auto t = juce::jlimit(0.0f, 1.0f, u / seq.glide);
        return { index, std::lerp(previous, current, t * t * (3.0f - 2.0f * t)) };
    }

    // Where in the curve the SHAPE source is: looping goes round, Bar and Transient stop at the end and hold it.
    double shapePhase(size_t index, double cycles) const
    {
        if (controls.shapes[index].trigger == 0)
            return cycles - std::floor(cycles);
        return juce::jlimit(0.0, 1.0, cycles);
    }

    float shapeValue(size_t index, double cycles) const { return lookUp(controls.shapes[index].table, shapePhase(index, cycles)); }

    ModulationSettings controls;
    std::array<Clock, 2> clocks;
    Clock sequencer;
    std::array<Clock, 2> shapers;
    // The XY pad's travelling path. One clock, because both axes are read off the same turn.
    Clock pathClock;
    std::array<bool, 2> shaperArmed { true, true };
    std::array<std::atomic<float>, 2> publishedShapePhase {};
    float envelope = 0, attackCoefficient = 0, releaseCoefficient = 0, envelopeGain = 1;
    std::array<std::atomic<float>, 9> published {};
    std::atomic<int> publishedStep { 0 };
    ModLayers current {};
    double sampleRate = 48000, tempo = 120;
    int remaining = 0;
    bool routed = false;
};

struct MotionFrame { float drift = 0, positiveDrift = 0, unstable = 0; };
using MotionFrames = std::array<MotionFrame, motionPedalCount>;

class AnalogMotion
{
public:
    void prepare(double rate, const MotionSettings& controls)
    {
        sampleRate = rate;
        phase = 0;
        position = duration = 0;
        wait = rate * 3.5;
        random.setSeed(juce::Random::getSystemRandom().nextInt64());
        for (size_t i = 0; i < drift.size(); ++i)
        {
            initialise(drift[i], rate, controls[i].drift, .025);
            initialise(unstable[i], rate, controls[i].unstable, .025);
        }
        setTargets(controls);
    }

    void setTargets(const MotionSettings& controls)
    {
        active = false;
        for (size_t i = 0; i < drift.size(); ++i)
        {
            drift[i].setTargetValue(controls[i].drift);
            unstable[i].setTargetValue(controls[i].unstable);
            active = active || controls[i].drift != 0 || controls[i].unstable != 0
                            || drift[i].getCurrentValue() != 0 || unstable[i].getCurrentValue() != 0;
        }
    }

    MotionFrames next()
    {
        MotionFrames frames {};
        if (!active)
            return frames;

        const auto triangle = static_cast<float>(1 - 4 * std::abs(phase - .5));
        phase += .23 / sampleRate;
        phase -= std::floor(phase);
        auto burst = 0.0f;
        if (position < duration)
        {
            const auto envelope = static_cast<float>(.5 - .5 * std::cos(juce::MathConstants<double>::twoPi * position / duration));
            burst = sign * envelope;
            ++position;
        }
        else if (--wait <= 0)
        {
            position = 0;
            duration = sampleRate * (.95 + .95 * random.nextFloat());
            wait = sampleRate * (2.6 + 3.1 * random.nextFloat());
            sign = random.nextBool() ? 1.0f : -1.0f;
        }
        for (size_t i = 0; i < drift.size(); ++i)
        {
            const auto depth = drift[i].getNextValue();
            frames[i] = { depth * triangle, depth * (1 + triangle), unstable[i].getNextValue() * burst };
        }
        return frames;
    }

private:
    std::array<juce::SmoothedValue<float>, motionPedalCount> drift, unstable;
    juce::Random random;
    double sampleRate = 48000, phase = 0, position = 0, duration = 0, wait = 0;
    float sign = 1;
    bool active = false;
};
}
