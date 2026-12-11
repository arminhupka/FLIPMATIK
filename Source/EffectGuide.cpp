#include "EffectGuide.h"

namespace rack::guide
{

const juce::StringArray& categories()
{
    // Every tag names a process -- what the card does to the sound -- rather than a property of the result, which
    // is why Stereo is not here: a card is not reached for because it is wide. Reverse is, because a producer
    // hunting for backwards material wants the two or three cards that make it and nothing else. FLIPMATIK last,
    // because it is the one tag that is about what a card is rather than what it treats, and it is kept for the
    // cards that generate new material instead of treating what is played: the strange ones.
    //
    // Time is a process by that same rule and was simply missing. It is not Delay: a delay repeats material at a
    // later moment and leaves the material alone, while these cards stretch, compress, displace or reverse the
    // material's own time axis. Somebody after half-time or a slowed phrase was being sent to Granular, which is
    // a tag about HOW those cards work rather than what they are wanted for.
    static const juce::StringArray all { "Reverb", "Delay", "Reverse", "Time", "Pitch", "Granular", "Spectral",
                                         "Filter", "Distortion", "Dynamics", "Modulation", "Tape", "Lo-fi",
                                         "Generative", "FLIPMATIK" };
    return all;
}

const std::vector<Part>& parts()
{
    static const std::vector<Part> all {
        { "The deck", "Routing",
          "Cards sit in the deck in the order they are seated, and the sound runs through them left to right. "
          "Drag a cartridge from the shelf into an empty slot to seat it, drag a seated card sideways to change "
          "the order, and press its eject key to take it out. The same cartridge can be seated more than once: "
          "each copy keeps its own settings." },
        { "Mix, Dry and Wet", "Routing",
          "Every card has a Mix of its own on its face, and two small dots on its dock bar. Mix decides how much "
          "of the card is heard; Wet is a level on what the card made, and Dry a level on the part of the input "
          "the card's Mix left standing. Both dots at full is the card exactly as its own Mix set it, which is "
          "why they start there. With Mix at full the card leaves no dry at all, so the Dry dot has nothing to "
          "scale and goes dim: pull Mix back to hear it." },
        { "The two buses", "Routing",
          "TAP on a card's patch key sends a copy of what that card made to bus A or B; FEED on another card "
          "takes that bus as its input instead of the deck. A white lead is drawn between the two cards to show "
          "it. Tap is a send, not a split: the card stays in the main path. The bus returns, with their own level "
          "and pan, are in the global controls." },
        { "The nine modulators", "Modulation",
          "LFO 1 and LFO 2 are free or tempo-synced waves. MACRO is one knob you turn yourself, or your host "
          "automates. ENV follows how loud the input is. SEQ is a sixteen-step pattern locked to the bar. X and Y "
          "are the two axes of the pad. SHAPE and SHAPE 2 are curves you draw. Open any of them from the Mods "
          "menu." },
        { "Patch cables", "Modulation",
          "Drag from a modulator's jack onto any knob on any card to patch it. The ring that appears around the "
          "knob is the range the modulator can move it through, and the marker running round that ring is where "
          "it is being pushed right now. The wheel on the plug sets the depth, right-click it for its polarity "
          "-- both ways, up only or down only -- and a double-click pulls it out. One cable per knob." },
        { "The Modulation manager", "Modulation",
          "Every patch in the rack on one page: which modulator, which knob, which copy of the card, how deep, "
          "which way, and whether it is live. Change any of it there, or pull a cable out, without hunting for "
          "the knob on the deck." },
        { "Motion", "Modulation",
          "Six of the older cards have a Motion pedal: Drift wanders their timing slowly, Unstable shakes it. "
          "They are depths for the rack's own wander rather than knobs on the card, which is why no cable goes "
          "to them." },
        { "Generate", "Routing",
          "The dice above the deck deals a whole rack at random. Generate style narrows what it is allowed to "
          "reach for, Randomness decides how far it goes, and Previous and Next rack step back and forth through "
          "what it has dealt." },
    };
    return all;
}

const std::vector<Card>& cards()
{
    static const std::vector<Card> all {
        { 0, "Tape, Modulation, Lo-fi",
          "A tape machine that will not run steady. It plays your sound back off a wandering transport, adds the "
          "noise and the dropouts of worn tape, and dulls the top the way a tape path does.",
          { { "tape_depth", "How far the tape wanders. At nothing it runs true." },
            { "tape_wow_rate", "The slow drift, under a cycle a second: the long sag in pitch." },
            { "tape_flutter_rate", "The fast shake, a few cycles a second." },
            { "tape_flutter_amount", "How much of that fast shake there is against the slow drift." },
            { "tape_aged_color", "How tired the tape path is: the top comes off and the middle thickens." },
            { "tape_noise", "How much tape noise is mixed in under the sound." },
            { "tape_noise_type", "Which noise: tape hiss, vinyl, or room." },
            { "tape_noise_gain", "The noise's own level, set apart from how much is mixed in." },
            { "tape_dropout_rate", "How often the tape loses contact and the sound ducks away." },
            { "tape_dropout_depth", "How far it ducks when it does." } } },
        { 1, "Modulation",
          "Tremolo: the level goes up and down. The shape control takes it from a gentle breath to a hard "
          "on-off chop, and it can be set in note values so the chop lands with the track.",
          { { "tremolo_mode", "Which law the level follows: the gentler ones breathe, the harder ones chop." },
            { "tremolo_depth", "How far the level drops at the bottom of each cycle." },
            { "tremolo_rate", "How fast it cycles, in cycles a second, while Sync is off." },
            { "tremolo_sync", "Counts in note values against the host's tempo instead of in seconds." },
            { "tremolo_note", "Which note value a cycle takes while Sync is on." },
            { "tremolo_timing", "Straight, dotted or triplet, for that note value." },
            { "tremolo_shape", "From a round swell to a square chop." },
            { "tremolo_stereo", "Offsets the right side's cycle, so the level sways across the field." } } },
        { 2, "Distortion, Tape",
          "Saturation. It warms and thickens rather than tears: the harder you drive it the more it rounds the "
          "peaks off, and the frequency control decides which part of the sound gets driven.",
          { { "saturation_mode", "Which curve does the rounding: tape, tube, transistor and the harder ones." },
            { "saturation_drive", "How hard the sound is pushed into the curve." },
            { "saturation_frequency", "Where the drive is aimed: low for weight, high for bite." },
            { "saturation_tone", "Darkens or brightens what comes out." } } },
        { 3, "Lo-fi, Distortion",
          "A sampler from before samplers were good: it throws samples and bits away, and models what the old "
          "machines did either side of their converters. Starve and skew make it misbehave.",
          { { "resampler_rate", "The sample rate it runs at. The lower it goes the more it aliases." },
            { "resampler_drive", "How hard the sound hits the converter." },
            { "resampler_pre_filter", "The filter in front of the converter: open it and the aliasing comes through." },
            { "resampler_post_filter", "The filter after it, which is what the old machines smoothed with." },
            { "resampler_jitter", "Unsteadiness in the clock: the sample points stop being evenly spaced." },
            { "resampler_bits", "How many bits each sample keeps. Fewer bits, more grit." },
            { "resampler_machine", "Which machine it stands in for, each with its own converter manners." },
            { "resampler_starve", "Starves the machine of power: it sags and loses its grip." },
            { "resampler_skew", "Bends the converter's steps so the quiet parts distort differently from the loud." },
            { "resampler_stutter", "Lets the machine repeat a buffer it has not finished reading." } } },
        { 4, "Modulation",
          "Chorus. Several delayed copies move slowly against the sound and against each other, which widens it "
          "and makes it shimmer. It can be driven and aged for a pedal's worth of grit.",
          { { "chorus_depth", "How far each copy moves in time." },
            { "chorus_rate", "How fast they move." },
            { "chorus_waveform", "The shape they move on." },
            { "chorus_saturation", "Drives the delayed copies, not the dry." },
            { "chorus_analog", "Ages the copies: the top comes off them and they drift." },
            { "chorus_stereo", "How far apart the two sides' movements are." },
            { "chorus_width", "How wide the copies are placed." } } },
        { 5, "Delay",
          "A delay with the manners of the machines it is named after: digital, tape, bucket brigade and drum. "
          "The two sides can be unlinked for different times left and right, and Freeze holds what is in it.",
          { { "delay_type", "Which machine: digital, tape, bucket brigade or drum." },
            { "delay_warp", "Bends the repeats' pitch as they go round." },
            { "delay_time", "The delay in milliseconds, while Sync is off." },
            { "delay_sync", "Counts the delay in note values against the host's tempo." },
            { "delay_note", "Which note value, while Sync is on." },
            { "delay_timing", "Straight, dotted or triplet." },
            { "delay_feedback", "How much of the output goes back in: how many repeats there are." },
            { "delay_saturation", "Drives each pass round the loop." },
            { "delay_analog", "Ages each pass: the repeats get darker and less steady as they go." },
            { "delay_highpass", "Cuts the bottom off the repeats." },
            { "delay_lowpass", "Cuts the top off the repeats." },
            { "delay_slope", "How steep those two cuts are." },
            { "delay_mod_rate", "How fast the delay time wobbles." },
            { "delay_mod_depth", "How far it wobbles." },
            { "delay_freeze", "Stops writing: what is in the delay goes round for ever." },
            { "delay_link", "The right side follows the left. Turn it off for two different delays." },
            { "delay_time_right", "The right side's own delay, while the two are unlinked." },
            { "delay_note_right", "The right side's own note value." },
            { "delay_timing_right", "The right side's own straight, dotted or triplet." },
            { "delay_feedback_right", "The right side's own feedback." } } },
        { 6, "Reverse, Time, Delay",
          "Reverse. It records a slice of what you play and plays that slice backwards, in time with the track, "
          "so notes swell up to where they started instead of decaying away from it.",
          { { "reverse_type", "How the backwards slice is made and smoothed." },
            { "reverse_note", "How long a slice is, as a note value." },
            { "reverse_timing", "Straight, dotted or triplet, for that slice." },
            { "reverse_forward", "Lets some of the slice play the right way round as well." },
            { "reverse_highpass", "Cuts the bottom off the backwards sound." },
            { "reverse_lowpass", "Cuts the top off it." },
            { "reverse_pitch", "Shifts the backwards sound's pitch." } } },
        { 7, "Reverb",
          "A reverb for rooms large and small: plates, halls, chambers and springs. The size and decay set the "
          "space, the two filters tame it, and a slow movement keeps its tail from standing still.",
          { { "reverb_type", "Which kind of space: plate, hall, chamber, spring and the rest." },
            { "reverb_pre_delay", "How long before the space answers: the distance to the nearest wall." },
            { "reverb_early_late", "The balance of early reflections against the tail." },
            { "reverb_size", "How big the space is." },
            { "reverb_decay", "How long the tail takes to die away." },
            { "reverb_highpass", "Cuts the bottom out of the space." },
            { "reverb_lowpass", "Cuts the top out of it, which is what makes a space sound soft." },
            { "reverb_mod_rate", "How fast the tail moves, so it never sits still." },
            { "reverb_mod_depth", "How far it moves." },
            { "reverb_saturation", "Drives the space itself." } } },
        { 8, "Time, Granular, Pitch",
          "Time stretching, live and in time. A tempo-synced program decides where the sound slows down; inside "
          "that region it crawls through what you played while the pitch holds, then lands back on the beat.",
          { { "stretch_engine", "Which stretcher does the work, each with its own way of holding pitch." },
            { "stretch_length", "How long the program is, in bars." },
            { "stretch_shape", "Where in that program the stretching happens, and how it eases in and out." },
            { "stretch_ratio", "How far it slows down inside the region." },
            { "stretch_start", "Where in the bar the region begins." },
            { "stretch_land", "Where it has to be back on live audio." },
            { "stretch_cycle", "The length of the little pieces it replays to hold the pitch." },
            { "stretch_overlap", "How much those pieces overlap, which trades smoothness for clarity." } } },
        { 9, "Lo-fi, Tape, Modulation",
          "A worn VHS tape. The picture's sound: wobbling heads, tracking that will not hold, and the dull, "
          "noisy, slightly smeared sound of a cassette that has been played too many times.",
          { { "vhs_speed", "Which tape speed it was recorded at. The slower ones keep less." },
            { "vhs_wear", "How worn the tape is: noise, dropouts and lost top." },
            { "vhs_tracking", "How badly the heads are aligned: smear and buzz." },
            { "vhs_wobble", "How much the transport wanders." } } },
        { 10, "Granular, Pitch",
          "A granular cloud. It chops what you play into short grains and throws them back at you by the "
          "handful, each at its own pitch and from its own place in the recent past, so one note becomes a "
          "swarm. Everything about a grain can be randomised.",
          { { "grain_scale", "Which notes the grains are allowed to be pitched to." },
            { "grain_size", "How long each grain is." },
            { "grain_density", "How many grains there are at once." },
            { "grain_sync", "Fires the grains in time with the host instead of freely." },
            { "grain_division", "Which note value they fire on, while Sync is on." },
            { "grain_position", "How far back in the recent past the grains are taken from." },
            { "grain_pitch", "Shifts every grain's pitch." },
            { "grain_pitch_random", "Scatters the grains' pitches around that." },
            { "grain_size_random", "Scatters their lengths." },
            { "grain_density_random", "Scatters how evenly they arrive." },
            { "grain_width", "How far across the field the grains are thrown." },
            { "grain_reverse", "How many of them play backwards." },
            { "grain_window", "The shape of each grain's fade in and out." },
            { "grain_voices", "How many grains may sound at once at most." },
            { "grain_feedback", "Feeds the cloud back into itself, so grains are made of grains." },
            { "grain_highpass", "Cuts the bottom off what the grains are taken from." },
            { "grain_lowpass", "Cuts the top off it." },
            { "grain_stretch", "Walks the grain source through time instead of holding it still." },
            { "grain_stretch_speed", "How fast it walks." },
            { "grain_retrigger", "Starts the cloud again from the newest audio." },
            { "grain_offset", "Nudges where the whole cloud reads from." },
            { "grain_tone_highpass", "Cuts the bottom off the cloud itself, after the grains are made." },
            { "grain_tone_lowpass", "Cuts the top off the cloud." } } },
        { 11, "Spectral",
          "A spectral freezer. It takes the sound apart into its frequencies and then does something to them as "
          "a set: holds them still, smears them out, drifts them, warps them, or throws most of them away.",
          { { "spectral_mode", "What it does to the frequencies: freeze, smear, drift, warp, sparse and the rest." },
            { "spectral_amount", "How much of it is done." },
            { "spectral_size", "The size of the analysis window: small is sharp in time, large is sharp in pitch." },
            { "spectral_tone", "Tilts the held spectrum darker or brighter." },
            { "spectral_rate", "How fast the chosen mode moves." },
            { "spectral_smear_tilt", "In Smear: whether the top or the bottom smears further." },
            { "spectral_smear_blur", "In Smear: how far each frequency is dragged over time." },
            { "spectral_smear_shimmer", "In Smear: how much the smear sparkles as it goes." },
            { "spectral_low", "Leaves everything below this alone." },
            { "spectral_high", "Leaves everything above this alone." } } },
        { 12, "Reverb",
          "Convolution reverb: it plays your sound through a recording of a real space. Short impulses make it "
          "a room, long ones a cathedral, and strange ones make it something that never existed.",
          { { "convolution_ir", "Which space it plays you through." },
            { "convolution_size", "Stretches or shrinks the space, which moves its pitch as well as its length." },
            { "convolution_decay", "Shortens the tail without changing the room." },
            { "convolution_pre_delay", "How long before the space answers." },
            { "convolution_low_cut", "Cuts the bottom out of the space." },
            { "convolution_high_cut", "Cuts the top out of it." },
            { "convolution_width", "How wide the space is placed." } } },
        { 13, "Pitch, Filter",
          "A set of strings that ring at the notes of a chord. Whatever you play excites them and they sing it "
          "back in tune, which turns noise into harmony and drums into a chord.",
          { { "resonator_chord", "Which chord the strings are tuned to." },
            { "resonator_key", "The root that chord is built on." },
            { "resonator_octave", "Which octave the strings sit in." },
            { "resonator_body", "How much of a body the strings ring in." },
            { "resonator_decay", "How long they ring for." },
            { "resonator_tone", "Darkens or brightens the ringing." },
            { "resonator_spread", "Spreads the chord's notes apart in pitch." },
            { "resonator_width", "How wide the strings are placed." },
            { "resonator_gain", "The level of the ringing itself." } } },
        { 14, "Spectral, Pitch",
          "A vocoder. It measures the shape of what you play and prints that shape onto a carrier -- a chord, a "
          "synth, a noise -- so the carrier talks or sings with your sound's own movement.",
          { { "vocoder_carrier", "What gets played through: the chord, a saw, noise, or the sound itself." },
            { "vocoder_chord", "Which chord the carrier plays, where the carrier is a chord." },
            { "vocoder_key", "The root of that chord." },
            { "vocoder_octave", "Which octave the carrier sits in." },
            { "vocoder_bands", "How many bands the shape is measured in: fewer is coarser and more robotic." },
            { "vocoder_formant", "Shifts the measured shape up or down, which changes the apparent size of the mouth." },
            { "vocoder_response", "How quickly the bands follow: fast is intelligible, slow is smeared." },
            { "vocoder_sibilance", "How much of the original's hiss is let through, so words keep their edges." } } },
        { 15, "Pitch",
          "A pitch shifter. It moves the pitch without moving the time, keeps the formants where they were if "
          "you ask it to, and can slide to each new pitch instead of jumping.",
          { { "pitch_semitones", "How far the pitch moves, in semitones." },
            { "pitch_fine", "The same, in cents, for the part between semitones." },
            { "pitch_formant", "Moves the formants: with the pitch, against it, or not at all." },
            { "pitch_formant_mode", "Which way that correction works." },
            { "pitch_glide", "How long it takes to reach a new pitch instead of arriving at once." } } },
        { 16, "Distortion",
          "Distortion that does tear. Harder curves than Ember's, a bias control that makes it lopsided and "
          "brings in the even harmonics, and a gate for when the destruction should stop between notes.",
          { { "distortion_mode", "Which curve: fold, clip, rectify, crush and the rest." },
            { "distortion_drive", "How hard it is pushed." },
            { "distortion_tone", "Darkens or brightens what comes out." },
            { "distortion_level", "The output level, because the harder curves get very loud." },
            { "distortion_bias", "Pushes the sound off centre, so the curve treats the two halves differently." },
            { "distortion_tight", "Keeps the bottom end out of the distortion, so it stays solid." },
            { "distortion_gate", "Shuts the card up below this level." } } },
        { 17, "Filter",
          "The tone stack from an electric organ: four bands with the shapes and the overlaps of the real "
          "thing. It is an equaliser that always sounds like that instrument, however you set it.",
          { { "tonewheel_low_freq", "Where the low band sits." },
            { "tonewheel_low_gain", "How much of it there is." },
            { "tonewheel_mid1_freq", "Where the first middle band sits." },
            { "tonewheel_mid1_gain", "How much of it there is." },
            { "tonewheel_mid1_q", "How narrow it is." },
            { "tonewheel_mid2_freq", "Where the second middle band sits." },
            { "tonewheel_mid2_gain", "How much of it there is." },
            { "tonewheel_mid2_q", "How narrow it is." },
            { "tonewheel_high_freq", "Where the high band sits." },
            { "tonewheel_high_gain", "How much of it there is." },
            { "tonewheel_output", "The level after all four." } } },
        { 18, "Filter, Distortion",
          "A filter with a bad attitude. Five kinds, each driven into its own resonance, so sweeping it is as "
          "much a sound in itself as what you sweep.",
          { { "slurry_type", "Which filter: low, high, band, notch or peak." },
            { "slurry_cutoff", "Where it cuts." },
            { "slurry_resonance", "How much it rings at the cut." },
            { "slurry_drive", "How hard the filter itself is driven." } } },
        { 19, "Dynamics",
          "A compressor that is about grip rather than numbers. One knob sets how hard it holds; the rest is "
          "there when you want it, including a ghost that pumps in time with the track.",
          { { "compressor_grip", "How hard it holds, from a hand on the shoulder to a fist." },
            { "compressor_threshold", "The level above which it starts to hold." },
            { "compressor_ratio", "How much of what is above the threshold it takes away." },
            { "compressor_attack", "How quickly it takes hold." },
            { "compressor_release", "How quickly it lets go." },
            { "compressor_knee", "How gently it starts holding around the threshold." },
            { "compressor_makeup", "Puts back the level it took away." },
            { "compressor_lean", "Leans the detector so it hears less bottom end and pumps less on the kick." },
            { "compressor_bloom", "Lets the level swell back up after each hold." },
            { "compressor_split", "Compresses the low and the high separately." },
            { "compressor_crossover", "Where that split happens." },
            { "compressor_ghost", "Pumps the level in time with the track, whether or not anything triggered it." },
            { "compressor_ghost_division", "Which note value that pumping lands on." },
            { "compressor_drive", "Drives the sound into the compressor." } } },
        { 20, "Spectral, Generative, FLIPMATIK",
          "A card you feed a photograph. It reads the picture's colours and its shapes, and makes those into the "
          "card's sound -- its tone, its movement, its grain -- so two pictures sound as different as they look.",
          { { "pigment_depth", "How much of the picture is heard." },
            { "pigment_scan", "Where across the picture it is reading." },
            { "pigment_focus", "How much of the picture it reads at once: a narrow slit or a wide swathe." },
            { "pigment_rate", "How fast the reading head travels." },
            { "pigment_resonance", "How much the colours ring rather than just colour the sound." },
            { "pigment_drive", "How hard the picture's sound is driven." },
            { "pigment_tilt", "Tilts the picture's sound darker or brighter." },
            { "pigment_engine", "Colour reads the palette; Material keeps where things are in the frame." },
            { "pigment_excite", "How much of your own sound excites the picture, against the picture sounding alone." },
            { "pigment_texture", "How much of the picture's fine grain survives." },
            { "pigment_track", "Follows the pitch of what you play instead of the picture's own." } } },
        { 21, "Generative, Spectral, FLIPMATIK",
          "It remembers the sounds that have gone past and makes the next one out of them. Every event is given "
          "the timbre of an earlier one it chooses for itself, so a part slowly turns into its own history "
          "instead of being treated by an effect.",
          { { "cell_mode", "Evolve passes the timbre down a chain of generations; Transport carries it bodily." },
            { "cell_mutation", "How far each generation is allowed to move from the one before it." },
            { "cell_distance", "How unlike the current sound the one it borrows from may be." },
            { "cell_motion", "Lets the donor's movement lead and holds its fixed shape back behind it." },
            { "cell_evolve", "How long the chain of generations is before it starts again." },
            { "cell_punch", "How much of each event's own attack is protected from all of this." },
            { "cell_bass", "How much of the bottom end is kept as it arrived." },
            { "cell_bass_freq", "Where that protected bottom end ends." },
            { "cell_memory", "How many past events it keeps to choose from." },
            { "cell_freeze", "Stops taking new events in: it works from what it already has." },
            { "cell_seed", "The number its choices are drawn from. The same seed gives the same decisions." },
            { "cell_transport", "In Transport: how far the borrowed timbre is carried onto the new sound." } } },
        { 22, "Spectral, Reverse, FLIPMATIK",
          "Twenty-four bands, each with a buffer of its own and its own read speed: slower than real time, "
          "faster, or backwards. The sound comes apart in frequency and each piece arrives at a different time.",
          { { "riptide_spread", "How far apart the bands' speeds are: at nothing they all run together." },
            { "riptide_tilt", "Which end runs fastest -- the bottom or the top." },
            { "riptide_reverse", "How many of the bands read backwards." },
            { "riptide_span", "How much audio each band keeps to read through." },
            { "riptide_catch", "How quickly a band that has fallen behind is brought back." },
            { "riptide_grip", "How tightly the bands hold together, against each going its own way." } } },
        { 23, "Spectral, Generative, FLIPMATIK",
          "It swaps a sound's dimensions over: its rhythm becomes a waveform, so the groove is heard as a "
          "timbre, and its tone becomes a rhythm, so the harmonics are heard as a pattern.",
          { { "paradox_recast", "How much of the swap happens: at nothing the card is the sound as it arrived." },
            { "paradox_fold", "How many times the rhythm is folded into one cycle of the new waveform." },
            { "paradox_pulse", "How hard the resulting waveform is driven into a pulse." },
            { "paradox_weave", "How much the two operators are woven together rather than heard apart." },
            { "paradox_pitch", "The pitch the rhythm-as-waveform plays at." },
            { "paradox_root", "The note that pitch is measured from." },
            { "paradox_capture", "Takes a new phrase to work from." },
            { "paradox_envelope", "How much of the phrase's own loudness shape survives." },
            { "paradox_scan", "Where in the phrase the reading is happening." },
            { "paradox_hold", "Holds the phrase it has: nothing new is taken in." },
            { "paradox_tilt", "Tilts what comes out darker or brighter." },
            { "paradox_trim", "The card's own output level." } } },
        { 24, "Pitch, Spectral, FLIPMATIK",
          "It changes a loop's chord without changing anything else. The tempo, the groove and the drums stay "
          "exactly where they were and the third of the chord walks down a semitone, so a major loop is now a "
          "minor one. Nothing else does this live.",
          { { "moodring_flip", "How far the chord is moved towards the chosen mood." },
            { "moodring_grip", "How surely it has to have found a note before it will move it." },
            { "moodring_body", "How much of a note's timbre travels with it, against only its pitch moving." },
            { "moodring_sift", "The balance between the notes it moved and everything it did not claim." },
            { "moodring_mood", "Which way the chord goes: minor, major, suspended and the rest." },
            { "moodring_key", "The key it is working in, or Auto to find it." },
            { "moodring_voices", "How many notes at once it will try to move." } } },
        { 25, "Time, Delay, Pitch, FLIPMATIK",
          "It borrows time from a phrase and then makes the phrase pay it back, landing on the beat. The sound "
          "is pulled out of time and arrives late, and the repayment is planned so it is square again by the bar.",
          { { "timedebt_borrow", "How much time is taken out of the phrase." },
            { "timedebt_pressure", "How hard the repayment is pushed: gently over a bar, or crammed in at once." },
            { "timedebt_repay", "Where in the phrase the time is given back." },
            { "timedebt_landing", "Which beat it has to be square on again." },
            { "timedebt_mode", "Which plan it borrows and repays by." },
            { "timedebt_capture", "Takes a new phrase to work on." },
            { "timedebt_recipe", "Which of the plans it has made for this phrase is being played." },
            { "timedebt_policy", "What it does when the debt cannot be repaid in time." },
            { "timedebt_seed", "The number its plans are drawn from." },
            { "timedebt_lock", "Keeps the plan it has instead of making a new one for each phrase." },
            { "timedebt_texture", "How much the borrowed time is allowed to change the sound as well as its timing." } } },
        { 26, "Time, Granular, Generative, FLIPMATIK",
          "Sounds thrown into a box. They fly, collide, swap behaviours with whatever they hit and rebound as "
          "something new, so one hit becomes a scatter of related hits that are all slightly each other.",
          { { "ricochet_population", "How many sounds are in the box at once." },
            { "ricochet_spread", "How far a sound's speed carries it from the pitch it went in at. At nothing "
                                 "they come back the pitch they left; wide open, three octaves either side." },
            { "ricochet_density", "How often a new sound is thrown in." },
            { "ricochet_speed", "How fast they travel, and so how soon they come back." },
            { "ricochet_collision", "How much two sounds take from each other when they meet." },
            { "ricochet_instability", "How far their paths wander from where they were thrown." },
            { "ricochet_mode", "The shape of the box, which decides how they come back." },
            { "ricochet_interval", "How far apart in pitch the rebounds are allowed to be." },
            { "ricochet_lifetime", "How long a sound stays in the box before it fades out of it." },
            { "ricochet_seed", "The number the throws are drawn from." },
            { "ricochet_lock", "Keeps the pattern it has instead of rolling a new one." },
            { "ricochet_freeze", "Stops taking new sounds in: what is in the box keeps going." } } },
        { 27, "Time, Granular, Generative, FLIPMATIK",
          "It misremembers what you played. The phrase comes back with some events forgotten, some moved, and "
          "some inheriting another event's pitch or body -- a memory of the part rather than a copy of it. Every "
          "generation is reproducible from its seed.",
          { { "falsememory_forget", "How many of the phrase's events do not come back." },
            { "falsememory_rearrange", "How far the events that do come back move from where they were." },
            { "falsememory_inherit", "How often an event comes back wearing another one's pitch or body." },
            { "falsememory_capture", "Takes a new phrase to remember." },
            { "falsememory_seed", "The number the memory is drawn from. The same seed remembers the same way." },
            { "falsememory_generation", "Which of the memories it has made is playing." },
            { "falsememory_generate", "Makes the next memory of the phrase it holds." },
            { "falsememory_fresh", "Throws the memories away and starts again from what it hears now." },
            { "falsememory_lock", "Keeps the memory it is playing instead of making new ones." },
            { "falsememory_freeze", "Stops taking new audio in." },
            { "falsememory_hold_timing", "Keeps every event where it was, however much else changes." },
            { "falsememory_hold_pitch", "Keeps every event's pitch." },
            { "falsememory_hold_body", "Keeps every event's timbre." },
            { "falsememory_texture", "How grainy the remembered events are: smooth, or made of visible pieces." },
            { "falsememory_tone", "Darkens or brightens the memory." },
            { "falsememory_reverse", "How many of the events come back backwards." },
            { "falsememory_range", "How far pitches are allowed to move when they do." },
            { "falsememory_interval", "Which intervals it is allowed to move them by." },
            { "falsememory_space", "How much of the phrase's own silence survives. At nothing, no gaps at all." } } },
        { 28, "Time, Granular, Reverse, FLIPMATIK",
          "One sound changing identity as it unfolds. Each event is given a few stages to pass through: the "
          "attack says what it was, the middle changes its length, its pitch and its colour, and the last stage "
          "sheds it -- into fragments, backwards, or a ringing body.",
          { { "molting_mutation", "How far each stage is allowed to move from the one before it." },
            { "molting_stages", "How many stages an event passes through." },
            { "molting_lifetime", "How long it takes to pass through them." },
            { "molting_scatter", "How differently two events of the same kind are treated." },
            { "molting_capture", "Takes new events in." },
            { "molting_seed", "The number the graphs are drawn from." },
            { "molting_range", "How far the pitch may move across a lifetime." },
            { "molting_family", "Which kinds of change the stages are drawn from." },
            { "molting_retrigger", "Starts an event's stages again from the newest audio." },
            { "molting_protect", "How much of the attack is left alone, so the sound still says what it was." },
            { "molting_lock", "Keeps the graphs it has." },
            { "molting_freeze", "Stops taking new events in." } } },
        { 29, "Distortion, Filter, FLIPMATIK",
          "A little network of three coupled oscillators that your sound drives. It is not a curve: it has its "
          "own stiffness and its own memory, so it answers quietly to quiet playing and breaks into something "
          "of its own when pushed. At full Obedience it follows you; below that it argues.",
          { { "feral_obedience", "How closely the network follows what you play, against going its own way." },
            { "feral_tension", "How stiff the oscillators are: slack and loose, or tight and ringing." },
            { "feral_fracture", "How easily the couplings between them break and heal as it is driven." },
            { "feral_body", "The balance of the network's position against its movement, which is its voice." },
            { "feral_root", "The note the network is tuned around." },
            { "feral_family", "Which set of couplings the three are wired in." },
            { "feral_in_trim", "How hard the sound is fed into the network." },
            { "feral_out_trim", "The card's own output level." },
            { "feral_sense", "How much of your playing's shape the network is allowed to feel." },
            { "feral_protect", "Holds the network back from the states it cannot come out of." } } },
        { 30, "Spectral, Distortion, FLIPMATIK",
          "It makes the sound that two sounds make when they are driven together, and gives you only that. Two "
          "notes through one saturator produce difference tones that belong to neither; this card splits the "
          "input into bands, drives them in pairs and keeps what only the pairs made.",
          { { "alloy_reaction", "How hard the pairs are driven, and so how much they make between them." },
            { "alloy_connections", "How many pairs of bands are put together." },
            { "alloy_purity", "The balance between each band's own saturation and what only the pairs made." },
            { "alloy_weight", "Tilts what comes out towards the bottom or the top." },
            { "alloy_asymmetry", "Pushes the pairs off centre, which brings in the even-order tones." },
            { "alloy_in_trim", "How hard the sound is fed in." },
            { "alloy_out_trim", "The card's own output level." },
            { "alloy_protect", "Holds the card back from the levels it cannot come out of." } } },
        { 31, "Modulation",
          "Where the sound sits and how far it spreads, as a card rather than a mix decision at the end. Put it "
          "anywhere in the chain, cable an LFO to Pan and it moves; cable one to Width and it breathes. Anchor "
          "keeps the bottom in the middle, so none of it falls apart on a system that sums to mono.",
          { { "sway_pan", "Where it sits, left to right. Constant power, so a sweep keeps its weight." },
            { "sway_width", "Below the middle it closes towards mono, above it the sides are pushed apart." },
            { "sway_anchor", "Everything under this stays in the middle however wide the rest is." },
            { "sway_mix", "How much of the placed sound you hear against what came in." } } },
        { 32, "Modulation",
          "The imager, where Sway is the mix knob. Rotation turns the whole image instead of levelling its two "
          "sides, so a centred sound can arrive hard left with its width intact -- a pan cannot do that. "
          "Asymmetry moves the middle and leaves the edges alone. Shuffle lifts the sides below a corner only, "
          "which is Gerzon's correction for the fact that the ear stops reading level differences down there "
          "and a stereo recording's bottom end therefore arrives narrower than the rest of it. Every knob takes "
          "a cable, so the image can be made to move.",
          { { "azimuth_rotation", "Turns the image, where a pan only levels its two sides. At -100 or 100 a centred sound has arrived fully on one side with its width intact." },
            { "azimuth_width", "100% is untouched, 0% mono, 200% twice as far apart. Below zero the sides swap." },
            { "azimuth_asymmetry", "Slides the middle of the image across while its edges stay put." },
            { "azimuth_shuffle", "Widens what is under Shuffle Freq, and only that, by up to 6 dB." },
            { "azimuth_shuffle_hz", "The corner Shuffle works below. Around 700 Hz is where Gerzon put it." },
            { "azimuth_mix", "How much of the imaged sound you hear against what came in." } } },
        { 33, "Time, Granular, FLIPMATIK",
          "Taffy pointed the other way. Reading faster than real time has an obvious problem -- there is no "
          "future to read -- so this card buys the room first: at the top of each program it drops the "
          "playhead back into the bar you just played, then rushes forward through it and arrives at live "
          "audio on the downbeat. A bar's music delivered in half a bar, in time. Catch it once and hand back "
          "the real thing, roll it continuously for a double-time section, or let it chase itself, covering "
          "half the ground each pass so the runs shorten and crowd into whatever comes next.",
          { { "whiplash_rate", "How much faster than real time it reads. 2x gets through two bars in one." },
            { "whiplash_reach", "How far back into the program it throws the playhead before rushing." },
            { "whiplash_length", "The program length, which is the bar it works over." },
            { "whiplash_shape", "How the rate moves across the program: flat, winding up into an accelerando, winding down, surging in the middle or stepping." },
            { "whiplash_engine", "Smooth and Snap keep the pitch and differ in how hard the joins are. Tape resamples, so it comes back faster AND higher." },
            { "whiplash_mode", "What happens when it catches live: Catch stops there, Loop runs again, Chase halves its reach each pass and accelerates." },
            { "whiplash_cycle", "The length of the pieces it reads in. Short is grainy, long keeps more of the phrase." },
            { "whiplash_overlap", "How much those pieces cross over. More hides the joins, less keeps the edges." },
            { "whiplash_start", "Where in the bar the throw back happens." },
            { "whiplash_land", "The deadline for the rush. At 100% there is none, and it runs until it catches live." },
            { "whiplash_mix", "How much of the rush you hear against what came in." } } },
    };
    return all;
}

juce::StringArray tagsOf(size_t effect)
{
    for (const auto& card : cards())
        if (card.effect != effect)
            continue;
        else
        {
            // Trimmed: the table is written "Distortion, Generative, FLIPMATIK" for the sake of reading it, and
            // a caller comparing a tag against a chip's own word would otherwise be matching " FLIPMATIK".
            auto split = juce::StringArray::fromTokens(juce::String(card.tags), ",", "");
            split.trim();
            split.removeEmptyStrings();
            return split;
        }
    return {};
}

bool matches(size_t effect, const juce::String& typed)
{
    const auto wanted = typed.trim();
    if (wanted.isEmpty())
        return true;
    if (effect >= effectNames.size())
        return false;
    if (juce::String(effectNames[effect].name).containsIgnoreCase(wanted))
        return true;
    for (const auto& card : cards())
    {
        if (card.effect != effect)
            continue;
        if (juce::String(card.tags).containsIgnoreCase(wanted) || juce::String(card.says).containsIgnoreCase(wanted))
            return true;
        for (const auto& knob : card.knobs)
            if (juce::String(knob.says).containsIgnoreCase(wanted)
                || juce::String(knob.id).replaceCharacter('_', ' ').containsIgnoreCase(wanted))
                return true;
    }
    return false;
}

}
