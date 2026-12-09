# FLIPMATIK — False Memory given real voicing, Molting's clicks found and fixed, FERAL and ALLOY built. 9 December 2026 (second pass)

Everything is local on `feature/flipmatics-preset-category`. **Nothing pushed to Armin's repository.**

All **thirteen** suites pass. The build to open:

```
~/Library/Audio/Plug-Ins/VST3/FLIPMATIK LAB.vst3
```

---

## 1. False Memory: why every generation sounded the same, and what it has now

You heard one sound — "some kind of repetitive reversed thing" — no matter which generation came up. That was
real and it had one cause: **every event was rendered through the same granular path with the same grain
size, and the pitch recipe never left a whole tone.** The card had plenty of variety in *which* events it
chose and *where* it put them, and almost none in *what they sounded like*.

Five controls are new. Three change the generation you are already hearing, so a knob move is audible without
pressing Generate; two are recipe-time and take effect on the next generation.

| Control | What it does | Measured |
| --- | --- | --- |
| **Texture** | Grain size, from short and granular to long and smooth | crest 5.77 short against 7.53 long |
| **Tone** | The voice's brightness, dark through bright | brightness moves **248x** while the level moves 3.1x |
| **Reverse** | How much of an event plays backwards, weighted to the end of a phrase | 8.46 → 6.30 → 2.84 → 0.12 across the knob |
| **Range** | How far the pitch recipe may move | — |
| **Interval** | Which intervals it may pick: chromatic, fifths, octaves, a scale | chromatic at 24 st gives **12 distinct intervals**, widest 1200 cents |

Two things worth knowing about the measurements. Tone moving the brightness by 248x while only moving the
level by 3x is the point: it is a voicing control, not a filter sweep that gets quieter. And the stretch stays
clean — x2 and x4 both keep a purity of 0.999 and the pitch within 0.2 Hz of 220, so a long Texture does not
smear the note it was given.

---

## 2. Molting's clicks

Found, and it was not where I first looked. Three things that *sounded* like plausible causes measured as
making no difference at all, byte for byte: orphaning a voice on a new bank, orphaning its fragments, and
holding the render open while a shed voice finished. I stopped guessing and instrumented it.

**The cause was in the shared capture layer, not in Molting.** `EventCapture::commit()` swapped a new phrase's
audio into the buffer that every live voice and fragment was still reading from, and when that phrase was
silent it swapped in a buffer of *silence* — while leaving the bank's identity unchanged, so the card was
never told anything had happened and nothing was faded. It measured as a step of **37x the local slope** at
−9.8 dB, landing on the exact sample of the bar line.

Two fixes, both in `Source/Dsp/EventCapture.h`:

- **A phrase with no events in it is not a bank.** `commit()` now refuses it and leaves the previous one
  standing. A bank is its audio, its events and its identity together: all three change, or none do.
- **`write()` now reports whether the bank *changed*,** not whether it *has* events. It used to return
  `eventCount > 0`, which is true again on the next boundary after an unchanged bank — so the card re-planned
  material it had already planned.

This fix is shared with False Memory, which reads the same layer.

**Where it stands now:** no step anywhere in any fixture is more than **4.97x** the local slope. A click is
8x; an injected reference step scores 17x. That includes a 3x3 mutation and scatter sweep, a sustained
four-tone fixture with 2.6 s of tail, and the single-event case. The detector is a permanent test, with a
self-check that injects a known step so it cannot silently stop working.

### Molting, re-reviewed

Every control is now measured end to end and guarded: scatter 0.30, lifetime 1.39, stages 1.24, mutation 1.68.
None of them is a dead knob.

Two correctness bounds went into the grain engine while I was in there. A grain now locks to the **running**
grain's position in the source's **local** period rather than to the phrase's average, and a grain may not be
longer than the material it reads (`span.length / |step|`). Both measured neutral on the existing fixtures —
they fix cases those fixtures do not reach — and both are kept with the reasoning written at the code.

---

## 3. FERAL

Your sound plays an unstable instrument: three coupled nonlinear resonators, driven by the incoming waveform.
A harder push does not just get louder, it bends and changes colour, and enough pressure breaks the couplings
between the nodes into a different arrangement.

**The model is verified, not asserted.**

- The integrator (implicit midpoint, bounded Newton, analytic Jacobian) tracks an **RK4 reference at h/64 to
  9.0e-06** of displacement over 2400 samples.
