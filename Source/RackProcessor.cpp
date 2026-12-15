#include "Effects.h"
#include "GlobalEffects.h"
#include "Modulation.h"
#include "PresetFile.h"
#include "CartridgeCopies.h"
#include "RackEditor.h"
#include "licensing/LicenseManager.h"
#include "RackPresets.h"
#include "PresetLibrary.h"
#include "ReverseReverb.h"
#include "SpatialEffects.h"
#include "TapeDsp.h"
#include "TapeTexture.h"
#include "TimeStretch.h"
#include "VhsDegrade.h"
#include "Granular.h"
#include "Spectral.h"
#include "Convolver.h"
#include "Resonator.h"
#include "Vocoder.h"
#include "PitchShifter.h"
#include "Destructor.h"
#include "Tonewheel.h"
#include "Clutch.h"
#include "SonicCell.h"
#include "Riptide.h"
#include "Paradox.h"
#include "Moodring.h"
#include "TimeDebt.h"
#include "Alloy.h"
#include "Sway.h"
#include "Azimuth.h"
#include "Whiplash.h"
#include "Feral.h"
#include "Ricochet.h"
#include "FalseMemory.h"
#include "Molting.h"
#include "EffectNames.h"
#include "Slurry.h"
#include "TapeTransport.h"
#include "GenerationLoss.h"

#include <thread>

namespace
{
enum Parameter
{
    tapeActive, tapeDepth, tapeWowRate, tapeFlutterRate, tapeFlutterAmount, tapeAgedColor,
    tremoloActive, tremoloMode, tremoloDepth, tremoloRate, tremoloSync, tremoloNote, tremoloTiming,
    tremoloShape, tremoloStereo,
    saturationActive, saturationMode, saturationDrive, saturationFrequency, saturationTone, saturationMix,
    effectOrder, globalMix,
    resamplerSlot, chorusSlot, delaySlot,
    tapeNoise, tapeNoiseType, tapeNoiseGain, tapeDropoutRate, tapeDropoutDepth,
    resamplerActive, resamplerRate, resamplerDrive, resamplerPreFilter, resamplerPostFilter, resamplerJitter,
    chorusActive, chorusDepth, chorusRate, chorusWaveform, chorusSaturation, chorusAnalog, chorusStereo, chorusWidth, chorusMix,
    delayActive, delayType, delayWarp, delayTime, delaySync, delayNote, delayTiming, delayFeedback, delaySaturation,
    delayAnalog, delayHighpass, delayLowpass, delaySlope, delayModRate, delayModDepth, delayFreeze, delayMix,
    reverseSlot, reverbSlot,
    reverseActive, reverseType, reverseNote, reverseTiming, reverseForward, reverseHighpass, reverseLowpass,
    reversePitch, reverseMix,
    reverbActive, reverbType, reverbPreDelay, reverbEarlyLate, reverbSize, reverbDecay, reverbHighpass, reverbLowpass,
    reverbModRate, reverbModDepth, reverbSaturation, reverbMix,
    inputGain, outputGain, globalWidth, globalPitch, globalDetune,
    eqActive, eqLowFrequency, eqLowGain, eqMidFrequency, eqMidGain, eqHighFrequency, eqHighGain,
    stretchSlot,
    stretchActive, stretchEngine, stretchLength, stretchShape, stretchRatio, stretchStart, stretchLand,
    stretchCycle, stretchOverlap, stretchMix,
    vhsActive, vhsSpeed, vhsWear, vhsTracking, vhsWobble, vhsMix,
    transportStop, transportStopTime, transportStartTime, globalGenerations,
    grainActive, grainScale, grainSize, grainDensity, grainSync, grainDivision, grainPosition, grainPitch,
    grainPitchRandom, grainSizeRandom, grainDensityRandom, grainWidth, grainReverse, grainWindow, grainVoices,
    grainFeedback, grainHighpass, grainLowpass, grainStretch, grainStretchSpeed, grainRetrigger, grainMix,
    grainOffset, grainToneHighpass, grainToneLowpass,
    spectralActive, spectralMode, spectralAmount, spectralSize, spectralTone, spectralMix, spectralRate,
    resamplerBits, resamplerMachine, resamplerStarve, resamplerSkew, resamplerStutter,
    convolutionActive, convolutionImpulse, convolutionSize, convolutionDecay, convolutionPreDelay,
    convolutionLowCut, convolutionHighCut, convolutionWidth, convolutionMix, convolutionDry,
    resonatorActive, resonatorChord, resonatorKey, resonatorOctave, resonatorBody, resonatorDecay, resonatorTone,
    resonatorSpread, resonatorWidth, resonatorMix,
    vocoderActive, vocoderCarrier, vocoderChord, vocoderKey, vocoderOctave, vocoderBands, vocoderFormant,
    vocoderResponse, vocoderSibilance, vocoderMix,
    pitchActive, pitchSemitones, pitchFine, pitchFormant, pitchFormantMode, pitchGlide, pitchMix,
    distortionActive, distortionMode, distortionDrive, distortionTone, distortionLevel, distortionMix, distortionBias,
    distortionTight, distortionGate,
    delayLink, delayTimeRight, delayNoteRight, delayTimingRight, delayFeedbackRight,
    tonewheelActive, tonewheelLowFreq, tonewheelLowGain, tonewheelMid1Freq, tonewheelMid1Gain, tonewheelMid1Q,
    tonewheelMid2Freq, tonewheelMid2Gain, tonewheelMid2Q, tonewheelHighFreq, tonewheelHighGain, tonewheelOutput,
    slurryActive, slurryType, slurryCutoff, slurryResonance, slurryDrive, slurryMix,
    globalBypass,
    resonatorGain,
    spectralSmearTilt, spectralSmearBlur, spectralSmearShimmer,
    compressorActive, compressorGrip, compressorThreshold, compressorRatio, compressorAttack, compressorRelease,
    compressorKnee, compressorMakeup, compressorLean, compressorBloom, compressorSplit, compressorCrossover,
    compressorGhost, compressorGhostDivision, compressorDrive, compressorMix,
    // The patch buses: every card can send what it adds to a bus and read its input from one.
    // Registered last, so no earlier parameter moves.
    tapeTap, tapeFeed, tremoloTap, tremoloFeed, saturationTap, saturationFeed, resamplerTap, resamplerFeed,
    chorusTap, chorusFeed, delayTap, delayFeed, reverseTap, reverseFeed, reverbTap, reverbFeed,
    stretchTap, stretchFeed, vhsTap, vhsFeed, grainTap, grainFeed, spectralTap, spectralFeed,
    convolutionTap, convolutionFeed, resonatorTap, resonatorFeed, vocoderTap, vocoderFeed, pitchTap, pitchFeed,
    distortionTap, distortionFeed, tonewheelTap, tonewheelFeed, slurryTap, slurryFeed, compressorTap, compressorFeed,
    busAReturn, busBReturn,
    // Pigment. Registered after the buses because it was added later, so again nothing above it moves.
    pigmentActive, pigmentDepth, pigmentScan, pigmentFocus, pigmentRate, pigmentResonance, pigmentDrive,
    pigmentTilt, pigmentMix, pigmentTap, pigmentFeed,
    // SONIC CELL. Registered after Pigment, so again nothing above it moves.
    cellActive, cellMode, cellMutation, cellDistance, cellMotion, cellEvolve, cellPunch, cellBass, cellBassFreq,
    cellMemory, cellFreeze, cellSeed, cellMix, cellTap, cellFeed,
    // Riptide. Registered after SONIC CELL, so again nothing above it moves.
    riptideActive, riptideSpread, riptideTilt, riptideReverse, riptideSpan, riptideCatch, riptideGrip, riptideMix,
    riptideTap, riptideFeed,
    // The dry and wet levels of every card, as two dots on its face. They are the last parameters registered, so
    // nothing above them moves. At 100 and 100 a card behaves exactly as it did before they existed: see the audio
    // loop, which rebuilds the frame as before * Dry + (what the card added) * Wet.
    tapeDryDot, tapeWetDot, tremoloDryDot, tremoloWetDot, saturationDryDot, saturationWetDot, resamplerDryDot, resamplerWetDot,
    chorusDryDot, chorusWetDot, delayDryDot, delayWetDot, reverseDryDot, reverseWetDot, reverbDryDot, reverbWetDot,
    stretchDryDot, stretchWetDot, vhsDryDot, vhsWetDot, grainDryDot, grainWetDot, spectralDryDot, spectralWetDot,
    convolutionDryDot, convolutionWetDot, resonatorDryDot, resonatorWetDot, vocoderDryDot, vocoderWetDot, pitchDryDot, pitchWetDot,
    distortionDryDot, distortionWetDot, tonewheelDryDot, tonewheelWetDot, slurryDryDot, slurryWetDot, compressorDryDot, compressorWetDot,
    pigmentDryDot, pigmentWetDot, cellDryDot, cellWetDot, riptideDryDot, riptideWetDot,
    // Pigment's second engine and its two controls. Appended last, so every parameter index a host has already
    // learned keeps pointing at the same knob.
    pigmentEngine, pigmentExcite, pigmentTexture,
    // SONIC CELL's transport engine. Appended after those, for the same reason they were appended after the dots.
    cellTransport,
    // Where each bus comes back in the stereo field. Appended after it, like everything else.
    busAPan, busBPan,
    // How far Pigment's body is tuned to the note playing rather than to the picture's own ladder. Last, like
    // every other late arrival.
    pigmentTrack,
    // The band Prism works in. Appended after it, like everything else.
    spectralLow, spectralHigh,
    // Paradox. Appended after everything, so no parameter index a host has already learned moves. Its two dots
    // are in this block with it rather than in the contiguous run the first twenty-three cards' dots form, for
    // the same reason: that run cannot be extended without shifting everything registered after it.
    paradoxActive, paradoxRecast, paradoxFold, paradoxPulse, paradoxWeave, paradoxMix, paradoxPitch, paradoxRoot,
    paradoxCapture, paradoxEnvelope, paradoxScan, paradoxHold, paradoxTilt, paradoxTrim, paradoxTap, paradoxFeed,
    paradoxDryDot, paradoxWetDot,
    // Moodring, appended after Paradox for the same reason.
    moodringActive, moodringFlip, moodringGrip, moodringBody, moodringSift, moodringMix, moodringMood,
    moodringKey, moodringVoices, moodringTap, moodringFeed, moodringDryDot, moodringWetDot,
    // TIME DEBT, appended after Moodring for the same reason.
    timeDebtActive, timeDebtBorrow, timeDebtPressure, timeDebtRepay, timeDebtLanding, timeDebtMix,
    timeDebtMode, timeDebtCapture, timeDebtRecipe, timeDebtPolicy, timeDebtSeed, timeDebtLock, timeDebtTexture,
    timeDebtTap, timeDebtFeed, timeDebtDryDot, timeDebtWetDot,
    // RICOCHET, appended after TIME DEBT for the same reason.
    ricochetActive, ricochetPopulation, ricochetSpeed, ricochetCollision, ricochetInstability, ricochetMix,
    ricochetMode, ricochetInterval, ricochetLifetime, ricochetSeed, ricochetLock, ricochetFreeze,
    ricochetTap, ricochetFeed, ricochetDryDot, ricochetWetDot,
    falseMemoryActive, falseMemoryForget, falseMemoryRearrange, falseMemoryInherit, falseMemoryMix,
    falseMemoryCapture, falseMemorySeed, falseMemoryGeneration, falseMemoryGenerate, falseMemoryFresh,
    falseMemoryLock, falseMemoryFreeze, falseMemoryHoldTiming, falseMemoryHoldPitch, falseMemoryHoldBody,
    falseMemoryTap, falseMemoryFeed, falseMemoryDryDot, falseMemoryWetDot,
    moltingActive, moltingMutation, moltingStages, moltingLifetime, moltingScatter, moltingMix,
    moltingCapture, moltingSeed, moltingRange, moltingFamily, moltingRetrigger, moltingProtect,
    moltingLock, moltingFreeze, moltingTap, moltingFeed, moltingDryDot, moltingWetDot,
    // Appended after the first FALSE MEMORY audition: every generation came back sounding like the same
    // granular smear, with intervals that never left a whole tone. These five are the flexibility that was
    // missing. Appended at the END of the whole list, not beside the card's other parameters, because the
    // index a host and a saved session see is the registration order.
    falseMemoryTexture, falseMemoryTone, falseMemoryReverse, falseMemoryRange, falseMemoryInterval,
    // FERAL and ALLOY. Appended at the end for the same reason as everything above: the index a host automates
    // and a saved session stores is the registration order, so nothing may be inserted mid-list.
    feralActive, feralObedience, feralTension, feralFracture, feralBody, feralMix,
    feralRoot, feralFamily, feralInTrim, feralOutTrim, feralSense, feralProtect,
    feralTap, feralFeed, feralDryDot, feralWetDot,
    alloyActive, alloyReaction, alloyConnections, alloyPurity, alloyWeight, alloyMix,
    alloyAsymmetry, alloyInTrim, alloyOutTrim, alloyProtect,
    alloyTap, alloyFeed, alloyDryDot, alloyWetDot,
    // FALSE MEMORY's Space, appended after its second audition.
    falseMemorySpace,
    // The main path's own return and pan. The two buses have had both since they existed; the chain itself had
    // neither, which made Main the one route in the patch bay you could not place or level. Appended last.
    mainReturn, mainPan,
    // Sway. Appended after them, like everything else: the index a host automates and a saved session stores is
    // the registration order, so nothing may be inserted mid-list.
    swayActive, swayPan, swayWidth, swayAnchor, swayMix,
    swayTap, swayFeed, swayDryDot, swayWetDot,
    // Azimuth. Appended after Sway for the same reason Sway was appended after Alloy.
    azimuthActive, azimuthRotation, azimuthWidth, azimuthAsymmetry, azimuthShuffle, azimuthShuffleHz,
    azimuthMix, azimuthTap, azimuthFeed, azimuthDryDot, azimuthWetDot,
    // Ricochet grew two controls long after its own block was written. They go HERE, at the end, not beside the
    // rest of Ricochet's: a saved session stores parameter indices, and inserting in the middle would re-point
    // every index after it onto the wrong knob in every project anybody has already saved.
    ricochetSpread, ricochetDensity,
    // WHIPLASH, the speed-up card. Appended after Ricochet's two for the same reason they were appended here.
    whiplashActive, whiplashRate, whiplashReach, whiplashLength, whiplashShape, whiplashEngine, whiplashMode,
    whiplashCycle, whiplashOverlap, whiplashMix, whiplashTap, whiplashFeed, whiplashDryDot, whiplashWetDot,
    // Appended after the rest, so no parameter already here moves: where in the program the rush starts and
    // where it has to be over. See the note on the enum about this list being append-only.
    whiplashStart, whiplashLand,
    parameterCount
};

constexpr std::array<const char*, parameterCount> parameterIds
{
    "tape_active", "tape_depth", "tape_wow_rate", "tape_flutter_rate", "tape_flutter_amount", "tape_aged_color",
    "tremolo_active", "tremolo_mode", "tremolo_depth", "tremolo_rate", "tremolo_sync", "tremolo_note",
    "tremolo_timing", "tremolo_shape", "tremolo_stereo",
    "saturation_active", "saturation_mode", "saturation_drive", "saturation_frequency", "saturation_tone",
    "saturation_mix", "effect_order", "global_mix",
    "resampler_slot", "chorus_slot", "delay_slot",
    "tape_noise", "tape_noise_type", "tape_noise_gain", "tape_dropout_rate", "tape_dropout_depth",
    "resampler_active", "resampler_rate", "resampler_drive", "resampler_pre_filter", "resampler_post_filter", "resampler_jitter",
    "chorus_active", "chorus_depth", "chorus_rate", "chorus_waveform", "chorus_saturation", "chorus_analog",
    "chorus_stereo", "chorus_width", "chorus_mix",
    "delay_active", "delay_type", "delay_warp", "delay_time", "delay_sync", "delay_note", "delay_timing", "delay_feedback",
    "delay_saturation", "delay_analog", "delay_highpass", "delay_lowpass", "delay_slope", "delay_mod_rate",
    "delay_mod_depth", "delay_freeze", "delay_mix",
    "reverse_slot", "reverb_slot",
    "reverse_active", "reverse_type", "reverse_note", "reverse_timing", "reverse_forward", "reverse_highpass",
    "reverse_lowpass", "reverse_pitch", "reverse_mix",
    "reverb_active", "reverb_type", "reverb_pre_delay", "reverb_early_late", "reverb_size", "reverb_decay", "reverb_highpass",
    "reverb_lowpass", "reverb_mod_rate", "reverb_mod_depth", "reverb_saturation", "reverb_mix",
    "input_gain", "output_gain", "global_width", "global_pitch", "global_detune",
    "eq_active", "eq_low_freq", "eq_low_gain", "eq_mid_freq", "eq_mid_gain", "eq_high_freq", "eq_high_gain",
    "stretch_slot",
    "stretch_active", "stretch_engine", "stretch_length", "stretch_shape", "stretch_ratio", "stretch_start",
    "stretch_land", "stretch_cycle", "stretch_overlap", "stretch_mix",
    "vhs_active", "vhs_speed", "vhs_wear", "vhs_tracking", "vhs_wobble", "vhs_mix",
    "transport_stop", "transport_stop_time", "transport_start_time", "global_generations",
    "grain_active", "grain_scale", "grain_size", "grain_density", "grain_sync", "grain_division", "grain_position",
    "grain_pitch", "grain_pitch_random", "grain_size_random", "grain_density_random", "grain_width", "grain_reverse",
    "grain_window", "grain_voices", "grain_feedback", "grain_highpass", "grain_lowpass", "grain_stretch",
    "grain_stretch_speed", "grain_retrigger", "grain_mix", "grain_offset", "grain_tone_highpass", "grain_tone_lowpass",
    "spectral_active", "spectral_mode", "spectral_amount", "spectral_size", "spectral_tone", "spectral_mix",
    "spectral_rate", "resampler_bits", "resampler_machine", "resampler_starve", "resampler_skew", "resampler_stutter",
    "convolution_active", "convolution_ir", "convolution_size", "convolution_decay", "convolution_pre_delay",
    "convolution_low_cut", "convolution_high_cut", "convolution_width", "convolution_mix", "convolution_dry",
    "resonator_active", "resonator_chord", "resonator_key", "resonator_octave", "resonator_body", "resonator_decay",
    "resonator_tone", "resonator_spread", "resonator_width", "resonator_mix",
    "vocoder_active", "vocoder_carrier", "vocoder_chord", "vocoder_key", "vocoder_octave", "vocoder_bands",
    "vocoder_formant", "vocoder_response", "vocoder_sibilance", "vocoder_mix",
    "pitch_active", "pitch_semitones", "pitch_fine", "pitch_formant", "pitch_formant_mode", "pitch_glide", "pitch_mix",
    "distortion_active", "distortion_mode", "distortion_drive", "distortion_tone", "distortion_level", "distortion_mix",
    "distortion_bias", "distortion_tight", "distortion_gate",
    "delay_link", "delay_time_right", "delay_note_right", "delay_timing_right", "delay_feedback_right",
    "tonewheel_active", "tonewheel_low_freq", "tonewheel_low_gain", "tonewheel_mid1_freq", "tonewheel_mid1_gain",
    "tonewheel_mid1_q", "tonewheel_mid2_freq", "tonewheel_mid2_gain", "tonewheel_mid2_q", "tonewheel_high_freq",
    "tonewheel_high_gain", "tonewheel_output",
    "slurry_active", "slurry_type", "slurry_cutoff", "slurry_resonance", "slurry_drive", "slurry_mix",
    "global_bypass", "resonator_gain",
    "spectral_smear_tilt", "spectral_smear_blur", "spectral_smear_shimmer",
    "compressor_active", "compressor_grip", "compressor_threshold", "compressor_ratio", "compressor_attack",
    "compressor_release", "compressor_knee", "compressor_makeup", "compressor_lean", "compressor_bloom",
    "compressor_split", "compressor_crossover", "compressor_ghost", "compressor_ghost_division",
    "compressor_drive", "compressor_mix",
    "tape_tap", "tape_feed", "tremolo_tap", "tremolo_feed", "saturation_tap", "saturation_feed",
    "resampler_tap", "resampler_feed", "chorus_tap", "chorus_feed", "delay_tap", "delay_feed",
    "reverse_tap", "reverse_feed", "reverb_tap", "reverb_feed", "stretch_tap", "stretch_feed",
    "vhs_tap", "vhs_feed", "grain_tap", "grain_feed", "spectral_tap", "spectral_feed",
    "convolution_tap", "convolution_feed", "resonator_tap", "resonator_feed", "vocoder_tap", "vocoder_feed",
    "pitch_tap", "pitch_feed", "distortion_tap", "distortion_feed", "tonewheel_tap", "tonewheel_feed",
    "slurry_tap", "slurry_feed", "compressor_tap", "compressor_feed",
    "bus_a_return", "bus_b_return",
    "pigment_active", "pigment_depth", "pigment_scan", "pigment_focus", "pigment_rate", "pigment_resonance",
    "pigment_drive", "pigment_tilt", "pigment_mix", "pigment_tap", "pigment_feed",
    "cell_active", "cell_mode", "cell_mutation", "cell_distance", "cell_motion", "cell_evolve", "cell_punch",
    "cell_bass", "cell_bass_freq", "cell_memory", "cell_freeze", "cell_seed", "cell_mix", "cell_tap", "cell_feed",
    "riptide_active", "riptide_spread", "riptide_tilt", "riptide_reverse", "riptide_span", "riptide_catch",
    "riptide_grip", "riptide_mix", "riptide_tap", "riptide_feed",
    "tape_dry_dot", "tape_wet_dot", "tremolo_dry_dot", "tremolo_wet_dot", "saturation_dry_dot", "saturation_wet_dot",
    "resampler_dry_dot", "resampler_wet_dot", "chorus_dry_dot", "chorus_wet_dot", "delay_dry_dot", "delay_wet_dot",
    "reverse_dry_dot", "reverse_wet_dot", "reverb_dry_dot", "reverb_wet_dot", "stretch_dry_dot", "stretch_wet_dot",
    "vhs_dry_dot", "vhs_wet_dot", "grain_dry_dot", "grain_wet_dot", "spectral_dry_dot", "spectral_wet_dot",
    "convolution_dry_dot", "convolution_wet_dot", "resonator_dry_dot", "resonator_wet_dot", "vocoder_dry_dot", "vocoder_wet_dot",
    "pitch_dry_dot", "pitch_wet_dot", "distortion_dry_dot", "distortion_wet_dot", "tonewheel_dry_dot", "tonewheel_wet_dot",
    "slurry_dry_dot", "slurry_wet_dot", "compressor_dry_dot", "compressor_wet_dot", "pigment_dry_dot", "pigment_wet_dot",
    "cell_dry_dot", "cell_wet_dot", "riptide_dry_dot", "riptide_wet_dot",
    "pigment_engine", "pigment_excite", "pigment_texture",
    "cell_transport",
    "bus_a_pan", "bus_b_pan",
    "pigment_track",
    "spectral_low", "spectral_high",
    "paradox_active", "paradox_recast", "paradox_fold", "paradox_pulse", "paradox_weave", "paradox_mix",
    "paradox_pitch", "paradox_root", "paradox_capture", "paradox_envelope", "paradox_scan", "paradox_hold",
    "paradox_tilt", "paradox_trim", "paradox_tap", "paradox_feed", "paradox_dry_dot", "paradox_wet_dot",
    "moodring_active", "moodring_flip", "moodring_grip", "moodring_body", "moodring_sift", "moodring_mix",
    "moodring_mood", "moodring_key", "moodring_voices", "moodring_tap", "moodring_feed", "moodring_dry_dot",
    "moodring_wet_dot",
    "timedebt_active", "timedebt_borrow", "timedebt_pressure", "timedebt_repay", "timedebt_landing",
    "timedebt_mix", "timedebt_mode", "timedebt_capture", "timedebt_recipe", "timedebt_policy", "timedebt_seed",
    "timedebt_lock", "timedebt_texture", "timedebt_tap", "timedebt_feed", "timedebt_dry_dot", "timedebt_wet_dot",
    "ricochet_active", "ricochet_population", "ricochet_speed", "ricochet_collision", "ricochet_instability",
    "ricochet_mix", "ricochet_mode", "ricochet_interval", "ricochet_lifetime", "ricochet_seed", "ricochet_lock",
    "ricochet_freeze", "ricochet_tap", "ricochet_feed", "ricochet_dry_dot", "ricochet_wet_dot",
    "falsememory_active", "falsememory_forget", "falsememory_rearrange", "falsememory_inherit",
    "falsememory_mix", "falsememory_capture", "falsememory_seed", "falsememory_generation",
    "falsememory_generate", "falsememory_fresh", "falsememory_lock", "falsememory_freeze",
    "falsememory_hold_timing", "falsememory_hold_pitch", "falsememory_hold_body", "falsememory_tap",
    "falsememory_feed", "falsememory_dry_dot", "falsememory_wet_dot",
    "molting_active", "molting_mutation", "molting_stages", "molting_lifetime", "molting_scatter",
    "molting_mix", "molting_capture", "molting_seed", "molting_range", "molting_family",
    "molting_retrigger", "molting_protect", "molting_lock", "molting_freeze", "molting_tap",
    "molting_feed", "molting_dry_dot", "molting_wet_dot",
    "falsememory_texture", "falsememory_tone", "falsememory_reverse", "falsememory_range",
    "falsememory_interval",
    "feral_active", "feral_obedience", "feral_tension", "feral_fracture", "feral_body", "feral_mix",
    "feral_root", "feral_family", "feral_in_trim", "feral_out_trim", "feral_sense", "feral_protect",
    "feral_tap", "feral_feed", "feral_dry_dot", "feral_wet_dot",
    "alloy_active", "alloy_reaction", "alloy_connections", "alloy_purity", "alloy_weight", "alloy_mix",
    "alloy_asymmetry", "alloy_in_trim", "alloy_out_trim", "alloy_protect",
    "alloy_tap", "alloy_feed", "alloy_dry_dot", "alloy_wet_dot",
    "falsememory_space",
    "main_return", "main_pan",
    "sway_active", "sway_pan", "sway_width", "sway_anchor", "sway_mix",
    "sway_tap", "sway_feed", "sway_dry_dot", "sway_wet_dot",
    "azimuth_active", "azimuth_rotation", "azimuth_width", "azimuth_asymmetry", "azimuth_shuffle",
    "azimuth_shuffle_hz", "azimuth_mix", "azimuth_tap", "azimuth_feed", "azimuth_dry_dot", "azimuth_wet_dot",
    "ricochet_spread", "ricochet_density",
    "whiplash_active", "whiplash_rate", "whiplash_reach", "whiplash_length", "whiplash_shape", "whiplash_engine",
    "whiplash_mode", "whiplash_cycle", "whiplash_overlap", "whiplash_mix", "whiplash_tap", "whiplash_feed",
    "whiplash_dry_dot", "whiplash_wet_dot",
    "whiplash_start", "whiplash_land"
};

enum Module
{
    tapeModule, tremoloModule, saturationModule, resamplerModule, chorusModule, delayModule,
    reverseModule, reverbModule, stretchModule, vhsModule, grainModule, spectralModule, convolutionModule, resonatorModule,
    vocoderModule, pitchModule, destructorModule, tonewheelModule, slurryModule, compressorModule, pigmentModule,
    cellModule, riptideModule, paradoxModule, moodringModule, timeDebtModule, ricochetModule,
    falseMemoryModule, moltingModule, feralModule, alloyModule, swayModule, azimuthModule, whiplashModule,
    moduleCount
};
using ChainOrder = std::array<Module, moduleCount>;
// The chain as it runs. A custom rack holds at most cartridgeSlots cards, but a preset's fixed rack runs every effect
// type, which can be more than there are slots.
using ProcessingOrder = std::array<int, std::max(static_cast<size_t>(rack::cartridgeSlots), static_cast<size_t>(moduleCount))>;
static_assert(moduleCount == rack::editorModuleCount);
constexpr std::array cartridgePrefixes { "tape_", "tremolo_", "saturation_", "resampler_", "chorus_",
                                         "delay_", "reverse_", "reverb_", "stretch_", "vhs_", "grain_", "spectral_",
                                         "convolution_", "resonator_", "vocoder_", "pitch_", "distortion_",
                                         "tonewheel_", "slurry_", "compressor_", "pigment_", "cell_",
                                         "riptide_", "paradox_", "moodring_", "timedebt_", "ricochet_",
                                         "falsememory_", "molting_", "feral_", "alloy_", "sway_", "azimuth_",
                                         "whiplash_" };
// The modules that existed when the patch buses were added. Their Tap and Feed were registered in one loop; a
// module appended after them registers its own pair in its own block, so no earlier parameter ever moves.
constexpr size_t patchedModules = compressorModule + 1;
// The patch choices of each module, in Module order, so the chain can read a card's routing by index.
constexpr std::array<Parameter, moduleCount> tapParameters {
    tapeTap, tremoloTap, saturationTap, resamplerTap, chorusTap, delayTap,
    reverseTap, reverbTap, stretchTap, vhsTap, grainTap, spectralTap,
    convolutionTap, resonatorTap, vocoderTap, pitchTap, distortionTap, tonewheelTap,
    slurryTap, compressorTap, pigmentTap, cellTap, riptideTap, paradoxTap, moodringTap,
    timeDebtTap, ricochetTap, falseMemoryTap, moltingTap, feralTap, alloyTap, swayTap, azimuthTap, whiplashTap };
constexpr std::array<Parameter, moduleCount> feedParameters {
    tapeFeed, tremoloFeed, saturationFeed, resamplerFeed, chorusFeed, delayFeed,
    reverseFeed, reverbFeed, stretchFeed, vhsFeed, grainFeed, spectralFeed,
    convolutionFeed, resonatorFeed, vocoderFeed, pitchFeed, distortionFeed, tonewheelFeed,
    slurryFeed, compressorFeed, pigmentFeed, cellFeed, riptideFeed, paradoxFeed, moodringFeed,
    timeDebtFeed, ricochetFeed, falseMemoryFeed, moltingFeed, feralFeed, alloyFeed, swayFeed, azimuthFeed, whiplashFeed };

// The dry and wet level of each module, in Module order, so the chain can read them by index.
constexpr std::array<Parameter, moduleCount> dryParameters {
    tapeDryDot, tremoloDryDot, saturationDryDot, resamplerDryDot,
    chorusDryDot, delayDryDot, reverseDryDot, reverbDryDot,
    stretchDryDot, vhsDryDot, grainDryDot, spectralDryDot,
    convolutionDryDot, resonatorDryDot, vocoderDryDot, pitchDryDot,
    distortionDryDot, tonewheelDryDot, slurryDryDot, compressorDryDot,
    pigmentDryDot, cellDryDot, riptideDryDot, paradoxDryDot, moodringDryDot,
    timeDebtDryDot, ricochetDryDot, falseMemoryDryDot, moltingDryDot, feralDryDot, alloyDryDot, swayDryDot, azimuthDryDot, whiplashDryDot };
constexpr std::array<Parameter, moduleCount> wetParameters {
    tapeWetDot, tremoloWetDot, saturationWetDot, resamplerWetDot,
    chorusWetDot, delayWetDot, reverseWetDot, reverbWetDot,
    stretchWetDot, vhsWetDot, grainWetDot, spectralWetDot,
    convolutionWetDot, resonatorWetDot, vocoderWetDot, pitchWetDot,
    distortionWetDot, tonewheelWetDot, slurryWetDot, compressorWetDot,
    pigmentWetDot, cellWetDot, riptideWetDot, paradoxWetDot, moodringWetDot,
    timeDebtWetDot, ricochetWetDot, falseMemoryWetDot, moltingWetDot, feralWetDot, alloyWetDot, swayWetDot, azimuthWetDot, whiplashWetDot };

// Each card's own Mix, in Module order, so the rack can recover what the card actually added rather than
// guessing at it. `parameterCount` means the card has no Mix of its own: its output IS its effect, with no
// internal dry path, which is the same thing as a Mix pinned at 100 %.
constexpr std::array<Parameter, moduleCount> mixParameters {
    parameterCount, parameterCount, saturationMix, parameterCount,
    chorusMix, delayMix, reverseMix, reverbMix,
    stretchMix, vhsMix, grainMix, spectralMix,
    convolutionMix, resonatorMix, vocoderMix, pitchMix,
    distortionMix, parameterCount, slurryMix, compressorMix,
    pigmentMix, cellMix, riptideMix, paradoxMix, moodringMix,
    timeDebtMix, ricochetMix, falseMemoryMix, moltingMix, feralMix, alloyMix, swayMix, azimuthMix, whiplashMix };

constexpr std::array enabledParameters { tapeActive, tremoloActive, saturationActive, resamplerActive,
                                        chorusActive, delayActive, reverseActive, reverbActive, stretchActive,
                                        vhsActive, grainActive, spectralActive, convolutionActive,
                                        resonatorActive, vocoderActive, pitchActive, distortionActive,
                                        tonewheelActive, slurryActive, compressorActive, pigmentActive,
                                        cellActive, riptideActive, paradoxActive, moodringActive,
                                        timeDebtActive, ricochetActive, falseMemoryActive, moltingActive,
                                        feralActive, alloyActive, swayActive, azimuthActive, whiplashActive };
// Sessions saved before version 11 packed a custom rack of up to 12 cards into one 64-bit word: 5 bits per slot
// (instance + 2; 0 ends the list, 1 is an empty slot), with the top bit marking the rack as custom.
constexpr uint64_t legacyCustomRack = uint64_t{1} << 63;
constexpr int legacyBitsPerSlot = 5;
constexpr size_t legacySlots = 12;
constexpr uint64_t legacySlotMask = (1u << legacyBitsPerSlot) - 1u;

// The cards of a custom rack, in order, shared with the audio thread. Writes happen under a sequence lock: the
// counter is odd while one is in progress, so a reader that finds it odd, or changed by the time it has read every
// slot, knows its copy may be torn and tries again (or, on the audio thread, keeps the order it already has).
class RackLayout
{
public:
    RackLayout()
    {
        for (auto& slot : slots)
            slot.store(rack::noCartridge, std::memory_order_relaxed);
    }

