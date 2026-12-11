#pragma once

#include "Dsp/Modulation.h"

#include <array>

namespace rack
{
// Parameter ids of the knobs each modulation target drives, in the order of rack::ModTarget.
inline constexpr std::array<const char*, modTargetCount> modulationKnobs {
    "", "tape_depth", "tape_wow_rate", "tremolo_depth", "tremolo_rate", "saturation_drive", "saturation_mix",
    "resampler_drive", "resampler_rate", "chorus_depth", "chorus_saturation", "chorus_mix", "delay_feedback",
    "delay_saturation", "delay_mix", "reverse_forward", "reverse_pitch", "reverse_mix", "reverb_decay",
    "reverb_mix", "stretch_ratio", "stretch_cycle", "stretch_mix", "vhs_wear", "vhs_tracking", "vhs_wobble",
    "vhs_mix", "tape_flutter_rate", "tape_flutter_amount", "tremolo_shape", "saturation_frequency",
    "saturation_tone", "resampler_jitter", "chorus_rate", "chorus_width", "delay_analog", "reverse_highpass",
    "reverb_size", "reverb_pre_delay", "grain_size", "grain_density", "grain_pitch", "grain_mix",
    "grain_position", "grain_feedback", "grain_window", "grain_pitch_random", "grain_size_random",
    "grain_density_random", "grain_width", "grain_offset", "grain_voices", "grain_stretch_speed",
    "grain_tone_lowpass", "grain_tone_highpass", "spectral_amount", "spectral_tone", "spectral_mix",
    "convolution_width", "convolution_mix", "resonator_decay", "resonator_tone", "resonator_mix", "vocoder_formant",
    "vocoder_mix", "convolution_dry", "pitch_semitones", "pitch_formant", "pitch_mix",
    "distortion_drive", "distortion_tone", "distortion_mix",
    "tonewheel_low_gain", "tonewheel_mid1_gain", "tonewheel_mid2_gain", "tonewheel_high_gain",
    "tonewheel_mid1_freq", "tonewheel_mid2_freq", "slurry_cutoff", "slurry_resonance", "slurry_drive",
    "delay_feedback_right", "tape_aged_color", "tape_noise_gain", "tape_dropout_rate", "tape_dropout_depth",
    "chorus_analog", "delay_warp", "delay_time", "delay_time_right", "delay_highpass", "delay_lowpass",
    "delay_mod_rate", "delay_mod_depth", "reverse_lowpass", "reverb_early_late", "reverb_highpass",
    "reverb_lowpass", "reverb_mod_rate", "reverb_mod_depth", "reverb_saturation", "stretch_start", "stretch_land",
    "stretch_overlap", "grain_highpass", "grain_lowpass", "resampler_bits", "resampler_starve", "resampler_skew",
    "resampler_stutter", "resonator_spread", "resonator_width", "vocoder_response", "vocoder_sibilance",
    "pitch_fine", "pitch_glide", "distortion_level", "distortion_bias", "distortion_tight", "distortion_gate",
    "tonewheel_low_freq", "tonewheel_mid1_q", "tonewheel_mid2_q", "tonewheel_high_freq", "tonewheel_output",
    "slurry_mix", "resonator_gain",
    "spectral_smear_tilt", "spectral_smear_blur", "spectral_smear_shimmer",
    "compressor_threshold", "compressor_ratio", "compressor_attack", "compressor_release", "compressor_makeup",
    "compressor_lean", "compressor_bloom", "compressor_split", "compressor_crossover", "compressor_ghost",
    "compressor_drive", "compressor_mix",
    "pigment_depth", "pigment_scan", "pigment_focus", "pigment_tilt", "pigment_drive", "pigment_mix",
    "cell_mutation", "cell_distance", "cell_motion", "cell_evolve", "cell_punch", "cell_mix",
    "riptide_spread", "riptide_tilt", "riptide_reverse", "riptide_span", "riptide_grip", "riptide_mix",
    // The two dots on every card, in Module order, Dry then Wet (see rack::dryDotTarget).
    "tape_dry_dot", "tape_wet_dot", "tremolo_dry_dot", "tremolo_wet_dot", "saturation_dry_dot", "saturation_wet_dot",
    "resampler_dry_dot", "resampler_wet_dot", "chorus_dry_dot", "chorus_wet_dot", "delay_dry_dot", "delay_wet_dot",
    "reverse_dry_dot", "reverse_wet_dot", "reverb_dry_dot", "reverb_wet_dot", "stretch_dry_dot", "stretch_wet_dot",
    "vhs_dry_dot", "vhs_wet_dot", "grain_dry_dot", "grain_wet_dot", "spectral_dry_dot", "spectral_wet_dot",
    "convolution_dry_dot", "convolution_wet_dot", "resonator_dry_dot", "resonator_wet_dot", "vocoder_dry_dot", "vocoder_wet_dot",
    "pitch_dry_dot", "pitch_wet_dot", "distortion_dry_dot", "distortion_wet_dot", "tonewheel_dry_dot", "tonewheel_wet_dot",
    "slurry_dry_dot", "slurry_wet_dot", "compressor_dry_dot", "compressor_wet_dot", "pigment_dry_dot", "pigment_wet_dot",
    "cell_dry_dot", "cell_wet_dot", "riptide_dry_dot", "riptide_wet_dot",
    "pigment_excite", "pigment_texture",
    // SONIC CELL's transport amount, last in ModTarget and so last here.
    "cell_transport",
    // Pigment's Follow, last in ModTarget and so last here.
    "pigment_track",
    // Prism's working band, last in ModTarget and so last here.
    "spectral_low", "spectral_high",
    // Paradox and Moodring, last in ModTarget and so last here. Their dots come after their knobs, together,
    // because rack::dryDotTarget counts a late card's pair on from paradox_dry_dot.
    "paradox_recast", "paradox_fold", "paradox_pulse", "paradox_weave", "paradox_mix", "paradox_root",
    "paradox_tilt", "paradox_trim",
    "moodring_flip", "moodring_grip", "moodring_body", "moodring_sift", "moodring_mix",
    "paradox_dry_dot", "paradox_wet_dot", "moodring_dry_dot", "moodring_wet_dot",
    // TIME DEBT and RICOCHET. Their DOTS come first, because rack::dryDotTarget counts a late card's pair on
    // from paradox_dry_dot and the run has to stay contiguous in Module order; their knobs follow.
    "timedebt_dry_dot", "timedebt_wet_dot", "ricochet_dry_dot", "ricochet_wet_dot",
    "timedebt_borrow", "timedebt_pressure", "timedebt_repay", "timedebt_landing", "timedebt_texture",
    "timedebt_mix",
    "ricochet_population", "ricochet_speed", "ricochet_collision", "ricochet_instability", "ricochet_lifetime",
    "ricochet_mix",
    // FALSE MEMORY and MOLTING, in a third run of dot pairs (see rack::dottedInSecondRun). Dots first again,
    // then knobs, for the same reason: the knobs would otherwise sit where modules 27 and 28 look for dots.
    "falsememory_dry_dot", "falsememory_wet_dot", "molting_dry_dot", "molting_wet_dot",
    "falsememory_forget", "falsememory_rearrange", "falsememory_inherit", "falsememory_mix",
    "molting_mutation", "molting_stages", "molting_lifetime", "molting_scatter", "molting_mix",
    "falsememory_texture", "falsememory_tone", "falsememory_reverse",
    // FERAL and ALLOY, in a fourth run of dot pairs (see rack::dottedInThirdRun). Dots first, then knobs.
    "feral_dry_dot", "feral_wet_dot", "alloy_dry_dot", "alloy_wet_dot",
    "feral_obedience", "feral_tension", "feral_fracture", "feral_body", "feral_mix", "feral_sense",
    "alloy_reaction", "alloy_connections", "alloy_purity", "alloy_weight", "alloy_mix",
    "alloy_asymmetry",
    "falsememory_space",
    "convolution_size", "convolution_decay", "convolution_pre_delay", "convolution_low_cut",
    "convolution_high_cut",
    "compressor_knee",
    "pigment_resonance",
    "cell_bass_freq",
    "molting_protect",
    "feral_in_trim", "feral_out_trim",
    "alloy_in_trim", "alloy_out_trim",
    "sway_dry_dot", "sway_wet_dot",
    "sway_pan", "sway_width", "sway_anchor", "sway_mix",
    "azimuth_dry_dot", "azimuth_wet_dot",
    "azimuth_rotation", "azimuth_width", "azimuth_asymmetry", "azimuth_shuffle", "azimuth_shuffle_hz",
    "azimuth_mix",
    "ricochet_spread", "ricochet_density",
    "whiplash_dry_dot", "whiplash_wet_dot",
    "whiplash_rate", "whiplash_reach", "whiplash_cycle", "whiplash_overlap", "whiplash_mix",
    "whiplash_start", "whiplash_land" };


// modulationKnobs is sized by modTargetCount, so a target appended to ModTarget without a name appended here
// still compiles: a short initialiser list is legal and value-initialises the rest, leaving a null const char*
// behind the new target. That is a crash waiting on whoever next opens the modulation panel, and nothing says a
// word about it at build time. This makes it say one.
inline constexpr bool everyModTargetIsNamed()
{
    for (const auto* name : modulationKnobs)
        if (name == nullptr)
            return false;
    return true;
}
static_assert(everyModTargetIsNamed(),
              "A ModTarget was appended without its name in modulationKnobs. Append the parameter id as the last "
              "element, matching the new target's place at the end of the enum.");
}