- Unforced energy falls from 52178.6 to **7.3e-14** in a second, and the worst single step **rose by 0**.
- **72 settings at full drive: worst solver residual 1.0e-09, 0 fallbacks, 0 faults.** The fallback path (retry
  as two half steps, then trim the forcing) exists and is counted, and nothing has needed it yet.
- A second of full-speed automation on a ringing network left 3.4e-14 of energy from 89967, with 0.65 of
  accounted parameter work. Moving the knobs does not pump the model.
- Five hostile fixtures peaked at 3.97 with **0 protective resets**.
- The alias floor is **at the −100 dB reporting limit at every oversampling factor measured (1x, 2x, 4x, 8x)**.
- Block size is exact: **0** difference across 16, 240 and 1024, and **0** away from the input at Mix zero.
- Across 27 settings the output sits between **−18.0 and +13.7 dB** of its input, peaking at 2.96. It is usable
  without touching the trims.
- **4.6 % of one core** for one stereo card at the most expensive setting (21.7x realtime), **0 reported
  latency** — the band limits are minimum phase, so the card pays in phase rotation rather than in delay.

**Two things were measurably wrong on the way and are fixed.**

*Obedience was a volume control wearing a character control's name* — 185x at first, then 26x. Forcing, drive
and damping were all moving together and the damping alone is worth 1/(2ζ) of output. The ranges are narrowed
and the normalisation now compensates an *effective* damping that includes the nonlinear drag at a declared
displacement. Every control is now measured on **level-matched** renders with the level ratio reported beside
it: obedience 1.00 at 3.6x, body 1.27 at 2.4x, tension 0.77 at 1.4x, family 0.94, root 0.93. And Obedience is
not a dry/wet: at full obedience the wet correlates **0.66** with the dry.

*Fracture was nearly a dead knob* — 0.12 end to end, which is the number Sonic Cell's dead controls were
scoring. Two causes, both fixed by measurement:

- The pressure threshold never came down far enough. A sustained note at a normal level only reaches about 0.6
  of full pressure (0.05 → 0.19, 0.3 → 0.58, 0.8 → 0.78 measured), so even at the top of the knob the network
  did not break. The threshold now reaches 0.15 at the top, where any real note breaks it, while a 0.25 ms
  tick (0.08) still does not. One shared mapping serves the card, its face and the test.
- The couplings were too weak for the topology to matter. At 0.45 a node's own stiffness dominated the tie
  (node three is nine times stiffer than the reference). At **1.9** the Fracture sweep moves the level-matched
  render by **0.51 at a level ratio of 1.24**. The same change is what makes the card amplitude-dependent
  rather than merely distorted: the upper-against-lower balance between a quiet and a loud excitation moves
  1.27x at 1.4, **2.11x at 1.9**, and back to 1.47x at 2.4 — past about two the nodes move as one body. 1.9 is
  the top of that curve, and both numbers are asserted so a change that flattens either one fails.

One test premise of mine was simply wrong and is now documented rather than papered over: a loud transient
*does* trip the fracture, because the pressure follower's 120 ms release carries it past the 30 ms dwell. That
is the intended behaviour. What the dwell and the gap are for is chatter, and that is what is measured: **0
topology changes in two seconds balanced on the threshold.**

---

## 4. ALLOY

Hear what the frequencies make *between* themselves. The card splits the sound into four regions, pairs them
up, and keeps only what each pair creates together — discarding everything either region would have produced
alone.

The mechanism is a pairwise residual, `I(a,b) = F(a+b) − F(a) − F(b) + F(0)`, and it is exact:

- **The algebra holds to 1e-15.** A linear curve gives 1.3e-15 (nothing, correctly), a square gives the
  predicted `2ab`, a cube the predicted `3a²b + 3ab²`, and one side silent gives **exactly 0**.
- **It is not saturation.** Level-matched, the interaction differs from plain drive by 1.46 and from
  independent per-band drive by 1.67, and at the chord's combination frequencies it holds **2.35x** the
  content either of those does.
- **A single band gives −9.3 dB of its input where a chord gives +1.0 dB**, and silence gives 0. There is less
  interaction in one region because there is less to interact.
- **Bias is what admits the difference tones.** With no Asymmetry, `f2−f1` and `f2+f1` measure 1.9e-07; with
  full Asymmetry, 0.15 — a factor of **762,000**. The odd product `2f2−f1` is there either way, as it must be.
