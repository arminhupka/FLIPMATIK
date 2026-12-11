#pragma once

#include <array>

namespace rack
{
// Every cartridge's own name, printed on its label and used in its host parameter names ("Halo Decay").
// `prefix` is the parameter ID prefix, which keeps the original effect name: IDs never change with the names,
// so saved sessions and presets keep loading.
struct EffectName
{
    const char* name;
    const char* prefix;
    const char* about; // a sentence or two for the tooltip on the cartridge's shelf
};

inline constexpr std::array<EffectName, 34> effectNames {{
    { "Warbler", "tape", "Tape wow and flutter: slow pitch drift and fast wobble, with dropouts, noise and aged colour." },
    { "Shiver", "tremolo", "Tremolo: pulses the volume in time with the tempo or at a free rate, with its own shape and stereo mode." },
    { "Ember", "saturation", "Saturation: warms and thickens the sound, from soft tape-like curves to a gritty pedal-style drive." },
    { "Bitrot", "resampler", "Lo-fi resampler: crushes the sample rate and bit depth, with machine models, jitter and stutter." },
    { "Mirage", "chorus", "Chorus: layers a slowly swaying copy of the sound for width and shimmer." },
    { "Echolot", "delay", "Delay: repeating echoes with feedback, tempo sync, ping-pong, analogue grit and freeze." },
    { "Rewind", "reverse", "Reverse delay: plays slices of the sound backwards, in time with the beat." },
    { "Halo", "reverb", "Reverb: room, plate or hall space, with pre-delay, damping and modulation." },
    { "Taffy", "stretch", "Time stretch: slows and warps the audio as it plays, pulling it like taffy." },
    { "Camcorder", "vhs", "VHS wear: worn-tape wobble, tracking errors and soft, smeared colour." },
    { "Swarm", "grain", "Granular cloud: chops the input into tiny grains you can scatter, pitch and stretch." },
    { "Prism", "spectral", "Spectral mutator: freezes, smears, drifts or warps the spectrum for glassy textures." },
    { "Postcard", "convolution", "Convolution reverb: puts the sound in a real room, plate or spring tank from a recorded impulse." },
    { "Windharp", "resonator", "Resonator: rings the input through tuned strings, so any sound plays a chord." },
    { "Choirbot", "vocoder", "Vocoder: your input sings through a synthesized choir, robot or organ on the chord you pick." },
    { "Shifty", "pitch", "Pitch shifter: moves the pitch up or down and shifts the formants on their own, from natural to chipmunk." },
    { "Destructor", "distortion", "Distortion: five harsh characters, hard clip, diode, fuzz, folder and rectifier, for when saturation is not enough." },
    { "Tonewheel", "tonewheel", "Four-band equaliser: low and high shelves with two sweepable peaks in between, each up to 15 dB either way." },
    { "Slurry", "slurry", "Resonant filter: low pass (12 or 24 dB), high pass, band pass or notch, with resonance and drive for a squelchy sweep." },
    { "Clutch", "compressor", "Compressor that bends the sound as it squeezes: the reduction tilts the tone, lifts quiet tails, splits across a crossover so a kick stops ducking the mix, and ghosts back a division later." },
    { "Pigment", "pigment", "Drop a photograph on it and the picture plays: its colours pick which of twelve bands ring, red lowest and violet highest, while its brightness read left to right sweeps a window across them in time." },
    { "Sonic Cell", "cell", "Learns the sounds it has already heard and rebuilds the next one out of them: the timbre of one note and the movement of another, transplanted onto whatever is playing now." },
    { "Riptide", "riptide", "Twenty-four bands, each running at its own speed through its own buffer, some of them backwards: one hit comes apart along the spectrum and snaps back at each band's next transient." },
    { "Paradox", "paradox", "Swaps the jobs of a sound's dimensions: a bar's rhythm becomes the waveform of a new instrument, and the same bar's tone becomes the groove that plays it. Move a hit and the timbre changes; change the tone and the groove does." },
    { "Moodring", "moodring", "Changes the chord without changing anything else. The third of a major loop walks down a semitone and the loop is minor, while the tempo, the groove and the drums stay exactly where they were." },
    { "Time Debt", "timedebt", "Holds one moment of a bar too long, then makes the rest of it rush to catch up, and lands exactly on the boundary it started from. Pitch and texture follow how far behind the schedule it has fallen, so the buildup and the catch-up are one gesture." },
    { "Ricochet", "ricochet", "Keeps the events it has heard and launches them as particles that collide. When two of them meet they swap how fast each runs through its own recording, how its pitch moves and the shape of its loudness, so a hit comes back as a sustain and a sustain comes back articulated." },
    { "False Memory", "falsememory", "Remembers a phrase and plays it back wrong, differently every time. An event keeps its attack where it was and borrows another event's body, pitch movement or ending; a quiet tail is promoted into a foreground note. Every version is built from the original recording, so it never degrades however far it drifts." },
    { "Molting", "molting", "Each sound it hears changes identity as it unfolds. A familiar attack opens into a stretched, bending body and then sheds into fragments, reversed material or a ringing decay. Which path a sound takes is decided from how it began, so two different sources come apart in two different ways." },
    { "Feral", "feral", "Your sound plays an unstable instrument. Three coupled resonators are driven by the incoming waveform, and because they are nonlinear a harder push does not just get louder: it bends, roughens and changes colour. Enough pressure breaks the connections between them into another arrangement." },
    { "Alloy", "alloy", "Hear what the frequencies make between themselves. The card splits the sound into regions, pairs them up and keeps only what each pair creates together, discarding everything either region would have produced alone. A chord turns metallic and hollow; the interaction follows the notes because it is made of them." },
    { "Sway", "sway", "Where the sound sits and how far it spreads, at a point in the chain you choose, with a cable on both. Pan it, widen it or collapse it to mono, and anchor the bottom in the middle so the low end survives a system that sums." },
    { "Azimuth", "azimuth", "Stereo imager in the Gerzon tradition. Rotate the whole image instead of levelling its two sides, move its middle while its edges stay where they are, and widen the low end on its own -- the correction a stereo recording usually needs, and the one no mix knob offers." },
    { "Whiplash", "whiplash", "Taffy pointed the other way. It drops the playhead back into the bar you just played and rushes forward through it faster than real time, arriving on the downbeat with a bar's worth of music delivered in half of one. Catch it once, roll it continuously, or let it chase itself into an accelerating run." }
}};
}
