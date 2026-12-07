# Riptide: one hit, pulled apart along the spectrum

Cartridge index 23, parameter prefix `riptide_`.

## The idea

Twenty-four bands. Each band has its own short buffer and its own **read speed**, which can be slower than real
time, faster, or negative. So a single drum hit does not arrive as one event: its low end plays at speed, its
midrange drags behind at a third of the rate, and its top end runs backwards. The hit falls apart along the
spectrum and then reassembles at each band's own next transient.

Nothing in the rack does this. It is specifically **not**:

- **granular** — there are no grains, no windows, no envelopes, no density. Each band is one continuous read.
- **a phase vocoder** — no FFT, no bins, no phase estimation. The bands are filters and the signal stays in the
  time domain throughout, which is why it keeps its bite.
- **a multitap or multiband delay** — a delay reads at speed 1 from a fixed offset. Here the offset *moves*, at a
  different rate in every band, and the rate can be negative.
- **a pitch shifter** — reading a band faster does raise it, but each band is shifted by a different amount and
  only while it is drifting, so the result is a sound coming apart rather than a sound transposed.

The closest honest description is a **dispersive tide**: twenty-four currents running at twenty-four speeds
through the same sound.

## The problem this design exists to solve

A read head moving at a speed other than one drifts away from the write head, and eventually laps it. Every
effect that reads a buffer at the wrong speed has to deal with that moment, and the usual answers are a click, a
crossfade, or a window — and a crossfade or a window is how you end up with a granular effect after all.

Riptide's answer: **a band is pulled back to the write head when that band detects its own onset.** The read head
resets exactly where that band is loudest and changing fastest, which is where a discontinuity is least audible.
Each band therefore has its own rhythm of resets, derived from the signal in that band, and what the ear hears is
the sound breaking up and snapping back rather than a seam.

There is a hard safety reset too, for a band with no transients in it at all: if it drifts past its buffer, it is
pulled back. With Span at its default that is a quarter of a second of drift, long enough that it almost never
fires on real material.

## The bands sum to the input exactly

The filterbank is twenty-three **complementary one-pole splits** in a cascade: each stage splits what is left of
the high side into a band and a remainder, and because the low and high halves of a complementary one-pole sum
back to their input by construction, all twenty-four bands sum to the input bit for bit.

That gives Riptide a property worth having: **at Spread 0 with no band reversed, every read head sits on the
write head at speed one, so the output is the input, exactly.** The card can always be backed out of, and that is
a test rather than a claim. It is the same trick the Clutch card's Lean and Split use.

Six decibels an octave is a gentle slope and the bands overlap heavily. That is fine here: the overlap is what
makes a transient's energy spill across several currents instead of being cut into twenty-four separate pieces,
and the exact sum means nothing is lost to it.

## The controls

| Control | Range | What it does |
|---|---|---|
| Spread | 0–100 % | how far apart the twenty-four read speeds are. 0 is every band at speed one — the input. |
| Tilt | −100…+100 % | which end of the spectrum runs ahead. At 0 the midrange runs ahead and both edges drag. Positive runs the highs ahead and drags the lows; negative does the opposite. |
| Reverse | 0–100 % | how many of the bands run backwards, taken from the top of the spectrum down. |
| Span | 20–120 ms | how far a band may drift before it is pulled back regardless. |
| Catch | choice | what pulls a band back: its own transient, or a tempo division. |
| Grip | 0–100 % | how hard the pull is — a snap at 0, a glide at 100. |
| Mix | 0–100 % | |

Featured on the card's face: Spread, Tilt, Reverse, Mix. Catch is the header selector.

## Memory

Twenty-four bands, two channels, 120 ms: about 1.6 MB a copy at 48 kHz, so about 12 MB for the rack's eight
copies. Allocated once in `prepare`, from the session's real sample rate rather than the highest one supported, so
a 48 kHz session does not carry a 96 kHz rack's memory. Nothing is allocated on the audio thread.

120 ms rather than the 250 ms first sketched: eight copies of 250 ms came to 50 MB, and a band at the slowest
speed already lags 120 ms behind after 160 ms of audio, which is far more smear than the effect needs.

## What was settled while building it

- **The onset detector is the card's own**, not the rack's envelope follower: a fast follower (2 ms) rising 1.8×
  over a slow one (80 ms), with a 30 ms refractory, per band per channel. A band is narrow enough that this is
  enough, and it keeps the detection where the drift is.
- **Linear interpolation on the read.** A band is narrow, so the interpolator's own gentle low-pass sits mostly
  outside the band's content. Hermite was left for later if the top bands ever sound dull at speed four.
- **Tilt at zero is not "nothing".** At Spread 1 and Tilt 0 the midrange runs ahead and both edges drag, so the
  sound comes apart from its centre; Tilt then slides that shape to one end or the other. Spread, not Tilt, is
  what makes the card neutral.
- **`bandSpeed()` is exposed** so the tests can state the mechanism exactly rather than inferring it from a
  drifting read head, which is two sawtooths and tells you nothing at an arbitrary moment.

## What the tests check

| Test | What it would catch |
|---|---|
| `riptideSpreadZeroIsTheInput` | the twenty-four splits summing back to the input, with every head at speed one |
| `riptideMixZeroIsDry` | Mix 0 leaving the sound alone at the extremes of everything else |
| `riptideSpreadAndReverseBothBite` | Spread doing something, and Reverse doing something Spread was not already doing |
| `riptideSpeedsAreWhatTheyClaim` | every band at exactly real time at Spread 0; Tilt's two ends and its middle; and the sign of Tilt being audible |
| `riptideReversesFromTheTopDown` | Reverse taking bands from the top of the spectrum, not the bottom |
| `riptideSurvivesEverything` | silence, DC, over-scale impulses, full-scale square, denormals, three catch modes, every extreme |
