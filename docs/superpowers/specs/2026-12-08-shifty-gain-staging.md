# Shifty's gain staging — 8 December 2026

## The complaint

Shifty at Mix 100 % was about 18 dB quieter than its input. That was the number that got reported; it turned
out to be one point on a much wider curve.

## What was actually happening

Measured against its own input, at Mix 100 %, driving `rack::PitchShifter` directly at 48 kHz and comparing
the RMS of the second half of a one-second render:

| semitones | 400 Hz tone | voice (20 harmonics, two formant bumps) | white noise |
|---:|---:|---:|---:|
| −24 | +4.9 | **+9.2** | +3.1 |
| −19 | +4.0 | **+11.2** | +1.6 |
| −12 | +0.5 | **+11.1** | +0.2 |
| −7 | +3.4 | +5.4 | −1.0 |
| −3 | +1.2 | +0.9 | −2.2 |
| 0 | 0.0 | 0.0 | 0.0 |
| +3 | −2.6 | −1.9 | −4.4 |
| +7 | −11.5 | −4.6 | −5.7 |
| +12 | **−18.8** | −4.2 | −6.5 |
| +19 | **−37.1** | −6.4 | −9.9 |
| +24 | **−50.5** | −8.6 | −11.6 |

So the card's level ran over **61 dB**, and which way it went depended on the direction of the shift and on
what you fed it. Down an octave on a voice was 11 dB too loud. Up two octaves on a tone was 50 dB down — not
an effect, silence.

## The cause: the formant round trip is not a round trip

`frame()` flattens the spectrum and puts an envelope back:

```cpp
const auto flat = c.mag[k] * std::exp(-c.logEnvelope[k]);   // divide the envelope out at the source bin
c.synthMag[target] += flat;                                  // move it
...
const auto envelope = std::exp(envelopeAt(c.logEnvelope, j / formantRatio, bins));
const auto magnitude = c.synthMag[j] * envelope;             // multiply an envelope back in at the target bin
```

The envelope is divided out at the bin the partial came **from** and multiplied back in at the bin it moved
**to**. Those are two different points on the curve, so the pair only cancels when the curve is flat.

And a cepstral envelope of sparse material is not flat — it is not an envelope at all. It follows the partials
themselves. For a 400 Hz sine the "envelope" is a bump at 400 Hz, so a note moved to 800 Hz reads the envelope
where there was no sound, and arrives gutted. Moved *down* to 200 Hz it reads the skirt of that same bump and
arrives too loud. That is the whole table: the error is the slope of a phantom envelope between two bins, and
it grows with the distance between them.

This also explains the columns. White noise has a genuinely flat envelope, so its column is untouched by the
problem (and by the fix — see below). The voice sits in between: a real envelope, but one that is still
partly a comb.

## The fix

The envelope is divided out at the source bin and multiplied back in at the target bin. **Carrying the
formants along with the pitch is the one choice of mode where those are the same bin**, so it is the only
setting that is a guaranteed round trip. Every other setting re-reads the curve somewhere else.

So the mode's re-colouring is held to the level that the carried round trip would have given:

```cpp
const auto knobRatio   = exp2(formantNow / 12);                              // the Formant knob alone
const auto formantRatio = knobRatio * (mode == Follow ? ratio : 1);          // what the card applies
const auto carried      = knobRatio * ratio;                                 // the guaranteed round trip

built        = Σ_j  flat[j] · env(j / formantRatio)     // the frame as the card built it
carriedLevel = Σ_j  flat[j] · env(j / carried)          // the frame the round trip would have given
levelGain    = clamp(carriedLevel / built, 1/32, 32)
```

Properties that matter:

- **The Formant knob is deliberately left out of the correction.** Both sums are taken *through* the knob's
  own warp, so when the pitch is not moving (`ratio == 1`) the two are term-for-term identical and the
  correction is **exactly 1 whatever the knob is set to**. Tilting the spectrum is what the knob is for and the
  loudness that comes with the tilt is part of it; only the pitch move is held to account.
- **Exactly neutral in Follow mode**, where `formantRatio == carried`.
- **Exactly neutral at no shift**, so the identity case is preserved to a hair (0.00 dB measured).
- **Neutral when the envelope really is flat.** The white-noise column is unchanged to within 0.01 dB — the
  fix touches only the error it is there for.
- **The shape of the formant change is untouched** — it is one scalar per frame.
- The clamp is for frames where `built` is almost nothing; a bounded correction cannot lift the quantisation
  floor under a near-silent frame into a click.

