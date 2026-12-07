# Pigment: the Material engine

**Date** 7 December 2026
**Status** built
**Files** `Source/Dsp/Pigment.h`, `Source/RackProcessor.cpp`, `Source/RackEditor.cpp`, `Tests/test_spectral.cpp`

## Why there is a second engine

The card shipped with one engine, now called **Colour**: twelve resonant band-passes, log spaced from 80 Hz to
10 kHz, whose levels come from the picture's hue histogram, with a window sweeping them in time.

It is a tone control. A filter has nothing to ring with except its input, so a filter bank can only make the
partials already in the signal louder or quieter — it cannot put a partial where the signal has none. Push a dry
drum loop through it and you get the same drum loop with a different EQ curve. That is the whole of the complaint
"I don't feel any significant change on the sound", and no amount of re-weighting the histogram fixes it, because
the limit is the architecture and not the numbers.

**Material** reads the photograph as a body that rings instead. Thirty-two modal resonators, and the input's
transients *strike* them. What comes back is the body's own pitch, not yours.

## What the picture becomes

The analysis pass already walked the image on a grid of at most 256 × 256 samples for the histogram. The Material
grid is accumulated in the same pass, 32 rows × 32 columns, four bytes a cell:

| Field | From the picture | What it does to the sound |
| --- | --- | --- |
| `energy` | local luminance | how hard that mode is driven |
| `hue` | local hue, averaged as a vector | a bounded detune, ±0.17 of an octave |
| `colour` | local saturation | how long that mode rings |
| `grain` | local luminance difference from its neighbours | how much breath comes with the strike |

**A row is a mode and a column is a moment.** Row 0 is the top of the photograph and the highest mode, so the
shape you see is the shape you hear, the right way up. Columns are scan time, read at the Rate division.

Hue is averaged as a vector (cos/sin weighted by saturation) and not arithmetically, because hue wraps: the mean of
5° and 355° is 0°, not 180°.

## The modes

One resonator is `z <- c·z + x` with `c = r·e^(iw)`, output `Im(z)`. Written this way the resonator *is* its
frequency and its decay, which is what the picture gives us; a biquad's `a1` and `a2` are not.

- Frequencies are log spaced 60 Hz to 12 kHz over the 32 modes, about three semitones a step, then detuned by the
  cell's hue by at most a sixth of an octave either way. Bounded on purpose: enough for a photograph to sound like
  a struck object rather than a row of equal-tempered notes, little enough that it stays in tune with the music.
- T60 runs 20 ms to 2 s from Decay, scaled by the cell's saturation: `r = exp(ln(0.001) / (T60·fs))`.
- Tuning, decay and level are worked out once every 32 samples, the same window the Colour engine uses. Thirty-two
  exponentials and sixty-four trigonometric calls a sample would cost more than the resonators themselves, for a
  tuning that follows a scan counted in bars.

### Three ways in, and why they are scaled differently

| Path | Scaled by | Why |
| --- | --- | --- |
| the input poured through | `sqrt(1 - r²)` | a resonator's power gain for a signal that keeps arriving is `1/(1-r²)`, so this makes every mode pass broadband material at the same level whatever its decay. Without it a long ring is a narrow band, a narrow band passes almost nothing, and the card goes quiet as Decay goes up. |
| a strike | nothing | a strike deposits its energy once and the ring is what is left of it. Scaling a strike by its bandwidth made a two-second decay inaudible, which is exactly what it did until the two paths were split. |
| gated noise | `sqrt(1 - r²)` | it keeps arriving, so it is the first case. Its share per mode is the cell's `grain`. |

**Excite** trades the first for the second. At 0 the card is a resonant filter — all Colour could ever be. At 1
only the attacks strike the body.

A strike is a short raised-cosine pulse rather than a single sample: one sample is the same value in every mode at
once, which arrives as a click standing well above the ring it starts. The contact time comes from the picture's
own `edges`, 3 to 24 samples, so hard-edged graphics are struck with something hard and bright and a soft gradient
with something soft.

Onsets come from a fast envelope (1.2 ms) pulling 35% clear of a slow one (30 ms), with a 12 ms gap afterwards so
one drum hit is not counted as five. The strike's weight is the input's own level at the attack, not the
envelope's reading of it: one sample into a transient the envelope has barely moved, so taking its value would
make a loud hit and a quiet one almost the same.

### Level

Thirty-two high-Q modes will build a large peak if the music sits on one of them long enough. Below full scale the
card's output is exactly what the modes produced; above it the curve bends (`1 + tanh(x - 1)`) so the body can
never leave more than twice full scale, however hard it is rung. At Mix 0 the output is the input bit for bit, in
both engines.

## Getting the grid to the audio thread

The numbers travel through the existing seqlock. The grid is four kilobytes, far too much to read a block at a time
through atomic floats, so it travels beside them: the message thread writes it into one of four slots and bumps a
generation counter, and the audio thread copies it out only when that number has moved. A picture arrives at human
speed, so by the time the writer comes back round to a slot the reader has long finished with it. Being lapped
mid-copy would take four pictures dropped inside one audio block; if it happens the card keeps the grid it has.

## State

`pigment_engine`, `pigment_excite` and `pigment_texture` are appended after every existing parameter, so every
index a host has already learned still points at the same knob.

The grid is written into the session's `pigmentDna` string, base64, after the thumbnail, and read back only if the
field is there. **State version 20.** A session saved at version 19 or below is forced to `Colour` on restore:
a new instance gets Material, because it is the better card, but Material is a different sound and not a better
version of the same one, so a mix somebody has already balanced must not change under them.

A card with no picture in it still rings when it is struck — the grid starts flat, which is a plain struck comb.
A card that sat silent until a file was dropped on it would read as broken.

## What the tests hold

| Test | What would otherwise rot |
| --- | --- |
| `pigmentMaterialRingsOnAfterTheInput` | the whole point: struck and then left alone, the body rings on, and far longer than the band bank. |
| `pigmentMaterialHearsTheLayout` | a photograph and the same photograph flipped have the *same hue histogram*, so Colour cannot tell them apart at all. Material rings higher for the one lit along its top. |
| `pigmentMaterialHoldsItsLevel` | a flat body at Mix 100 comes back within a factor of 2.5 of its input. |
| `pigmentMaterialMixZeroIsDry` | Mix 0 is bit-exact. |
| `pigmentMaterialStaysFinite` | every corner of every knob, with a picture, stays finite and bounded. |
| `pigmentGridSurvivesASession` | the grid round-trips, and a session written before the grid existed still loads. |

The spectral tilt measure in the tests (`rms(diff(y)) / rms(y)`) is used in place of a bin reading because a bin
reading can land in a null between two modes, and thirty-two very narrow resonators are full of those.

## What was settled while building it

- The strike had to stop being scaled by `(1 - r)`. It was the first thing written and it made the whole engine
  inaudible; the ring measured seven millionths of full scale.
- The flow path had to *gain* `sqrt(1 - r²)`, not lose `(1 - r)`, or Decay doubled as a volume control.
- `PigmentControls::engine` defaults to Colour in C++ while the host parameter defaults to Material. The processor
  always writes the control from the parameter, and the older DSP tests build the struct directly — so they go on
  testing the engine they were written for.
