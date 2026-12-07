# SONIC CELL: the corrections

**Date** 7 December 2026
**Status** built
**Files** `Source/Dsp/SonicCell.h`, `Source/RackProcessor.cpp`, `Tests/test_spectral.cpp`
**Supersedes the relevant parts of** `2026-12-07-sonic-cell-design.md`

The card was built to the specification and still did not do what it claimed. Seven faults, found by reading it
against its own promises. Six are fixed; the seventh was an audit and all six of its items turned out to be real.

## The defect table

| | Defect | What it did | Fix | Test |
| --- | --- | --- | --- | --- |
| SC-01 | The broadband envelope term was added to every band *before* `removeWeightedMean` | For any non-zero total weight, centring removes a constant exactly. The envelope transfer the card advertised did nothing beyond rounding error. | The scalar envelope correction is worked out and applied **after** the spectral centring, bounded to ±9 dB, with its own smoothing. | `cellEnvelopeTransferSurvivesCentring` |
| SC-02 | `shapeDb` was mean-centred; motion was taken from it against *uncentred* frames, and `descriptorDistance` compared centred against uncentred | The removed mean stayed inside the motion as a constant offset — a frequency-independent gain pretending to be spectral movement — and the donor ranking moved with the input level instead of the timbre. | `Cell` now holds `rawShapeDb` (`Sraw`) as well as the centred descriptor. Motion is `R(t,b) − Sraw(b)`. Both shapes are centred against the same weights before any comparison. | `cellDependsOnWhatItHeard`, `cellMotionIsNotTheStaticShape` (existing, now meaningful) |
| SC-03 | `stage()` bucketed frames by `expectedLength`, a guess made before the event started | Anything longer than the guess piled into the last step; anything shorter left a neighbour's value repeated. A steady rise came back with its second half flat. | A bounded 72-frame buffer carries each frame's real sample position. On commit the 16 steps are resampled off the measured duration, and `stepSupport` records how far each step had to reach for a real observation. | `cellTrajectoryUsesTheRealDuration` |
| SC-04 | `level` came from unnormalised FFT power and was compared against −75 | The reading sat about 57 dB high, so **nothing was ever quiet**. The card filled its memory with room tone and reshaped music by it. | The offset is *measured* at `prepare` by running unit-RMS noise through the same window and transform. `level` is now true dBFS power; the silence gate is −64 dBFS with hysteresis to −58, and a cell below −70 is never committed. | `cellLevelIsCalibrated`, `cellDoesNotLearnFromSilence` |
| SC-05 | The Evolve chain sampled the whole bank while donor selection obeyed `memory` | Generations could evolve through cells Memory had already excluded. | One eligible list, built in `choose()` under the Memory policy, used by the donor choice and by every generation. | `cellEvolveStaysInsideMemory` |
| SC-06 | Confidence was a band's share of total power, and the motion correction used the *timbre* donor's confidence | Share of power rewards whichever band is loudest and suppresses every useful weak harmonic, so the card could only reshape the fundamental. And it read one cell's support for another cell's numbers. | Confidence is now how far a band stands above the frame's own noise floor (the quietest fifth of its bands), which is support and not loudness. Three separate confidences: recipient, timbre donor, motion donor. | existing suite; see below on defaults |
| SC-07 | Lifecycle audit | all six items real — see below | | `cellMutationFadesRatherThanSnaps`, `cellDoesNotCatchUpOnABacklog` |

## SC-07, item by item

1. **`reset()` was never called.** It was written, documented, and dead. The card now watches the transport in
   `beginBlock`, which was already handed the playhead: backwards at all, or forwards by more than a quarter of a
   second, is a jump. Stopping is *not* a discontinuity — somebody pausing to listen should not lose what the card
   has learned — but starting is, because that is where the next take begins.
2. **`reset()` was incomplete.** It cleared the bank and the buffers and left the duration estimate, the flux
   threshold, the level average, the quiet state, the band floor, the event counter and the pending donor choice
   in place. All of those are inferences about audio the card is no longer listening to. They go too.
3. **Frame-scheduler backlog.** A card out of the rack left `nextFrame` behind while `position` ran on, so putting
   it back processed every missed frame inside one audio callback. It now snaps to the latest frame the ring can
   serve whenever it is more than four windows behind, which also self-heals any other cause.
4. **An onset before the minimum duration** discarded the staging and started again, so a fast roll threw away
   nearly everything it heard. The documented policy is now **merge**: too soon to be a cell of its own, so the
   event runs on and the roll becomes one cell with several attacks in it, which is what it is. The attack
   protection still applies to each of them.
5. **Mutation through zero** cleared a possibly deep gain field in one frame. It now eases to zero and is still
   applied on the way down, so the knob *arrives* at the delayed input instead of stepping onto it.
6. **A selected donor could be overwritten.** `commit()` now steps `nextCell` past any slot the current event is
   drawing on, and `usable` is counted rather than incremented so the count cannot run ahead of the cells.

## Policies this settles

**Bass Protect turns the broadband envelope transfer off.** The two promises cannot both be kept: a broadband move
is by definition the same in every band, and Bass Protect promises the low bands do not move. A tapered envelope
would honour neither. The card keeps the one the listener asked for, and `picture().broadband` is 0 whenever Bass
Protect is on.

**Defaults.** Mutation and Punch compound. At the old 50 and 65, a card held at an attack mutated at 17.5% of
full, before the band confidences and the smoothing took their own share — and the card read as doing almost
nothing. New instances get Mutation 70 and Motion 50; Punch stays at 65 with its whole range intact. Sessions
saved before this keep their own values, because a stored parameter is restored over the default.

## What is not here

Section 4 of the brief — the anchored spectral-transport operator, with phase-continuous synthesis and tracked
upper-partial transport — is **not built**. It is a new engine rather than a correction, and the gain engine's
whole defence is that it is phase-preserving, which is what keeps a chord a chord. The corrected gain engine is
the conservative mode and the fallback the brief asks for; transport belongs in its own piece of work, behind a
third choice on `cell_mode`, which the enum is already append-only for.