    void store(const rack::CartridgeOrder& order, bool custom)
    {
        const juce::SpinLock::ScopedLockType lock(writing);
        sequence.fetch_add(1, std::memory_order_acq_rel);
        for (size_t i = 0; i < slots.size(); ++i)
            slots[i].store(order[i], std::memory_order_relaxed);
        customRack.store(custom, std::memory_order_relaxed);
        sequence.fetch_add(1, std::memory_order_release);
    }

    // Never blocks: false if a write got in the way.
    bool tryLoad(rack::CartridgeOrder& order, bool& custom) const
    {
        const auto before = sequence.load(std::memory_order_acquire);
        if ((before & 1u) != 0)
            return false;
        for (size_t i = 0; i < slots.size(); ++i)
            order[i] = slots[i].load(std::memory_order_relaxed);
        custom = customRack.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        return sequence.load(std::memory_order_relaxed) == before;
    }

    // Off the audio thread: waits out a write in progress.
    std::pair<rack::CartridgeOrder, bool> load() const
    {
        rack::CartridgeOrder order;
        auto custom = false;
        while (!tryLoad(order, custom))
            std::this_thread::yield();
        return { order, custom };
    }

    bool isCustom() const { return customRack.load(std::memory_order_acquire); }

private:
    std::array<std::atomic<int>, rack::cartridgeSlots> slots;
    std::atomic<bool> customRack { false };
    std::atomic<unsigned> sequence { 0 };
    juce::SpinLock writing;
};

juce::String copyId(const juce::String& id, int copy) { return rack::copyPrefix(copy) + id; }

bool hasSecondary(Parameter key)
{
    const juce::StringRef id(parameterIds[key]);
    return !juce::String(id).endsWith("_slot")
        && std::any_of(cartridgePrefixes.begin(), cartridgePrefixes.end(), [id](const char* prefix)
           { return juce::String(id).startsWith(prefix); });
}

// One bit per instance (an effect and which copy of it), shared with the audio thread.
class InstanceMask
{
public:
    using Words = std::array<uint64_t, (moduleCount * rack::cartridgeCopies + 63) / 64>;

    Words load() const
    {
        Words result {};
        for (size_t i = 0; i < words.size(); ++i)
            result[i] = words[i].load(std::memory_order_acquire);
        return result;
    }

    static bool test(const Words& mask, int instance)
    {
        return (mask[static_cast<size_t>(instance) / 64] >> (static_cast<unsigned>(instance) % 64) & 1u) != 0;
    }

    static void add(Words& mask, int instance)
    {
        mask[static_cast<size_t>(instance) / 64] |= uint64_t{1} << (static_cast<unsigned>(instance) % 64);
    }

    void set(int instance, bool on)
    {
        const auto bit = uint64_t{1} << (static_cast<unsigned>(instance) % 64);
        auto& word = words[static_cast<size_t>(instance) / 64];
        if (on)
            word.fetch_or(bit, std::memory_order_release);
        else
            word.fetch_and(~bit, std::memory_order_release);
    }

    void clear()
    {
        for (auto& word : words)
            word.store(0, std::memory_order_release);
    }

    // Drops every mark that is not in `keep`.
    void keepOnly(const Words& keep)
    {
        for (size_t i = 0; i < words.size(); ++i)
            if ((words[i].load(std::memory_order_relaxed) & ~keep[i]) != 0)
                words[i].fetch_and(keep[i], std::memory_order_acq_rel);
    }

private:
    std::array<std::atomic<uint64_t>, (moduleCount * rack::cartridgeCopies + 63) / 64> words {};
};

struct EffectBank
{
    tape::Processor tapeEffect;
    rack::TapeTexture tapeTexture;
    rack::Tremolo tremoloEffect;
    rack::Saturation saturationEffect;
    rack::Resampler resamplerEffect;
    rack::Chorus chorusEffect;
    rack::Delay delayEffect;
    rack::ReverseDelay reverseEffect;
    rack::Reverb reverbEffect;
    rack::TimeStretch stretchEffect;
    rack::VhsDegrade vhsEffect;
    rack::GranularCloud grainEffect;
    rack::SpectralMutator spectralEffect;
    rack::Convolver convolutionEffect;
    rack::ResonatorBank resonatorEffect;
    rack::VocoderBank vocoderEffect;
    rack::PitchShifter pitchEffect;
    rack::Destructor destructorEffect;
    rack::Tonewheel tonewheelEffect;
    rack::Slurry slurryEffect;
    rack::Clutch clutchEffect;
    rack::Pigment pigmentEffect;
    rack::SonicCell cellEffect;
    rack::Riptide riptideEffect;
    rack::Paradox paradoxEffect;
    rack::Moodring moodringEffect;
    rack::TimeDebt timeDebtEffect;
    rack::Ricochet ricochetEffect;
    rack::FalseMemory falseMemoryEffect;
    rack::Molting moltingEffect;
    rack::Feral feralEffect;
    rack::Alloy alloyEffect;
    rack::Sway swayEffect;
    rack::Azimuth azimuthEffect;
    rack::Whiplash whiplashEffect;
    rack::AnalogMotion analogMotion;
    std::array<juce::SmoothedValue<float>, moduleCount> moduleWet;
    // A cartridge just put into the rack swells in from silence while its card drops out of the dock, instead of
    // cutting in at once. Read through `entryLevel`, which turns the straight ramp into a soft S.
    std::array<juce::SmoothedValue<float>, moduleCount> moduleEntry;
    // The two dots on each card's face: the level of the sound as it arrived and the level of what the card put on
    // top of it. Both 1 until somebody moves them.
    std::array<juce::SmoothedValue<float>, moduleCount> moduleDryDot, moduleWetDot;
    // Each card's own Mix, read by the rack so the dot mixer can work out what the card put on top of its input
    // rather than taking the difference and hoping.
    std::array<juce::SmoothedValue<float>, moduleCount> moduleMix;
    // Four cards answer later than they are asked. Comparing their output against the input of the same instant
    // would subtract a sound that has not reached them yet, so the rack keeps their input delayed by exactly
    // their own latency and compares like with like. Every other card has an empty line and uses its input as it
    // stands.
    struct AlignedDry
    {
        std::vector<std::array<float, 2>> ring;
        int64_t mask = 0, write = 0;
        int delay = 0;
        float fraction = 0.0f;
        // Fractional, because not every card is late by a whole sample: the Destructor's half-band filters
        // delay it by sixteen and a half, and rounding that to sixteen or seventeen would leave exactly the
        // error this line exists to remove -- a half-sample comb of the dry sitting in the Wet dot.
        void prepare(double latency)
        {
            const auto whole = std::floor(juce::jmax(0.0, latency));
            delay = static_cast<int>(whole);
            fraction = static_cast<float>(juce::jmax(0.0, latency) - whole);
            auto size = 2;
            while (size < delay + 3)
                size <<= 1;
            ring.assign(static_cast<size_t>(size), std::array<float, 2> { 0.0f, 0.0f });
            mask = size - 1;
            write = 0;
        }
        std::array<float, 2> step(const std::array<float, 2>& in)
        {
            if (ring.empty() || (delay <= 0 && fraction <= 0.0f))
                return in;
            ring[static_cast<size_t>(write & mask)] = in;
            const auto& early = ring[static_cast<size_t>((write - delay) & mask)];
            const auto& late = ring[static_cast<size_t>((write - delay - 1) & mask)];
            ++write;
            return { early[0] + (late[0] - early[0]) * fraction,
                     early[1] + (late[1] - early[1]) * fraction };
        }
    };
    std::array<AlignedDry, moduleCount> alignedDry;
};

// How long a newly inserted effect takes to swell in, and how long the power switch takes to fade one in or out.
constexpr double entrySeconds = .7, exitSeconds = .4, powerSeconds = .12;

inline float entryLevel(juce::SmoothedValue<float>& entry)
{
    const auto t = entry.getNextValue();
    return t * t * (3.f - 2.f * t);
}

constexpr std::array<std::array<Module, 3>, 6> legacyOrders {{
    { tapeModule, tremoloModule, saturationModule }, { tapeModule, saturationModule, tremoloModule },
    { tremoloModule, tapeModule, saturationModule }, { tremoloModule, saturationModule, tapeModule },
    { saturationModule, tapeModule, tremoloModule }, { saturationModule, tremoloModule, tapeModule }
}};

juce::AudioProcessorValueTreeState::ParameterLayout parameters()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> extraCopies;
    const auto add = [&](Parameter key, const auto& make)
    {
        layout.add(make(juce::ParameterID { parameterIds[key], 1 }, juce::String{}));
        if (hasSecondary(key))
            for (int copy = 1; copy < rack::cartridgeCopies; ++copy)
                extraCopies.push_back(make(juce::ParameterID { copyId(parameterIds[key], copy), 2 }, rack::copySuffix(copy)));
    };
    const auto toggle = [&](Parameter key, const juce::String& name, bool value)
    {
        add(key, [&](auto id, const juce::String& suffix)
        {
            return std::make_unique<juce::AudioParameterBool>(id, name + suffix, value);
        });
    };
    const auto choice = [&](Parameter key, const juce::String& name, const juce::StringArray& items, int value)
    {
        add(key, [&](auto id, const juce::String& suffix)
        {
            return std::make_unique<juce::AudioParameterChoice>(id, name + suffix, items, value);
        });
    };
    const auto number = [&](Parameter key, const char* name, const char* unit, float minimum,
                            float maximum, float step, float value, float centre = 0.0f)
    {
        add(key, [&](auto id, const juce::String& suffix)
        {
            const float max = (key == delayFeedback || key == delayFeedbackRight) && suffix.isNotEmpty() ? 100.0f : maximum;
            juce::NormalisableRange<float> range { minimum, max, step };
            if (centre > minimum && centre < max)
                range.setSkewForCentre(centre);
            auto attributes = juce::AudioParameterFloatAttributes().withLabel(unit);
            // Percentages and milliseconds read as whole numbers everywhere (knobs, readouts, host).
            if (juce::String(unit) == "%" || juce::String(unit) == "ms")
                attributes = attributes.withStringFromValueFunction([](float v, int) { return juce::String(juce::roundToInt(v)); });
            return std::make_unique<juce::AudioParameterFloat>(id, name + suffix, range, value, attributes);
        });
    };

    choice(effectOrder, "Effect Order", { "Warbler > Shiver > Ember", "Warbler > Ember > Shiver",
        "Shiver > Warbler > Ember", "Shiver > Ember > Warbler", "Ember > Warbler > Shiver",
        "Ember > Shiver > Warbler" }, 0);
    choice(resamplerSlot, "Bitrot Slot", { "1", "2", "3", "4" }, 3);
    choice(chorusSlot, "Mirage Slot", { "1", "2", "3", "4", "5" }, 4);
    choice(delaySlot, "Echolot Slot", { "1", "2", "3", "4", "5", "6" }, 5);
    number(globalMix, "Global Mix", "%", 0, 100, 0.1f, 100);

    toggle(tapeActive, "Warbler Active", true);
    number(tapeDepth, "Warbler Depth", "%", 0, 100, 0.1f, 10);
    number(tapeWowRate, "Warbler Wow Rate", "Hz", 0.1f, 3, 0.01f, 0.6f);
    number(tapeFlutterRate, "Warbler Flutter Rate", "Hz", 3, 30, 0.01f, 11);
    number(tapeFlutterAmount, "Warbler Flutter Amount", "%", 0, 100, 0.1f, 10);
    number(tapeAgedColor, "Warbler Aged Color", "%", 0, 100, 0.1f, 0);
    toggle(tapeNoise, "Warbler Noise", false);
    choice(tapeNoiseType, "Warbler Noise Type", { "Vinyl", "Vinyl 2", "Electronic Hiss", "Tape Noise", "Room Noise" }, 0);
    number(tapeNoiseGain, "Warbler Noise Gain", "dB", -60, 0, .1f, -35);
    number(tapeDropoutRate, "Warbler Dropout Rate", "Hz", .1f, 15, .01f, 2.3f);
    number(tapeDropoutDepth, "Warbler Dropout Depth", "%", 0, 100, .1f, 0);

    toggle(tremoloActive, "Shiver Active", false);
    choice(tremoloMode, "Shiver Mode", { "Type A", "Type B" }, 0);
    number(tremoloDepth, "Shiver Depth", "%", 0, 100, 0.1f, 50);
    number(tremoloRate, "Shiver Rate", "Hz", 0.01f, 15, 0.001f, 0.5f, 1.88f);
    toggle(tremoloSync, "Shiver Sync", true);
    choice(tremoloNote, "Shiver Note", { "1/64", "1/32", "1/16", "1/8", "1/4", "1/2", "1/1" }, 3);
    choice(tremoloTiming, "Shiver Timing", { "Straight", "Triplet", "Dotted" }, 0);
    number(tremoloShape, "Shiver Shape", "%", 0, 100, 0.1f, 50);
    toggle(tremoloStereo, "Shiver Stereo", false);

    toggle(saturationActive, "Ember Active", false);
    choice(saturationMode, "Ember Mode", { "Soft", "Saturate", "Drive" }, 1);
    number(saturationDrive, "Ember Drive", "dB", 0, 30.9f, 0.01f, 0, 14.4f);
    number(saturationFrequency, "Ember Frequency", "Hz", 50, 10000, 1, 499, 499);
    number(saturationTone, "Ember Tone", "%", 0, 100, 0.1f, 50);
    number(saturationMix, "Ember Mix", "%", 0, 100, 0.1f, 100);

    toggle(resamplerActive, "Bitrot Active", false);
    number(resamplerRate, "Bitrot Rate", "Hz", 44, 44100, 1.0f, 11025, 5551);
    number(resamplerDrive, "Bitrot Drive", "dB", 0, 12, .01f, 0, 8);
    toggle(resamplerPreFilter, "Bitrot Pre Filter", false);
    toggle(resamplerPostFilter, "Bitrot Post Filter", true);
    number(resamplerJitter, "Bitrot Jitter", "%", 0, 100, .1f, 0);

    toggle(chorusActive, "Mirage Active", false);
    number(chorusDepth, "Mirage Depth", "%", 0, 100, .1f, 40);
    number(chorusRate, "Mirage Rate", "Hz", .01f, 5, .001f, .25f, .634f);
    choice(chorusWaveform, "Mirage Waveform", { "Triangle", "Sine" }, 0);
    number(chorusSaturation, "Mirage Saturation", "dB", 0, 18, .01f, 3);
    number(chorusAnalog, "Mirage Analog", "%", 0, 100, .1f, 0);
    toggle(chorusStereo, "Mirage Stereo", true);
    number(chorusWidth, "Mirage Width", "%", 0, 100, .1f, 30);
    number(chorusMix, "Mirage Mix", "%", 0, 100, .1f, 30);

    toggle(delayActive, "Echolot Active", false);
    choice(delayType, "Echolot Type", { "Standard", "PingPong" }, 0);
    number(delayWarp, "Echolot Warp", "x", .75f, 1.5f, .001f, 1);
    number(delayTime, "Echolot Time", "ms", 1, 2500, .1f, 374, 313);
    toggle(delaySync, "Echolot Sync", true);
    choice(delayNote, "Echolot Note", { "1/64", "1/32", "1/16", "1/8", "1/4", "1/2", "1/1" }, 3);
    choice(delayTiming, "Echolot Timing", { "Straight", "Triplet", "Dotted" }, 0);
    number(delayFeedback, "Echolot Feedback", "%", 0, 200, .1f, 50);
    number(delaySaturation, "Echolot Saturation", "dB", 0, 18, .01f, 3);
    number(delayAnalog, "Echolot Analog", "%", 0, 100, .1f, 0);
    number(delayHighpass, "Echolot HPF", "Hz", 10, 1000, 1, 10, 257);
    number(delayLowpass, "Echolot LPF", "Hz", 500, 22000, 1, 10000, 1171);
    choice(delaySlope, "Echolot LPF Slope", { "12 dB", "24 dB" }, 1);
    number(delayModRate, "Echolot Mod Rate", "Hz", .1f, 15, .001f, .4f, 1.96f);
    number(delayModDepth, "Echolot Mod Depth", "%", 0, 100, .1f, 0);
    toggle(delayFreeze, "Echolot Freeze", false);
    number(delayMix, "Echolot Mix", "%", 0, 100, .1f, 50);

    choice(reverseSlot, "Rewind Slot", { "1", "2", "3", "4", "5", "6", "7" }, 6);
    choice(reverbSlot, "Halo Slot", { "1", "2", "3", "4", "5", "6", "7", "8" }, 7);

    toggle(reverseActive, "Rewind Active", false);
    choice(reverseType, "Rewind Type", { "Standard", "PingPong" }, 0);
    choice(reverseNote, "Rewind Note", { "1/64", "1/32", "1/16", "1/8", "1/4", "1/2", "1/1" }, 5);
    choice(reverseTiming, "Rewind Timing", { "Straight", "Triplet", "Dotted" }, 0);
    number(reverseForward, "Rewind Forward", "%", 0, 100, .1f, 25);
    number(reverseHighpass, "Rewind HPF", "Hz", 10, 1000, 1, 10, 257);
    number(reverseLowpass, "Rewind LPF", "Hz", 500, 22000, 1, 10000, 1171);
    number(reversePitch, "Rewind Pitch", "semi", -12, 12, 1, 0);
    number(reverseMix, "Rewind Mix", "%", 0, 100, .1f, 50);

    toggle(reverbActive, "Halo Active", false);
    choice(reverbType, "Halo Type", { "Room", "Plate", "Hall" }, 1);
    number(reverbPreDelay, "Halo Pre Delay", "ms", 0, 200, .1f, 0, 50);
    number(reverbEarlyLate, "Halo Early Late", "%", 0, 100, .1f, 50);
    number(reverbSize, "Halo Size", "%", 0, 100, .1f, 50);
    number(reverbDecay, "Halo Decay", "s", .1f, 60, .01f, 2, 7.6f);
    number(reverbHighpass, "Halo HPF", "Hz", 10, 500, 1, 10, 132);
    number(reverbLowpass, "Halo LPF", "Hz", 500, 22000, 1, 10000, 1171);
    number(reverbModRate, "Halo Mod Rate", "Hz", .1f, 5, .001f, .5f, .713f);
    number(reverbModDepth, "Halo Mod Depth", "%", 0, 100, .1f, 0);
    number(reverbSaturation, "Halo Saturation", "dB", 0, 12, .01f, 0);
    number(reverbMix, "Halo Mix", "%", 0, 100, .1f, 25);

