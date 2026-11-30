# MELTIT: "Sound Mutation" module concepts

Brief (from Armin's friend): a creative-distortion / **sound transformer** card that turns the input into something else
(a "mutation"), via resynthesis or any other technique worth finding. Research widely, offer several candidates, test
them all, keep what fits.

## What the rack already covers (so we don't repeat it)

Tape texture, tremolo, saturation, resampler, chorus, delay, reverse delay, reverb, time-stretch (pitch-locked),
VHS degrade, granular cloud (16 voices, scale-quantised pitch, 20 s ring), global pitch (Signalsmith stretch).
Available libs: JUCE 9 DSP, `signalsmith-stretch.h`, `signalsmith-linear` (FFT). The granular card already has scale
tables and tempo-division code that new cards can reuse.

So "mutation" should mean **changing the identity of the sound** (timbre, harmonic structure, what it is made of),
not time/space/degradation, which exist.

## Candidates

| # | Name | What it does | Technique | Character | Effort | Risk |
|---|------|--------------|-----------|-----------|--------|------|
| 1 | **Formant Mutant** | Move formants independently of pitch: voice to giant / child / insect, drums to "bigger or smaller body" | Signalsmith stretch already has formant factor + pitch; add formant-preserve toggle, tilt, LFO | Creature, gender swap, uncanny | Low | Low |
| 2 | **Frequency Shifter + Ring Mod** | Inharmonic shift (not pitch): metallic, bell, alien; sweeps with feedback give barber-pole effect | Hilbert allpass pair (Bode shifter), ring mod, shifter feedback | Metallic, robotic, dissonant | Low | Low |
| 3 | **Spectral Smear / Freeze / Warp** | Freeze a moment into a pad, blur spectrum across time, shuffle / mirror / stretch bins, spectral gate | STFT (2048-4096), per-bin phase handling, magnitude blur, bin remap | Ghostly, glassy, pad-from-anything | Medium | Medium (latency, phase artifacts) |
| 4 | **Resonator Bank (Instrument-ise)** | Input excites tuned resonators, so drums / voice / noise play a chord or scale | Modal / comb / Karplus-Strong bank, scale-quantised (reuse granular scales), damping, inharmonicity | Bells, strings, kalimba, "ringing" | Medium | Low |
| 5 | **Vocoder / Cross-Synthesis** | Input's spectral envelope drives an internal carrier (saw stack, noise, chord, or the input's own pitch-shifted copy) | Channel vocoder 16-32 bands, or LPC / envelope cross-synthesis, internal carrier osc | Robot choir, talking synth | Medium | Low |
| 6 | **Pitch-Track Resynth** | Track pitch + loudness, throw away the audio and rebuild with an oscillator (saw, FM, wavetable, formant-vowel) | YIN / MPM pitch tracker, envelope follower, oscillator bank, glide | Input becomes a synth voice | Medium | Medium (mono only, tracker glitches, but glitches can sound good) |
| 7 | **Partial Morph (Additive)** | Decompose into sinusoidal partials, then stretch / compress their spacing, from harmonic to inharmonic to bell, drift partials | Peak picking + partial tracking, additive resynth | Harmonic to bell-like mutation knob | High | High |
| 8 | **Tonal / Transient Split Mutator** | Separate tonal and percussive parts and mutate them differently (tonal gets shift/resonator, transient stays or gets swapped) | Median-filter HPSS on STFT (or cheap crossover + transient detector) | Keeps groove, changes body | Medium | Medium |
| 9 | **Live Mosaic** | Rebuild the live input from grains of its own recent past, matched by spectral similarity (concatenative) | Reuse 20 s ring, centroid / MFCC-lite matching, grain scheduler | "It is made of itself", collage | High | Medium (CPU for matching) |
| 10 | **Neural timbre transfer** (RAVE / DDSP) | Real timbre transfer, voice to violin | ONNX runtime + trained model | Most "wow" | Very high | Very high: model licensing, realtime latency, plugin size. Not recommended for v1 |

## Suggested test order

1. **#2 Frequency shifter + ring mod** and **#1 Formant Mutant**: an evening each, instant payoff, fixes the "creative
   distortion" feel immediately.
2. **#4 Resonator bank**: cheapest way to get true transformation (anything becomes pitched), and reuses scale code.
3. **#3 Spectral freeze/smear/warp**: the "texture" card; unlocks #8 later since it shares STFT plumbing.
4. **#5 Vocoder** and **#6 Pitch-track resynth**: both resynthesis answers; build one first (vocoder is more forgiving).
5. #7, #9: only if 1-6 leave an itch. #10: parked.

## Proposed way to test "all of them"

A throwaway spike, not product code: a small offline tool in `Tests/` or `Tools/` that renders each candidate over a
set of source clips (voice, drum loop, guitar, noise) to WAV files, plus a parameter sweep, so you can listen to all of
them in one folder and pick winners before any GUI card exists. Winners then go back through design, then become rack cards.

## Open questions

- Which sources matter most (vocals, drums, full mixes, synths)? Decides if mono pitch-tracking (#6) is viable.
- One card with a "mutation type" selector, or separate cards per technique? (Rack currently uses one card per effect.)
- CPU budget per card, and is a few hundred ms of latency acceptable on a creative card?

## Addendum: ideas found by web search (2026-11-27)

Market check shows spectral morphing / cross-synthesis is hot right now, which confirms #3, #5 and #9 are relevant:
BlepFX Spectra (vocoder / formant / spectral morph, 4 algorithms, $25), Dystopian Waves NEUON (cepstral morph + vocoder,
separate formant and texture morph), Lese Fletcher (spectrum of the input as a slowly smoothing target), Zynaptiq Morph
Pro (incl. granular "style transfer" = our Live Mosaic), SoundMorph Dust (granular + convolution with non-reverb IRs).

| # | Name | What it does | Why it fits MELTIT |
|---|------|--------------|--------------------|
| 11 | **Donor Imprint** | Impose the spectral fingerprint (cepstral envelope + texture) of a built-in "donor" sound on the input: tape hiss, a vowel, a bell, a room tone | Cross-synthesis without a sidechain; donors can be cassette-themed. Ament Spectral Morphing Workstation does this with a recorded donor buffer |
| 12 | **Spectral Drift** | Input spectrum becomes a target that the output slowly chases (time-smoothing in the spectral domain) | One knob, very musical, cheap once STFT exists (shares #3 plumbing). Cf. Lese Fletcher |
| 13 | **Material Convolver** | Convolve with non-reverb impulses (glass, tubes, water, metal plates, speaker cones) instead of rooms | JUCE already ships a convolution engine; the IRs are the sound design. Cf. SoundMorph Dust |

Sources: [Spectra](https://www.kvraudio.com/news/blepfx-releases-spectra---spectral-morphing-plugin-vst3-au-and-clap-68653),
[NEUON](https://sonicstate.com/news/2026/09/28/spectral-sound-morpher/),
[Lese Fletcher](https://synthanatomy.com/2026/07/lese-fletcher-a-unique-spectral-fx-plugin-based-on-smoothing-time.html),
[Morph Pro 3](https://www.soundonsound.com/reviews/zynaptiq-morph-pro-3?amp),
[Dust](https://www.soundonsound.com/reviews/soundmorph-dust).
