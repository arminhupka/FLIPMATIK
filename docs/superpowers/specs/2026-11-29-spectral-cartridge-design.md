# MELTIT: "Spectral" cartridge - design (draft for approval)

Status: DRAFT. Nothing built. Modes marked (call) are my proposals; Armin's decisions are marked (Armin).

## Intent
Add one new rack cartridge that mutates the identity of a sound in the spectral domain: freezing a moment into a pad,
smearing, drifting toward the input spectrum, bending the spectrum. Chosen after a listening spike
(`Tools/mutation-spike`), where the spectral group was Armin's favourite. (Armin)

## Goals
- One cartridge, **one card with a mode selector** (Armin: one card, not two).
- Fits the existing rack: slot / active toggle, two cartridge copies, presets, modulation routing, tempo sync.
- Sounds musical on drums, voice, full mixes, not only on test tones.

## Non-goals
- Neural timbre transfer (parked for a different plugin, see `docs/ideas/`).
- Frequency shifter, formant, resonator, donor imprint, material convolver: judged separately later.
- No second input / sidechain.

## Anti-goals
- Phasey, metallic artifacts on freeze / smear that read as a bug rather than a texture (spike versions had these).
- CPU or latency spikes when switching mode or size.

## Constraints (from the codebase)
- A module touches: parameter list and name array and slot choice in `RackProcessor.cpp`, a `Controls` struct and DSP class
  in `Source/Dsp/`, the module/prefix lists and `featured` knob table in `RackEditor.cpp` (`editorModuleCount` 11 -> 12),
  artwork (cartridge label, panel face), preset format, and `cart2_` second copy per layer.
- Real-time safe: no allocation on the audio thread, FFT buffers sized in `prepare`.
- Latency equals the STFT window; must be reported to the host.

## Approaches considered
1. **One card, mode selector (chosen by Armin).** Shared STFT engine, modes swap what happens to magnitude / phase per frame.
   Trade-off: knob meanings change with mode, so labels must follow the mode.
2. Two cards ("Pad": freeze / smear / drift; "Mangle": warp / sparse / phase). Clearer knobs, but two shelf slots and two
   code paths. Rejected by Armin.
3. One card per technique. Most focused, but fills the shelf. Rejected.

## Proposed design (call)
**Engine:** one STFT, hop = window / 4, Hann analysis and synthesis. Window choice: 1024 / 2048 / 4096 (Size knob,
~23 / 46 / 93 ms latency at 44.1 kHz). Phase handling cleaner than the spike (phase-locked updates instead of
bin-centre advance), to be tuned by ear.

**Modes (call):**
| Mode | What it does | Amount means |
|------|--------------|--------------|
| Freeze | Captures the spectrum on trigger / tempo division, holds it as a pad | hold smoothness / phase jitter |
| Smear | Peak-hold with decay across frames | decay length |
| Drift | Output spectrum slowly chases the input (log domain) | chase speed |
| Warp | Bends the frequency axis (bin remap, ratio 0.5x - 2.5x) | warp ratio |
| Sparse | Keeps only the loudest N bins | N (few = ghostly) |
| Phase | Robot (zero phase) <-> Whisper (random phase) | position on that axis |

**Knobs:** Mode, Amount, Size, Tone (post low/high shelf), Mix; Freeze also gets Rate (tempo division, reusing the
existing division table from the grain card). Featured four on the card face: Mode, Amount, Size, Mix.

**Screen:** small live spectrum display on the card (like the Grain / VHS card screens), drawn from the engine's current frame.

## Left to the builder
Exact phase-locking scheme, Tone filter shape, parameter ranges and defaults, artwork, preset set (a few factory presets per mode).

## Open questions for Armin
1. Which modes to cut or add (e.g. Scramble)? Default above has six.
2. Which presets of `4_spectral` / `6_drift` did you like most? They set the factory presets.
3. OK with 23 - 93 ms latency on this card?