    choice(stretchSlot, "Taffy Slot", { "1", "2", "3", "4", "5", "6", "7", "8", "9" }, 8);
    toggle(stretchActive, "Taffy Active", false);
    choice(stretchEngine, "Taffy Engine", { "Smooth", "Nuskool", "OG Stretch", "Hard Stretch" }, 0);
    choice(stretchLength, "Taffy Length", { "1/4 Bar", "1/2 Bar", "1 Bar", "2 Bars", "4 Bars" }, 2);
    choice(stretchShape, "Taffy Shape", { "Hold", "Ramp Up", "Ramp Down", "Swell", "Steps" }, 0);
    number(stretchRatio, "Taffy Ratio", "x", 1, 20, .01f, 2, 4);
    number(stretchStart, "Taffy Start", "%", 0, 100, .1f, 0);
    number(stretchLand, "Taffy Land", "%", 0, 100, .1f, 75);
    // WHIPLASH marks its program out the same way. Land defaults to the whole bar, which means the rush runs
    // until it catches live by itself -- what the card did before these two existed.
    number(whiplashStart, "Whiplash Start", "%", 0, 100, .1f, 0);
    number(whiplashLand, "Whiplash Land", "%", 0, 100, .1f, 100);
    number(stretchCycle, "Taffy Cycle", "smp", 20, 4000, 1, 998, 700);
    number(stretchOverlap, "Taffy Overlap", "%", 0, 50, .1f, 25);
    number(stretchMix, "Taffy Mix", "%", 0, 100, .1f, 100);
    toggle(vhsActive, "Camcorder Active", false);
    choice(vhsSpeed, "Camcorder Speed", { "SP", "LP", "EP" }, 0);
    number(vhsWear, "Camcorder Wear", "%", 0, 100, .1f, 35);
    number(vhsTracking, "Camcorder Tracking", "%", 0, 100, .1f, 20);
    number(vhsWobble, "Camcorder Wobble", "%", 0, 100, .1f, 30);
    number(vhsMix, "Camcorder Mix", "%", 0, 100, .1f, 100);
    toggle(grainActive, "Swarm Active", false);
    choice(grainScale, "Swarm Scale", rack::GranularCloud::scaleNames(), 1);
    number(grainSize, "Swarm Size", "ms", 10, 1000, 1, 120, 120);
    number(grainDensity, "Swarm Density", "Hz", .5f, 100, .1f, 12, 12);
    toggle(grainSync, "Swarm Sync", false);
    choice(grainDivision, "Swarm Division", rack::GranularCloud::divisionNames(), 10);
    number(grainPosition, "Swarm Position", "ms", 0, 2000, .1f, 20, 300);
    number(grainPitch, "Swarm Pitch", "", -24, 24, 1, 0);
    number(grainPitchRandom, "Swarm Pitch Random", "%", 0, 100, .1f, 0);
    number(grainSizeRandom, "Swarm Size Random", "%", 0, 100, .1f, 0);
    number(grainDensityRandom, "Swarm Density Random", "%", 0, 100, .1f, 0);
    number(grainWidth, "Swarm Width", "%", 0, 100, .1f, 50);
    toggle(grainReverse, "Swarm Reverse", false);
    number(grainWindow, "Swarm Window", "%", 0, 100, .1f, 100);
    number(grainVoices, "Swarm Voices", "", 1, 16, 1, 8);
    number(grainFeedback, "Swarm Feedback", "%", 0, 100, .1f, 0);
    number(grainHighpass, "Swarm HPF", "Hz", 20, 2000, 1, 80, 200);
    number(grainLowpass, "Swarm LPF", "Hz", 20, 20000, 1, 9000, 2000);
    toggle(grainStretch, "Swarm Stretch", false);
    number(grainStretchSpeed, "Swarm Stretch Speed", "%", 0, 100, .1f, 50);
    choice(grainRetrigger, "Swarm Retrigger", rack::GranularCloud::retriggerNames(), 0);
    number(grainOffset, "Swarm Offset", "ms", 0, 250, .1f, 0, 40);
    number(grainToneHighpass, "Swarm Tone HPF", "Hz", 20, 5000, 1, 20, 300);
    number(grainToneLowpass, "Swarm Tone LPF", "Hz", 200, 20000, 1, 20000, 3000);
    number(grainMix, "Swarm Mix", "%", 0, 100, .1f, 50);
    toggle(spectralActive, "Prism Active", false);
    choice(spectralMode, "Prism Mode", { "Freeze", "Smear", "Drift", "Warp", "Sparse", "Phase",
                                         "Mirror", "Sieve", "Shimmer", "Contrast" }, 1);
    number(spectralAmount, "Prism Amount", "%", 0, 100, .1f, 50);
    choice(spectralSize, "Prism Size", { "1K", "2K", "4K" }, 1);
    number(spectralTone, "Prism Tone", "%", 0, 100, .1f, 50);
    number(spectralMix, "Prism Mix", "%", 0, 100, .1f, 50);
    choice(spectralRate, "Prism Rate", rack::GranularCloud::divisionNames(), 18);
    // Smear only, and all three neutral at their defaults: a session saved before they existed loads them at 0
    // and sounds exactly as it did. See docs/superpowers/specs/2026-12-07-smear-expansion-design.md.
    number(spectralSmearTilt, "Prism Smear Tilt", "%", -100, 100, .1f, 0);
    number(spectralSmearBlur, "Prism Smear Blur", "%", 0, 100, .1f, 0);
    number(spectralSmearShimmer, "Prism Smear Shimmer", "%", 0, 100, .1f, 0);
    // The Clutch cartridge. Registered last, so no earlier parameter moves.
    toggle(compressorActive, "Clutch Active", false);
    choice(compressorGrip, "Clutch Grip", rack::Clutch::gripNames(), 1);
    number(compressorThreshold, "Clutch Threshold", "dB", -60, 0, .1f, -18);
    number(compressorRatio, "Clutch Ratio", ":1", 1, 20, .1f, 4, 4);
    number(compressorAttack, "Clutch Attack", "ms", .1f, 200, .1f, 10, 20);
    number(compressorRelease, "Clutch Release", "ms", 5, 2000, 1, 150, 250);
    number(compressorKnee, "Clutch Knee", "dB", 0, 24, .1f, 6);
    number(compressorMakeup, "Clutch Makeup", "dB", -12, 24, .1f, 0);
    number(compressorLean, "Clutch Lean", "%", -100, 100, .1f, 0);
    number(compressorBloom, "Clutch Bloom", "%", 0, 100, .1f, 0);
    number(compressorSplit, "Clutch Split", "%", 0, 100, .1f, 0);
    number(compressorCrossover, "Clutch Crossover", "Hz", 60, 2000, 1, 220, 400);
    number(compressorGhost, "Clutch Ghost", "%", 0, 100, .1f, 0);
    choice(compressorGhostDivision, "Clutch Ghost Division", rack::GranularCloud::divisionNames(), 12);
    number(compressorDrive, "Clutch Drive", "%", 0, 100, .1f, 0);
    number(compressorMix, "Clutch Mix", "%", 0, 100, .1f, 100);
    // The patch buses. Tap sends what a card adds to a bus; Feed reads a card's input from one instead of the
    // main path. Both default to no routing, so a session saved before them sounds the same.
    // See docs/superpowers/specs/2026-12-07-patch-bus-routing-design.md.
    for (size_t i = 0; i < patchedModules; ++i)
    {
        const juce::String effect(rack::effectNames[i].name);
        choice(tapParameters[i], effect + " Tap", { "Off", "A", "B", "A only", "B only" }, 0);
        choice(feedParameters[i], effect + " Feed", { "Main", "A", "B" }, 0);
    }
    number(busAReturn, "Bus A Return", "%", 0, 200, .1f, 100);
    number(busBReturn, "Bus B Return", "%", 0, 200, .1f, 100);
    // The Pigment cartridge, whose band levels come from a dropped photograph rather than from knobs.
    // See docs/superpowers/specs/2026-12-07-pigment-image-dna-design.md.
    toggle(pigmentActive, "Pigment Active", false);
    number(pigmentDepth, "Pigment Depth", "%", 0, 100, .1f, 100);
    number(pigmentScan, "Pigment Scan", "%", 0, 100, .1f, 70);
    number(pigmentFocus, "Pigment Focus", "%", 0, 100, .1f, 50);
    choice(pigmentRate, "Pigment Rate", rack::GranularCloud::divisionNames(), 18);
    number(pigmentResonance, "Pigment Resonance", "%", 0, 100, .1f, 50);
    number(pigmentDrive, "Pigment Drive", "%", 0, 100, .1f, 0);
    number(pigmentTilt, "Pigment Tilt", "%", -100, 100, .1f, 0);
    number(pigmentMix, "Pigment Mix", "%", 0, 100, .1f, 100);
    choice(pigmentTap, "Pigment Tap", { "Off", "A", "B", "A only", "B only" }, 0);
    choice(pigmentFeed, "Pigment Feed", { "Main", "A", "B" }, 0);
    // SONIC CELL, to the specification's own parameter table. Mutation at 0 is the input itself, every protection
    // is on by default, and Evolve starts at nothing, so a card just inserted is the mildest version of itself.
    // See docs/superpowers/specs/2026-12-07-sonic-cell-design.md.
    toggle(cellActive, "Sonic Cell Active", false);
    // A new card opens in Transport, because Transport is the only mode that can put a partial where the input
    // has none: the other three are bounded gains on what is already there, and a bounded gain can emphasise but
    // never create, which is why the card read as "doing something, but nothing useful". A session saved before
    // this keeps whichever mode it stored, and one saved before the mode existed at all is put back to Motion.
    choice(cellMode, "Sonic Cell Mode", rack::SonicCell::modeNames(), 1);
    // Mutation and Punch compound: at the old 50 and 65, a card held at an attack was mutating at 17.5% of full,
    // before the band confidences and the smoothing took their own share of it, and the card read as doing almost
    // nothing. 70 is clearly transformative where it matters and still leaves Punch its whole range to stand the
    // card back at an onset. Sessions saved before this keep their own values; only a new card gets these.
    number(cellMutation, "Sonic Cell Mutation", "%", 0, 100, .1f, 70);
    number(cellDistance, "Sonic Cell Distance", "%", 0, 100, .1f, 45);
    number(cellMotion, "Sonic Cell Motion", "%", 0, 100, .1f, 50);
    // Evolve defaulted to zero, and Evolve is the only ingredient the Evolve mode has that Motion does not:
    // selecting the mode and leaving the card alone gave output bit-identical to Motion's, which is what "evolve
    // doesn't change anything" means. A mode's own depth control cannot default to off.
    number(cellEvolve, "Sonic Cell Evolve", "%", 0, 100, .1f, 50);
    number(cellPunch, "Sonic Cell Punch", "%", 0, 100, .1f, 65);
    toggle(cellBass, "Sonic Cell Protect Bass", true);
    number(cellBassFreq, "Sonic Cell Bass Anchor", "Hz", 50, 250, 1, 120, 110);
    number(cellMemory, "Sonic Cell Memory", " events", 4, 32, 1, 16);
    toggle(cellFreeze, "Sonic Cell Freeze", false);
    number(cellSeed, "Sonic Cell Seed", "", 1, 999, 1, 1);
    number(cellMix, "Sonic Cell Mix", "%", 0, 100, .1f, 100);
    choice(cellTap, "Sonic Cell Tap", { "Off", "A", "B", "A only", "B only" }, 0);
    choice(cellFeed, "Sonic Cell Feed", { "Main", "A", "B" }, 0);
    // Riptide. Spread at 0 is every band at speed one, which is the input exactly.
    // See docs/superpowers/specs/2026-12-07-riptide-design.md.
    toggle(riptideActive, "Riptide Active", false);
    number(riptideSpread, "Riptide Spread", "%", 0, 100, .1f, 50);
    number(riptideTilt, "Riptide Tilt", "%", -100, 100, .1f, 0);
    number(riptideReverse, "Riptide Reverse", "%", 0, 100, .1f, 0);
    number(riptideSpan, "Riptide Span", "ms", 20, 120, 1, 60);
    choice(riptideCatch, "Riptide Catch", rack::Riptide::catchNames(), 0);
    number(riptideGrip, "Riptide Grip", "%", 0, 100, .1f, 25);
    number(riptideMix, "Riptide Mix", "%", 0, 100, .1f, 100);
    choice(riptideTap, "Riptide Tap", { "Off", "A", "B", "A only", "B only" }, 0);
    choice(riptideFeed, "Riptide Feed", { "Main", "A", "B" }, 0);
    toggle(transportStop, "Tape Stop", false);
    number(transportStopTime, "Tape Stop Time", "ms", 50, 4000, 1, 900, 700);
    number(transportStartTime, "Tape Start Time", "ms", 20, 2000, 1, 350, 300);
    number(globalGenerations, "Global Generations", "x", 1, 10, .01f, 1);
    rack::ModulationParameters::add(layout);

    number(inputGain, "Input Gain", "dB", -24, 24, .01f, 0);
    number(outputGain, "Output Gain", "dB", -24, 24, .01f, 0);
    number(globalWidth, "Global Width", "%", 0, 200, .1f, 100);
    number(globalPitch, "Global Pitch", "semi", -12, 12, 1, 0);
    number(globalDetune, "Global Detune", "cents", -50, 50, 1, 0);
    toggle(eqActive, "EQ Active", true);
    number(eqLowFrequency, "EQ Low Freq", "Hz", 80, 500, 1, 250, 132);
    number(eqLowGain, "EQ Low Gain", "dB", -15, 15, .01f, 0);
    number(eqMidFrequency, "EQ Mid Freq", "Hz", 500, 3000, 1, 2000, 812);
    number(eqMidGain, "EQ Mid Gain", "dB", -15, 15, .01f, 0);
    number(eqHighFrequency, "EQ High Freq", "Hz", 3000, 15000, 1, 8000, 4500);
    number(eqHighGain, "EQ High Gain", "dB", -15, 15, .01f, 0);
    number(resamplerBits, "Bitrot Bits", "bit", 2, 24, .1f, 12, 10);
    {
        juce::StringArray machines;
        for (const auto& machine : rack::ResamplerMachine::profiles())
            machines.add(machine.name);
        choice(resamplerMachine, "Bitrot Machine", machines, 0);
    }
    number(resamplerStarve, "Bitrot Starve", "%", -100, 100, .1f, 0);
    number(resamplerSkew, "Bitrot Skew", "%", 0, 100, .1f, 0);
    number(resamplerStutter, "Bitrot Stutter", "%", 0, 100, .1f, 0);
    toggle(convolutionActive, "Postcard Active", false);
    choice(convolutionImpulse, "Postcard IR", rack::ImpulseLibrary::names(), rack::ImpulseLibrary::indexOf("Hall Grand"));
    number(convolutionSize, "Postcard Size", "%", 50, 150, .1f, 100);
    number(convolutionDecay, "Postcard Decay", "%", 10, 100, .1f, 100);
    number(convolutionPreDelay, "Postcard Pre Delay", "ms", 0, 250, .1f, 0, 40);
    number(convolutionLowCut, "Postcard Low Cut", "Hz", 20, 1000, 1, 20, 150);
    number(convolutionHighCut, "Postcard High Cut", "Hz", 1000, 20000, 1, 20000, 6000);
    number(convolutionWidth, "Postcard Width", "%", 0, 150, .1f, 100);
    // The Wet knob keeps the old Mix parameter's ID, so automation and saved sessions still find it.
    number(convolutionMix, "Postcard Mix", "%", 0, 100, .1f, 35);
    number(convolutionDry, "Postcard Dry", "%", 0, 100, .1f, 100);
    toggle(resonatorActive, "Windharp Active", false);
    choice(resonatorChord, "Windharp Chord", rack::Harmony::chordNames(), 0);
    choice(resonatorKey, "Windharp Key", rack::Harmony::keyNames(), 9);
    choice(resonatorOctave, "Windharp Octave", rack::Harmony::octaveNames(), 2);
    choice(resonatorBody, "Windharp Body", rack::ResonatorBank::bodyNames(), 0);
    number(resonatorDecay, "Windharp Decay", "s", .05f, 8, .01f, 1.2f, 1);
    number(resonatorTone, "Windharp Tone", "%", 0, 100, .1f, 50);
    number(resonatorSpread, "Windharp Spread", "ct", 0, 30, .1f, 5);
    number(resonatorWidth, "Windharp Width", "%", 0, 100, .1f, 60);
    number(resonatorMix, "Windharp Mix", "%", 0, 100, .1f, 50);
    toggle(vocoderActive, "Choirbot Active", false);
    choice(vocoderCarrier, "Choirbot Carrier", rack::VocoderBank::carrierNames(), 0);
    choice(vocoderChord, "Choirbot Chord", rack::Harmony::chordNames(), 0);
    choice(vocoderKey, "Choirbot Key", rack::Harmony::keyNames(), 9);
    choice(vocoderOctave, "Choirbot Octave", rack::Harmony::octaveNames(), 2);
    choice(vocoderBands, "Choirbot Bands", rack::VocoderBank::bandNames(), 1);
    number(vocoderFormant, "Choirbot Formant", "st", -12, 12, .01f, 0);
    number(vocoderResponse, "Choirbot Response", "ms", 2, 200, .1f, 20, 30);
    number(vocoderSibilance, "Choirbot Sibilance", "%", 0, 100, .1f, 30);
    number(vocoderMix, "Choirbot Mix", "%", 0, 100, .1f, 80);
    toggle(pitchActive, "Shifty Active", false);
    number(pitchSemitones, "Shifty Pitch", "st", -24, 24, 1, 0);
    number(pitchFine, "Shifty Fine", "ct", -100, 100, 1, 0);
    number(pitchFormant, "Shifty Formant", "st", -12, 12, .01f, 0);
    choice(pitchFormantMode, "Shifty Formant Mode", rack::PitchShifter::formantModeNames(), 0);
    number(pitchGlide, "Shifty Glide", "ms", 0, 2000, 1, 0, 150);
    number(pitchMix, "Shifty Mix", "%", 0, 100, .1f, 100);
    toggle(distortionActive, "Destructor Active", false);
    choice(distortionMode, "Destructor Mode", { "Hard", "Diode", "Fuzz", "Fold", "Rectify" }, 0);
    number(distortionDrive, "Destructor Drive", "%", 0, 100, .1f, 50);
    number(distortionTone, "Destructor Tone", "%", 0, 100, .1f, 50);
    number(distortionLevel, "Destructor Level", "dB", -24, 12, .1f, 0);
    number(distortionMix, "Destructor Mix", "%", 0, 100, .1f, 100);
    number(distortionBias, "Destructor Bias", "%", -100, 100, .1f, 0);
    number(distortionTight, "Destructor Tight", "Hz", 20, 500, 1, 60, 120);
    number(distortionGate, "Destructor Gate", "dB", -80, -20, .1f, -80);
    // Echolot's right side. Linked (the default) the right channel follows Time, Note, Timing and Feedback, which are
    // then the left channel's own; unlinked the right channel runs on these. Registered last so that no earlier
    // parameter changes its place.
    toggle(delayLink, "Echolot Link L/R", true);
    number(delayTimeRight, "Echolot Time R", "ms", 1, 2500, .1f, 374, 313);
    choice(delayNoteRight, "Echolot Note R", { "1/64", "1/32", "1/16", "1/8", "1/4", "1/2", "1/1" }, 3);
    choice(delayTimingRight, "Echolot Timing R", { "Straight", "Triplet", "Dotted" }, 0);
    number(delayFeedbackRight, "Echolot Feedback R", "%", 0, 200, .1f, 50);
    // The Tonewheel and Slurry cartridges, then the header's Bypass. Registered last so no earlier parameter moves.
    toggle(tonewheelActive, "Tonewheel Active", false);
    number(tonewheelLowFreq, "Tonewheel Low Freq", "Hz", 20, 500, 1, 100, 100);
    number(tonewheelLowGain, "Tonewheel Low Gain", "dB", -15, 15, .1f, 0);
    number(tonewheelMid1Freq, "Tonewheel Mid 1 Freq", "Hz", 100, 8000, 1, 400, 800);
    number(tonewheelMid1Gain, "Tonewheel Mid 1 Gain", "dB", -15, 15, .1f, 0);
    number(tonewheelMid1Q, "Tonewheel Mid 1 Q", "", .2f, 10, .01f, 1, 1);
    number(tonewheelMid2Freq, "Tonewheel Mid 2 Freq", "Hz", 500, 16000, 1, 2500, 3000);
    number(tonewheelMid2Gain, "Tonewheel Mid 2 Gain", "dB", -15, 15, .1f, 0);
    number(tonewheelMid2Q, "Tonewheel Mid 2 Q", "", .2f, 10, .01f, 1, 1);
    number(tonewheelHighFreq, "Tonewheel High Freq", "Hz", 1000, 20000, 1, 8000, 6000);
    number(tonewheelHighGain, "Tonewheel High Gain", "dB", -15, 15, .1f, 0);
    number(tonewheelOutput, "Tonewheel Output", "dB", -12, 12, .1f, 0);
    toggle(slurryActive, "Slurry Active", false);
    choice(slurryType, "Slurry Type", { "LP 12", "LP 24", "HP", "BP", "Notch" }, 0);
    number(slurryCutoff, "Slurry Cutoff", "Hz", 20, 20000, 1, 1000, 800);
    number(slurryResonance, "Slurry Resonance", "%", 0, 100, .1f, 30);
    number(slurryDrive, "Slurry Drive", "%", 0, 100, .1f, 0);
    number(slurryMix, "Slurry Mix", "%", 0, 100, .1f, 100);
    toggle(globalBypass, "Bypass", false);
    // Windharp's Gain, registered after everything else so no earlier parameter moves.
    number(resonatorGain, "Windharp Gain", "dB", -24, 12, .1f, 0);
    // The Dry and Wet levels of every card, as the two dots on its face. Both start at 100, where the card is
    // exactly what it was before they existed, so every session and preset saved without them is unchanged.
    //
    // They are separate from Mix on purpose. Mix decides how much of the card is in the sound; Dry and Wet are
    // levels on either side of that decision, so a modulator can duck the untreated sound while the treated one
    // holds, or pump only the treated one, which Mix alone cannot do from one knob.
    // See docs/superpowers/specs/2026-12-07-dry-wet-dots-design.md.
    // Only the cards that existed when the dots were added. A card added since then registers its own pair in
    // its own block at the end, like every other late arrival, because extending this loop would shift every
    // parameter registered after it and re-point whatever a host has already automated.
    // "Dry Level" and "Wet Level", not "Dry" and "Wet": Postcard already had a "Postcard Dry" and a "Postcard
    // Wet" of its own from before the dots existed, so the plain names gave the host -- and the modulation
    // destination list, which is a choice parameter -- two entries spelled identically. A host restoring
    // automation by name resolves a repeated string to whichever came first, which is not a coin the user gets
    // to see flipped. The longer name also says what these are: levels either side of the card, not a blend.
    for (size_t i = 0; i < rack::dottedInRun; ++i)
    {
        const juce::String effect(rack::effectNames[i].name);
        const auto dryName = effect + " Dry Level", wetName = effect + " Wet Level";
        number(dryParameters[i], dryName.toRawUTF8(), "%", 0, 100, .1f, 100);
        number(wetParameters[i], wetName.toRawUTF8(), "%", 0, 100, .1f, 100);
    }

    // Pigment's engine, and the two controls only its second engine uses.
    //
    // Colour is the twelve-band bank the card shipped with. Material reads the picture as a body that rings, which
    // is the only way the image can put a partial into the sound rather than merely shade the ones already there.
    // A new instance gets Material, because that is the better card; a session saved before Material existed is
    // forced back to Colour when its state is restored, so nothing anybody has already mixed changes under them.
    // See docs/superpowers/specs/2026-12-07-pigment-material-engine-design.md.
    choice(pigmentEngine, "Pigment Engine", { "Colour", "Material" }, 1);
    number(pigmentExcite, "Pigment Excite", "%", 0, 100, .1f, 60);
    number(pigmentTexture, "Pigment Texture", "%", 0, 100, .1f, 35);
    // Registered last, so no host-visible parameter index moves. A new card opens with it well up, because
    // Transport at nothing is the gain engine exactly and a mode that does nothing until a second knob is found
    // is a mode nobody will find. A session saved before it existed is put back to 0, so nothing already mixed
    // moves under anybody.
    number(cellTransport, "Sonic Cell Transport", "%", 0, 100, .1f, 65);
    // Pigment's body follows the melody. Full by default: a body that plays one note whatever is fed to it is
    // not what anybody wants from the card, and a session saved before this existed is put back to 0 when its
    // state is restored, so nothing already mixed changes.
    number(pigmentTrack, "Pigment Follow", "%", 0, 100, .1f, 100);
    // Prism's working band. Wide open by default, which is the card as it was: a session saved before these
    // existed has them at their own defaults and is untouched.
    // Paradox. See Source/Dsp/Paradox.h, and the pitch it was built from: a bar's rhythm becomes the waveform
    // of a new instrument and the same bar's tone becomes the groove that articulates it. Recast at 0 is the
    // card's input exactly, which is also where it sits until it has learned a phrase.
    toggle(paradoxActive, "Paradox Active", false);
    number(paradoxRecast, "Paradox Recast", "%", 0, 100, .1f, 100);
    number(paradoxFold, "Paradox Fold", "%", 0, 100, .1f, 70);
    number(paradoxPulse, "Paradox Pulse", "%", 0, 100, .1f, 50);
    number(paradoxWeave, "Paradox Weave", "%", 0, 100, .1f, 35);
    number(paradoxMix, "Paradox Mix", "%", 0, 100, .1f, 100);
    choice(paradoxPitch, "Paradox Pitch", rack::Paradox::pitchNames(), 0);
    number(paradoxRoot, "Paradox Root", "st", -24, 24, 1, 0);
    choice(paradoxCapture, "Paradox Capture", rack::Paradox::captureNames(), 2);
    choice(paradoxEnvelope, "Paradox Envelope", rack::Paradox::envelopeNames(), 0);
    choice(paradoxScan, "Paradox Scan", rack::Paradox::scanNames(), 0);
    toggle(paradoxHold, "Paradox Hold", false);
    number(paradoxTilt, "Paradox Tilt", "%", -100, 100, .1f, 0);
    number(paradoxTrim, "Paradox Trim", "%", 0, 200, .1f, 100);
    choice(paradoxTap, "Paradox Tap", { "Off", "A", "B", "A only", "B only" }, 0);
    choice(paradoxFeed, "Paradox Feed", { "Main", "A", "B" }, 0);
    number(paradoxDryDot, "Paradox Dry Level", "%", 0, 100, .1f, 100);
    number(paradoxWetDot, "Paradox Wet Level", "%", 0, 100, .1f, 100);

    // Moodring. See Source/Dsp/Moodring.h. Flip at 0 is the card's input exactly; Key Auto reads the root from
    // the material itself. Mood is what the card is for: the chord changes quality and nothing else moves.
    toggle(moodringActive, "Moodring Active", false);
    number(moodringFlip, "Moodring Flip", "%", 0, 100, .1f, 100);
    number(moodringGrip, "Moodring Grip", "%", 0, 100, .1f, 50);
    number(moodringBody, "Moodring Body", "%", 0, 100, .1f, 100);
    number(moodringSift, "Moodring Sift", "%", 0, 100, .1f, 50);
    number(moodringMix, "Moodring Mix", "%", 0, 100, .1f, 100);
    choice(moodringMood, "Moodring Mood", rack::Moodring::moodNames(), 0);
    choice(moodringKey, "Moodring Key", rack::Moodring::keyNames(), 0);
    number(moodringVoices, "Moodring Voices", "", 1, rack::moodVoices, 1, 6);
    choice(moodringTap, "Moodring Tap", { "Off", "A", "B", "A only", "B only" }, 0);
    choice(moodringFeed, "Moodring Feed", { "Main", "A", "B" }, 0);
    number(moodringDryDot, "Moodring Dry Level", "%", 0, 100, .1f, 100);
    number(moodringWetDot, "Moodring Wet Level", "%", 0, 100, .1f, 100);

    // TIME DEBT. See Source/Dsp/TimeDebt.h. Borrow at 0 is a straight replay of the phrase; every setting above
    // it lands on the same boundary, because the plan is solved so the borrowing and the repayment cancel.
    toggle(timeDebtActive, "Time Debt Active", false);
    number(timeDebtBorrow, "Time Debt Borrow", "%", 0, 100, .1f, 50);
    number(timeDebtPressure, "Time Debt Pressure", "%", 0, 100, .1f, 50);
    number(timeDebtRepay, "Time Debt Repay", "%", 0, 100, .1f, 50);
    number(timeDebtLanding, "Time Debt Landing", "%", 0, 100, .1f, 35);
    number(timeDebtMix, "Time Debt Mix", "%", 0, 100, .1f, 100);
    choice(timeDebtMode, "Time Debt Mode", rack::TimeDebt::modeNames(), 0);
    choice(timeDebtCapture, "Time Debt Capture", rack::TimeDebt::captureNames(), 2);
    choice(timeDebtRecipe, "Time Debt Recipe", rack::TimeDebt::recipeNames(), 0);
    choice(timeDebtPolicy, "Time Debt Policy", rack::TimeDebt::policyNames(), 0);
    number(timeDebtSeed, "Time Debt Seed", "", 1, 64, 1, 1);
    toggle(timeDebtLock, "Time Debt Lock", false);
    number(timeDebtTexture, "Time Debt Texture", "%", 0, 100, .1f, 50);
    choice(timeDebtTap, "Time Debt Tap", { "Off", "A", "B", "A only", "B only" }, 0);
    choice(timeDebtFeed, "Time Debt Feed", { "Main", "A", "B" }, 0);
    number(timeDebtDryDot, "Time Debt Dry Level", "%", 0, 100, .1f, 100);
    number(timeDebtWetDot, "Time Debt Wet Level", "%", 0, 100, .1f, 100);

