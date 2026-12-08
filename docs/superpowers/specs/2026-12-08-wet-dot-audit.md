# The Wet dot, audited across every card — 8 December 2026

## The complaint

> and wet signal contains the dry in these, not sure if its impossible to separate or whatever but recheck
> them > Paradox, riptide, sonic cell, destructor

## How the dot is supposed to work

A card does not hand the rack a wet signal. It hands it one signal, with its own Mix already applied. The rack
recovers what the card *added* by subtraction:

```
wetOnly = (frame - aligned) + aligned * cardMix
```

`frame` is what the card returned; `aligned` is what the card was given; `cardMix` is the card's whole depth.
If the card's output is `aligned·(1 − mix) + wet·mix`, the identity is exact.

**`aligned` is the card's input delayed by the card's own latency.** That is the part that is easy to get
wrong, because a card that is late and does not say so still *sounds* right — the error appears only on the
dot. Subtracting a live input from a delayed output is a comb filter, and what comes out of the comb is the
dry, sitting in the Wet dot where no dry should be.

## What the audit found

| card | verdict |
|---|---|
| **Paradox** | **Bug, fixed.** Its depth is Recast × Mix, but `cardMix()` reported only the Mix, so at any Recast below full the dot was handed the whole input. Fixed at `4568021`. |
| **Destructor** | **Bug, fixed here.** See below. |
| Riptide | Correct. Only its Mix crossfades, and it adds no latency. |
| Sonic Cell | Correct. It declares its latency and the rack aligns against it. |

What the user hears on Riptide and Sonic Cell is not dry leaking into the wet: both cards *process* the whole
signal rather than adding something beside it, so their wet is a treated copy of the input, and a treated copy
of a sound still sounds like that sound. That is the card working, not the dot failing.

## The Destructor

Its shaper runs at four times the sample rate behind linear-phase half-band filters, which delay it by about
**16.5 samples**. The card knows this — its own Mix crossfades against a dry it has delayed by exactly that
much (`dryLine` in `Destructor.h`). The rack did not, because `alignedDry` was only ever prepared for the five
cards that are late by thousands of samples, and sixteen and a half looked like nothing.

Measured, at 48 kHz, through the whole plugin with Warbler off, Dry dot 0 and Wet dot 100, reading the
wet-only output at the input tone's own pitch as a fraction of that tone:

| tone | Mix 0 (before) | Mix 0 (after) |
|---:|---:|---:|
| 220 Hz | 0.47 | **0.000** |
| 725 Hz | 1.41 | **0.000** |
| 1450 Hz | **1.995** | **0.000** |
| 2900 Hz | 0.026 | **0.000** |
| 4350 Hz | 1.960 | **0.000** |

With the card's Mix at **zero** — doing nothing at all — its Wet dot carried up to **twice the input**. The
shape is the comb's own: a null at 2900 Hz, which is 48000 / 16.55, and peaks at the odd half-multiples either
side of it, where the live and delayed copies are in antiphase and the subtraction doubles instead of
cancelling.

### The fix

`Destructor::latencySamples()` returns 16.5, and the rack prepares a line for it like the five late cards.
`AlignedDry` now takes a `double` and reads its ring with a one-tap linear interpolation, because rounding
16.5 to 16 or 17 leaves half a sample of exactly the error the line exists to remove.

After: wet-only level is **0.000 at every tone with Mix at zero**, and scales linearly with Mix — 0.43, 0.87,
1.73 of the input at Mix 25, 50 and 100 (above 1 because the drive adds gain, which is the card's job).

## The test that would have caught both

`verifyWetDotsCarryNoDry()` in `Tests/test_transport.cpp` makes one claim about every card that has a Mix:

> With that Mix at zero the card adds nothing, so its Wet dot must be silent.

It drives the whole plugin with four tones spread over the band — so a comb cannot hide in a null the way a
single tone can — and reads the last second, long after any card's entry fade, latency and smoothing. Cards
with no Mix of their own (Warbler, Shiver, Bitrot, Tonewheel) are skipped: their output *is* their effect and
there is no setting at which they add nothing.

Verified to fail against the unfixed Destructor (0.305 against the input's 0.198 — 154 %) and to pass against
every one of the twenty-one cards that has a Mix, the worst residue being 9.4e-9.