- At the bottom of Reaction the interaction is 60.2 dB down **with no compensation**.
- Alias floor **−68.4 dB at 1x, −81.9 at 2x, −86.6 at 4x, below −100 at 8x**.
- Block size exact: **0** across 16, 240 and 1024; **0** at Mix zero and **0** at Purity zero (the untouched
  original is bit-exact, not a reconstruction).
- Graph changes do not step: the worst step with two abrupt graph jumps is **identical** to the same fixture on
  a fixed graph, which is the only honest way to measure it — a chord's own attack scores about 8x the local
  slope by itself.
- Ordinary material needs **0** output protections. The hostile set (a +12 dBFS noise fixture with another
  12 dB of input trim and 12 dB of output trim on top) does, and the count is reported rather than hidden.
- **2.8 % of one core** for one stereo card at the most expensive graph, **0 reported latency**.
- Every control audible on level-matched renders: weight 1.50, asymmetry 1.68, purity 1.37, reaction 1.27,
  connections 0.67. Stereo stays separate.

The make-up gain was recalibrated down (2.6 → 1.2): at 2.6 a four-note chord came out 7.8 dB *louder* than it
went in, which put ordinary material within reach of the output protection.

---

## Shared: `Source/Dsp/Cascade.h`

Both new cards needed band limiting and ALLOY needed a crossover, so there is one small shared header:
prewarped Butterworth cascades of any even order, and an LR4 crossover built as two cascaded Q=0.7071
sections. (Not a 4th-order Butterworth — those are Q .541 and 1.307, which do not sum flat.)

Both cards are **minimum phase with zero reported latency**, deliberately. A linear-phase halfband steep
enough to reconstruct to 20 kHz costs about 45 input samples each way and would mean wiring both cards into
the rack's dry-alignment and latency compensation. The price is paid instead by bounding what the nonlinearity
is allowed to see, and the alias floor is then *measured* at four oversampling factors rather than assumed.

---

## Integration

Both cards are appended everywhere: effect names, parameter enum and id list, module enum, modulation targets
and names, tap/feed/dot/mix/active tables, presence, pictures, the process switch, the generator, the art.
**No existing index moves**, so a saved session keeps pointing at the cards it was pointing at.

FERAL and ALLOY open a **fourth** dot-target run — the third was closed the moment knob targets were appended
after it. `dryDotTarget()` now has four branches and each one is pinned by its own named `static_assert`.

State version is **28**. Both literals moved together.

Ten audition presets, five per card — Strained Wire, Feral Low, Bent Chrome, Pressure Voice, Thin Ring;
Black Keys, Broken Bell, Throat Circuit, Chrome Dust, Undertone. **Nobody has heard them.** They are places
to start listening, not tuned settings.

### The faces

Each card has its own screen, its own palette that no other card uses, and its own label art, drawn to show
the mechanism rather than decorate it.

- **FERAL** — hot ember over rust. The screen is the network itself: three nodes in a triangle, the coupling
  between them drawn as the lines that carry it, a line thinning to nothing as it is let go, and pressure
  along the bottom **with both thresholds marked**, so the hysteresis is visible rather than mysterious. The
  label is the same network with one coupling released, the nodes shown displaced off the faint lattice of
  where they would rest.
- **ALLOY** — cold steel over deep navy. Four bars for the four regions, and an arc over every connected pair.
  The arc's *weight* is the edge in the graph; its *brightness* is what that pair is producing right now. The
  difference between the two is the useful part: an edge can be wide open and contributing nothing because one
  of its bands is empty.

A pre-existing bug surfaced here too: the plate-radius tables in `face()` and `inspectorPlate()` were short of
their declared size again, which reads a zero out of the tail and squares off the corners. Both now have the
new entries and both already carried a `static_assert`, which is what caught it.

---

## What I have not done

- **No audition.** Neither new card has been heard on real material, and I am not going to tell you how they
  sound. Everything above is measured. The judgement is yours — that is what the lab build is for.
- **The ten new presets are untested by ear**, as above.
- **Shifty still loses about 3 dB broadband and 6.5 dB an octave up.** Reported three times now, still open.
- **TIME DEBT still does not persist its accepted plan across a session save.** `Lock` covers a session only.
- **Sonic Cell's two surviving modes sit 1.38 dB apart** at middle settings. Measured, not judged.
- **The licence secret is still hard-coded at `CMakeLists.txt:165`** (pre-existing, from `4417111`). It belongs
  in an environment variable or on the cmake command line. Your call, and I have not touched it.