    // RICOCHET. See Source/Dsp/Ricochet.h. Collision at 0 leaves the particles running their own recordings
    // untouched, which is the baseline every other setting is heard against.
    toggle(ricochetActive, "Ricochet Active", false);
    number(ricochetPopulation, "Ricochet Population", "%", 0, 100, .1f, 50);
    number(ricochetSpeed, "Ricochet Speed", "%", 0, 100, .1f, 50);
    number(ricochetSpread, "Ricochet Spread", "%", 0, 100, .1f, 70);
    number(ricochetDensity, "Ricochet Density", "%", 0, 100, .1f, 50);
    number(ricochetCollision, "Ricochet Collision", "%", 0, 100, .1f, 60);
    number(ricochetInstability, "Ricochet Instability", "%", 0, 100, .1f, 30);
    number(ricochetMix, "Ricochet Mix", "%", 0, 100, .1f, 100);
    choice(ricochetMode, "Ricochet Mode", rack::Ricochet::modeNames(), 0);
    choice(ricochetInterval, "Ricochet Interval", rack::Ricochet::intervalNames(), 0);
    number(ricochetLifetime, "Ricochet Lifetime", "%", 0, 100, .1f, 50);
    number(ricochetSeed, "Ricochet Seed", "", 1, 64, 1, 1);
    toggle(ricochetLock, "Ricochet Lock", false);
    toggle(ricochetFreeze, "Ricochet Freeze", false);
    choice(ricochetTap, "Ricochet Tap", { "Off", "A", "B", "A only", "B only" }, 0);
    choice(ricochetFeed, "Ricochet Feed", { "Main", "A", "B" }, 0);
    number(ricochetDryDot, "Ricochet Dry Level", "%", 0, 100, .1f, 100);
    number(ricochetWetDot, "Ricochet Wet Level", "%", 0, 100, .1f, 100);

    // FALSE MEMORY. See Source/Dsp/FalseMemory.h. Generate and Fresh are momentary: the card acts on the rising
    // edge and browsing a generation never makes one, so a session can be auditioned without changing it.
    toggle(falseMemoryActive, "False Memory Active", false);
    number(falseMemoryForget, "False Memory Forget", "%", 0, 100, .1f, 30);
    number(falseMemoryRearrange, "False Memory Rearrange", "%", 0, 100, .1f, 40);
    number(falseMemoryInherit, "False Memory Inherit", "%", 0, 100, .1f, 60);
    number(falseMemoryMix, "False Memory Mix", "%", 0, 100, .1f, 100);
    choice(falseMemoryCapture, "False Memory Capture", rack::FalseMemory::captureNames(), 2);
    number(falseMemorySeed, "False Memory Seed", "", 1, 64, 1, 1);
    number(falseMemoryGeneration, "False Memory Generation", "", 0, 15, 1, 0);
    toggle(falseMemoryGenerate, "False Memory Generate", false);
    toggle(falseMemoryFresh, "False Memory Fresh", false);
    toggle(falseMemoryLock, "False Memory Lock", false);
    toggle(falseMemoryFreeze, "False Memory Freeze", false);
    toggle(falseMemoryHoldTiming, "False Memory Hold Timing", false);
    toggle(falseMemoryHoldPitch, "False Memory Hold Pitch", false);
    toggle(falseMemoryHoldBody, "False Memory Hold Body", false);
    choice(falseMemoryTap, "False Memory Tap", { "Off", "A", "B", "A only", "B only" }, 0);
    choice(falseMemoryFeed, "False Memory Feed", { "Main", "A", "B" }, 0);
    number(falseMemoryDryDot, "False Memory Dry Level", "%", 0, 100, .1f, 100);
    number(falseMemoryWetDot, "False Memory Wet Level", "%", 0, 100, .1f, 100);

    // MOLTING. See Source/Dsp/Molting.h. Mutation at zero is the aligned dry path, so the card's own baseline
    // is reachable from the knob rather than only from Mix.
    toggle(moltingActive, "Molting Active", false);
    number(moltingMutation, "Molting Mutation", "%", 0, 100, .1f, 55);
    number(moltingStages, "Molting Stages", "%", 0, 100, .1f, 50);
    number(moltingLifetime, "Molting Lifetime", "%", 0, 100, .1f, 50);
    number(moltingScatter, "Molting Scatter", "%", 0, 100, .1f, 50);
    number(moltingMix, "Molting Mix", "%", 0, 100, .1f, 100);
    choice(moltingCapture, "Molting Capture", rack::Molting::captureNames(), 2);
    number(moltingSeed, "Molting Seed", "", 1, 64, 1, 1);
    choice(moltingRange, "Molting Range", rack::Molting::rangeNames(), 1);
    choice(moltingFamily, "Molting Family", rack::Molting::familyNames(), 0);
    choice(moltingRetrigger, "Molting Retrigger", rack::Molting::retriggerNames(), 0);
    number(moltingProtect, "Molting Protect", "%", 0, 100, .1f, 50);
    toggle(moltingLock, "Molting Lock", false);
    toggle(moltingFreeze, "Molting Freeze", false);
    choice(moltingTap, "Molting Tap", { "Off", "A", "B", "A only", "B only" }, 0);
    choice(moltingFeed, "Molting Feed", { "Main", "A", "B" }, 0);
    number(moltingDryDot, "Molting Dry Level", "%", 0, 100, .1f, 100);
    number(moltingWetDot, "Molting Wet Level", "%", 0, 100, .1f, 100);

    // FALSE MEMORY's voicing controls. Texture and Tone are render-time: they change the generation already
    // selected, so a knob move is audible without regenerating. Reverse, Range and Interval are recipe-time
    // and take effect on the next generation.
    number(falseMemoryTexture, "False Memory Texture", "%", 0, 100, .1f, 50);
    number(falseMemoryTone, "False Memory Tone", "%", 0, 100, .1f, 50);
    number(falseMemoryReverse, "False Memory Reverse", "%", 0, 100, .1f, 35);
    choice(falseMemoryRange, "False Memory Range", rack::FalseMemory::rangeNames(), 2);
    choice(falseMemoryInterval, "False Memory Interval", rack::FalseMemory::intervalNames(), 0);
    // Space defaults to 100 %, which is what the card did before the control existed: every gap the phrase
    // remembers is reproduced. Turning it down holds each event on towards the next attack; at 0 nothing in
    // the phrase is silent.
    number(falseMemorySpace, "False Memory Space", "%", 0, 100, .1f, 100);

    // FERAL. See Source/Dsp/Feral.h. Obedience is the source's insistence against the network's own ring;
    // the Inspector holds the tuning, the trims and the pressure sensitivity.
    toggle(feralActive, "Feral Active", false);
    number(feralObedience, "Feral Obedience", "%", 0, 100, .1f, 55);
    number(feralTension, "Feral Tension", "%", 0, 100, .1f, 45);
    number(feralFracture, "Feral Fracture", "%", 0, 100, .1f, 30);
    number(feralBody, "Feral Body", "%", 0, 100, .1f, 50);
    number(feralMix, "Feral Mix", "%", 0, 100, .1f, 100);
    choice(feralRoot, "Feral Root", rack::Feral::rootNames(), 3);
    choice(feralFamily, "Feral Family", rack::Feral::familyNames(), 0);
    number(feralInTrim, "Feral In Trim", "%", 0, 100, .1f, 50);
    number(feralOutTrim, "Feral Out Trim", "%", 0, 100, .1f, 50);
    number(feralSense, "Feral Sensitivity", "%", 0, 100, .1f, 50);
    toggle(feralProtect, "Feral Protect", true);
    choice(feralTap, "Feral Tap", { "Off", "A", "B", "A only", "B only" }, 0);
    choice(feralFeed, "Feral Feed", { "Main", "A", "B" }, 0);
    number(feralDryDot, "Feral Dry Level", "%", 0, 100, .1f, 100);
    number(feralWetDot, "Feral Wet Level", "%", 0, 100, .1f, 100);

    // ALLOY. See Source/Dsp/Alloy.h. Purity is the card's internal composition -- the untouched original
    // against the extracted interaction -- and Mix stays the rack's bypass blend.
    toggle(alloyActive, "Alloy Active", false);
    number(alloyReaction, "Alloy Reaction", "%", 0, 100, .1f, 60);
    number(alloyConnections, "Alloy Connections", "%", 0, 100, .1f, 0);
    number(alloyPurity, "Alloy Purity", "%", 0, 100, .1f, 65);
    number(alloyWeight, "Alloy Weight", "%", 0, 100, .1f, 50);
    number(alloyMix, "Alloy Mix", "%", 0, 100, .1f, 100);
    number(alloyAsymmetry, "Alloy Asymmetry", "%", 0, 100, .1f, 35);
    number(alloyInTrim, "Alloy In Trim", "%", 0, 100, .1f, 50);
    number(alloyOutTrim, "Alloy Out Trim", "%", 0, 100, .1f, 50);
    toggle(alloyProtect, "Alloy Protect", true);
    choice(alloyTap, "Alloy Tap", { "Off", "A", "B", "A only", "B only" }, 0);
    choice(alloyFeed, "Alloy Feed", { "Main", "A", "B" }, 0);
    number(alloyDryDot, "Alloy Dry Level", "%", 0, 100, .1f, 100);
    number(alloyWetDot, "Alloy Wet Level", "%", 0, 100, .1f, 100);

    // Sway. See Source/Dsp/Sway.h. Width's middle is unity, so a card dropped in and left alone sounds exactly
    // like no card at all until something is turned -- which is what every other card here does too.
    toggle(swayActive, "Sway Active", false);
    number(swayPan, "Sway Pan", "", -100, 100, 1, 0);
    number(swayWidth, "Sway Width", "%", 0, 100, .1f, 50);
    number(swayAnchor, "Sway Anchor", "Hz", 20, 500, 1, 20, 120);
    number(swayMix, "Sway Mix", "%", 0, 100, .1f, 100);
    choice(swayTap, "Sway Tap", { "Off", "A", "B", "A only", "B only" }, 0);
    choice(swayFeed, "Sway Feed", { "Main", "A", "B" }, 0);
    number(swayDryDot, "Sway Dry Level", "%", 0, 100, .1f, 100);
    number(swayWetDot, "Sway Wet Level", "%", 0, 100, .1f, 100);

    // Azimuth. See Source/Dsp/Azimuth.h. Width's unity is 100%, not the middle of the range, because this card
    // follows the imager convention a balance engineer already knows rather than Sway's knob-centred one.
    toggle(azimuthActive, "Azimuth Active", false);
    // Unitless -100..100, like Pan and Asymmetry, not degrees. An imager conventionally reads in degrees, but
    // the readout double-encodes the degree sign (it comes out "A\xc2\xb0"), and every other directional control
    // in this rack is already a bare -100..100. Matching them beats a broken glyph.
    number(azimuthRotation, "Azimuth Rotation", "", -100, 100, .1f, 0);
    number(azimuthWidth, "Azimuth Width", "%", -100, 200, .1f, 100);
    number(azimuthAsymmetry, "Azimuth Asymmetry", "", -100, 100, .1f, 0);
    number(azimuthShuffle, "Azimuth Shuffle", "%", 0, 100, .1f, 0);
    number(azimuthShuffleHz, "Azimuth Shuffle Freq", "Hz", 100, 2000, 1, 700, 400);
    number(azimuthMix, "Azimuth Mix", "%", 0, 100, .1f, 100);
    choice(azimuthTap, "Azimuth Tap", { "Off", "A", "B", "A only", "B only" }, 0);
    choice(azimuthFeed, "Azimuth Feed", { "Main", "A", "B" }, 0);
    number(azimuthDryDot, "Azimuth Dry Level", "%", 0, 100, .1f, 100);
    number(azimuthWetDot, "Azimuth Wet Level", "%", 0, 100, .1f, 100);

    toggle(whiplashActive, "Whiplash Active", false);
    // WHIPLASH. See Source/Dsp/Whiplash.h. Rate reads in x like Taffy's Ratio, because it is the same quantity
    // pointed the other way: Taffy's 2x makes a bar last two, Whiplash's 2x gets through two bars in one.
    number(whiplashRate, "Whiplash Rate", "x", 1, 8, .01f, 2, 3);
    number(whiplashReach, "Whiplash Reach", "%", 0, 100, .1f, 60);
    choice(whiplashLength, "Whiplash Length", { "1/4 Bar", "1/2 Bar", "1 Bar", "2 Bars", "4 Bars" }, 2);
    choice(whiplashShape, "Whiplash Shape", { "Flat", "Wind Up", "Wind Down", "Surge", "Stairs" }, 0);
    choice(whiplashEngine, "Whiplash Engine", { "Smooth", "Snap", "Tape" }, 0);
    choice(whiplashMode, "Whiplash Mode", { "Catch", "Loop", "Chase" }, 0);
    number(whiplashCycle, "Whiplash Cycle", "smp", 20, 4000, 1, 998, 700);
    number(whiplashOverlap, "Whiplash Overlap", "%", 0, 50, .1f, 25);
    number(whiplashMix, "Whiplash Mix", "%", 0, 100, .1f, 100);
    choice(whiplashTap, "Whiplash Tap", { "Off", "A", "B", "A only", "B only" }, 0);
    choice(whiplashFeed, "Whiplash Feed", { "Main", "A", "B" }, 0);
    number(whiplashDryDot, "Whiplash Dry Level", "%", 0, 100, .1f, 100);
    number(whiplashWetDot, "Whiplash Wet Level", "%", 0, 100, .1f, 100);

    number(spectralLow, "Prism Low", "Hz", 20, 2000, 1, 20, 300);
    number(spectralHigh, "Prism High", "Hz", 500, 20000, 1, 20000, 2000);
    // A bus carries the wet of every card that taps it, so where it lands in the stereo field is a mix decision
    // of its own: centre is unity, either extreme is that side alone, constant power in between.
    number(busAPan, "Bus A Pan", "", -100, 100, 1, 0);
    number(busBPan, "Bus B Pan", "", -100, 100, 1, 0);
    // The main path is a route like the two buses, so it is levelled and placed like one. At 100 % and centre it
    // is exactly what the chain has always handed on, which is what a session that predates these two gets.
    number(mainReturn, "Main Return", "%", 0, 200, .1f, 100);
    number(mainPan, "Main Pan", "", -100, 100, 1, 0);

    for (auto& parameter : extraCopies)
        layout.add(std::move(parameter));
    return layout;
}

