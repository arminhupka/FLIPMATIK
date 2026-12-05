# Tonewheel, Slurry and Bypass: design

Approved by the user in chat on 2026-12-04 (names chosen by the user; the rest are proposals the user accepted with "ok").

## Intent
The user's screenshot asked for an "Eq component" and a "filter component" as new cartridges, and for a BYPASS
button in the top bar that switches the effects off without the tape slow-down of Tape Stop.

## Goals
- **Tonewheel** (EQ, parameter prefix `tonewheel`; `eq_` is taken by the master EQ): four bands, low shelf, two peaks, high shelf. Each has Gain (+-15 dB)
  and Freq; the peaks also have Q. Plus Output. Biquads (RBJ) with smoothed coefficients.
  Featured knobs: the four Gains. Modulation targets: four Gains, Mid 1 Freq, Mid 2 Freq.
- **Slurry** (Filter, prefix `slurry`): Type (LP12, LP24, HP, BP, Notch), Cutoff (20 Hz-20 kHz, log), Resonance,
  Drive, Mix. State-variable filter, stable at maximum resonance, a soft saturator before it for Drive. Featured:
  Cutoff, Resonance, Drive. Modulation targets: Cutoff, Resonance, Drive.
- **BYPASS** button in the header beside Tape Stop. A new parameter `global_bypass`. When on, the output crossfades
  (about 20 ms) to the latency-aligned dry signal. It never touches `transport`, so there is no tape slow-down.
- Both cards behave like every other cartridge: two copies (`cart2_` prefix), a cable drives only the copy it was
  dropped on, they save and restore with presets and sessions, and old sessions still load.

## Non-goals
No built-in LFO in Slurry (modulation cables cover that). No change to the 30-card rack limit. No commit or push
without asking the user.

## Constraints
- Module count goes 17 -> 19; `moduleCount * cartridgeCopies` = 38 fits the existing 64-bit `leavingCartridges`.
- New modules go at the END of the module enum; new `rack::ModTarget` values at the END, with the destinations
  list and `modulationKnobs` extended to match. State version bumps and second-copy numbering migrates as it did
  for Pitch and Destructor.
- Card names: Tonewheel and Slurry; the parameter IDs use `tonewheel_` and `slurry_`, which never change.

## Approaches
Follow the existing cartridge pattern (DSP in `Effects.h`/own header, parameters and `renderChainFrame` in
`RackProcessor.cpp`, names in `EffectNames.h`, UI in `RackEditor.cpp`). Considered and rejected: a Slurry with its own
LFO (duplicates cables), and putting Bypass into the transport (would give the tape slow-down the user does not want).
Bypass as a separate crossfade at the output was chosen.

## Left to the builder
Exact knob layout on each card, default values, and the shape of the ramp in the Bypass crossfade.

## Changes after review (2026-12-05)
- Tonewheel's card shows four equal knobs (2x2). Both full panels carry a frequency-response screen drawn from the
  knobs (`Tonewheel::responseDb`, `Slurry::responseDb`, tested against the heard response).
- Tonewheel's full panel runs one column per band (Gain over Freq over Q), Output closing the top row; Slurry's five
  controls run in one row.
- The Randomise dice sits on the left of the dock bar, beside the power lamp.
