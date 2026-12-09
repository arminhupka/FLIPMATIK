#pragma once

#include "ImpulsePack.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace rack
{
struct PresetValue
{
    const char* id;
    float value, variation = 0;
    bool operator==(const PresetValue&) const = default;
};

struct Preset
{
    const char* name;
    int tag;
    std::vector<PresetValue> values;
};

inline constexpr std::array tagNames { "Any", "Texture", "Motion", "Echo", "Space" };
inline constexpr int generatedOriginBase = 100;

struct PresetIdentity
{
    int origin = -1;
    int variation = -1;
    bool operator==(const PresetIdentity&) const = default;
};

struct GeneratedPreset
{
    std::vector<PresetValue> values;
    int variation = -1;
    bool operator==(const GeneratedPreset&) const = default;
};

inline const std::array<Preset, 9>& presets()
{
    static const std::array<Preset, 9> library {{
        { "Initialize", 0, {{ "tape_active", 0 }} },
        { "Line Print", 1, {{ "tape_depth", 20, 8 }, { "tape_aged_color", 23, 8 }, { "tape_drift", 17, 6 },
            { "saturation_active", 1 }, { "saturation_mode", 0 }, { "saturation_drive", 4.7f, 2 },
            { "saturation_mix", 34, 7 }, { "output_gain", -2 }} },
        { "Low-Band Copy", 1, {{ "tape_depth", 15, 6 }, { "resampler_active", 1 }, { "resampler_rate", 11800, 2400 },
            { "resampler_slot", 0 }, { "resampler_jitter", 5, 3 }, { "resampler_drive", 1.7f, 1 },
            { "resampler_pre_filter", 1 }, { "resampler_bits", 24 },
            { "eq_high_gain", -2.6f, 1 }, { "global_mix", 65, 10 }} },
        { "Wide Reel", 2, {{ "tape_depth", 18, 6 }, { "tape_flutter_amount", 25, 8 }, { "chorus_active", 1 },
            { "chorus_depth", 34, 10 }, { "chorus_rate", .3f, .12f }, { "chorus_mix", 26, 8 },
            { "chorus_width", 54, 9 }, { "global_width", 109, 10 }} },
        { "Pulse Send", 2, {{ "tape_active", 0 }, { "tremolo_active", 1 }, { "tremolo_note", 4 },
            { "tremolo_depth", 57, 12 }, { "tremolo_stereo", 1 }, { "tremolo_shape", 39, 9 },
            { "chorus_active", 1 }, { "chorus_mix", 16, 6 }, { "global_mix", 74, 10 }} },
        { "Tape Repeat", 3, {{ "tape_depth", 17, 7 }, { "delay_active", 1 }, { "delay_type", 1 },
            { "delay_feedback", 37, 8 }, { "delay_lowpass", 3900, 1100 }, { "delay_highpass", 140, 60 },
            { "delay_mix", 26, 7 }, { "delay_drift", 16, 7 }} },
        { "Reverse Splice", 3, {{ "tape_active", 0 }, { "reverse_active", 1 }, { "reverse_note", 4 },
            { "reverse_forward", 23, 8 }, { "reverse_mix", 39, 9 }, { "delay_active", 1 },
            { "delay_note", 3 }, { "delay_feedback", 26, 8 }, { "delay_mix", 16, 6 }, { "reverse_slot", 3 }} },
        { "Room Return", 4, {{ "tape_active", 0 }, { "reverb_active", 1 }, { "reverb_type", 0 },
            { "reverb_decay", .86f, .3f }, { "reverb_size", 34, 8 }, { "reverb_mix", 23, 6 },
            { "reverb_highpass", 135, 40 }, { "reverb_lowpass", 6400, 1000 }} },
        { "Hall Return", 4, {{ "tape_depth", 16, 6 }, { "chorus_active", 1 }, { "chorus_mix", 17, 6 },
            { "reverb_active", 1 }, { "reverb_type", 2 }, { "reverb_decay", 4.8f, 1.1f },
            { "reverb_pre_delay", 31, 9 }, { "reverb_mix", 30, 7 }, { "reverb_lowpass", 5300, 1000 }} }
    }};
    return library;
}

// The cartridge a preset value belongs to ("delay" for "delay_mix"), or empty for rack-wide values
// (global mix, width, output, the master EQ).
struct CartridgeIds
{
    const char* name;
    const char* active;
};

inline constexpr std::array<CartridgeIds, 31> cartridgeIds {{
    { "tape", "tape_active" }, { "tremolo", "tremolo_active" }, { "saturation", "saturation_active" },
    { "resampler", "resampler_active" }, { "chorus", "chorus_active" }, { "delay", "delay_active" },
    { "reverse", "reverse_active" }, { "reverb", "reverb_active" }, { "stretch", "stretch_active" },
    { "vhs", "vhs_active" }, { "grain", "grain_active" }, { "spectral", "spectral_active" },
    { "convolution", "convolution_active" }, { "resonator", "resonator_active" }, { "vocoder", "vocoder_active" },
    { "pitch", "pitch_active" }, { "distortion", "distortion_active" },
    { "tonewheel", "tonewheel_active" }, { "slurry", "slurry_active" },
    { "compressor", "compressor_active" }, { "pigment", "pigment_active" },
    { "cell", "cell_active" }, { "riptide", "riptide_active" },
    { "paradox", "paradox_active" }, { "moodring", "moodring_active" },
    { "timedebt", "timedebt_active" }, { "ricochet", "ricochet_active" },
    { "falsememory", "falsememory_active" }, { "molting", "molting_active" },
    { "feral", "feral_active" }, { "alloy", "alloy_active" } }};

inline std::string cartridgeOf(const char* id)
{
    const std::string name(id);
    for (const auto& cartridge : cartridgeIds)
        if (name.rfind(std::string(cartridge.name) + "_", 0) == 0)
            return cartridge.name;
    return {};
}

inline const char* activeIdOf(const std::string& cartridge)
{
    for (const auto& ids : cartridgeIds)
        if (cartridge == ids.name)
            return ids.active;
    return nullptr;
}

// A generated rack's name: two words picked from the variation number, so the same variation always reads the same.
inline std::string generatedName(int variation)
{
    static constexpr std::array adjectives { "Amber", "Velvet", "Dusty", "Hollow", "Faded", "Molten", "Silver",
        "Warm", "Broken", "Drifting", "Lazy", "Copper", "Midnight", "Pale", "Wobbly", "Smoky", "Rusty", "Golden",
        "Soft", "Grainy", "Distant", "Sunlit", "Murky", "Glass", "Cobalt", "Ghost", "Worn", "Crooked", "Sleepy",
        "Bent", "Paper", "Neon" };
    static constexpr std::array nouns { "Reel", "Loop", "Echo", "Splice", "Drift", "Signal", "Bloom", "Haze",
        "Dub", "Ribbon", "Spool", "Memory", "Room", "Tide", "Pulse", "Fade", "Wash", "Dream", "Garden", "Engine",
        "Hum", "Shimmer", "Capstan", "Hiss", "Halo", "Mirror", "Postcard", "Lantern", "Static", "Motel", "Orbit",
        "Choir" };
    std::mt19937 random(static_cast<uint32_t>(variation));
    const auto* adjective = adjectives[random() % adjectives.size()];
    const auto* noun = nouns[random() % nouns.size()];
    return std::string(adjective) + " " + noun;
}

// Where a named impulse sits in the Convolution card's IR list.
inline float impulseIndex(const char* name)
{
    return static_cast<float>(juce::jmax(0, impulses::names().indexOf(name)));
}

// Settings for the cartridges no factory preset uses, so Generate can reach every effect in the rack. They are not
// listed in the preset menu.
inline const std::array<Preset, 59>& generatorExtras()
{
    static const std::array<Preset, 59> extras {{
        { "Stretch Swell", 2, {{ "stretch_active", 1 }, { "stretch_engine", 0 }, { "stretch_length", 2 },
            { "stretch_shape", 3 }, { "stretch_ratio", 3, 1 }, { "stretch_start", 0 }, { "stretch_land", 70, 15 },
            { "stretch_mix", 55, 10 }} },
        { "Worn Tape Deck", 1, {{ "vhs_active", 1 }, { "vhs_speed", 1 }, { "vhs_wear", 40, 12 },
            { "vhs_tracking", 25, 10 }, { "vhs_wobble", 35, 10 }, { "vhs_mix", 70, 10 }} },
        { "Grain Cloud", 4, {{ "grain_active", 1 }, { "grain_size", 140, 40 }, { "grain_density", 14, 5 },
            { "grain_position", 120, 60 }, { "grain_pitch", 0 }, { "grain_voices", 8 }, { "grain_width", 70, 10 },
            { "grain_feedback", 20, 8 }, { "grain_mix", 40, 10 }} },
        { "Spectral Freeze Pad", 4, {{ "spectral_active", 1 }, { "spectral_mode", 0 }, { "spectral_amount", 70, 10 },
            { "spectral_size", 2 }, { "spectral_rate", 19 }, { "spectral_tone", 50, 10 }, { "spectral_mix", 70, 10 }} },
        { "Spectral Glass Smear", 1, {{ "spectral_active", 1 }, { "spectral_mode", 1 }, { "spectral_amount", 85, 8 },
            { "spectral_size", 1 }, { "spectral_tone", 65, 10 }, { "spectral_mix", 60, 10 }} },
        { "Spectral Drift Dream", 2, {{ "spectral_active", 1 }, { "spectral_mode", 2 }, { "spectral_amount", 80, 8 },
            { "spectral_size", 2 }, { "spectral_tone", 50, 10 }, { "spectral_mix", 80, 10 }} },
        { "Convolution Hall", 2, {{ "convolution_active", 1 }, { "convolution_ir", impulseIndex("Hall Grand") }, { "convolution_size", 100, 15 },
            { "convolution_decay", 85, 10 }, { "convolution_pre_delay", 20, 10 }, { "convolution_low_cut", 120, 40 },
            { "convolution_mix", 35, 10 }, { "convolution_dry", 65 }} },
        { "Convolution Plate", 1, {{ "convolution_active", 1 }, { "convolution_ir", impulseIndex("Plate Classic") }, { "convolution_size", 90, 10 },
            { "convolution_decay", 70, 15 }, { "convolution_high_cut", 9000, 2000 }, { "convolution_mix", 30, 8 }, { "convolution_dry", 70 }} },
        { "Resonator Strings", 4, {{ "resonator_active", 1 }, { "resonator_chord", 0 }, { "resonator_body", 0 },
            { "resonator_decay", 1.6f, .5f }, { "resonator_tone", 50, 12 }, { "resonator_width", 70, 15 },
            { "resonator_mix", 45, 10 }} },
        { "Vocoder Choir", 4, {{ "vocoder_active", 1 }, { "vocoder_carrier", 0 }, { "vocoder_chord", 1 },
            { "vocoder_formant", 0, 3 }, { "vocoder_response", 25, 10 }, { "vocoder_mix", 75, 10 }} },
        { "Shifty Octave Down", 2, {{ "pitch_active", 1 }, { "pitch_semitones", -12 }, { "pitch_formant", 0 },
            { "pitch_formant_mode", 0 }, { "pitch_mix", 70, 10 }} },
        { "Shifty Chipmunk", 4, {{ "pitch_active", 1 }, { "pitch_semitones", 7 }, { "pitch_formant_mode", 1 },
            { "pitch_formant", 0 }, { "pitch_mix", 100 }} },
        { "Shifty Fifth Up Blend", 4, {{ "pitch_active", 1 }, { "pitch_semitones", 7 }, { "pitch_formant_mode", 0 },
            { "pitch_mix", 45, 10 }} },
        { "Destructor Wall", 2, {{ "distortion_active", 1 }, { "distortion_mode", 0 }, { "distortion_drive", 70, 10 },
            { "distortion_tone", 45, 8 }, { "distortion_tight", 110, 20 }, { "distortion_mix", 100 }} },
        { "Destructor Fuzz Face", 2, {{ "distortion_active", 1 }, { "distortion_mode", 2 }, { "distortion_drive", 65, 10 },
            { "distortion_tone", 55, 8 }, { "distortion_gate", -52, 5 }, { "distortion_mix", 85, 8 }} },
        { "Destructor Folded Bell", 2, {{ "distortion_active", 1 }, { "distortion_mode", 3 }, { "distortion_drive", 55, 12 },
            { "distortion_tone", 60, 10 }, { "distortion_mix", 60, 10 }} },
        { "Tonewheel Smile", 1, {{ "tonewheel_active", 1 }, { "tonewheel_low_gain", 5, 2 }, { "tonewheel_mid1_gain", -3, 2 },
            { "tonewheel_mid1_freq", 800, 200 }, { "tonewheel_high_gain", 5, 2 }, { "tonewheel_high_freq", 8000, 1500 }} },
        { "Slurry Squelch", 2, {{ "slurry_active", 1 }, { "slurry_type", 1 }, { "slurry_cutoff", 700, 250 },
            { "slurry_resonance", 70, 10 }, { "slurry_drive", 30, 10 }, { "slurry_mix", 100 }} },
        // Split keeps the low end out of the detector, so the kick stops ducking the mix, and Lean pulls the top
        // down only while it is actually squeezing.
        { "Clutch Split Glue", 1, {{ "compressor_active", 1 }, { "compressor_grip", 1 },
            { "compressor_threshold", -20, 4 }, { "compressor_ratio", 3, 1 }, { "compressor_attack", 25, 8 },
            { "compressor_release", 220, 60 }, { "compressor_split", 80, 15 }, { "compressor_crossover", 180, 50 },
            { "compressor_lean", -35, 15 }, { "compressor_makeup", 4, 2 }, { "compressor_mix", 100 }} },
        // The squeeze from one beat comes back on the next, and Bloom pushes the tail between them back up.
        { "Clutch Ghost Pump", 2, {{ "compressor_active", 1 }, { "compressor_grip", 3 },
            { "compressor_threshold", -24, 5 }, { "compressor_ratio", 7, 2 }, { "compressor_attack", 4, 2 },
            { "compressor_release", 180, 50 }, { "compressor_ghost", 70, 15 }, { "compressor_ghost_division", 12 },
            { "compressor_bloom", 55, 15 }, { "compressor_drive", 25, 10 }, { "compressor_mix", 90, 8 }} },
        // Pigment with no photograph on it is a twelve-band resonant filter with a scanning window, which is worth
        // generating on its own; a picture dropped on the card afterwards reshapes these same settings.
        { "Pigment Colour Scan", 2, {{ "pigment_active", 1 }, { "pigment_depth", 100 }, { "pigment_scan", 85, 10 },
            { "pigment_focus", 70, 12 }, { "pigment_rate", 18 }, { "pigment_resonance", 65, 12 },
            { "pigment_tilt", 0, 25 }, { "pigment_mix", 60, 12 }} },
        { "Pigment Prism Hold", 4, {{ "pigment_active", 1 }, { "pigment_depth", 90, 8 }, { "pigment_scan", 20, 10 },
            { "pigment_focus", 25, 10 }, { "pigment_rate", 21 }, { "pigment_resonance", 85, 8 },
            { "pigment_drive", 20, 10 }, { "pigment_mix", 45, 12 }} },
        // Two of the specification's own audition starting points, which is what they were written to be.
        { "Cell Soul Recast", 1, {{ "cell_active", 1 }, { "cell_mode", 1 }, { "cell_mutation", 45, 10 },
            { "cell_distance", 30, 12 }, { "cell_motion", 35, 12 }, { "cell_evolve", 10, 8 }, { "cell_punch", 80, 10 },
            { "cell_bass", 1 }, { "cell_mix", 100 }} },
        { "Cell Drill Phantom", 2, {{ "cell_active", 1 }, { "cell_mode", 2 }, { "cell_mutation", 80, 10 },
            { "cell_distance", 90, 8 }, { "cell_motion", 65, 12 }, { "cell_evolve", 40, 15 }, { "cell_punch", 55, 15 },
            { "cell_bass", 1 }, { "cell_mix", 85, 10 }} },
        { "Riptide Undertow", 2, {{ "riptide_active", 1 }, { "riptide_spread", 55, 15 }, { "riptide_tilt", -40, 20 },
            { "riptide_reverse", 0 }, { "riptide_span", 70, 20 }, { "riptide_catch", 0 }, { "riptide_grip", 30, 15 },
            { "riptide_mix", 70, 12 }} },
        { "Riptide Backwash", 4, {{ "riptide_active", 1 }, { "riptide_spread", 80, 10 }, { "riptide_tilt", 60, 20 },
            { "riptide_reverse", 45, 15 }, { "riptide_span", 100, 15 }, { "riptide_catch", 15 },
            { "riptide_grip", 70, 15 }, { "riptide_mix", 55, 12 }} },
        // Paradox. Hat Engine from the pitch document: a swung bar becomes the waveform of a bass at C2, with
        // Carry holding the envelope through the gaps so the spectral groove can articulate between the hits.
        { "Paradox Hat Engine", 1, {{ "paradox_active", 1 }, { "paradox_recast", 100 }, { "paradox_fold", 85, 10 },
            { "paradox_pulse", 60, 15 }, { "paradox_weave", 40, 15 }, { "paradox_pitch", 0 },
            { "paradox_root", 0 }, { "paradox_capture", 2 }, { "paradox_envelope", 1 },
            { "paradox_mix", 100 }} },
        // Inside Out: everything resynthesized, held, for resampling.
        { "Paradox Inside Out", 3, {{ "paradox_active", 1 }, { "paradox_recast", 100 }, { "paradox_fold", 100 },
            { "paradox_pulse", 90, 10 }, { "paradox_weave", 85, 10 }, { "paradox_pitch", 0 },
            { "paradox_root", -12 }, { "paradox_capture", 3 }, { "paradox_envelope", 1 },
            { "paradox_mix", 100 }} },
        // Moodring. The whole point of the card in one preset: a major loop comes back minor.
        { "Moodring Minor Key", 2, {{ "moodring_active", 1 }, { "moodring_flip", 100 }, { "moodring_mood", 0 },
            { "moodring_key", 0 }, { "moodring_grip", 50, 10 }, { "moodring_body", 100 },
            { "moodring_sift", 50 }, { "moodring_mix", 100 }} },
        // Only the moved notes, with the drums and the room left behind: the eerie pad inside a loop.
        { "Moodring Ghost Chord", 4, {{ "moodring_active", 1 }, { "moodring_flip", 100 }, { "moodring_mood", 6 },
            { "moodring_key", 0 }, { "moodring_grip", 35, 10 }, { "moodring_body", 25, 15 },
            { "moodring_sift", 100 }, { "moodring_mix", 100 }} },
        // TIME DEBT and RICOCHET. These nine are the audition starting points named in the two design briefs,
        // entered as written there. They are NOT tuned settings: nobody has listened to them yet, and the briefs
        // say so in as many words. They exist so there is something to audition from, and each one should be
        // revised or dropped once it has been heard on real material.
        //
        // Vowel Ransom: a stable vocal body stretched, pitch rising smoothly with the debt, poured back.
        { "Time Debt Vowel Ransom", 2, {{ "timedebt_active", 1 }, { "timedebt_borrow", 55, 10 },
            { "timedebt_pressure", 45, 10 }, { "timedebt_repay", 40, 10 }, { "timedebt_landing", 40 },
            { "timedebt_texture", 35, 10 }, { "timedebt_mode", 0 }, { "timedebt_capture", 2 },
            { "timedebt_recipe", 0 }, { "timedebt_policy", 0 }, { "timedebt_mix", 100 }} },
        // Rubber Deadline: a larger debt on a melodic sample, bending down as it builds, rushed back late.
        { "Time Debt Rubber Deadline", 2, {{ "timedebt_active", 1 }, { "timedebt_borrow", 85, 8 },
            { "timedebt_pressure", 70, 12 }, { "timedebt_repay", 75, 10 }, { "timedebt_landing", 20 },
            { "timedebt_texture", 45, 12 }, { "timedebt_mode", 0 }, { "timedebt_capture", 2 },
            { "timedebt_recipe", 1 }, { "timedebt_policy", 1 }, { "timedebt_mix", 100 }} },
        // Beat Collector: drums, with the attacks protected and the catch-up taken in steps between them.
        { "Time Debt Beat Collector", 2, {{ "timedebt_active", 1 }, { "timedebt_borrow", 45, 10 },
            { "timedebt_pressure", 25, 8 }, { "timedebt_repay", 85, 8 }, { "timedebt_landing", 45 },
            { "timedebt_texture", 15, 8 }, { "timedebt_mode", 0 }, { "timedebt_capture", 2 },
            { "timedebt_recipe", 0 }, { "timedebt_policy", 2 }, { "timedebt_mix", 100 }} },
        // Slow Panic: a mixed loop in Fluid mode, the whole gesture as hard as it goes, barely landing.
        { "Time Debt Slow Panic", 2, {{ "timedebt_active", 1 }, { "timedebt_borrow", 90, 8 },
            { "timedebt_pressure", 90, 8 }, { "timedebt_repay", 60, 12 }, { "timedebt_landing", 12 },
            { "timedebt_texture", 70, 12 }, { "timedebt_mode", 1 }, { "timedebt_capture", 2 },
            { "timedebt_recipe", 2 }, { "timedebt_policy", 1 }, { "timedebt_mix", 100 }} },
        // Held Breath: a sustained instrument over two bars, the debt growing gently and landing long.
        { "Time Debt Held Breath", 1, {{ "timedebt_active", 1 }, { "timedebt_borrow", 30, 8 },
            { "timedebt_pressure", 30, 8 }, { "timedebt_repay", 25, 10 }, { "timedebt_landing", 65 },
            { "timedebt_texture", 40, 10 }, { "timedebt_mode", 0 }, { "timedebt_capture", 3 },
            { "timedebt_recipe", 0 }, { "timedebt_policy", 0 }, { "timedebt_mix", 100 }} },
        // Glass Fight: plucks and percussion trading articulation hard, over short lives.
        { "Ricochet Glass Fight", 2, {{ "ricochet_active", 1 }, { "ricochet_population", 70, 10 },
            { "ricochet_speed", 65, 10 }, { "ricochet_collision", 85, 8 }, { "ricochet_instability", 40, 12 },
            { "ricochet_lifetime", 25, 10 }, { "ricochet_mode", 0 }, { "ricochet_interval", 3 },
            { "ricochet_mix", 100 }} },
        // Vocal Pinball: phrases launched on their own anchors, contours traded, some rebounds reversed.
        { "Ricochet Vocal Pinball", 2, {{ "ricochet_active", 1 }, { "ricochet_population", 50, 10 },
            { "ricochet_speed", 45, 10 }, { "ricochet_collision", 75, 10 }, { "ricochet_instability", 55, 12 },
            { "ricochet_lifetime", 60, 12 }, { "ricochet_mode", 0 }, { "ricochet_interval", 0 },
            { "ricochet_mix", 100 }} },
        // Broken Arpeggio: melodic plucks, moderate spread, the collisions allowed octaves and fifths.
        { "Ricochet Broken Arpeggio", 2, {{ "ricochet_active", 1 }, { "ricochet_population", 65, 10 },
            { "ricochet_speed", 55, 10 }, { "ricochet_collision", 60, 10 }, { "ricochet_instability", 30, 10 },
            { "ricochet_lifetime", 50, 12 }, { "ricochet_mode", 0 }, { "ricochet_interval", 2 },
            { "ricochet_mix", 100 }} },
        // Low Collision: bass, few voices, long lives, octaves only and a conservative exchange.
        { "Ricochet Low Collision", 1, {{ "ricochet_active", 1 }, { "ricochet_population", 35, 8 },
            { "ricochet_speed", 30, 8 }, { "ricochet_collision", 45, 10 }, { "ricochet_instability", 15, 8 },
            { "ricochet_lifetime", 70, 10 }, { "ricochet_mode", 0 }, { "ricochet_interval", 1 },
            { "ricochet_mix", 100 }} },
        // FALSE MEMORY and MOLTING. These ten are the audition directions tabled in the two briefs, entered as
        // written there. Like the nine above they are NOT tuned settings: nobody has heard them on real
        // material, and both briefs say in as many words that the names and behaviours are hypotheses. They
        // exist so there is somewhere to start listening from, and each should be revised or dropped after that.
        //
        // Half-Remembered Guitar: some attacks kept, bodies and contours exchanged, moderate displacement.
        { "False Memory Half-Remembered", 2, {{ "falsememory_active", 1 }, { "falsememory_forget", 30, 10 },
            { "falsememory_rearrange", 45, 12 }, { "falsememory_inherit", 65, 10 },
            { "falsememory_capture", 2 }, { "falsememory_mix", 100 }} },
        // Ghost Verse: bodies omitted, tails promoted, a few endings reversed.
        { "False Memory Ghost Verse", 4, {{ "falsememory_active", 1 }, { "falsememory_forget", 70, 10 },
            { "falsememory_rearrange", 35, 12 }, { "falsememory_inherit", 55, 12 },
            { "falsememory_capture", 3 }, { "falsememory_mix", 100 }} },
        // Wrong Take: the rhythmic anchors held while the events are fused from different behaviours.
        { "False Memory Wrong Take", 1, {{ "falsememory_active", 1 }, { "falsememory_forget", 25, 10 },
            { "falsememory_rearrange", 15, 8 }, { "falsememory_inherit", 85, 8 },
            { "falsememory_capture", 2 }, { "falsememory_hold_timing", 1 }, { "falsememory_mix", 100 }} },
        // Broken Recall: stronger rearrangement, less reuse, sparse foreground details.
        { "False Memory Broken Recall", 2, {{ "falsememory_active", 1 }, { "falsememory_forget", 60, 12 },
            { "falsememory_rearrange", 85, 10 }, { "falsememory_inherit", 40, 12 },
            { "falsememory_capture", 3 }, { "falsememory_mix", 100 }} },
        // Familiar Stranger: barely displaced, strongly attributed, the phrase skeleton still recognisable.
        { "False Memory Familiar Stranger", 1, {{ "falsememory_active", 1 }, { "falsememory_forget", 15, 8 },
            { "falsememory_rearrange", 10, 8 }, { "falsememory_inherit", 90, 8 },
            { "falsememory_capture", 2 }, { "falsememory_mix", 100 }} },
        // Skinwalker Keys: a recognisable attack opening into an expanded bend and rising fragments.
        { "Molting Skinwalker Keys", 2, {{ "molting_active", 1 }, { "molting_mutation", 60, 10 },
            { "molting_stages", 65, 12 }, { "molting_lifetime", 55, 12 }, { "molting_scatter", 55, 12 },
            { "molting_capture", 2 }, { "molting_range", 1 }, { "molting_family", 2 },
            { "molting_protect", 60, 10 }, { "molting_mix", 100 }} },
        // Breath to Wire: a short identity, a narrowed stretched body, a reversed release.
        { "Molting Breath to Wire", 4, {{ "molting_active", 1 }, { "molting_mutation", 75, 10 },
            { "molting_stages", 45, 12 }, { "molting_lifetime", 70, 10 }, { "molting_scatter", 30, 12 },
            { "molting_capture", 2 }, { "molting_range", 0 }, { "molting_family", 4 },
            { "molting_protect", 25, 10 }, { "molting_mix", 100 }} },
        // Metal Bloom: the original impact, a ringing body derived from it, and a sparse shed.
        { "Molting Metal Bloom", 2, {{ "molting_active", 1 }, { "molting_mutation", 55, 12 },
            { "molting_stages", 50, 12 }, { "molting_lifetime", 80, 10 }, { "molting_scatter", 20, 10 },
            { "molting_capture", 1 }, { "molting_range", 1 }, { "molting_family", 3 },
            { "molting_protect", 75, 10 }, { "molting_mix", 100 }} },
        // Broken Tendon: an attack, a descending stretched body, an accelerating flutter.
        { "Molting Broken Tendon", 2, {{ "molting_active", 1 }, { "molting_mutation", 80, 8 },
            { "molting_stages", 80, 10 }, { "molting_lifetime", 60, 12 }, { "molting_scatter", 75, 10 },
            { "molting_capture", 2 }, { "molting_range", 2 }, { "molting_family", 2 },
            { "molting_protect", 45, 12 }, { "molting_mix", 100 }} },
        // One-Shot Creature: a short impact, a long unfamiliar body, a finite fragment tail.
        { "Molting One-Shot Creature", 4, {{ "molting_active", 1 }, { "molting_mutation", 90, 8 },
            { "molting_stages", 70, 12 }, { "molting_lifetime", 85, 8 }, { "molting_scatter", 85, 8 },
            { "molting_capture", 1 }, { "molting_range", 2 }, { "molting_family", 1 },
            { "molting_protect", 20, 10 }, { "molting_retrigger", 2 }, { "molting_mix", 100 }} },
        // FERAL. Obedience decides whether the source is driving the network or the network is ringing on its
        // own, so each of these picks a different side of that argument.
        // Strained Wire: obedient and tense -- the source still leads, but every note arrives bent.
        { "Feral Strained Wire", 2, {{ "feral_active", 1 }, { "feral_obedience", 75, 10 },
            { "feral_tension", 70, 10 }, { "feral_fracture", 15, 10 }, { "feral_body", 35, 12 },
            { "feral_root", 5 }, { "feral_family", 1 }, { "feral_mix", 100 }} },
        // Feral Low: the network left to speak for itself, tuned low and heavy.
        { "Feral Low", 1, {{ "feral_active", 1 }, { "feral_obedience", 25, 10 },
            { "feral_tension", 45, 12 }, { "feral_fracture", 35, 12 }, { "feral_body", 80, 10 },
            { "feral_root", 1 }, { "feral_family", 0 }, { "feral_mix", 100 }} },
        // Bent Chrome: inharmonic and hollow, with the couplings ready to break under any real push.
        { "Feral Bent Chrome", 4, {{ "feral_active", 1 }, { "feral_obedience", 55, 12 },
            { "feral_tension", 60, 12 }, { "feral_fracture", 75, 10 }, { "feral_body", 40, 12 },
            { "feral_root", 6 }, { "feral_family", 3 }, { "feral_sense", 70, 10 }, { "feral_mix", 100 }} },
        // Pressure Voice: sensitive enough that the transients do the breaking, so the card answers playing.
        { "Feral Pressure Voice", 2, {{ "feral_active", 1 }, { "feral_obedience", 65, 10 },
            { "feral_tension", 35, 12 }, { "feral_fracture", 55, 12 }, { "feral_body", 60, 12 },
            { "feral_root", 3 }, { "feral_family", 2 }, { "feral_sense", 85, 8 }, { "feral_mix", 100 }} },
        // Feral Rest: barely driven, tuned high, so the card adds a thin unstable ring over the source.
        { "Feral Thin Ring", 1, {{ "feral_active", 1 }, { "feral_obedience", 40, 12 },
            { "feral_tension", 20, 10 }, { "feral_fracture", 10, 8 }, { "feral_body", 25, 10 },
            { "feral_root", 8 }, { "feral_family", 1 }, { "feral_mix", 85, 10 }} },
        // ALLOY. Connections picks which regions are allowed to interact, and that choice is most of the
        // card's character, so these spread across all three graphs.
        // Black Keys: adjacent pairs only -- the interaction sits close to the notes that made it.
        { "Alloy Black Keys", 2, {{ "alloy_active", 1 }, { "alloy_reaction", 55, 10 },
            { "alloy_connections", 0 }, { "alloy_purity", 60, 12 }, { "alloy_weight", 45, 12 },
            { "alloy_asymmetry", 25, 12 }, { "alloy_mix", 100 }} },
        // Broken Bell: opposed pairs, hard reaction -- low against high, which is where the metal comes from.
        { "Alloy Broken Bell", 1, {{ "alloy_active", 1 }, { "alloy_reaction", 85, 8 },
            { "alloy_connections", 50 }, { "alloy_purity", 80, 10 }, { "alloy_weight", 35, 12 },
            { "alloy_asymmetry", 55, 12 }, { "alloy_mix", 100 }} },
        // Throat Circuit: biased hard, so the difference tones come through and the result sits under the note.
        { "Alloy Throat Circuit", 4, {{ "alloy_active", 1 }, { "alloy_reaction", 70, 10 },
            { "alloy_connections", 100 }, { "alloy_purity", 70, 12 }, { "alloy_weight", 70, 10 },
            { "alloy_asymmetry", 95, 6 }, { "alloy_mix", 100 }} },
        // Chrome Dust: light reaction held mostly behind the original, for a sheen rather than a transformation.
        { "Alloy Chrome Dust", 2, {{ "alloy_active", 1 }, { "alloy_reaction", 30, 12 },
            { "alloy_connections", 0 }, { "alloy_purity", 35, 12 }, { "alloy_weight", 25, 10 },
            { "alloy_asymmetry", 15, 10 }, { "alloy_mix", 100 }} },
        // Undertone: opposed and biased, weighted down, so what is added is mostly below what played.
        { "Alloy Undertone", 1, {{ "alloy_active", 1 }, { "alloy_reaction", 60, 12 },
            { "alloy_connections", 50 }, { "alloy_purity", 90, 8 }, { "alloy_weight", 90, 8 },
            { "alloy_asymmetry", 80, 10 }, { "alloy_mix", 100 }} }
    }};
    return extras;
}

// A new setting for one cartridge ("delay", "reverb", ...): how a randomly picked preset sets that effect up, with
// every value that varies between racks pushed well past what Generate does. The power switch and the slot choice
// are left out, so the cartridge stays on or off as it was.
inline std::vector<PresetValue> randomCartridgeValues(const std::string& cartridge, uint32_t seed)
{
    const auto active = cartridge + "_active";
    std::vector<const Preset*> candidates;
    const auto consider = [&](const Preset& preset)
    {
        const auto& values = preset.values;
        const auto uses = std::any_of(values.begin(), values.end(),
            [&](const auto& entry) { return cartridgeOf(entry.id) == cartridge && active != entry.id; });
        const auto off = std::any_of(values.begin(), values.end(),
            [&](const auto& entry) { return active == entry.id && entry.value < .5f; });
        if (uses && !off)
            candidates.push_back(&preset);
    };
    for (size_t i = 1; i < presets().size(); ++i)
        consider(presets()[i]);
    for (const auto& extra : generatorExtras())
        consider(extra);
    if (candidates.empty())
        return {};

    std::mt19937 random(seed);
    std::vector<PresetValue> result;
    for (auto entry : candidates[random() % candidates.size()]->values)
    {
        const std::string id(entry.id);
        if (cartridgeOf(entry.id) != cartridge || id == active || id.size() >= 5 && id.compare(id.size() - 5, 5, "_slot") == 0)
            continue;
        if (entry.variation != 0)
        {
            const auto bipolar = (static_cast<float>(random() & 0xffffu) / 65535.0f) * 2.0f - 1.0f;
            entry.value += 2.2f * entry.variation * bipolar;
        }
        result.push_back(entry);
    }
    return result;
}

// Builds a new rack from cartridges set up in different presets: a lead preset (of the chosen style) gives one of
// its cartridges and the rack-wide settings, and two or three more cartridges come from other presets, each with
// its own preset's settings, nudged a little. Every effect can be picked.
// `strength` (0 subtle, 1 normal, 2 wild) sets how many cartridges the rack gets and how far values are nudged.
inline GeneratedPreset generatePreset(int tag, uint32_t seed, int strength = 1)
{
    strength = std::clamp(strength, 0, 2);
    struct Part
    {
        size_t preset;
        std::string cartridge;
    };
    // The factory presets (not Initialize) followed by the generator-only ones.
    std::vector<const Preset*> sources;
    for (size_t i = 1; i < presets().size(); ++i)
        sources.push_back(&presets()[i]);
    for (const auto& extra : generatorExtras())
        sources.push_back(&extra);

    // Every cartridge a preset switches on, with the preset it is set up in.
    std::vector<Part> parts;
    for (size_t i = 0; i < sources.size(); ++i)
    {
        std::vector<std::string> seen;
        for (const auto& entry : sources[i]->values)
        {
            const auto cartridge = cartridgeOf(entry.id);
            if (cartridge.empty() || std::find(seen.begin(), seen.end(), cartridge) != seen.end())
                continue;
            seen.push_back(cartridge);
            const auto active = cartridge + "_active";
            const auto& values = sources[i]->values;
            const auto off = std::any_of(values.begin(), values.end(), [&active](const auto& value)
                { return active == value.id && value.value < .5f; });
            if (!off)
                parts.push_back({ i, cartridge });
        }
    }

    std::mt19937 random(seed);
    std::vector<size_t> leads;
    for (size_t i = 0; i < parts.size(); ++i)
        if (tag == 0 || sources[parts[i].preset]->tag == tag)
            leads.push_back(i);
    if (leads.empty())
        return {};

    std::vector<Part> chosen { parts[leads[random() % leads.size()]] };
    std::vector<size_t> order(parts.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::shuffle(order.begin(), order.end(), random);
    const size_t wanted = strength == 0 ? 2 + random() % 2 : strength == 1 ? 3 + random() % 2 : 5 + random() % 2;
    // Prefer cartridges from presets not used yet; fall back to any preset for a cartridge not in the rack.
    for (const bool freshPreset : { true, false })
        for (const auto i : order)
        {
            if (chosen.size() >= wanted)
                break;
            const auto& part = parts[i];
            const auto sameCartridge = std::any_of(chosen.begin(), chosen.end(),
                [&part](const auto& other) { return other.cartridge == part.cartridge; });
            const auto samePreset = std::any_of(chosen.begin(), chosen.end(),
                [&part](const auto& other) { return other.preset == part.preset; });
            if (!sameCartridge && (!freshPreset || !samePreset))
                chosen.push_back(part);
        }

    const auto reach = std::array { .35f, .8f, 1.6f }[static_cast<size_t>(strength)];
    const auto nudge = [&random, reach](PresetValue entry)
    {
        if (entry.variation != 0)
        {
            const auto bipolar = (static_cast<float>(random() & 0xffffu) / 65535.0f) * 2.0f - 1.0f;
            entry.value += reach * entry.variation * bipolar;
        }
        return entry;
    };
    std::vector<PresetValue> values;
    for (const auto& entry : sources[chosen.front().preset]->values)
        if (cartridgeOf(entry.id).empty())
            values.push_back(nudge(entry));
    bool tape = false;
    for (const auto& part : chosen)
    {
        tape = tape || part.cartridge == "tape";
        for (const auto& entry : sources[part.preset]->values)
            if (cartridgeOf(entry.id) == part.cartridge && part.cartridge + "_active" != entry.id)
                values.push_back(nudge(entry));
    }
    // Every effect starts switched off except tape, so name the ones this rack uses and silence tape if it isn't.
    for (const auto& part : chosen)
        values.push_back({ activeIdOf(part.cartridge), 1 });
    if (!tape)
        values.push_back({ "tape_active", 0 });
    return { std::move(values), static_cast<int>(seed & 0x7fffffffu) };
}
}