class RackProcessor final : public juce::AudioProcessor, private rack::EditorModel,
                            private juce::AudioProcessorValueTreeState::Listener, private juce::AsyncUpdater,
                            private juce::Timer
{
public:
    RackProcessor()
        : AudioProcessor(BusesProperties().withInput("Input", juce::AudioChannelSet::stereo(), true)
                                          .withOutput("Output", juce::AudioChannelSet::stereo(), true)
                                          .withInput("Sidechain", juce::AudioChannelSet::stereo(), false)),
          state(*this, nullptr, "TapeMultiFxSettings", parameters()), modulationParameters(state)
    {
        for (size_t i = 0; i < parameterIds.size(); ++i)
        {
            for (int copy = 0; copy < rack::cartridgeCopies; ++copy)
                values[static_cast<size_t>(copy)][i] = state.getRawParameterValue(copyId(parameterIds[i], copy));
        }
        defaultState = state.copyState();
        for (size_t i = 0; i < shapeExchange.size(); ++i)
            modulationParameters.setShapeSource(i, &shapeExchange[i]);
        for (const auto& id : machineIds())
            state.addParameterListener(id, this);
        // Convolution cards rebuild their impulse here, off the audio thread, when IR, Size or Decay change.
        startTimerHz(15);
        // Unpack the built-in presets into the user's data folder when they are not there yet.
        juce::Thread::launch([] { rack::presetLibraryDirectory(); });
        // Licence: loads any stored activation for this machine, then verifies online.
        licence.checkOnStartup();
    }

    ~RackProcessor() override
    {
        for (const auto& id : machineIds())
            state.removeParameterListener(id, this);
        stopTimer();
        cancelPendingUpdate();
    }

    void prepareToPlay(double sampleRate, int maximumBlockSize) override
    {
        const auto channels = juce::jlimit(1, 2, getTotalNumOutputChannels());
        const auto capacity = juce::jlimit(32, 1024, maximumBlockSize);
        wetBuffer.setSize(channels, capacity);
        dryBuffer.setSize(channels, capacity);
        blendBuffer.resize(static_cast<size_t>(capacity));
        globals.prepare(sampleRate, channels, globalControls());
        displayTempo.store(120.0f, std::memory_order_relaxed);
        for (auto& peak : outputPeaks)
            peak.store(0.0f, std::memory_order_relaxed);
        modulation.prepare(sampleRate, modulationParameters.settings());
        for (int layer = 0; layer < rack::cartridgeCopies; ++layer)
        {
            const auto& routed = modulation.offsets(layer);
            auto& bank = banks[layer];
            bank.analogMotion.prepare(sampleRate, modulationParameters.motion(layer));
            bank.tapeEffect.prepare(sampleRate, tapeControls(routed, layer));
            bank.tapeTexture.prepare(sampleRate, textureControls(layer));
            bank.tremoloEffect.prepare(sampleRate, tremoloControls(routed, layer));
            bank.saturationEffect.prepare(sampleRate, saturationControls(routed, layer));
            bank.resamplerEffect.prepare(sampleRate, resamplerControls(routed, layer));
            bank.chorusEffect.prepare(sampleRate, chorusControls(routed, layer));
            bank.delayEffect.prepare(sampleRate, delayControls(routed, layer));
            bank.reverseEffect.prepare(sampleRate, reverseControls(routed, layer));
            bank.reverbEffect.prepare(sampleRate, reverbControls(routed, layer));
            bank.stretchEffect.prepare(sampleRate, stretchControls(routed, layer));
            bank.whiplashEffect.prepare(sampleRate, whiplashControls(routed, layer));
            bank.vhsEffect.prepare(sampleRate, vhsControls(routed, layer));
            bank.grainEffect.setSeed(layer);
            bank.grainEffect.prepare(sampleRate, grainControls(routed, layer));
            bank.spectralEffect.setGridPhase(layer);
            bank.spectralEffect.prepare(sampleRate, spectralControls(routed, layer));
            bank.convolutionEffect.prepare(sampleRate, convolutionControls(routed, layer));
            bank.resonatorEffect.prepare(sampleRate, resonatorControls(routed, layer));
            bank.vocoderEffect.prepare(sampleRate, vocoderControls(routed, layer));
            bank.pitchEffect.prepare(sampleRate, pitchControls(routed, layer));
            bank.destructorEffect.prepare(sampleRate, destructorControls(routed, layer));
            bank.tonewheelEffect.prepare(sampleRate, tonewheelControls(routed, layer));
            bank.slurryEffect.prepare(sampleRate, slurryControls(routed, layer));
            bank.clutchEffect.prepare(sampleRate, clutchControls(routed, layer));
            bank.pigmentEffect.prepare(sampleRate, pigmentControls(routed, layer));
            bank.cellEffect.prepare(sampleRate, cellControls(routed, layer));
            bank.riptideEffect.prepare(sampleRate, riptideControls(routed, layer));
            bank.paradoxEffect.prepare(sampleRate, paradoxControls(routed, layer));
            bank.moodringEffect.prepare(sampleRate, moodringControls(routed, layer));
            bank.timeDebtEffect.prepare(sampleRate, timeDebtControls(routed, layer));
            bank.ricochetEffect.prepare(sampleRate, ricochetControls(routed, layer));
            bank.falseMemoryEffect.prepare(sampleRate, falseMemoryControls(routed, layer));
            bank.moltingEffect.prepare(sampleRate, moltingControls(routed, layer));
            bank.feralEffect.prepare(sampleRate, feralControls(routed, layer));
            bank.alloyEffect.prepare(sampleRate, alloyControls(routed, layer));
            bank.swayEffect.prepare(sampleRate, swayControls(routed, layer));
            bank.azimuthEffect.prepare(sampleRate, azimuthControls(routed, layer));
            for (size_t i = 0; i < enabledParameters.size(); ++i)
            {
                rack::initialise(bank.moduleWet[i], sampleRate, value(enabledParameters[i], layer), powerSeconds);
                // Whatever is already in the rack when playback starts plays at once.
                rack::initialise(bank.moduleEntry[i], sampleRate, 1.0f, entrySeconds);
                rack::initialise(bank.moduleDryDot[i], sampleRate, percent(dryParameters[i], layer), .02);
                rack::initialise(bank.moduleWetDot[i], sampleRate, percent(wetParameters[i], layer), .02);
                rack::initialise(bank.moduleMix[i], sampleRate, cardMix(i, layer), .02);
                bank.alignedDry[i].prepare(0);
            }
        }
        // Only the cards that answer late need a line, and each one only as long as it is late by.
        for (auto& bank : banks)
        {
            bank.alignedDry[spectralModule].prepare(banks[0].spectralEffect.latencySamples());
            bank.alignedDry[convolutionModule].prepare(banks[0].convolutionEffect.latencySamples());
            bank.alignedDry[pitchModule].prepare(banks[0].pitchEffect.latencySamples());
            bank.alignedDry[cellModule].prepare(banks[0].cellEffect.latencySamples());
            bank.alignedDry[moodringModule].prepare(banks[0].moodringEffect.latencySamples());
            // The Destructor is late by only sixteen and a half samples, which is why it was overlooked. It is
            // enough: with no line here the rack subtracted the live input from an output that had been through
            // the card's filters, and what was left in the Wet dot was a comb of the dry -- measured at a fifth
            // to two fifths of the input at every pitch but the comb's own null, even with Mix at zero, where
            // the card is doing nothing whatever. See docs/superpowers/specs/2026-12-08-wet-dot-audit.md.
            bank.alignedDry[destructorModule].prepare(rack::Destructor::latencySamples());
        }
        rack::initialise(mix, sampleRate, percent(globalMix));
        for (size_t b = 0; b < rack::busCount; ++b)
        {
            rack::initialise(busReturn[b], sampleRate, percent(b == 0 ? busAReturn : busBReturn), .02);
            rack::initialise(busPan[b], sampleRate, percent(b == 0 ? busAPan : busBPan), .02);
        }
        rack::initialise(mainReturnLevel, sampleRate, percent(mainReturn), .02);
        rack::initialise(mainPanPlace, sampleRate, juce::jlimit(-1.0f, 1.0f, percent(mainPan)), .02);
        // Bypass crossfades to the dry path in about 20 ms; it never touches the transport, so the tape does not slow.
        rack::initialise(bypass, sampleRate, value(globalBypass) > .5f ? 1.0f : 0.0f, .02);
        transport.prepare(sampleRate, channels);
        generationLoss.prepare(sampleRate, value(globalGenerations));
        heldNotes = 0;
        rack::initialise(orderFade, sampleRate, 1.0f, 0.005);
        activeOrder = processingOrder();

        // The dry path of Global Mix waits as long as the cards in the chain that answer late do, and the output
        // pad waits as long as the difference between that and what the host was told. Both read from a ring, and
        // a ring has to be long enough for the longest wait either can ask for: every card that answers late, in
        // every copy the rack can hold. It used to be sized for one copy of each, which is a third of a second at
        // 48k against the two and a quarter the rack can reach -- eight Moodrings and eight Spectrals in one rack
        // read straight past the end of it and handed the dry path audio from a tenth of a second ago instead.
        const auto perCopy = banks[0].spectralEffect.latencySamples() + banks[0].convolutionEffect.latencySamples()
                           + banks[0].pitchEffect.latencySamples() + banks[0].cellEffect.latencySamples()
                           + banks[0].moodringEffect.latencySamples();
        maximumLatency = rack::cartridgeCopies * perCopy;
        size_t ringSize = 1;
        while (ringSize < static_cast<size_t>(maximumLatency + 8))
            ringSize <<= 1;
        for (auto& ring : dryRing)
            ring.assign(ringSize, 0.0f);
        for (auto& ring : padRing)
            ring.assign(ringSize, 0.0f);
        dryMask = padMask = static_cast<int64_t>(ringSize) - 1;
        dryPosition = padPosition = 0;
        dryStep = static_cast<float>(1.0 / (.025 * sampleRate));
        dryBlend = padBlend = 1.0f;
        padFrom = padTo = 0;
        // Playback is about to start, so the host is expecting to be told: this is the one place the figure moves
        // without waiting for the transport to stop.
        dryFrom = dryTo = reportedLatency = chainLatency(true);
        setLatencySamples(reportedLatency);
    }

    // What the cards in the chain are really late by, never more than the rings can delay.
    int chainLatency(bool immediately = false)
    {
        return juce::jmin(updateLatentPresence(immediately), maximumLatency);
    }

    // Whether the host's transport is moving. A host that offers no playhead, or no position in it, is one with
    // no transport to upset -- a standalone build, a plugin scanner -- so there the figure is published at once.
    static bool hostRolling(const juce::AudioPlayHead* playHead)
    {
        if (playHead == nullptr)
            return false;
        if (const auto position = playHead->getPosition())
            return position->getIsPlaying();
        return false;
    }

    // The latency pad: `padTo` samples of delay on everything that leaves the plugin, so the rack comes out
    // exactly as late as the host was told however many late-answering cards are switched on right now. A change
    // of length would click, so it crossfades from the old length to the new over the same 25 ms the dry path
    // uses. At a length of nothing the sample read back is the one just written, which costs a copy and does
    // nothing else.
    void applyLatencyPad(juce::AudioBuffer<float>& audio, int channelCount)
    {
        if (padMask <= 0)
            return;
        auto* const* data = audio.getArrayOfWritePointers();
        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            for (int c = 0; c < channelCount; ++c)
            {
                auto& ring = padRing[static_cast<size_t>(c)];
                ring[static_cast<size_t>(padPosition & padMask)] = data[c][i];
                const auto late = ring[static_cast<size_t>((padPosition - padTo) & padMask)];
                data[c][i] = padFrom == padTo ? late
                    : std::lerp(ring[static_cast<size_t>((padPosition - padFrom) & padMask)], late, padBlend);
            }
            ++padPosition;
            if (padBlend < 1.0f && (padBlend += dryStep) >= 1.0f)
            {
                padBlend = 1.0f;
                padFrom = padTo;
            }
        }
    }

    void releaseResources() override {}

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override
    {
        const auto output = layouts.getMainOutputChannelSet();
        // The sidechain, which only feeds the envelope follower, may be off, mono or stereo.
        const auto side = layouts.inputBuses.size() > 1 ? layouts.getChannelSet(true, 1) : juce::AudioChannelSet::disabled();
        return output == layouts.getMainInputChannelSet()
            && (output == juce::AudioChannelSet::mono() || output == juce::AudioChannelSet::stereo())
            && (side.isDisabled() || side == juce::AudioChannelSet::mono() || side == juce::AudioChannelSet::stereo());
    }

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
    {
        // Licence gate. Before any DSP: an unactivated plug-in passes no audio.
        // isUnlocked() is a std::atomic<bool>, the only licence state the audio
        // thread ever touches.
       #if FLIPMATIK_LICENSE_TEST_HOOK
        if (!licence.isUnlocked() && !rack::licenseGateBypassed)
       #else
        if (!licence.isUnlocked())
       #endif
        {
            buffer.clear();
            midi.clear();
            return;
        }

        // The main bus carries the audio; an enabled sidechain bus only feeds the envelope follower.
        auto audio = getBusBuffer(buffer, false, 0);
        const auto* sideBus = getBusCount(true) > 1 ? getBus(true, 1) : nullptr;
        const auto sideChannels = sideBus != nullptr && sideBus->isEnabled() ? sideBus->getNumberOfChannels() : 0;
        const auto sideOffset = sideChannels > 0 ? getChannelIndexInProcessBlockBuffer(true, 1, 0) : 0;
        // Any held note stops the tape, for playing tape stops from a keyboard or a MIDI clip.
        for (const auto metadata : midi)
        {
            const auto message = metadata.getMessage();
            if (message.isNoteOn())
                ++heldNotes;
            else if (message.isNoteOff())
                heldNotes = juce::jmax(0, heldNotes - 1);
            else if (message.isAllNotesOff() || message.isAllSoundOff())
                heldNotes = 0;
        }
        midi.clear();
        if (audio.getNumSamples() == 0 || audio.getNumChannels() == 0)
            return;

        juce::ScopedNoDenormals noDenormals;
        const auto* playHead = getPlayHead();
        modulation.beginBlock(modulationParameters.settings(), playHead);
        const auto routingVersion = orderEdit.load(std::memory_order_acquire);
        auto newOrder = processingOrder();
        if ((routingVersion & 1u) || routingVersion != orderEdit.load(std::memory_order_acquire))
            newOrder = activeOrder;
        // Every copy up to the highest one in the chain is kept up to date; copies past it are not touched.
        const auto layersIn = [](const ProcessingOrder& order)
        {
            const auto highest = *std::max_element(order.begin(), order.end());
            return highest < 0 ? 1 : highest / moduleCount + 1;
        };
        const int layers = juce::jmax(layersIn(newOrder), layersIn(activeOrder));
        for (int layer = 0; layer < layers; ++layer)
        {
            const auto& routed = modulation.offsets(layer);
            auto& bank = banks[layer];
            bank.analogMotion.setTargets(modulationParameters.motion(layer));
            bank.tapeEffect.setTargets(tapeControls(routed, layer));
            bank.tapeTexture.setTargets(textureControls(layer, routed));
            bank.tremoloEffect.beginBlock(tremoloControls(routed, layer), playHead);
            bank.saturationEffect.setTargets(saturationControls(routed, layer));
            bank.resamplerEffect.setTargets(resamplerControls(routed, layer));
            bank.chorusEffect.setTargets(chorusControls(routed, layer));
            bank.delayEffect.beginBlock(delayControls(routed, layer), playHead);
            bank.reverseEffect.beginBlock(reverseControls(routed, layer), playHead, audio.getNumSamples());
            bank.reverbEffect.setTargets(reverbControls(routed, layer));
            bank.stretchEffect.beginBlock(stretchControls(routed, layer), playHead, audio.getNumSamples());
            bank.whiplashEffect.beginBlock(whiplashControls(routed, layer), playHead, audio.getNumSamples());
            bank.vhsEffect.setTargets(vhsControls(routed, layer));
            bank.grainEffect.beginBlock(grainControls(routed, layer), playHead);
            bank.spectralEffect.beginBlock(spectralControls(routed, layer), playHead);
            bank.convolutionEffect.setTargets(convolutionControls(routed, layer));
            bank.resonatorEffect.setTargets(resonatorControls(routed, layer));
            bank.vocoderEffect.setTargets(vocoderControls(routed, layer));
            bank.pitchEffect.setTargets(pitchControls(routed, layer));
            bank.destructorEffect.setTargets(destructorControls(routed, layer));
            bank.tonewheelEffect.setTargets(tonewheelControls(routed, layer));
            bank.slurryEffect.setTargets(slurryControls(routed, layer));
            bank.clutchEffect.beginBlock(clutchControls(routed, layer), playHead);
            bank.pigmentEffect.beginBlock(pigmentControls(routed, layer), pigmentExchange, playHead);
            bank.cellEffect.beginBlock(cellControls(routed, layer), playHead);
            bank.riptideEffect.beginBlock(riptideControls(routed, layer), playHead);
            bank.paradoxEffect.beginBlock(paradoxControls(routed, layer), playHead);
            bank.moodringEffect.beginBlock(moodringControls(routed, layer), playHead);
            bank.timeDebtEffect.beginBlock(timeDebtControls(routed, layer), playHead);
            bank.ricochetEffect.beginBlock(ricochetControls(routed, layer), playHead);
            bank.falseMemoryEffect.beginBlock(falseMemoryControls(routed, layer), playHead);
            bank.moltingEffect.beginBlock(moltingControls(routed, layer), playHead);
            bank.feralEffect.beginBlock(feralControls(routed, layer), playHead);
            bank.alloyEffect.beginBlock(alloyControls(routed, layer), playHead);
            // Every card needs its controls refreshed HERE, once a block, as well as in applyRoutedTargets.
            // applyRoutedTargets runs at the modulation rate, and the modulation rate only ticks while
            // something is actually modulating -- so a card listed only there is frozen at whatever it was
            // prepared with. Sway and Azimuth were, and since both are deliberately transparent at their
            // defaults, they did nothing at all, however far their knobs were turned.
            bank.swayEffect.setTargets(swayControls(routed, layer));
            bank.azimuthEffect.setTargets(azimuthControls(routed, layer));
            for (size_t i = 0; i < enabledParameters.size(); ++i)
            {
                bank.moduleWet[i].setTargetValue(value(enabledParameters[i], layer));
                // The two dots, through the same modulation routing every other control uses.
                bank.moduleDryDot[i].setTargetValue(
                    route(percent(dryParameters[i], layer), routed, rack::dryDotTarget(i), 0, 1));
                bank.moduleWetDot[i].setTargetValue(
                    route(percent(wetParameters[i], layer), routed, rack::wetDotTarget(i), 0, 1));
                bank.moduleMix[i].setTargetValue(cardMix(i, layer));
            }
        }
        for (size_t b = 0; b < rack::busCount; ++b)
        {
            busReturn[b].setTargetValue(percent(b == 0 ? busAReturn : busBReturn));
            busPan[b].setTargetValue(juce::jlimit(-1.0f, 1.0f, percent(b == 0 ? busAPan : busBPan)));
        }
        mainReturnLevel.setTargetValue(percent(mainReturn));
        mainPanPlace.setTargetValue(juce::jlimit(-1.0f, 1.0f, percent(mainPan)));
        displayTempo.store(static_cast<float>(banks[0].delayEffect.currentTempo()), std::memory_order_relaxed);
        globals.setTargets(globalControls());
        mix.setTargetValue(percent(globalMix));
        bypass.setTargetValue(value(globalBypass) > .5f ? 1.0f : 0.0f);
        generationLoss.setTarget(value(globalGenerations));
        transport.setControls({ value(transportStop) > .5f || heldNotes > 0, scrubbing.load(std::memory_order_relaxed),
                                scrubSpeed.load(std::memory_order_relaxed), value(transportStopTime) * .001f,
                                value(transportStartTime) * .001f });
        // Effects leaving the chain, or whose cartridge is being pulled out, fade to silence first; the chain is
        // only rebuilt (through its short dip to dry) once they are quiet. One that stays after all comes back.
        const auto leaving = leavingCartridges.load();
        auto departingSounds = false;
        for (const auto instance : activeOrder)
        {
            if (instance < 0)
                break;
            auto& entry = banks[instance / moduleCount].moduleEntry[instance % moduleCount];
            const auto stays = std::find(newOrder.begin(), newOrder.end(), instance) != newOrder.end();
            const auto fadingOut = !stays || InstanceMask::test(leaving, instance);
            if (fadingOut && entry.getTargetValue() > 0.0f)
                rampEntry(entry, 0.0f, exitSeconds);
            else if (!fadingOut && entry.getTargetValue() < 1.0f)
                rampEntry(entry, 1.0f, entrySeconds);
            if (!stays && entry.getCurrentValue() > 0.0f)
                departingSounds = true;
        }
        orderFade.setTargetValue(newOrder == activeOrder || departingSounds ? 1.0f : 0.0f);
        // A mark for a cartridge no longer in the rack has done its job; dropping it lets the same effect come back.
        InstanceMask::Words present {};
        for (const auto instance : newOrder)
        {
            if (instance < 0)
                break;
            InstanceMask::add(present, instance);
        }
        leavingCartridges.keepOnly(present);
        // Cards in the signal path that answer late add their fixed latency. The dry path of Global Mix always
        // follows what the chain is really late by, so Mix stays in phase whatever is switched on.
        const auto latency = chainLatency();
        if (latency != dryTo)
        {
            dryFrom = dryTo;
            dryTo = latency;
            dryBlend = 0.0f;
        }
        // The host, though, is only told while the transport is still -- see `reportedLatency`. An offline render
        // is told at once: there is no transport to upset and the bounce has to come out in the right place.
        if (latency != reportedLatency && (isNonRealtime() || !hostRolling(playHead)))
        {
            reportedLatency = latency;
            setLatencySamples(reportedLatency);
        }
        // Until it is told, the output is padded by whatever the chain is short of that figure, so switching a
        // card in or out moves nothing in time and the host's own compensation stays right. A card switched in
        // while the transport rolls needs time the plugin has not got, so that way round the rack is late by the
        // card's window until the transport next stops. Nothing goes quiet either way.
        if (const auto pad = juce::jmax(0, reportedLatency - latency); pad != padTo)
        {
            padFrom = padTo;
            padTo = pad;
            padBlend = 0.0f;
        }
        const auto channelCount = audio.getNumChannels();
        auto* const* data = audio.getArrayOfWritePointers();
        const auto fromSidechain = sideChannels > 0 && modulationParameters.settings().env.sidechain;
        const auto* sideLeft = fromSidechain ? buffer.getReadPointer(sideOffset) : nullptr;
        const auto* sideRight = fromSidechain ? buffer.getReadPointer(sideOffset + juce::jmin(1, sideChannels - 1)) : nullptr;
        auto* const* wet = wetBuffer.getArrayOfWritePointers();
        auto* const* dry = dryBuffer.getArrayOfWritePointers();
        for (int start = 0; start < audio.getNumSamples(); start += wetBuffer.getNumSamples())
        {
            const auto count = juce::jmin(wetBuffer.getNumSamples(), audio.getNumSamples() - start);
            for (int j = 0; j < count; ++j)
            {
                const auto i = start + j;
                // The envelope follower hears the sidechain when it is chosen and connected, else the input.
                modulation.feed(fromSidechain ? juce::jmax(std::abs(sideLeft[i]), std::abs(sideRight[i]))
                                              : juce::jmax(std::abs(data[0][i]), std::abs(data[juce::jmin(1, channelCount - 1)][i])));
                if (modulation.update(i))
                    for (int layer = 0; layer < layers; ++layer)
                        applyRoutedTargets(modulation.offsets(layer), layer);
                for (int c = 0; c < channelCount; ++c)
                {
                    auto& ring = dryRing[static_cast<size_t>(c)];
                    ring[static_cast<size_t>(dryPosition & dryMask)] = data[c][i];
                    const auto late = ring[static_cast<size_t>((dryPosition - dryTo) & dryMask)];
                    dry[c][j] = dryFrom == dryTo ? late
                        : std::lerp(ring[static_cast<size_t>((dryPosition - dryFrom) & dryMask)], late, dryBlend);
                }
                ++dryPosition;
                if (dryBlend < 1.0f && (dryBlend += dryStep) >= 1.0f)
                {
                    dryBlend = 1.0f;
                    dryFrom = dryTo;
                }
                std::array<rack::MotionFrames, rack::cartridgeCopies> motion {};
                for (int layer = 0; layer < layers; ++layer)
                    motion[layer] = banks[layer].analogMotion.next();
                // An order change fades the wet signal through dry before reusing module state.
                const auto orderLevel = orderFade.getNextValue();
                if (newOrder != activeOrder && orderLevel <= 0.0f)
                {
                    // Effects that were not in the chain before start silent and swell in.
                    for (const auto instance : newOrder)
                    {
                        if (instance < 0)
                            break;
                        if (std::find(activeOrder.begin(), activeOrder.end(), instance) == activeOrder.end())
                        {
                            auto& entry = banks[instance / moduleCount].moduleEntry[instance % moduleCount];
                            entry.setCurrentAndTargetValue(0.0f);
                            rampEntry(entry, 1.0f, entrySeconds);
                        }
                    }
                    activeOrder = newOrder;
                    orderFade.setTargetValue(1.0f);
                }

                std::array frame { data[0][i], channelCount == 2 ? data[1][i] : 0.0f };
                globals.applyInput(frame, channelCount);
                // The reorder dip passes only the effect chain through dry; input and output gain, EQ, width and
                // pitch stay applied throughout, so a reorder never jumps the level.
                auto chained = frame;
                renderChainFrame(chained, channelCount, motion);
                rack::mixFrames(frame, chained, channelCount, orderLevel);
                generationLoss.process(frame, channelCount);
                blendBuffer[static_cast<size_t>(j)] = mix.getNextValue() * (1.0f - bypass.getNextValue());
                for (int c = 0; c < channelCount; ++c)
                    wet[c][j] = frame[static_cast<size_t>(c)];
            }

            globals.applyOutput(wetBuffer, channelCount, count);
            for (int c = 0; c < channelCount; ++c)
            {
                for (int j = 0; j < count; ++j)
                {
                    auto& output = data[c][start + j];
                    output = std::lerp(dry[c][j], wet[c][j], blendBuffer[static_cast<size_t>(j)]);
                }
            }
        }
        transport.process(audio, audio.getNumSamples());
        applyLatencyPad(audio, channelCount);
        modulation.endBlock(audio.getNumSamples());
        for (size_t c = 0; c < outputPeaks.size(); ++c)
        {
            const auto channel = juce::jmin(static_cast<int>(c), channelCount - 1);
            const auto peak = audio.getMagnitude(channel, 0, audio.getNumSamples());
            auto& held = outputPeaks[c];
            auto previous = held.load(std::memory_order_relaxed);
            if (std::isfinite(peak) && peak > previous
                && !held.compare_exchange_strong(previous, peak, std::memory_order_relaxed))
                held.store(peak, std::memory_order_relaxed);
        }
    }

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override { return rack::makeCartridgeEditor(*this, state, *this); }

    // rack::EditorModel: hands the sign-in window the real licence manager.
    LicenseManager* licenceManager() override { return &licence; }
    const juce::String getName() const override { return "FLIPMATIK"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override
    {
        double tail = .25;
        for (const auto instance : processingOrder())
        {
            if (instance < 0)
                break;
            const auto layer = instance / moduleCount;
            const auto type = instance % moduleCount;
            if (value(enabledParameters[type], layer) < .5f)
                continue;
            if (type == delayModule)
            {
                const auto delayTail = value(delayFreeze, layer) > .5f || value(delayFeedback, layer) >= 100.f
                                       || (value(delayLink, layer) < .5f && value(delayFeedbackRight, layer) >= 100.f)
                    ? 60.0 : 30.0;
                tail = std::max(tail, delayTail);
            }
            if (type == reverseModule)
                tail = std::max(tail, banks[layer].reverseEffect.tailSeconds(reverseControls({}, layer)));
            if (type == reverbModule)
                tail = std::max(tail, static_cast<double>(value(reverbDecay, layer)) + .5);
            if (type == stretchModule)
                tail = std::max(tail, banks[layer].stretchEffect.tailSeconds());
                tail = std::max(tail, banks[layer].whiplashEffect.tailSeconds());
            if (type == grainModule)
                tail = std::max(tail, banks[layer].grainEffect.tailSeconds());
            if (type == spectralModule)
                tail = std::max(tail, banks[layer].spectralEffect.tailSeconds());
            if (type == convolutionModule)
                tail = std::max(tail, banks[layer].convolutionEffect.tailSeconds());
            if (type == resonatorModule)
                tail = std::max(tail, banks[layer].resonatorEffect.tailSeconds());
            if (type == vocoderModule)
                tail = std::max(tail, banks[layer].vocoderEffect.tailSeconds());
            if (type == pitchModule)
                tail = std::max(tail, banks[layer].pitchEffect.tailSeconds());
        }
        return tail + (globalPitchAmount() == 0 ? 0.0 : globals.pitchTailSeconds());
    }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& output) override
    {
        auto updated = state.copyState();
        updated.setProperty("stateVersion", 28, nullptr);
        if (const auto [order, custom] = layout.load(); custom)
            updated.setProperty("cartridges", cartridgeList(order), nullptr);
        updated.setProperty("shapeCurve", shapeCurve(0).toText(), nullptr);
        updated.setProperty("shapeCurve2", shapeCurve(1).toText(), nullptr);
        // The photograph's DNA, not its path: a session opened elsewhere sounds right with nothing to find on disk.
        if (const auto dna = pigmentDna(); dna.loaded)
            updated.setProperty("pigmentDna", dna.toText(), nullptr);
        const auto identity = presetIdentity();
        if (identity.origin >= 0)
            updated.setProperty("presetOrigin", identity.origin, nullptr);
        if (identity.variation >= 0)
            updated.setProperty("presetVariation", identity.variation, nullptr);
        updated.setProperty("editorScale", static_cast<double>(editorScale()), nullptr);
        if (const auto xml = updated.createXml())
            copyXmlToBinary(*xml, output);
    }

    void setStateInformation(const void* input, int size) override
    {
        orderEdit.fetch_add(1, std::memory_order_acq_rel);
        restoreState(input, size);
        orderEdit.fetch_add(1, std::memory_order_release);
    }