Cost: one extra pass over the bins and one extra envelope lerp per bin. No allocation, no branching in the
inner loop.

### A first attempt that was wrong, and how it was caught

The first version held the whole frame to `Σ_k mag[k]` — the level the pitch move alone carries — with no
knob/mode split. It fixed the reported bug and **broke the Formant knob**: with the pitch standing still, a
frame tilted bright has a different total magnitude from the same frame tilted dark, so normalising the total
undid most of the tilt. `FLIPMATIK.Transport` caught it immediately — *"The Pitch card's Formant did not tilt
the spectrum"* — on a 1/h buzz with the formants up against the formants down.

Measured, on that buzz with no pitch shift, highs in harmonics 17–30, formants up against formants down:

| | ratio | level up | level down |
|---|---:|---:|---:|
| first attempt | *under 1.5, failed* | — | — |
| mode/knob split | **4.6×** | +3.4 dB | −1.6 dB |

It also showed up with a shift: on a voice an octave up, the blunt version made Formant −12 come out *brighter
and 2 dB louder* than Formant 0, which is backwards. With the split it is darker and 2 dB quieter, and +12 is
brighter and 3 dB louder — monotonic, which is what a knob should be.

### After

| semitones | 400 Hz tone | voice | white noise |
|---:|---:|---:|---:|
| −24 | −0.2 | +2.2 | +3.1 |
| −19 | −1.0 | +3.9 | +1.5 |
| −12 | −3.9 | +3.8 | +0.2 |
| −7 | +0.5 | +0.3 | −1.0 |
| 0 | 0.0 | 0.0 | 0.0 |
| +7 | −5.1 | −1.7 | −5.7 |
| +12 | −3.6 | −0.0 | −6.5 |
| +19 | −7.0 | +0.1 | −9.8 |
| +24 | −20.4 | +1.4 | −11.5 |

The voice — the case the formant machinery exists for — now holds within about 4 dB across the card's whole
±24 semitone range, against ±11 before.

## What is left, and why it was not fixed here

The residual is a different defect with a different cause, and it is this engine's own character.

`target = lround(k · ratio)` moves each bin to the nearest integer bin. A partial lives in three neighbouring
bins with a fixed phase relation between them; a move of ratio *r* spreads those three over ~3*r* bins with
nothing in the gaps. The rebuilt bins then beat against one another instead of adding up into one partial.

Two cheap fixes were tried and **falsified by measurement**:

1. **Fill the gaps** — share each source bin between the two bins straddling its fractional target. This made
   non-octave shifts *worse*: +7 went from −5.2 to −8.2 dB. Neighbouring bins given the same phase cancel —
   the same finding Moodring turned up, from the other end.
2. **Calibrate the frame in the time domain** — measure the rebuilt frame's power after the inverse transform
   and scale it back to the power that arrived. The correction came out at ≈1 for every upshift and actively
   hurt downshifts (−12 on a tone went from −3.6 to −6.0 dB). Each frame is already at the right power on its
   own; the loss is in how consecutive frames fail to cohere in the overlap-add, which a per-frame scalar
   cannot see.

Fixing it properly means moving **peaks** rather than bins and rebuilding each moved peak's lobe analytically
at its new fractional position — the technique Moodring already proves works, but a new resynthesis stage
rather than an adjustment to this one. It would change how Shifty sounds, not just how loud it is, so it wants
a decision and a listen rather than a patch applied in the dark.

Its size, measured: about 3 dB on broadband material at any shift, rising to 6.5 dB an octave up and 11.5 dB
two octaves up. On tonal material about 3.5 dB, rising at the extremes.

## The test

`shiftyKeepsTheLevelItWasGiven()` in `Tests/test_spectral.cpp` drives the engine directly and asserts:

- no shift is the input, within 0.25 dB;
- every shift in ±{1, 3, 5, 7, 12, 19, 24} holds the voice within 5 dB of its input;
- a tone an octave up is within 8 dB and is still an octave up;
- Follow is still brighter than Preserve, so holding the level has not cost the formant mode its meaning;
- with the pitch standing still the Formant knob still moves the level by more than 1.5 dB across its range,
  which is the assertion that would have caught the first attempt above.

It fails against the old engine on the first assertion it reaches (−24 semitones, +9.2 dB) and passes against
the new one. `FLIPMATIK.Transport`'s existing Formant-tilt claim is the other half of the guard.