private:
    // Picking a machine on a Resampler card sets its Rate, Bits and Pre Filter knobs to that machine's specs. The
    // knobs stay free afterwards. Loading a session or preset never does this: their knobs are already as saved.
    static std::array<juce::String, rack::cartridgeCopies> machineIds()
    {
        std::array<juce::String, rack::cartridgeCopies> ids;
        for (int copy = 0; copy < rack::cartridgeCopies; ++copy)
            ids[static_cast<size_t>(copy)] = copyId(parameterIds[resamplerMachine], copy);
        return ids;
    }

    struct QuietMachines
    {
        explicit QuietMachines(std::atomic<int>& count) : quiet(count) { quiet.fetch_add(1); }
        ~QuietMachines() { quiet.fetch_sub(1); }
        std::atomic<int>& quiet;
    };

    void parameterChanged(const juce::String& id, float) override
    {
        if (machinesQuiet.load() > 0)
            return;
        pendingMachine[static_cast<size_t>(rack::copyOfId(id))].store(true);
        triggerAsyncUpdate();
    }

    void handleAsyncUpdate() override
    {
        for (int layer = 0; layer < rack::cartridgeCopies; ++layer)
        {
            if (!pendingMachine[static_cast<size_t>(layer)].exchange(false))
                continue;
            const auto& machine = rack::ResamplerMachine::of(option(resamplerMachine, layer));
            if (machine.rate <= 0)
                continue;
            const auto set = [&](Parameter key, float plain)
            {
                const auto id = copyId(parameterIds[key], layer);
                if (auto* parameter = state.getParameter(id))
                    setParameter(*parameter, parameter->convertTo0to1(plain));
            };
            set(resamplerRate, machine.rate);
            set(resamplerBits, machine.bits);
            set(resamplerPreFilter, machine.preFilter ? 1.0f : 0.0f);
        }
    }

    bool restoreState(const void* input, int size)
    {
        const QuietMachines quiet(machinesQuiet);
        if (const auto xml = getXmlFromBinary(input, size); xml && xml->hasTagName(state.state.getType()))
        {
            const auto restored = juce::ValueTree::fromXml(*xml);
            const auto version = static_cast<int>(restored.getProperty("stateVersion", 1));
            // The newest version this build knows how to read. It MUST rise with the version written in
            // getStateInformation: left behind, it rejects every session the running build has just saved --
            // restoreState returns false, nothing is restored, and the user's rack opens empty.
            if (version < 1 || version > 28)
                return false;

            rackGeneration.fetch_add(1, std::memory_order_acq_rel);
            leavingCartridges.clear();
            auto migrated = defaultState.createCopy();
            for (const auto& parameter : restored)
            {
                auto target = migrated.getChildWithProperty("id", parameter.getProperty("id"));
                if (target.isValid() && parameter.hasProperty("value"))
                    target.setProperty("value", parameter.getProperty("value"), nullptr);
            }
            // Racks saved before Convolution had a Dry knob mixed the reverb in against the dry signal: Dry is what Mix left.
            for (int copy = 0; copy < rack::cartridgeCopies; ++copy)
            {
                const auto mixId = copyId(parameterIds[convolutionMix], copy);
                const auto dryId = mixId.replace("convolution_mix", "convolution_dry");
                const auto old = restored.getChildWithProperty("id", mixId);
                if (old.isValid() && !restored.getChildWithProperty("id", dryId).isValid())
                    migrated.getChildWithProperty("id", dryId).setProperty("value", 100.0f - static_cast<float>(old.getProperty("value", 35.0f)), nullptr);
            }
            // Racks saved before Pigment had a second engine were mixed against the twelve-band bank, so they
            // reopen on it. A new instance gets Material, which is the better card, but a mix somebody has already
            // balanced must not change under them: Material is a different sound, not a better version of the
            // same one. See docs/superpowers/specs/2026-12-07-pigment-material-engine-design.md.
            if (version <= 19)
                for (int copy = 0; copy < rack::cartridgeCopies; ++copy)
                    if (auto engine = migrated.getChildWithProperty("id", copyId(parameterIds[pigmentEngine], copy));
                        engine.isValid())
                        engine.setProperty("value", 0.0f, nullptr);
            // Three controls whose defaults a new card wants somewhere a saved session must not be moved to.
            // A session that never stored one of them was mixed against the value it did not have, so it gets
            // that value back rather than the new default; a session that stored one keeps what it stored.
            //
            //   Pigment Follow: a body that played the picture's own fixed ladder whatever went in.
            //   Sonic Cell Mode: Motion, the mode the card opened in before Transport existed.
            //   Sonic Cell Transport: nothing, which is the gain engine exactly.
            for (const auto& [parameter, before] : std::initializer_list<std::pair<Parameter, float>> {
                     { pigmentTrack, 0.0f }, { cellMode, 0.0f }, { cellTransport, 0.0f } })
                for (int copy = 0; copy < rack::cartridgeCopies; ++copy)
                    if (const auto id = copyId(parameterIds[parameter], copy);
                        !restored.getChildWithProperty("id", id).isValid())
                        migrated.getChildWithProperty("id", id).setProperty("value", before, nullptr);
            // SONIC CELL had four modes and now has two: Recombine and Motion were removed because all four sat
            // close enough together to read as one. A stored mode is an index into that list, so every session
            // saved at version 25 or earlier has to be moved or it would open in the wrong mode -- an index of 3
            // would be out of range entirely. Recombine, Motion and Evolve all go to Evolve, which is the
            // nearest surviving behaviour (the Motion knob at zero is the old Recombine, and the Evolve chain
            // only runs once its own knob is up), and Transport stays Transport.
            if (version <= 25)
                for (int copy = 0; copy < rack::cartridgeCopies; ++copy)
                    if (auto mode = migrated.getChildWithProperty("id", copyId(parameterIds[cellMode], copy));
                        mode.isValid())
                    {
                        const auto stored = static_cast<int>(std::lround(static_cast<float>(mode.getProperty("value", 0.0f))));
                        mode.setProperty("value", stored >= 3 ? 1.0f : 0.0f, nullptr);
                    }
            // Racks saved before the Resampler had Bits ran it at full depth; keep them sounding the same.
            for (int copy = 0; copy < rack::cartridgeCopies; ++copy)
                if (const auto id = copyId(parameterIds[resamplerBits], copy); !restored.getChildWithProperty("id", id).isValid())
                    migrated.getChildWithProperty("id", id).setProperty("value", 24.0f, nullptr);
            rack::CartridgeOrder order;
            order.fill(rack::noCartridge);
            auto custom = false;
            if (version >= 11)
            {
                custom = restored.hasProperty("cartridges");
                if (custom)
                    order = parseCartridges(restored.getProperty("cartridges").toString());
                // Racks saved before the Pitch cartridge numbered second copies from 15, before Destructor from 16,
                // before Tonewheel and Slurry from 17, before Clutch from 19, before Pigment from 20 and before
                // SONIC CELL from 21, before Riptide from 22, before Paradox and Moodring from 23, and before
                // TIME DEBT and RICOCHET from 25, and before FALSE MEMORY and MOLTING from 27; they now start
                // at moduleCount.
                if (version <= 26)
                {
                    const auto previous = version == 11 ? pitchModule : version == 12 ? destructorModule
                                        : version == 13 ? tonewheelModule : version <= 15 ? compressorModule
                                        : version == 16 ? pigmentModule : version == 17 ? cellModule
                                        : version == 18 ? riptideModule : version <= 23 ? paradoxModule
                                        : version == 24 ? timeDebtModule : falseMemoryModule;
                    for (auto& item : order)
                        if (item >= previous)
                            item += moduleCount - previous;
                }
            }
            else
            {
                const auto packed = static_cast<uint64_t>(restored.getProperty("cartridgeOrder").toString().getHexValue64());
                // Racks saved with fewer effects numbered second copies from that count; they now start later.
                const auto previous = version < 6 ? vhsModule : version < 7 ? grainModule
                                    : version < 8 ? spectralModule : version < 9 ? convolutionModule
                                    : version < 10 ? resonatorModule : pitchModule;
                custom = (packed & legacyCustomRack) != 0;
                if (custom)
                    order = decodeLegacyCartridges(packed, previous);
            }
            if (restored.hasProperty("editorScale"))
                setEditorScale(static_cast<float>(static_cast<double>(restored.getProperty("editorScale"))));
            state.replaceState(migrated);
            layout.store(order, custom);
            // Sessions from before the SHAPE source get its default curve.
            // Sessions from before the second SHAPE get its default curve too.
            setShapeCurve(0, restored.hasProperty("shapeCurve") ? rack::ShapeCurve::fromText(restored.getProperty("shapeCurve").toString())
                                                                : rack::ShapeCurve {});
            setShapeCurve(1, restored.hasProperty("shapeCurve2") ? rack::ShapeCurve::fromText(restored.getProperty("shapeCurve2").toString())
                                                                 : rack::ShapeCurve {});
            // Sessions from before Pigment, and sessions where no picture was ever dropped, get the flat DNA: all
            // twelve bands alike, so the card is an ordinary resonant filter rather than silent.
            setPigmentDna(restored.hasProperty("pigmentDna")
                              ? rack::PigmentDna::fromText(restored.getProperty("pigmentDna").toString())
                              : rack::PigmentDna::neutral());
            const auto origin = static_cast<int>(restored.getProperty("presetOrigin", -1));
            const auto isPreset = origin >= 0 && origin < static_cast<int>(rack::presets().size());
            const auto isGenerated = origin >= rack::generatedOriginBase
                && origin < rack::generatedOriginBase + static_cast<int>(rack::tagNames.size());
            rack::PresetIdentity identity { isPreset || isGenerated ? origin : -1 };
            if (isGenerated)
            {
                const auto variation = static_cast<int>(restored.getProperty("presetVariation", -1));
                if (variation >= 0)
                    identity.variation = variation;
            }
            currentPreset.store(identity, std::memory_order_relaxed);
            return true;
        }
        return false;
    }

    // Racks saved before the VHS cartridge numbered second copies from 9 (one past the nine effects then), and
    // racks saved before the Grain cartridge from 10, and racks saved before Spectral from 11, and racks saved before Convolution from 12, and racks saved before Resonator and Vocoder from 13; they now start at
    // moduleCount.
    // Works on the legacy packed word, before decodeLegacyCartridges reads it. A renumbered instance that no longer
    // fits the word's five bits ends the list there.
    // Keeps empty slots and each valid instance once, in order, up to the end marker or the rack's size.
    template <typename Items>
    static rack::CartridgeOrder cleanCartridges(const Items& items)
    {
        rack::CartridgeOrder ordered;
        ordered.fill(rack::noCartridge);
        std::array<bool, moduleCount * rack::cartridgeCopies> used {};
        size_t destination = 0;
        for (const auto item : items)
        {
            if (item == rack::noCartridge || destination >= ordered.size())
                break;
            if (item == rack::emptyCartridge)
                ordered[destination++] = item;
            else if (item >= 0 && item < static_cast<int>(used.size()) && !std::exchange(used[static_cast<size_t>(item)], true))
                ordered[destination++] = item;
        }
        return ordered;
    }

    // Unpacks a rack from the five-bits-per-slot word sessions used before version 11, renumbering the second and
    // later copies of each cartridge for however many modules there are now.
    //
    // The renumbering happens here, on the unpacked numbers, and not on the word itself: a second copy numbered
    // from twenty-one modules does not fit in five bits, so renumbering in place would have had to throw the card
    // away. Nothing is limited by the old format once it has been read.
    static rack::CartridgeOrder decodeLegacyCartridges(uint64_t packed, int previousModules)
    {
        std::array<int, legacySlots> items {};
        for (size_t i = 0; i < legacySlots; ++i)
        {
            auto item = static_cast<int>((packed >> (legacyBitsPerSlot * i)) & legacySlotMask) - 2;
            if (item >= previousModules)
                item += moduleCount - previousModules;
            items[i] = item;
        }
        return cleanCartridges(items);
    }

    // A custom rack as saved in the session: instances separated by commas, -1 for an empty slot.
    static juce::String cartridgeList(const rack::CartridgeOrder& order)
    {
        juce::StringArray items;
        for (const auto item : order)
        {
            if (item == rack::noCartridge)
                break;
            items.add(juce::String(item));
        }
        return items.joinIntoString(",");
    }

    static rack::CartridgeOrder parseCartridges(const juce::String& text)
    {
        std::vector<int> items;
        for (const auto& token : juce::StringArray::fromTokens(text, ",", {}))
            if (token.trim().isNotEmpty())
                items.push_back(token.trim().getIntValue());
        return cleanCartridges(items);
    }

    rack::CartridgeOrder cartridges() const override
    {
        if (const auto [order, custom] = layout.load(); custom)
            return order;

        rack::CartridgeOrder order;
        order.fill(rack::noCartridge);
        size_t position = 0;
        for (const auto type : readOrder())
            if (value(enabledParameters[type]) >= .5f && position < order.size())
                order[position++] = type;
        return order;
    }

    // Safe on the audio thread: if the rack is being rearranged right now, the chain already running stays.
    ProcessingOrder processingOrder() const
    {
        rack::CartridgeOrder visible;
        auto custom = false;
        auto read = false;
        for (int attempt = 0; attempt < 4 && !read; ++attempt)
            read = layout.tryLoad(visible, custom);
        if (!read)
            return activeOrder;
        ProcessingOrder order;
        order.fill(rack::noCartridge);
        if (!custom)
        {
            const auto legacy = readOrder();
            std::copy(legacy.begin(), legacy.end(), order.begin());
        }
        else
        {
            std::copy_if(visible.begin(), visible.end(), order.begin(), [](int item) { return item >= 0; });
        }
        return order;
    }

    // Marks which Spectral cards are in the signal path and returns the latency they add up to. A card in a custom
    // rack counts for as long as it is inserted; in a preset's fixed rack it counts while it is powered on (or
    // still fading out), since there the power switch is what takes it out of the chain.
    int updateLatentPresence(bool immediately = false)
    {
        return updateSpectralPresence(immediately) + updateConvolutionPresence(immediately)
             + updatePitchPresence(immediately) + updateCellPresence(immediately)
             + updateMoodringPresence(immediately) + updateRicochetPresence(immediately)
             + updateFalseMemoryPresence(immediately) + updateMoltingPresence(immediately)
             + updateFeralPresence(immediately) + updateAlloyPresence(immediately);
    }

    // RICOCHET adds no latency, so this contributes nothing to the sum. It is here because the card has to be
    // told when it has left the chain: its particles keep running on stored audio, and a card nobody can hear
    // should not go on spending its collision budget.
    int updateRicochetPresence(bool immediately = false)
    {
        const auto custom = layout.isCustom();
        for (int layer = 0; layer < rack::cartridgeCopies; ++layer)
        {
            const auto instance = layer * moduleCount + ricochetModule;
            const auto inOrder = std::find(activeOrder.begin(), activeOrder.end(), instance) != activeOrder.end();
            const auto present = inOrder && (custom || value(ricochetActive, layer) > .5f
                                             || banks[layer].moduleWet[ricochetModule].getCurrentValue() > .001f);
            banks[layer].ricochetEffect.setPresent(present, immediately);
        }
        return 0;
    }

    // Neither new card adds latency. Both need telling when they leave the chain: FALSE MEMORY keeps a captured
    // bank and MOLTING keeps voices running on stored audio, and a card nobody can hear should not go on
    // spending that budget. The analysis in both is continuous, so being absent is what stops it.
    int updateFalseMemoryPresence(bool immediately = false)
    {
        const auto custom = layout.isCustom();
        for (int layer = 0; layer < rack::cartridgeCopies; ++layer)
        {
            const auto instance = layer * moduleCount + falseMemoryModule;
            const auto inOrder = std::find(activeOrder.begin(), activeOrder.end(), instance) != activeOrder.end();
            const auto present = inOrder && (custom || value(falseMemoryActive, layer) > .5f
                                             || banks[layer].moduleWet[falseMemoryModule].getCurrentValue() > .001f);
            banks[layer].falseMemoryEffect.setPresent(present, immediately);
        }
        return 0;
    }

    int updateMoltingPresence(bool immediately = false)
    {
        const auto custom = layout.isCustom();
        for (int layer = 0; layer < rack::cartridgeCopies; ++layer)
        {
            const auto instance = layer * moduleCount + moltingModule;
            const auto inOrder = std::find(activeOrder.begin(), activeOrder.end(), instance) != activeOrder.end();
            const auto present = inOrder && (custom || value(moltingActive, layer) > .5f
                                             || banks[layer].moduleWet[moltingModule].getCurrentValue() > .001f);
            banks[layer].moltingEffect.setPresent(present, immediately);
        }
        return 0;
    }

    // FERAL and ALLOY both run continuously and both cost real work -- a bounded Newton solve per substep and
    // ten evaluations of one curve per substep -- so being absent from the rack is what stops them.
    int updateFeralPresence(bool immediately = false)
    {
        const auto custom = layout.isCustom();
        for (int layer = 0; layer < rack::cartridgeCopies; ++layer)
        {
            const auto instance = layer * moduleCount + feralModule;
            const auto inOrder = std::find(activeOrder.begin(), activeOrder.end(), instance) != activeOrder.end();
            const auto present = inOrder && (custom || value(feralActive, layer) > .5f
                                             || banks[layer].moduleWet[feralModule].getCurrentValue() > .001f);
            banks[layer].feralEffect.setPresent(present, immediately);
        }
        return 0;
    }

    int updateAlloyPresence(bool immediately = false)
    {
        const auto custom = layout.isCustom();
        for (int layer = 0; layer < rack::cartridgeCopies; ++layer)
        {
            const auto instance = layer * moduleCount + alloyModule;
            const auto inOrder = std::find(activeOrder.begin(), activeOrder.end(), instance) != activeOrder.end();
            const auto present = inOrder && (custom || value(alloyActive, layer) > .5f
                                             || banks[layer].moduleWet[alloyModule].getCurrentValue() > .001f);
            banks[layer].alloyEffect.setPresent(present, immediately);
        }
        return 0;
    }

    int updateMoodringPresence(bool immediately = false)
    {
        const auto custom = layout.isCustom();
        auto count = 0;
        for (int layer = 0; layer < rack::cartridgeCopies; ++layer)
        {
            const auto instance = layer * moduleCount + moodringModule;
            const auto inOrder = std::find(activeOrder.begin(), activeOrder.end(), instance) != activeOrder.end();
            const auto present = inOrder && (custom || value(moodringActive, layer) > .5f
                                             || banks[layer].moduleWet[moodringModule].getCurrentValue() > .001f);
            banks[layer].moodringEffect.setPresent(present, immediately);
            count += present ? 1 : 0;
        }
        return count * banks[0].moodringEffect.latencySamples();
    }

    int updateCellPresence(bool immediately = false)
    {
        const auto custom = layout.isCustom();
        auto count = 0;
        for (int layer = 0; layer < rack::cartridgeCopies; ++layer)
        {
            const auto instance = layer * moduleCount + cellModule;
            const auto inOrder = std::find(activeOrder.begin(), activeOrder.end(), instance) != activeOrder.end();
            const auto present = inOrder && (custom || value(cellActive, layer) > .5f
                                             || banks[layer].moduleWet[cellModule].getCurrentValue() > .001f);
            banks[layer].cellEffect.setPresent(present, immediately);
            count += present ? 1 : 0;
        }
        return count * banks[0].cellEffect.latencySamples();
    }

    int updateConvolutionPresence(bool immediately = false)
    {
        const auto custom = layout.isCustom();
        auto count = 0;
        for (int layer = 0; layer < rack::cartridgeCopies; ++layer)
        {
            const auto instance = layer * moduleCount + convolutionModule;
            const auto inOrder = std::find(activeOrder.begin(), activeOrder.end(), instance) != activeOrder.end();
            const auto present = inOrder && (custom || value(convolutionActive, layer) > .5f
                                             || banks[layer].moduleWet[convolutionModule].getCurrentValue() > .001f);
            banks[layer].convolutionEffect.setPresent(present, immediately);
            count += present ? 1 : 0;
        }
        return count * banks[0].convolutionEffect.latencySamples();
    }

    int updatePitchPresence(bool immediately = false)
    {
        const auto custom = layout.isCustom();
        auto count = 0;
        for (int layer = 0; layer < rack::cartridgeCopies; ++layer)
        {
            const auto instance = layer * moduleCount + pitchModule;
            const auto inOrder = std::find(activeOrder.begin(), activeOrder.end(), instance) != activeOrder.end();
            const auto present = inOrder && (custom || value(pitchActive, layer) > .5f
                                             || banks[layer].moduleWet[pitchModule].getCurrentValue() > .001f);
            banks[layer].pitchEffect.setPresent(present, immediately);
            count += present ? 1 : 0;
        }
        return count * banks[0].pitchEffect.latencySamples();
    }

    int updateSpectralPresence(bool immediately = false)
    {
        const auto custom = layout.isCustom();
        auto count = 0;
        for (int layer = 0; layer < rack::cartridgeCopies; ++layer)
        {
            const auto instance = layer * moduleCount + spectralModule;
            const auto inOrder = std::find(activeOrder.begin(), activeOrder.end(), instance) != activeOrder.end();
            const auto present = inOrder && (custom || value(spectralActive, layer) > .5f
                                             || banks[layer].moduleWet[spectralModule].getCurrentValue() > .001f);
            banks[layer].spectralEffect.setPresent(present, immediately);
            count += present ? 1 : 0;
        }
        return count * banks[0].spectralEffect.latencySamples();
    }

    static int slotCount(const rack::CartridgeOrder& order)
    {
        return static_cast<int>(std::find(order.begin(), order.end(), rack::noCartridge) - order.begin());
    }

    void publishCartridges(const rack::CartridgeOrder& order)
    {
        layout.store(order, true);
        updateHostDisplay(ChangeDetails{}.withNonParameterStateChanged(true));
    }

    juce::RangedAudioParameter& powerParameter(int instance)
    {
        const auto* id = parameterIds[enabledParameters[instance % moduleCount]];
        return *state.getParameter(copyId(id, instance / moduleCount));
    }

    bool insertCartridge(int type, int position) override
    {
        auto order = cartridges();
        const auto count = slotCount(order);
        if (type < rack::emptyCartridge || type >= moduleCount || position < 0 || position > count
            || position >= rack::cartridgeSlots || (position < count && order[position] != rack::emptyCartridge))
            return false;

        auto instance = type;
        if (type >= 0)
        {
            while (instance < moduleCount * rack::cartridgeCopies
                   && std::find(order.begin(), order.end(), instance) != order.end())
                instance += moduleCount;
            if (instance >= moduleCount * rack::cartridgeCopies)
                return false;
            orderEdit.fetch_add(1, std::memory_order_acq_rel);
            setParameter(powerParameter(instance), 1.0f);
        }
        order[position] = instance;
        layout.store(order, true);
        if (type >= 0)
            orderEdit.fetch_add(1, std::memory_order_release);
        updateHostDisplay(ChangeDetails{}.withNonParameterStateChanged(true));
        return true;
    }

    void fadeOutCartridge(int instance, bool leaving) override
    {
        if (instance < 0 || instance >= moduleCount * rack::cartridgeCopies)
            return;
        leavingCartridges.set(instance, leaving);
    }

    void ejectCartridge(int position) override
    {
        auto order = cartridges();
        if (position < 0 || position >= slotCount(order))
            return;
        std::move(order.begin() + position + 1, order.end(), order.begin() + position);
        order.back() = rack::noCartridge;
        publishCartridges(order);
    }

    void moveCartridge(int source, int destination) override
    {
        auto order = cartridges();
        const auto count = slotCount(order);
        if (source < 0 || destination < 0 || source >= count || destination >= count || source == destination)
            return;
        if (source < destination)
            std::rotate(order.begin() + source, order.begin() + source + 1, order.begin() + destination + 1);
        else
            std::rotate(order.begin() + destination, order.begin() + source, order.begin() + source + 1);
        publishCartridges(order);
    }

    void clearCartridges() override
    {
        rack::CartridgeOrder blank;
        blank.fill(rack::noCartridge);
        publishCartridges(blank);
    }

    void toggleCartridge(int position) override
    {
        const auto order = cartridges();
        if (position < 0 || position >= slotCount(order) || order[position] < 0)
            return;
        auto& parameter = powerParameter(order[position]);
        layout.store(order, true);
        setParameter(parameter, parameter.getValue() >= .5f ? 0.0f : 1.0f);
        updateHostDisplay(ChangeDetails{}.withNonParameterStateChanged(true));
    }

    static void setParameter(juce::RangedAudioParameter& parameter, float normalized)
    {
        if (parameter.getValue() == normalized)
            return;
        parameter.beginChangeGesture();
        parameter.setValueNotifyingHost(normalized);
        parameter.endChangeGesture();
    }

    rack::DelayPreview delayPreview(int instance) const override
    {
        const auto layer = instance / moduleCount;
        const auto controls = delayControls({}, layer);
        const auto tempo = displayTempo.load(std::memory_order_relaxed);
        const auto seconds = rack::Delay::repeatSeconds(controls, tempo);
        const auto secondsRight = rack::Delay::repeatSeconds(controls, tempo, 1);
        const auto linked = value(delayLink, layer) >= .5f;
        return { static_cast<float>(seconds * 1000.0),
                 controls.freeze ? 1.0f : std::min(controls.feedback, rack::Delay::maximumFeedback),
                 controls.mix, value(delayActive, layer) > .5f,
                 static_cast<float>(secondsRight * 1000.0),
                 controls.freeze ? 1.0f : std::min(controls.feedbackRight, rack::Delay::maximumFeedback), linked };
    }

    rack::GrainPicture grainPicture(int instance) const override
    {
        return banks[instance / moduleCount].grainEffect.picture();
    }

    rack::ResonatorPicture resonatorPicture(int instance) const override
    {
        return banks[instance / moduleCount].resonatorEffect.picture();
    }

    rack::VocoderPicture vocoderPicture(int instance) const override
    {
        return banks[instance / moduleCount].vocoderEffect.picture();
    }

    rack::PitchPicture pitchPicture(int instance) const override
    {
        return banks[instance / moduleCount].pitchEffect.picture();
    }

    rack::ImpulsePicture convolutionPicture(int instance) const override
    {
        return banks[instance / moduleCount].convolutionEffect.picture();
    }

    rack::SpectrumPicture spectralPicture(int instance) const override
    {
        return banks[instance / moduleCount].spectralEffect.picture();
    }

    rack::ClutchPicture clutchPicture(int instance) const override
    {
        return banks[instance / moduleCount].clutchEffect.picture();
    }

    rack::PigmentPicture pigmentPicture(int instance) const override
    {
        return banks[instance / moduleCount].pigmentEffect.picture();
    }

    rack::RiptidePicture riptidePicture(int instance) const override
    {
        return banks[instance / moduleCount].riptideEffect.picture();
    }

    rack::ParadoxPicture paradoxPicture(int instance) const override
    {
        return banks[instance / moduleCount].paradoxEffect.picture();
    }

    rack::MoodringPicture moodringPicture(int instance) const override
    {
        return banks[instance / moduleCount].moodringEffect.picture();
    }

    rack::TimeDebtPicture timeDebtPicture(int instance) const override
    {
        return banks[instance / moduleCount].timeDebtEffect.picture();
    }

    rack::FalseMemoryPicture falseMemoryPicture(int instance) const override
    {
        return banks[instance / moduleCount].falseMemoryEffect.picture();
    }

    rack::FeralPicture feralPicture(int instance) const override
    {
        return banks[instance / moduleCount].feralEffect.picture();
    }

    rack::AlloyPicture alloyPicture(int instance) const override
    {
        return banks[instance / moduleCount].alloyEffect.picture();
    }

    rack::MoltingPicture moltingPicture(int instance) const override
    {
        return banks[instance / moduleCount].moltingEffect.picture();
    }

    rack::RicochetPicture ricochetPicture(int instance) const override
    {
        return banks[instance / moduleCount].ricochetEffect.picture();
    }

    rack::SonicCellPicture cellPicture(int instance) const override
    {
        return banks[instance / moduleCount].cellEffect.picture();
    }

    rack::PigmentDna pigmentDna() const override
    {
        const juce::ScopedLock lock(pigmentLock);
        return pigmentModel;
    }

    void setPigmentDna(const rack::PigmentDna& dna) override
    {
        const juce::ScopedLock lock(pigmentLock);
        pigmentModel = dna;
        pigmentExchange.store(dna);
    }

    rack::StretchPreview stretchPreview(int instance) const override
    {
        const auto layer = instance / moduleCount;
        const auto controls = stretchControls({}, layer);
        const auto& effect = banks[layer].stretchEffect;
        return { controls.ratio, controls.start, controls.land, effect.displayPhase(), effect.displayDebtSeconds(),
                 effect.displayRatio(), controls.shape, value(stretchActive, layer) > .5f, effect.displayStretching() };
    }

    rack::WhiplashPreview whiplashPreview(int instance) const override
    {
        const auto layer = instance / moduleCount;
        const auto controls = whiplashControls({}, layer);
        const auto& effect = banks[layer].whiplashEffect;
        return { effect.displayPhase(), controls.start, controls.land, controls.reach, effect.displayLeadSeconds(),
                 effect.displayRate(), value(whiplashActive, layer) > .5f, effect.displayRushing() };
    }

    std::array<float, 2> takeOutputPeaks() override
    {
        return { outputPeaks[0].exchange(0.0f, std::memory_order_relaxed),
                 outputPeaks[1].exchange(0.0f, std::memory_order_relaxed) };
    }

    void applyPreset(const std::vector<rack::PresetValue>& settings, rack::PresetIdentity identity)
    {
        const QuietMachines quiet(machinesQuiet);
        orderEdit.fetch_add(1, std::memory_order_acq_rel);
        rackGeneration.fetch_add(1, std::memory_order_acq_rel);
        leavingCartridges.clear();
        for (auto* item : getParameters())
        {
            auto* parameter = dynamic_cast<juce::RangedAudioParameter*>(item);
            if (parameter == nullptr)
                continue;
            const auto value = std::find_if(settings.begin(), settings.end(), [parameter](const auto& entry)
            {
                return parameter->paramID == entry.id;
            });
            setParameter(*parameter, value == settings.end() ? parameter->getDefaultValue()
                : parameter->convertTo0to1(value->value));
        }
        rack::CartridgeOrder blank;
        blank.fill(rack::noCartridge);
        layout.store(blank, false);
        setShapeCurve(0, {});
        setShapeCurve(1, {});
        currentPreset.store(identity, std::memory_order_relaxed);
        orderEdit.fetch_add(1, std::memory_order_release);
        updateHostDisplay(ChangeDetails{}.withNonParameterStateChanged(true));
    }

    void loadPreset(int index) override
    {
        if (index >= 0 && index < static_cast<int>(rack::presets().size()))
            applyPreset(rack::presets()[static_cast<size_t>(index)].values, { index });
    }

    bool loadPresetFile(const juce::File& file) override
    {
        const auto data = rack::readPresetComponent(file);
        if (!data)
            return false;
        orderEdit.fetch_add(1, std::memory_order_acq_rel);
        const auto loaded = restoreState(data->getData(), static_cast<int>(data->getSize()));
        orderEdit.fetch_add(1, std::memory_order_release);
        if (loaded)
            updateHostDisplay(ChangeDetails{}.withNonParameterStateChanged(true));
        return loaded;
    }

    bool savePresetFile(const juce::File& file) override
    {
        juce::MemoryBlock component;
        getStateInformation(component);
        const auto like = rack::presetLibraryDirectory().findChildFiles(juce::File::findFiles, true, "*.vstpreset");
        return rack::writePresetComponent(file, component, like.isEmpty() ? juce::File{} : like.getFirst());
    }

    void generate(int tag, uint32_t seed, int strength) override
    {
        if (tag >= 0 && tag < static_cast<int>(rack::tagNames.size()))
        {
            const auto generated = rack::generatePreset(tag, seed, strength);
            if (generated.variation >= 0)
                applyPreset(generated.values, { rack::generatedOriginBase + tag, generated.variation });
        }
    }

    rack::PresetIdentity presetIdentity() const override { return currentPreset.load(std::memory_order_relaxed); }
    uint64_t rackRevision() const override { return rackGeneration.load(std::memory_order_acquire); }

    void scrubTape(bool engaged, float speed) override
    {
        scrubSpeed.store(speed, std::memory_order_relaxed);
        scrubbing.store(engaged, std::memory_order_relaxed);
    }

    float tapeSpeed() const override { return transport.currentSpeed(); }

    float editorScale() const override { return savedEditorScale.load(std::memory_order_relaxed); }
    void setEditorScale(float scale) override
    {
        if (std::isfinite(scale))
            savedEditorScale.store(juce::jlimit(.8f, 1.5f, scale), std::memory_order_relaxed);
    }

    rack::ModulationActivity modulationActivity() const override { return modulation.activity(); }

    rack::ShapeCurve shapeCurve(int index) const override
    {
        const juce::ScopedLock lock(shapeLock);
        return shapeModel[static_cast<size_t>(juce::jlimit(0, 1, index))];
    }

    void setShapeCurve(int index, const rack::ShapeCurve& curve) override
    {
        const auto slot = static_cast<size_t>(juce::jlimit(0, 1, index));
        const juce::ScopedLock lock(shapeLock);
        shapeModel[slot] = curve;
        shapeExchange[slot].store(rack::bake(curve));
    }

    // `main` is the rack's single signal path. Alongside it run two patch buses: a card whose Tap is set adds
    // what it contributed (its output minus its input) to that bus, and a card whose Feed is set reads its input
    // from a bus and writes it back instead of touching the main path. Both buses start every frame at silence and
    // are summed into the main path at the end, so a card can only ever feed from what an earlier card tapped and
    // no routing the user can dial up can ring.
    void renderChainFrame(std::array<float, 2>& main, int channelCount, const std::array<rack::MotionFrames, rack::cartridgeCopies>& motions)
    {
        std::array<std::array<float, 2>, rack::busCount> buses {};
        auto patched = false;
        for (const auto instance : activeOrder)
        {
            if (instance < 0)
                break;
            const auto layer = instance / moduleCount;
            const auto effect = instance % moduleCount;
            auto& bank = banks[layer];
            const auto& motion = motions[layer];
            const auto wet = bank.moduleWet[effect].getNextValue() * entryLevel(bank.moduleEntry[effect]);
            const auto feed = rack::fedBus(option(feedParameters[effect], layer));
            // "A only" and "B only" are the same two rails as "A" and "B", appended after them so a stored
            // index never moves. What they add is that the card comes off the main path: everything it makes
            // goes to its bus and the main path carries its input past it untouched. That was always possible
            // -- Tap set with the Wet dot at nothing -- and nobody could be expected to find it.
            //
            // The fold lives in rack::tappedBus, which the editor reads too. It was written out by hand in both
            // places and the editor's copy was wrong, so the lamp and the leads disagreed with the audio.
            const auto tapChoice = option(tapParameters[effect], layer);
            const auto sendOnly = rack::tapsOnlyToBus(tapChoice);
            const auto tap = rack::tappedBus(tapChoice);
            // Named `frame` so every case below reads the same whether it is on the main path or on a bus.
            auto& frame = feed == 0 ? main : buses[static_cast<size_t>(feed - 1)];
            const auto before = frame;
            patched = patched || feed != 0 || tap != 0;
            switch (effect)
            {
                case tapeModule:
                {
                    auto effected = frame;
                    const auto& movement = motion[rack::motionTape];
                    bank.tapeEffect.process(effected, channelCount, 1.0f,
                                       .015f * movement.positiveDrift + .012f * std::abs(movement.unstable));
                    bank.tapeTexture.process(effected, channelCount);
                    rack::mixFrames(frame, effected, channelCount, wet);
                    break;
                }
                case tremoloModule:
                    bank.tremoloEffect.process(frame, channelCount, wet, .35f * motion[rack::motionTremolo].drift
                                                              + .5f * motion[rack::motionTremolo].unstable);
                    break;
                case saturationModule:
                    bank.saturationEffect.process(frame, channelCount, wet, .10f * motion[rack::motionSaturation].drift
                                                                  + .18f * motion[rack::motionSaturation].unstable);
                    break;
                case resamplerModule:
                    bank.resamplerEffect.process(frame, channelCount, wet, .06f * motion[rack::motionResampler].drift
                                                                 + .18f * motion[rack::motionResampler].unstable);
                    break;
                case chorusModule: bank.chorusEffect.process(frame, channelCount, wet); break;
                case delayModule:
                    bank.delayEffect.process(frame, channelCount, wet, .0126f * motion[rack::motionDelay].drift
                                                            + .009f * motion[rack::motionDelay].unstable);
                    break;
                case reverseModule: bank.reverseEffect.process(frame, channelCount, wet); break;
                case reverbModule:
                    bank.reverbEffect.process(frame, channelCount, wet, .0015f * motion[rack::motionReverb].drift
                                                             + .003f * motion[rack::motionReverb].unstable);
                    break;
                case stretchModule: bank.stretchEffect.process(frame, channelCount, wet); break;
                case vhsModule: bank.vhsEffect.process(frame, channelCount, wet); break;
                case grainModule: bank.grainEffect.process(frame, channelCount, wet); break;
                case spectralModule: bank.spectralEffect.process(frame, channelCount, wet); break;
                case convolutionModule: bank.convolutionEffect.process(frame, channelCount, wet); break;
                case resonatorModule: bank.resonatorEffect.process(frame, channelCount, wet); break;
                case vocoderModule: bank.vocoderEffect.process(frame, channelCount, wet); break;
                case pitchModule: bank.pitchEffect.process(frame, channelCount, wet); break;
                case destructorModule: bank.destructorEffect.process(frame, channelCount, wet); break;
                case tonewheelModule: bank.tonewheelEffect.process(frame, channelCount, wet); break;
                case slurryModule: bank.slurryEffect.process(frame, channelCount, wet); break;
                case compressorModule: bank.clutchEffect.process(frame, channelCount, wet); break;
                case pigmentModule: bank.pigmentEffect.process(frame, channelCount, wet); break;
                case cellModule: bank.cellEffect.process(frame, channelCount, wet); break;
                case riptideModule: bank.riptideEffect.process(frame, channelCount, wet); break;
                case paradoxModule: bank.paradoxEffect.process(frame, channelCount, wet); break;
                case moodringModule: bank.moodringEffect.process(frame, channelCount, wet); break;
                case timeDebtModule: bank.timeDebtEffect.process(frame, channelCount, wet); break;
                case ricochetModule: bank.ricochetEffect.process(frame, channelCount, wet); break;
                case falseMemoryModule: bank.falseMemoryEffect.process(frame, channelCount, wet); break;
                case moltingModule: bank.moltingEffect.process(frame, channelCount, wet); break;
                case feralModule: bank.feralEffect.process(frame, channelCount, wet); break;
                case alloyModule: bank.alloyEffect.process(frame, channelCount, wet); break;
                case swayModule: bank.swayEffect.process(frame, channelCount, wet); break;
                case azimuthModule: bank.azimuthEffect.process(frame, channelCount, wet); break;
                case whiplashModule: bank.whiplashEffect.process(frame, channelCount, wet); break;
                case moduleCount: jassertfalse; break;
            }
            // The card's dry and its wet, told apart properly.
            //
            // This used to be the plain difference `frame - before`, and on any card that takes something away
            // that is the wrong signal: the difference between a lowpass and its input is the band the filter
            // removed, phase inverted. Turning the Dry dot down on a filter handed you an upside-down highpass
            // instead of the filtered sound, which is why almost none of the cards sounded right on these knobs.
            //
            // What is wanted is the card's own wet -- its output as if its Mix were full -- and it can be had
            // exactly, with no division and without asking the card for anything. A card blends
            //     frame = aligned * (1 - mix) + wetOnly * mix
            // so the wet, already scaled by the card's Mix, is
            //     wetOnly * mix = (frame - aligned) + aligned * mix
            // where `aligned` is the card's input delayed by the card's own latency, because four of them answer
            // later than they are asked.
            //
            // The two dots are then levels on either side of that split:
            //     out = aligned * dry * (1 - mix * wet) + wetOnly * mix * wet
            // Both at 1 gives `frame` back exactly, so a session that has never touched them is untouched. Dry
            // alone gives the sound as it arrived; Wet alone gives what the card made of it and nothing else.
            // Tap sends that same wet to the bus, so a bus now carries a card's sound rather than a subtraction.
            const auto dryLevel = bank.moduleDryDot[effect].getNextValue();
            // The dot still has to be read every frame, or its smoother stops where the card was last heard.
            const auto dottedWet = bank.moduleWetDot[effect].getNextValue();
            const auto wetLevel = sendOnly ? 0.0f : dottedWet;
            const auto cardMixNow = bank.moduleMix[effect].getNextValue();
            const auto aligned = bank.alignedDry[effect].step(before);
            if (tap != 0 || dryLevel != 1.0f || wetLevel != 1.0f)
                for (int c = 0; c < channelCount; ++c)
                {
                    const auto cs = static_cast<size_t>(c);
                    const auto wetOnly = (frame[cs] - aligned[cs]) + aligned[cs] * cardMixNow;
                    // Tap is a send, not a split: it takes a copy of the card's wet and leaves the main path
                    // alone, exactly as it did when it sent the difference. It is deliberately not scaled by the
                    // Wet dot, so Wet at nothing with Tap set is a card removed from the main path and heard only
                    // through its bus -- which is the whole point of having a bus.
                    if (tap != 0)
                        buses[static_cast<size_t>(tap - 1)][cs] += wetOnly;
                    if (dryLevel != 1.0f || wetLevel != 1.0f)
                        frame[cs] = aligned[cs] * dryLevel * (1.0f - cardMixNow * wetLevel) + wetOnly * wetLevel;
                }
        }
        // Three routes land in the output: what came down the chain, and whatever each bus was sent. Main is
        // levelled and placed first, in itself; the buses are then added on top of it.
        const auto mainLevel = mainReturnLevel.getNextValue();
        const auto mainPlace = mainPanPlace.getNextValue();
        if (mainLevel != 1.0f || mainPlace != 0.0f)
            placeRoute(main, main, channelCount, mainLevel, mainPlace, false);
        if (patched)
            for (size_t b = 0; b < rack::busCount; ++b)
            {
                const auto level = busReturn[b].getNextValue();
                const auto pan = busPan[b].getNextValue();
                if (level <= .0001f)
                    continue;
                placeRoute(main, buses[b], channelCount, level, pan, true);
            }
        else
            for (size_t b = 0; b < rack::busCount; ++b)
            {
                busReturn[b].getNextValue();
                busPan[b].getNextValue();
            }
    }

    // A route at its own level and its own place in the field, either added to the output or replacing it.
    // Constant power, so a route swept across the field keeps its weight: centre is unity on both sides rather
    // than the -3 dB a linear law would leave in the middle.
    static void placeRoute(std::array<float, 2>& out, const std::array<float, 2>& route, int channelCount,
                           float level, float pan, bool add)
    {
        const auto angle = (pan * .5f + .5f) * 1.5707963f;
        const auto left = std::cos(angle) * 1.4142136f, right = std::sin(angle) * 1.4142136f;
        for (int c = 0; c < channelCount; ++c)
        {
            const auto cs = static_cast<size_t>(c);
            const auto side = channelCount > 1 ? (c == 0 ? left : right) : 1.0f;
            const auto placed = route[cs] * level * side;
            out[cs] = add ? out[cs] + placed : placed;
        }
    }

    float value(Parameter parameter, int layer = 0) const
    {
        return values[layer][parameter]->load(std::memory_order_relaxed);
    }
    // A card with no Mix of its own has no internal dry path, which is a Mix of 100 %.
    // How much of the card's output is the card and not its input. The two dots split a card's wet from its dry
    // by this number, so it has to be the card's WHOLE depth, not just the knob called Mix.
    //
    // Paradox has a second depth control inside it, Recast, which fades its resynthesis back towards the input
    // on its own. Reporting only Mix made the split wrong in exactly that proportion: at Recast 0 the Wet dot
    // handed back the untouched input, measured, because the arithmetic had been told the card was fully wet
    // when it was fully dry. A card with a depth control of its own has to declare it here or its dots lie.
    float cardMix(size_t module, int layer) const
    {
        const auto parameter = mixParameters[module];
        auto mix = parameter == parameterCount ? 1.0f : juce::jlimit(0.0f, 1.0f, percent(parameter, layer));
        if (module == paradoxModule)
            mix *= juce::jlimit(0.0f, 1.0f, percent(paradoxRecast, layer));
        return mix;
    }
    float percent(Parameter parameter, int layer = 0) const { return value(parameter, layer) * 0.01f; }
    int option(Parameter parameter, int layer = 0) const
    {
        return static_cast<int>(std::lround(value(parameter, layer)));
    }

    static float route(float base, const rack::ModOffsets& offsets, rack::ModTarget target, float minimum, float maximum)
    {
        const auto amount = offsets[static_cast<size_t>(target)];
        return amount == 0 ? base : juce::jlimit(minimum, maximum, base + (maximum - minimum) * amount);
    }

    // A knob that is a pitch in semitones, centred on zero; its span is the one the sequencer's semitone grid counts in.
    static float pitchRoute(float base, const rack::ModOffsets& offsets, rack::ModTarget target)
    {
        const auto half = rack::pitchSpan(target) * .5f;
        return route(base, offsets, target, -half, half);
    }

    void applyRoutedTargets(const rack::ModOffsets& routed, int layer)
    {
        auto& bank = banks[layer];
        bank.tapeEffect.setTargets(tapeControls(routed, layer));
        bank.tremoloEffect.setRoutedTargets(tremoloControls(routed, layer));
        bank.saturationEffect.setTargets(saturationControls(routed, layer));
        bank.resamplerEffect.setTargets(resamplerControls(routed, layer));
        bank.chorusEffect.setTargets(chorusControls(routed, layer));
        bank.delayEffect.setRoutedTargets(delayControls(routed, layer));
        bank.reverseEffect.setRoutedTargets(reverseControls(routed, layer));
        bank.reverbEffect.setTargets(reverbControls(routed, layer));
        bank.stretchEffect.setRoutedTargets(stretchControls(routed, layer));
        bank.whiplashEffect.setRoutedTargets(whiplashControls(routed, layer));
        bank.vhsEffect.setTargets(vhsControls(routed, layer));
        bank.grainEffect.setTargets(grainControls(routed, layer));
        bank.spectralEffect.setTargets(spectralControls(routed, layer));
        bank.convolutionEffect.setTargets(convolutionControls(routed, layer));
        bank.resonatorEffect.setTargets(resonatorControls(routed, layer));
        bank.vocoderEffect.setTargets(vocoderControls(routed, layer));
        bank.pitchEffect.setTargets(pitchControls(routed, layer));
        bank.destructorEffect.setTargets(destructorControls(routed, layer));
        bank.tonewheelEffect.setTargets(tonewheelControls(routed, layer));
        bank.slurryEffect.setTargets(slurryControls(routed, layer));
        bank.clutchEffect.setTargets(clutchControls(routed, layer));
        bank.pigmentEffect.setTargets(pigmentControls(routed, layer));
        bank.cellEffect.setTargets(cellControls(routed, layer));
        bank.riptideEffect.setTargets(riptideControls(routed, layer));
        bank.paradoxEffect.setTargets(paradoxControls(routed, layer));
        bank.moodringEffect.setTargets(moodringControls(routed, layer));
        bank.timeDebtEffect.setTargets(timeDebtControls(routed, layer));
        bank.ricochetEffect.setTargets(ricochetControls(routed, layer));
        bank.falseMemoryEffect.setTargets(falseMemoryControls(routed, layer));
        bank.moltingEffect.setTargets(moltingControls(routed, layer));
        bank.feralEffect.setTargets(feralControls(routed, layer));
        bank.alloyEffect.setTargets(alloyControls(routed, layer));
        bank.swayEffect.setTargets(swayControls(routed, layer));
        bank.azimuthEffect.setTargets(azimuthControls(routed, layer));
    }
    float globalPitchAmount() const { return value(globalPitch) + .01f * value(globalDetune); }

    rack::GlobalControls globalControls() const
    {
        return { value(inputGain), value(outputGain), percent(globalWidth), globalPitchAmount(), value(eqActive) > .5f,
                 { value(eqLowFrequency), value(eqMidFrequency), value(eqHighFrequency) },
                 { value(eqLowGain), value(eqMidGain), value(eqHighGain) } };
    }

    ChainOrder readOrder() const
    {
        // Every slot starts holding its own card, so a card added to the rack runs in its own place even if the
        // explicit lines below are not extended for it. Zero-initialising instead left the new slots holding a
        // second and third copy of Tape, which put Tape in the chain three times and in the rack three times.
        ChainOrder result {};
        for (size_t slot = 0; slot < result.size(); ++slot)
            result[slot] = static_cast<Module>(slot);
        const auto& initial = legacyOrders[static_cast<size_t>(juce::jlimit(0, 5, option(effectOrder)))];
        std::copy(initial.begin(), initial.end(), result.begin());
        const auto insert = [&result](Module module, int size, int position)
        {
            const auto slot = juce::jlimit(0, size, position);
            std::copy_backward(result.begin() + slot, result.begin() + size, result.begin() + size + 1);
            result[static_cast<size_t>(slot)] = module;
        };
        insert(resamplerModule, 3, option(resamplerSlot));
        insert(chorusModule, 4, option(chorusSlot));
        insert(delayModule, 5, option(delaySlot));
        insert(reverseModule, 6, option(reverseSlot));
        insert(reverbModule, 7, option(reverbSlot));
        insert(stretchModule, 8, option(stretchSlot));
        // Sessions from before the VHS, Grain, Spectral, Convolution, Resonator and Vocoder cartridges have no place
        // for them; they run last.
        result[vhsModule] = vhsModule;
        result[grainModule] = grainModule;
        result[spectralModule] = spectralModule;
        result[convolutionModule] = convolutionModule;
        result[resonatorModule] = resonatorModule;
        result[vocoderModule] = vocoderModule;
        result[pitchModule] = pitchModule;
        result[destructorModule] = destructorModule;
        result[tonewheelModule] = tonewheelModule;
        result[slurryModule] = slurryModule;
        result[compressorModule] = compressorModule;
        result[pigmentModule] = pigmentModule;
        result[cellModule] = cellModule;
        result[riptideModule] = riptideModule;
        result[paradoxModule] = paradoxModule;
        result[moodringModule] = moodringModule;
        result[timeDebtModule] = timeDebtModule;
        result[ricochetModule] = ricochetModule;
        result[falseMemoryModule] = falseMemoryModule;
        result[moltingModule] = moltingModule;
        result[feralModule] = feralModule;
        result[alloyModule] = alloyModule;
        result[swayModule] = swayModule;
        result[azimuthModule] = azimuthModule;
        return result;
    }

    tape::Controls tapeControls(const rack::ModOffsets& m, int layer = 0) const
    {
        return { route(value(tapeDepth, layer), m, rack::tapeDepthTarget, 0, 100),
                 route(value(tapeWowRate, layer), m, rack::tapeWowTarget, .1f, 3),
                 route(value(tapeFlutterRate, layer), m, rack::tapeFlutterRateTarget, 3, 30),
                 route(value(tapeFlutterAmount, layer), m, rack::tapeFlutterAmountTarget, 0, 100),
                 route(value(tapeAgedColor, layer), m, rack::tapeAgedColorTarget, 0, 100) };
    }

    rack::TremoloControls tremoloControls(const rack::ModOffsets& m, int layer = 0) const
    {
        return { route(percent(tremoloDepth, layer), m, rack::tremoloDepthTarget, 0, 1),
                 route(value(tremoloRate, layer), m, rack::tremoloRateTarget, .01f, 15),
                 route(percent(tremoloShape, layer), m, rack::tremoloShapeTarget, 0, 1),
                 juce::jlimit(0, 6, option(tremoloNote, layer)), juce::jlimit(0, 2, option(tremoloTiming, layer)),
                 value(tremoloSync, layer) > 0.5f, option(tremoloMode, layer) == 1, value(tremoloStereo, layer) > 0.5f };
    }

    rack::SaturationControls saturationControls(const rack::ModOffsets& m, int layer = 0) const
    {
        return { route(value(saturationDrive, layer), m, rack::saturationDriveTarget, 0, 30.9f),
                 route(percent(saturationTone, layer), m, rack::saturationToneTarget, 0, 1),
                 route(value(saturationFrequency, layer), m, rack::saturationFrequencyTarget, 50, 10000),
                 route(percent(saturationMix, layer), m, rack::saturationMixTarget, 0, 1),
                 juce::jlimit(0, 2, option(saturationMode, layer)) };
    }

    rack::TapeTextureControls textureControls(int layer = 0, const rack::ModOffsets& m = {}) const
    {
        return { route(value(tapeNoiseGain, layer), m, rack::tapeNoiseGainTarget, -60, 0),
                 route(percent(tapeDropoutDepth, layer), m, rack::tapeDropoutDepthTarget, 0, 1),
                 route(value(tapeDropoutRate, layer), m, rack::tapeDropoutRateTarget, .1f, 15),
                 juce::jlimit(0, 4, option(tapeNoiseType, layer)), value(tapeNoise, layer) > .5f };
    }

    rack::ResamplerControls resamplerControls(const rack::ModOffsets& m, int layer = 0) const
    {
        return { route(value(resamplerRate, layer), m, rack::resamplerRateTarget, 44, 44100),
                 route(value(resamplerDrive, layer), m, rack::resamplerDriveTarget, 0, 12),
                 route(percent(resamplerJitter, layer), m, rack::resamplerJitterTarget, 0, 1),
                 value(resamplerPreFilter, layer) > .5f, value(resamplerPostFilter, layer) > .5f,
                 modulation.changes(rack::resamplerRateTarget, layer),
                 route(value(resamplerBits, layer), m, rack::resamplerBitsTarget, 2, 24),
                 option(resamplerMachine, layer),
                 route(value(resamplerStarve, layer) * .01f, m, rack::resamplerStarveTarget, -1, 1),
                 route(percent(resamplerSkew, layer), m, rack::resamplerSkewTarget, 0, 1),
                 route(percent(resamplerStutter, layer), m, rack::resamplerStutterTarget, 0, 1) };
    }

    rack::ChorusControls chorusControls(const rack::ModOffsets& m, int layer = 0) const
    {
        return { route(percent(chorusDepth, layer), m, rack::chorusDepthTarget, 0, 1),
                 route(value(chorusRate, layer), m, rack::chorusRateTarget, .01f, 5),
                 route(value(chorusSaturation, layer), m, rack::chorusSaturationTarget, 0, 18),
                 route(percent(chorusAnalog, layer), m, rack::chorusAnalogTarget, 0, 1),
                 route(percent(chorusWidth, layer), m, rack::chorusWidthTarget, 0, 1),
                 route(percent(chorusMix, layer), m, rack::chorusMixTarget, 0, 1),
                 option(chorusWaveform, layer) == 1, value(chorusStereo, layer) > .5f };
    }

    rack::DelayControls delayControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::DelayControls c { route(value(delayWarp, layer), m, rack::delayWarpTarget, .75f, 1.5f),
                 route(value(delayTime, layer), m, rack::delayTimeTarget, 1, 2500), route(percent(delayFeedback, layer), m, rack::delayFeedbackTarget, 0, 2),
                 route(value(delaySaturation, layer), m, rack::delaySaturationTarget, 0, 18),
                 route(percent(delayAnalog, layer), m, rack::delayAnalogTarget, 0, 1),
                 route(value(delayHighpass, layer), m, rack::delayHighpassTarget, 10, 1000),
                 route(value(delayLowpass, layer), m, rack::delayLowpassTarget, 500, 22000),
                 route(value(delayModRate, layer), m, rack::delayModRateTarget, .1f, 15),
                 route(percent(delayModDepth, layer), m, rack::delayModDepthTarget, 0, 1),
                 route(percent(delayMix, layer), m, rack::delayMixTarget, 0, 1),
                 juce::jlimit(0, 6, option(delayNote, layer)), juce::jlimit(0, 2, option(delayTiming, layer)), option(delayType, layer) == 1,
                 value(delaySync, layer) > .5f, option(delaySlope, layer) == 1, value(delayFreeze, layer) > .5f };
        // Linked, the right channel is a copy of the left (including its routed feedback); unlinked it has its own.
        if (value(delayLink, layer) >= .5f)
        {
            c.millisecondsRight = c.milliseconds;
            c.noteRight = c.note;
            c.timingRight = c.timing;
            c.feedbackRight = c.feedback;
        }
        else
        {
            c.millisecondsRight = route(value(delayTimeRight, layer), m, rack::delayTimeRightTarget, 1, 2500);
            c.noteRight = juce::jlimit(0, 6, option(delayNoteRight, layer));
            c.timingRight = juce::jlimit(0, 2, option(delayTimingRight, layer));
            c.feedbackRight = route(percent(delayFeedbackRight, layer), m, rack::delayFeedbackRightTarget, 0, 2);
        }
        return c;
    }

    rack::ReverseControls reverseControls(const rack::ModOffsets& m = {}, int layer = 0) const
    {
        return { route(percent(reverseForward, layer), m, rack::reverseForwardTarget, 0, 1),
                 route(value(reverseHighpass, layer), m, rack::reverseHighpassTarget, 10, 1000),
                 route(value(reverseLowpass, layer), m, rack::reverseLowpassTarget, 500, 22000),
                 pitchRoute(value(reversePitch, layer), m, rack::reversePitchTarget),
                 route(percent(reverseMix, layer), m, rack::reverseMixTarget, 0, 1),
                 juce::jlimit(0, 6, option(reverseNote, layer)), juce::jlimit(0, 2, option(reverseTiming, layer)), option(reverseType, layer) == 1 };
    }

    rack::ReverbControls reverbControls(const rack::ModOffsets& m, int layer = 0) const
    {
        return { route(value(reverbPreDelay, layer), m, rack::reverbPreDelayTarget, 0, 200),
                 route(percent(reverbEarlyLate, layer), m, rack::reverbEarlyLateTarget, 0, 1),
                 route(percent(reverbSize, layer), m, rack::reverbSizeTarget, 0, 1),
                 route(value(reverbDecay, layer), m, rack::reverbDecayTarget, .1f, 60),
                 route(value(reverbHighpass, layer), m, rack::reverbHighpassTarget, 10, 500),
                 route(value(reverbLowpass, layer), m, rack::reverbLowpassTarget, 500, 22000),
                 route(value(reverbModRate, layer), m, rack::reverbModRateTarget, .1f, 5),
                 route(percent(reverbModDepth, layer), m, rack::reverbModDepthTarget, 0, 1),
                 route(value(reverbSaturation, layer), m, rack::reverbSaturationTarget, 0, 12),
                 route(percent(reverbMix, layer), m, rack::reverbMixTarget, 0, 1),
                 juce::jlimit(0, 2, option(reverbType, layer)) };
    }

    rack::VhsControls vhsControls(const rack::ModOffsets& m, int layer = 0) const
    {
        return { route(percent(vhsWear, layer), m, rack::vhsWearTarget, 0, 1),
                 route(percent(vhsTracking, layer), m, rack::vhsTrackingTarget, 0, 1),
                 route(percent(vhsWobble, layer), m, rack::vhsWobbleTarget, 0, 1),
                 route(percent(vhsMix, layer), m, rack::vhsMixTarget, 0, 1),
                 juce::jlimit(0, 2, option(vhsSpeed, layer)) };
    }

    rack::GrainControls grainControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::GrainControls c;
        c.size = route(value(grainSize, layer), m, rack::grainSizeTarget, 10, 1000);
        c.density = route(value(grainDensity, layer), m, rack::grainDensityTarget, .5f, 100);
        c.position = route(value(grainPosition, layer), m, rack::grainPositionTarget, 0, 2000);
        c.pitch = pitchRoute(value(grainPitch, layer), m, rack::grainPitchTarget);
        c.pitchRandom = route(percent(grainPitchRandom, layer), m, rack::grainPitchRandomTarget, 0, 1);
        c.sizeRandom = route(percent(grainSizeRandom, layer), m, rack::grainSizeRandomTarget, 0, 1);
        c.densityRandom = route(percent(grainDensityRandom, layer), m, rack::grainDensityRandomTarget, 0, 1);
        c.width = route(percent(grainWidth, layer), m, rack::grainWidthTarget, 0, 1);
        c.window = route(percent(grainWindow, layer), m, rack::grainWindowTarget, 0, 1);
        c.feedback = route(percent(grainFeedback, layer), m, rack::grainFeedbackTarget, 0, 1);
        c.highpass = route(value(grainHighpass, layer), m, rack::grainHighpassTarget, 20, 2000);
        c.lowpass = route(value(grainLowpass, layer), m, rack::grainLowpassTarget, 20, 20000);
        c.offset = route(value(grainOffset, layer), m, rack::grainOffsetTarget, 0, 250);
        c.toneHighpass = route(value(grainToneHighpass, layer), m, rack::grainToneHighpassTarget, 20, 5000);
        c.toneLowpass = route(value(grainToneLowpass, layer), m, rack::grainToneLowpassTarget, 200, 20000);
        c.stretchSpeed = route(percent(grainStretchSpeed, layer), m, rack::grainStretchSpeedTarget, 0, 1);
        c.mix = route(percent(grainMix, layer), m, rack::grainMixTarget, 0, 1);
        c.scale = juce::jlimit(0, 16, option(grainScale, layer));
        c.voices = juce::jlimit(1, 16, static_cast<int>(std::lround(route(value(grainVoices, layer), m, rack::grainVoicesTarget, 1, 16))));
        c.division = juce::jlimit(0, 25, option(grainDivision, layer));
        c.retrigger = juce::jlimit(0, 26, option(grainRetrigger, layer));
        c.reverse = value(grainReverse, layer) > .5f;
        c.sync = value(grainSync, layer) > .5f;
        c.stretch = value(grainStretch, layer) > .5f;
        return c;
    }

    rack::ConvolverControls convolutionControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::ConvolverControls c;
        c.impulse = juce::jlimit(0, rack::ImpulseLibrary::count() - 1, option(convolutionImpulse, layer));
        c.size = route(percent(convolutionSize, layer), m, rack::convolutionSizeTarget, .5f, 1.5f);
        c.decay = route(percent(convolutionDecay, layer), m, rack::convolutionDecayTarget, .1f, 1.0f);
        c.preDelayMs = route(value(convolutionPreDelay, layer), m, rack::convolutionPreDelayTarget, 0, 250);
        c.lowCut = route(value(convolutionLowCut, layer), m, rack::convolutionLowCutTarget, 20, 1000);
        c.highCut = route(value(convolutionHighCut, layer), m, rack::convolutionHighCutTarget, 1000, 20000);
        c.width = route(percent(convolutionWidth, layer), m, rack::convolutionWidthTarget, 0, 1.5f);
        c.mix = route(percent(convolutionMix, layer), m, rack::convolutionMixTarget, 0, 1);
        c.dry = route(percent(convolutionDry, layer), m, rack::convolutionDryTarget, 0, 1);
        return c;
    }

    rack::ResonatorControls resonatorControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::ResonatorControls c;
        c.chord = juce::jlimit(0, 11, option(resonatorChord, layer));
        c.key = juce::jlimit(0, 11, option(resonatorKey, layer));
        c.octave = juce::jlimit(0, 4, option(resonatorOctave, layer)) - 2;
        // Bounded by the name list itself, never by a number typed here: this clamp was left at 4 when five
        // more bodies were added, so Marimba, Steel, Tube, Gamelan and Can every one of them played as Pipe.
        c.body = juce::jlimit(0, rack::ResonatorBank::bodyNames().size() - 1, option(resonatorBody, layer));
        c.decay = route(value(resonatorDecay, layer), m, rack::resonatorDecayTarget, .05f, 8);
        c.tone = route(percent(resonatorTone, layer), m, rack::resonatorToneTarget, 0, 1);
        c.spread = route(value(resonatorSpread, layer), m, rack::resonatorSpreadTarget, 0, 30);
        c.width = route(percent(resonatorWidth, layer), m, rack::resonatorWidthTarget, 0, 1);
        c.mix = route(percent(resonatorMix, layer), m, rack::resonatorMixTarget, 0, 1);
        c.gainDb = route(value(resonatorGain, layer), m, rack::resonatorGainTarget, -24, 12);
        return c;
    }

    rack::TonewheelControls tonewheelControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::TonewheelControls c;
        c.lowGainDb = route(value(tonewheelLowGain, layer), m, rack::tonewheelLowGainTarget, -15, 15);
        c.lowHz = route(value(tonewheelLowFreq, layer), m, rack::tonewheelLowFreqTarget, 20, 500);
        c.mid1GainDb = route(value(tonewheelMid1Gain, layer), m, rack::tonewheelMid1GainTarget, -15, 15);
        c.mid1Hz = route(value(tonewheelMid1Freq, layer), m, rack::tonewheelMid1FreqTarget, 100, 8000);
        c.mid1Q = route(value(tonewheelMid1Q, layer), m, rack::tonewheelMid1QTarget, .2f, 10);
        c.mid2GainDb = route(value(tonewheelMid2Gain, layer), m, rack::tonewheelMid2GainTarget, -15, 15);
        c.mid2Hz = route(value(tonewheelMid2Freq, layer), m, rack::tonewheelMid2FreqTarget, 500, 16000);
        c.mid2Q = route(value(tonewheelMid2Q, layer), m, rack::tonewheelMid2QTarget, .2f, 10);
        c.highGainDb = route(value(tonewheelHighGain, layer), m, rack::tonewheelHighGainTarget, -15, 15);
        c.highHz = route(value(tonewheelHighFreq, layer), m, rack::tonewheelHighFreqTarget, 1000, 20000);
        c.outputDb = route(value(tonewheelOutput, layer), m, rack::tonewheelOutputTarget, -12, 12);
        return c;
    }

    rack::ClutchControls clutchControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::ClutchControls c;
        c.grip = juce::jlimit(0, rack::Clutch::gripNames().size() - 1, option(compressorGrip, layer));
        c.thresholdDb = route(value(compressorThreshold, layer), m, rack::compressorThresholdTarget, -60, 0);
        c.ratio = route(value(compressorRatio, layer), m, rack::compressorRatioTarget, 1, 20);
        c.attackMs = route(value(compressorAttack, layer), m, rack::compressorAttackTarget, .1f, 200);
        c.releaseMs = route(value(compressorRelease, layer), m, rack::compressorReleaseTarget, 5, 2000);
        c.kneeDb = route(value(compressorKnee, layer), m, rack::compressorKneeTarget, 0, 24);
        c.makeupDb = route(value(compressorMakeup, layer), m, rack::compressorMakeupTarget, -12, 24);
        c.lean = route(value(compressorLean, layer) * .01f, m, rack::compressorLeanTarget, -1, 1);
        c.bloom = route(percent(compressorBloom, layer), m, rack::compressorBloomTarget, 0, 1);
        c.split = route(percent(compressorSplit, layer), m, rack::compressorSplitTarget, 0, 1);
        c.crossoverHz = route(value(compressorCrossover, layer), m, rack::compressorCrossoverTarget, 60, 2000);
        c.ghost = route(percent(compressorGhost, layer), m, rack::compressorGhostTarget, 0, 1);
        c.ghostDivision = juce::jlimit(0, 25, option(compressorGhostDivision, layer));
        c.drive = route(percent(compressorDrive, layer), m, rack::compressorDriveTarget, 0, 1);
        c.mix = route(percent(compressorMix, layer), m, rack::compressorMixTarget, 0, 1);
        return c;
    }

    rack::ParadoxControls paradoxControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::ParadoxControls c;
        c.recast = route(percent(paradoxRecast, layer), m, rack::paradoxRecastTarget, 0, 1);
        c.fold = route(percent(paradoxFold, layer), m, rack::paradoxFoldTarget, 0, 1);
        c.pulse = route(percent(paradoxPulse, layer), m, rack::paradoxPulseTarget, 0, 1);
        c.weave = route(percent(paradoxWeave, layer), m, rack::paradoxWeaveTarget, 0, 1);
        c.mix = route(percent(paradoxMix, layer), m, rack::paradoxMixTarget, 0, 1);
        c.pitchMode = juce::jlimit(0, rack::Paradox::pitchNames().size() - 1, option(paradoxPitch, layer));
        c.rootSemitones = route(value(paradoxRoot, layer), m, rack::paradoxRootTarget, -24, 24);
        c.capture = juce::jlimit(0, rack::Paradox::captureNames().size() - 1, option(paradoxCapture, layer));
        c.envelopeMode = juce::jlimit(0, rack::Paradox::envelopeNames().size() - 1, option(paradoxEnvelope, layer));
        c.scan = juce::jlimit(0, rack::Paradox::scanNames().size() - 1, option(paradoxScan, layer));
        c.hold = value(paradoxHold, layer) > .5f;
        c.tilt = route(value(paradoxTilt, layer) * .01f, m, rack::paradoxTiltTarget, -1, 1);
        c.trim = route(percent(paradoxTrim, layer) * 2.0f, m, rack::paradoxTrimTarget, 0, 2);
        return c;
    }

    rack::MoodringControls moodringControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::MoodringControls c;
        c.flip = route(percent(moodringFlip, layer), m, rack::moodringFlipTarget, 0, 1);
        c.grip = route(percent(moodringGrip, layer), m, rack::moodringGripTarget, 0, 1);
        c.body = route(percent(moodringBody, layer), m, rack::moodringBodyTarget, 0, 1);
        c.sift = route(percent(moodringSift, layer), m, rack::moodringSiftTarget, 0, 1);
        c.mix = route(percent(moodringMix, layer), m, rack::moodringMixTarget, 0, 1);
        c.mood = juce::jlimit(0, rack::Moodring::moodNames().size() - 1, option(moodringMood, layer));
        c.key = juce::jlimit(0, rack::Moodring::keyNames().size() - 1, option(moodringKey, layer));
        c.voices = juce::jlimit(1, rack::moodVoices, static_cast<int>(std::lround(value(moodringVoices, layer))));
        return c;
    }

    rack::TimeDebtControls timeDebtControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::TimeDebtControls c;
        c.borrow = route(percent(timeDebtBorrow, layer), m, rack::timeDebtBorrowTarget, 0, 1);
        c.pressure = route(percent(timeDebtPressure, layer), m, rack::timeDebtPressureTarget, 0, 1);
        c.repay = route(percent(timeDebtRepay, layer), m, rack::timeDebtRepayTarget, 0, 1);
        c.landing = route(percent(timeDebtLanding, layer), m, rack::timeDebtLandingTarget, 0, 1);
        c.texture = route(percent(timeDebtTexture, layer), m, rack::timeDebtTextureTarget, 0, 1);
        c.mix = route(percent(timeDebtMix, layer), m, rack::timeDebtMixTarget, 0, 1);
        c.mode = juce::jlimit(0, rack::TimeDebt::modeNames().size() - 1, option(timeDebtMode, layer));
        c.capture = juce::jlimit(0, rack::TimeDebt::captureNames().size() - 1, option(timeDebtCapture, layer));
        c.recipe = juce::jlimit(0, rack::TimeDebt::recipeNames().size() - 1, option(timeDebtRecipe, layer));
        c.policy = juce::jlimit(0, rack::TimeDebt::policyNames().size() - 1, option(timeDebtPolicy, layer));
        c.seed = juce::jlimit(1, 64, static_cast<int>(std::lround(value(timeDebtSeed, layer))));
        c.lock = value(timeDebtLock, layer) > .5f;
        return c;
    }

    rack::RicochetControls ricochetControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::RicochetControls c;
        c.population = route(percent(ricochetPopulation, layer), m, rack::ricochetPopulationTarget, 0, 1);
        c.speed = route(percent(ricochetSpeed, layer), m, rack::ricochetSpeedTarget, 0, 1);
        c.spread = route(percent(ricochetSpread, layer), m, rack::ricochetSpreadTarget, 0, 1);
        c.density = route(percent(ricochetDensity, layer), m, rack::ricochetDensityTarget, 0, 1);
        c.collision = route(percent(ricochetCollision, layer), m, rack::ricochetCollisionTarget, 0, 1);
        c.instability = route(percent(ricochetInstability, layer), m, rack::ricochetInstabilityTarget, 0, 1);
        c.lifetime = route(percent(ricochetLifetime, layer), m, rack::ricochetLifetimeTarget, 0, 1);
        c.mix = route(percent(ricochetMix, layer), m, rack::ricochetMixTarget, 0, 1);
        c.mode = juce::jlimit(0, rack::Ricochet::modeNames().size() - 1, option(ricochetMode, layer));
        c.interval = juce::jlimit(0, rack::Ricochet::intervalNames().size() - 1, option(ricochetInterval, layer));
        c.seed = juce::jlimit(1, 64, static_cast<int>(std::lround(value(ricochetSeed, layer))));
        c.lockRecipe = value(ricochetLock, layer) > .5f;
        c.freezeBank = value(ricochetFreeze, layer) > .5f;
        return c;
    }

    rack::FalseMemoryControls falseMemoryControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::FalseMemoryControls c;
        c.forget = route(percent(falseMemoryForget, layer), m, rack::falseMemoryForgetTarget, 0, 1);
        c.rearrange = route(percent(falseMemoryRearrange, layer), m, rack::falseMemoryRearrangeTarget, 0, 1);
        c.inherit = route(percent(falseMemoryInherit, layer), m, rack::falseMemoryInheritTarget, 0, 1);
        c.mix = route(percent(falseMemoryMix, layer), m, rack::falseMemoryMixTarget, 0, 1);
        c.capture = juce::jlimit(0, rack::FalseMemory::captureNames().size() - 1, option(falseMemoryCapture, layer));
        c.seed = juce::jlimit(1, 64, static_cast<int>(std::lround(value(falseMemorySeed, layer))));
        c.generation = juce::jlimit(0, rack::memoryGenerations - 1,
                                    static_cast<int>(std::lround(value(falseMemoryGeneration, layer))));
        c.generate = value(falseMemoryGenerate, layer) > .5f;
        c.fresh = value(falseMemoryFresh, layer) > .5f;
        c.lock = value(falseMemoryLock, layer) > .5f;
        c.freeze = value(falseMemoryFreeze, layer) > .5f;
        // The three Hold switches pin one attribute of every event, so a generation can keep the rhythm it
        // found while the pitches go on moving (or the reverse). They are bits of one mask, not a mode.
        c.texture = route(percent(falseMemoryTexture, layer), m, rack::falseMemoryTextureTarget, 0, 1);
        c.tone = route(percent(falseMemoryTone, layer), m, rack::falseMemoryToneTarget, 0, 1);
        c.reverseUse = route(percent(falseMemoryReverse, layer), m, rack::falseMemoryReverseTarget, 0, 1);
        c.space = route(percent(falseMemorySpace, layer), m, rack::falseMemorySpaceTarget, 0, 1);
        c.pitchRange = juce::jlimit(0, rack::FalseMemory::rangeNames().size() - 1, option(falseMemoryRange, layer));
        c.intervalSet = juce::jlimit(0, rack::FalseMemory::intervalNames().size() - 1,
                                     option(falseMemoryInterval, layer));
        c.lockMask = (value(falseMemoryHoldTiming, layer) > .5f ? rack::memoryLockTiming : 0)
                   | (value(falseMemoryHoldPitch, layer) > .5f ? rack::memoryLockPitch : 0)
                   | (value(falseMemoryHoldBody, layer) > .5f ? rack::memoryLockBody : 0);
        return c;
    }

    rack::MoltingControls moltingControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::MoltingControls c;
        c.mutation = route(percent(moltingMutation, layer), m, rack::moltingMutationTarget, 0, 1);
        c.stages = route(percent(moltingStages, layer), m, rack::moltingStagesTarget, 0, 1);
        c.lifetime = route(percent(moltingLifetime, layer), m, rack::moltingLifetimeTarget, 0, 1);
        c.scatter = route(percent(moltingScatter, layer), m, rack::moltingScatterTarget, 0, 1);
        c.mix = route(percent(moltingMix, layer), m, rack::moltingMixTarget, 0, 1);
        c.capture = juce::jlimit(0, rack::Molting::captureNames().size() - 1, option(moltingCapture, layer));
        c.seed = juce::jlimit(1, 64, static_cast<int>(std::lround(value(moltingSeed, layer))));
        c.pitchRange = juce::jlimit(0, rack::Molting::rangeNames().size() - 1, option(moltingRange, layer));
        c.family = juce::jlimit(0, rack::Molting::familyNames().size() - 1, option(moltingFamily, layer));
        c.retrigger = juce::jlimit(0, rack::Molting::retriggerNames().size() - 1, option(moltingRetrigger, layer));
        c.protect = route(percent(moltingProtect, layer), m, rack::moltingProtectTarget, 0, 1);
        c.lock = value(moltingLock, layer) > .5f;
        c.freeze = value(moltingFreeze, layer) > .5f;
        return c;
    }

    rack::FeralControls feralControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::FeralControls c;
        c.obedience = route(percent(feralObedience, layer), m, rack::feralObedienceTarget, 0, 1);
        c.tension = route(percent(feralTension, layer), m, rack::feralTensionTarget, 0, 1);
        c.fracture = route(percent(feralFracture, layer), m, rack::feralFractureTarget, 0, 1);
        c.body = route(percent(feralBody, layer), m, rack::feralBodyTarget, 0, 1);
        c.mix = route(percent(feralMix, layer), m, rack::feralMixTarget, 0, 1);
        c.root = juce::jlimit(0, rack::Feral::rootNames().size() - 1, option(feralRoot, layer));
        c.family = juce::jlimit(0, rack::Feral::familyNames().size() - 1, option(feralFamily, layer));
        c.inputTrim = route(percent(feralInTrim, layer), m, rack::feralInTrimTarget, 0, 1);
        c.outputTrim = route(percent(feralOutTrim, layer), m, rack::feralOutTrimTarget, 0, 1);
        c.sensitivity = route(percent(feralSense, layer), m, rack::feralSenseTarget, 0, 1);
        c.protect = value(feralProtect, layer) > .5f;
        return c;
    }

    rack::SwayControls swayControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::SwayControls c;
        c.pan = route(percent(swayPan, layer), m, rack::swayPanTarget, -1, 1);
        c.width = route(percent(swayWidth, layer), m, rack::swayWidthTarget, 0, 1);
        c.anchorHz = route(value(swayAnchor, layer), m, rack::swayAnchorTarget, 20, 500);
        c.mix = route(percent(swayMix, layer), m, rack::swayMixTarget, 0, 1);
        return c;
    }

    rack::AzimuthControls azimuthControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::AzimuthControls c;
        // +-100 is the whole turn -- 45 degrees of it, at which point a centred sound has arrived fully on one
        // side and there is nowhere further for it to go.
        c.rotation = route(percent(azimuthRotation, layer), m, rack::azimuthRotationTarget, -1, 1);
        c.width = route(percent(azimuthWidth, layer), m, rack::azimuthWidthTarget, -1, 2);
        c.asymmetry = route(percent(azimuthAsymmetry, layer), m, rack::azimuthAsymmetryTarget, -1, 1);
        c.shuffle = route(percent(azimuthShuffle, layer), m, rack::azimuthShuffleTarget, 0, 1);
        c.shuffleHz = route(value(azimuthShuffleHz, layer), m, rack::azimuthShuffleHzTarget, 100, 2000);
        c.mix = route(percent(azimuthMix, layer), m, rack::azimuthMixTarget, 0, 1);
        return c;
    }

    rack::AlloyControls alloyControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::AlloyControls c;
        c.reaction = route(percent(alloyReaction, layer), m, rack::alloyReactionTarget, 0, 1);
        c.connections = route(percent(alloyConnections, layer), m, rack::alloyConnectionsTarget, 0, 1);
        c.purity = route(percent(alloyPurity, layer), m, rack::alloyPurityTarget, 0, 1);
        c.weight = route(percent(alloyWeight, layer), m, rack::alloyWeightTarget, 0, 1);
        c.mix = route(percent(alloyMix, layer), m, rack::alloyMixTarget, 0, 1);
        c.asymmetry = route(percent(alloyAsymmetry, layer), m, rack::alloyAsymmetryTarget, 0, 1);
        c.inputTrim = route(percent(alloyInTrim, layer), m, rack::alloyInTrimTarget, 0, 1);
        c.outputTrim = route(percent(alloyOutTrim, layer), m, rack::alloyOutTrimTarget, 0, 1);
        c.protectLow = value(alloyProtect, layer) > .5f;
        return c;
    }

    rack::RiptideControls riptideControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::RiptideControls c;
        c.spread = route(percent(riptideSpread, layer), m, rack::riptideSpreadTarget, 0, 1);
        c.tilt = route(value(riptideTilt, layer) * .01f, m, rack::riptideTiltTarget, -1, 1);
        c.reverse = route(percent(riptideReverse, layer), m, rack::riptideReverseTarget, 0, 1);
        c.spanMs = route(value(riptideSpan, layer), m, rack::riptideSpanTarget, 20, 120);
        c.catchMode = juce::jlimit(0, rack::Riptide::catchNames().size() - 1, option(riptideCatch, layer));
        c.grip = route(percent(riptideGrip, layer), m, rack::riptideGripTarget, 0, 1);
        c.mix = route(percent(riptideMix, layer), m, rack::riptideMixTarget, 0, 1);
        return c;
    }

    rack::SonicCellControls cellControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::SonicCellControls c;
        c.mode = juce::jlimit(0, rack::SonicCell::modeNames().size() - 1, option(cellMode, layer));
        c.mutation = route(percent(cellMutation, layer), m, rack::cellMutationTarget, 0, 1);
        c.transport = route(percent(cellTransport, layer), m, rack::cellTransportTarget, 0, 1);
        c.distance = route(percent(cellDistance, layer), m, rack::cellDistanceTarget, 0, 1);
        c.motion = route(percent(cellMotion, layer), m, rack::cellMotionTarget, 0, 1);
        c.evolve = route(percent(cellEvolve, layer), m, rack::cellEvolveTarget, 0, 1);
        c.punch = route(percent(cellPunch, layer), m, rack::cellPunchTarget, 0, 1);
        c.bassProtect = value(cellBass, layer) > .5f;
        c.bassHz = route(value(cellBassFreq, layer), m, rack::cellBassFreqTarget, 50, 250);
        c.memory = juce::jlimit(4, rack::cellCapacity, static_cast<int>(std::lround(value(cellMemory, layer))));
        c.freeze = value(cellFreeze, layer) > .5f;
        c.seed = static_cast<int>(std::lround(value(cellSeed, layer)));
        c.mix = route(percent(cellMix, layer), m, rack::cellMixTarget, 0, 1);
        return c;
    }

    rack::PigmentControls pigmentControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::PigmentControls c;
        c.depth = route(percent(pigmentDepth, layer), m, rack::pigmentDepthTarget, 0, 1);
        c.scanAmount = route(percent(pigmentScan, layer), m, rack::pigmentScanTarget, 0, 1);
        c.focus = route(percent(pigmentFocus, layer), m, rack::pigmentFocusTarget, 0, 1);
        c.division = juce::jlimit(0, 25, option(pigmentRate, layer));
        c.resonance = route(percent(pigmentResonance, layer), m, rack::pigmentResonanceTarget, 0, 1);
        c.drive = route(percent(pigmentDrive, layer), m, rack::pigmentDriveTarget, 0, 1);
        c.tilt = route(value(pigmentTilt, layer) * .01f, m, rack::pigmentTiltTarget, -1, 1);
        c.mix = route(percent(pigmentMix, layer), m, rack::pigmentMixTarget, 0, 1);
        c.engine = juce::jlimit(0, 1, option(pigmentEngine, layer));
        c.excite = route(percent(pigmentExcite, layer), m, rack::pigmentExciteTarget, 0, 1);
        c.texture = route(percent(pigmentTexture, layer), m, rack::pigmentTextureTarget, 0, 1);
        c.track = route(percent(pigmentTrack, layer), m, rack::pigmentTrackTarget, 0, 1);
        return c;
    }

    rack::SlurryControls slurryControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::SlurryControls c;
        c.type = juce::jlimit(0, 4, option(slurryType, layer));
        c.cutoffHz = route(value(slurryCutoff, layer), m, rack::slurryCutoffTarget, 20, 20000);
        c.resonance = route(percent(slurryResonance, layer), m, rack::slurryResonanceTarget, 0, 1);
        c.drive = route(percent(slurryDrive, layer), m, rack::slurryDriveTarget, 0, 1);
        c.mix = route(percent(slurryMix, layer), m, rack::slurryMixTarget, 0, 1);
        return c;
    }

    rack::DestructorControls destructorControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::DestructorControls c;
        c.mode = juce::jlimit(0, 4, option(distortionMode, layer));
        c.drive = route(percent(distortionDrive, layer), m, rack::destructorDriveTarget, 0, 1);
        c.tone = route(percent(distortionTone, layer), m, rack::destructorToneTarget, 0, 1);
        c.levelDb = route(value(distortionLevel, layer), m, rack::distortionLevelTarget, -24, 12);
        c.mix = route(percent(distortionMix, layer), m, rack::destructorMixTarget, 0, 1);
        c.bias = route(percent(distortionBias, layer), m, rack::distortionBiasTarget, -1, 1);
        c.tightHz = route(value(distortionTight, layer), m, rack::distortionTightTarget, 20, 500);
        c.gateDb = route(value(distortionGate, layer), m, rack::distortionGateTarget, -80, -20);
        return c;
    }

    rack::PitchControls pitchControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::PitchControls c;
        c.semitones = pitchRoute(value(pitchSemitones, layer), m, rack::pitchSemitonesTarget);
        c.fine = route(value(pitchFine, layer), m, rack::pitchFineTarget, -100, 100);
        c.formant = pitchRoute(value(pitchFormant, layer), m, rack::pitchFormantTarget);
        c.formantMode = juce::jlimit(0, 1, option(pitchFormantMode, layer));
        c.glideMs = route(value(pitchGlide, layer), m, rack::pitchGlideTarget, 0, 2000);
        c.mix = route(percent(pitchMix, layer), m, rack::pitchMixTarget, 0, 1);
        return c;
    }

    rack::VocoderControls vocoderControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::VocoderControls c;
        // As with Windharp's body: bounded by the list, so a voice added to it is reachable the same day. Left
        // at 4, it made Glass, Reed, Sub and Metal all come out as Organ.
        c.carrier = juce::jlimit(0, rack::VocoderBank::carrierNames().size() - 1, option(vocoderCarrier, layer));
        c.chord = juce::jlimit(0, 11, option(vocoderChord, layer));
        c.key = juce::jlimit(0, 11, option(vocoderKey, layer));
        c.octave = juce::jlimit(0, 4, option(vocoderOctave, layer)) - 2;
        c.bands = juce::jlimit(0, 2, option(vocoderBands, layer));
        c.formant = pitchRoute(value(vocoderFormant, layer), m, rack::vocoderFormantTarget);
        c.responseMs = route(value(vocoderResponse, layer), m, rack::vocoderResponseTarget, 2, 200);
        c.sibilance = route(percent(vocoderSibilance, layer), m, rack::vocoderSibilanceTarget, 0, 1);
        c.mix = route(percent(vocoderMix, layer), m, rack::vocoderMixTarget, 0, 1);
        return c;
    }

    void timerCallback() override
    {
        for (int layer = 0; layer < rack::cartridgeCopies; ++layer)
            banks[layer].convolutionEffect.refreshImpulse(convolutionControls({}, layer));
    }

    rack::SpectralControls spectralControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::SpectralControls c;
        c.mode = juce::jlimit(0, 9, option(spectralMode, layer));
        c.amount = route(percent(spectralAmount, layer), m, rack::spectralAmountTarget, 0, 1);
        c.size = juce::jlimit(0, 2, option(spectralSize, layer));
        c.tone = route(percent(spectralTone, layer), m, rack::spectralToneTarget, 0, 1);
        c.mix = route(percent(spectralMix, layer), m, rack::spectralMixTarget, 0, 1);
        c.division = juce::jlimit(0, 25, option(spectralRate, layer));
    c.smearTilt = route(value(spectralSmearTilt, layer) * .01f, m, rack::spectralSmearTiltTarget, -1, 1);
    c.smearBlur = route(percent(spectralSmearBlur, layer), m, rack::spectralSmearBlurTarget, 0, 1);
    c.smearShimmer = route(percent(spectralSmearShimmer, layer), m, rack::spectralSmearShimmerTarget, 0, 1);
        c.bandLow = route(value(spectralLow, layer), m, rack::spectralLowTarget, 20, 2000);
        c.bandHigh = route(value(spectralHigh, layer), m, rack::spectralHighTarget, 500, 20000);
        return c;
    }

    rack::StretchControls stretchControls(const rack::ModOffsets& m, int layer = 0) const
    {
        return { route(value(stretchRatio, layer), m, rack::stretchRatioTarget, 1, 20),
                 route(percent(stretchStart, layer), m, rack::stretchStartTarget, 0, 1),
                 route(percent(stretchLand, layer), m, rack::stretchLandTarget, 0, 1), route(value(stretchCycle, layer), m, rack::stretchCycleTarget, 20, 4000),
                 route(percent(stretchOverlap, layer), m, rack::stretchOverlapTarget, 0, .5f), route(percent(stretchMix, layer), m, rack::stretchMixTarget, 0, 1),
                 juce::jlimit(0, 4, option(stretchLength, layer)), juce::jlimit(0, 4, option(stretchShape, layer)),
                 juce::jlimit(0, 3, option(stretchEngine, layer)) };
    }

    rack::WhiplashControls whiplashControls(const rack::ModOffsets& m, int layer = 0) const
    {
        rack::WhiplashControls c;
        c.rate = route(value(whiplashRate, layer), m, rack::whiplashRateTarget, 1, 8);
        c.reach = route(percent(whiplashReach, layer), m, rack::whiplashReachTarget, 0, 1);
        c.cycle = route(value(whiplashCycle, layer), m, rack::whiplashCycleTarget, 20, 4000);
        c.overlap = route(percent(whiplashOverlap, layer), m, rack::whiplashOverlapTarget, 0, .5f);
        c.mix = route(percent(whiplashMix, layer), m, rack::whiplashMixTarget, 0, 1);
        c.length = juce::jlimit(0, 4, option(whiplashLength, layer));
        c.shape = juce::jlimit(0, 4, option(whiplashShape, layer));
        c.engine = juce::jlimit(0, 2, option(whiplashEngine, layer));
        c.mode = juce::jlimit(0, 2, option(whiplashMode, layer));
        c.start = route(percent(whiplashStart, layer), m, rack::whiplashStartTarget, 0, 1);
        c.land = route(percent(whiplashLand, layer), m, rack::whiplashLandTarget, 0, 1);
        return c;
    }

    LicenseManager licence;
    juce::AudioProcessorValueTreeState state;
    juce::ValueTree defaultState;
    std::atomic<int> machinesQuiet { 0 };
    std::array<juce::SmoothedValue<float>, rack::busCount> busReturn, busPan;
    // The main path's own, which the patch bay now offers beside the two buses'.
    juce::SmoothedValue<float> mainReturnLevel, mainPanPlace;
    // The SHAPE curve: edited on the message thread (and by state loading), published to the audio thread baked.
    std::array<rack::ShapeTableExchange, 2> shapeExchange;
    std::array<rack::ShapeCurve, 2> shapeModel;
    juce::CriticalSection shapeLock;
    // One photograph for the whole plug-in, shared by every copy of the Pigment card.
    rack::PigmentDnaExchange pigmentExchange;
    rack::PigmentDna pigmentModel = rack::PigmentDna::neutral();
    juce::CriticalSection pigmentLock;
    std::array<std::atomic<bool>, rack::cartridgeCopies> pendingMachine {};
    std::atomic<unsigned> orderEdit { 0 };
    std::atomic<uint64_t> rackGeneration { 0 };
    std::atomic<rack::PresetIdentity> currentPreset { rack::PresetIdentity{} };
    std::atomic<float> savedEditorScale { 1.f };
    std::atomic<float> displayTempo { 120.0f };
    std::array<std::atomic<float>, 2> outputPeaks {};
    rack::ModulationParameters modulationParameters;
    rack::Modulation modulation;
    rack::GlobalEffects globals;
    juce::AudioBuffer<float> wetBuffer, dryBuffer;
    std::array<std::vector<float>, 2> dryRing;
    int64_t dryPosition = 0, dryMask = 0;
    int dryFrom = 0, dryTo = 0;
    float dryBlend = 1.0f, dryStep = .01f;
    // The pad that keeps the plugin exactly as late as the host already believes it is. See `reportedLatency`.
    std::array<std::vector<float>, 2> padRing;
    int64_t padPosition = 0, padMask = 0;
    int padFrom = 0, padTo = 0;
    float padBlend = 1.0f;
    // What the host has been told the plugin is late by, and the most the chain can ever be late by.
    //
    // Switching a Spectral, Convolution, Shifty, SONIC CELL or Moodring card into the chain changes what the
    // chain is really late by. Handing the host a new figure makes it rebuild its delay compensation, and a
    // host asked to do that while the transport is rolling does not do it quietly: Logic stops and restarts
    // playback, which from the user's chair is the song jumping back to where it started, and others mute the
    // track for a bar or two while they re-align. So the figure the host holds only moves while the transport
    // is still. While it is rolling the output is padded to that figure instead, and the card is heard at once.
    int reportedLatency = 0, maximumLatency = 0;
    std::vector<float> blendBuffer;
    std::array<std::array<const std::atomic<float>*, parameterCount>, rack::cartridgeCopies> values {};
    std::array<EffectBank, rack::cartridgeCopies> banks;
    RackLayout layout;
    juce::SmoothedValue<float> mix, orderFade, bypass;
    // Instances whose cartridge is being pulled out of the rack, one bit each.
    InstanceMask leavingCartridges;

    // Starts `entry` towards `target` from wherever it is now, taking `seconds` for the whole way.
    void rampEntry(juce::SmoothedValue<float>& entry, float target, double seconds)
    {
        const auto from = entry.getCurrentValue();
        entry.reset(getSampleRate(), seconds);
        entry.setCurrentAndTargetValue(from);
        entry.setTargetValue(target);
    }
    rack::TapeTransport transport;
    rack::GenerationLoss generationLoss;
    std::atomic<bool> scrubbing { false };
    std::atomic<float> scrubSpeed { 0.0f };
    int heldNotes = 0;
    ProcessingOrder activeOrder {};
};
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new RackProcessor();
}
