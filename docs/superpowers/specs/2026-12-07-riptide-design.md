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
| Tilt | −100…+100 % | which end of the spectrum is slowed and which is sped up. Negative drags the lows, positive drags the highs. |
| Reverse | 0–100 % | how many of the bands run backwards, taken from the top of the spectrum down. |
| Span | 20–250 ms | how far a band may drift before it is pulled back regardless. |
| Catch | choice | what pulls a band back: its own transient, or a tempo division. |
| Grip | 0–100 % | how hard the pull is — a snap at 0, a glide at 100. |
| Mix | 0–100 % | |

Featured on the card's face: Spread, Tilt, Reverse, Mix. Catch is the header selector.

## Memory

Twenty-four bands, two channels, 250 ms at the highest supported rate: about 2.3 MB per instance, 18 MB for a rack
holding eight copies. Allocated once in `prepare`, never on the audio thread.

## Still to decide at implementation time

- Whether the per-band onset detector should share the envelope follower the rack already has, or get a simpler
  one of its own. A band is one sixth of an octave wide, so a plain fast-attack/slow-release pair compared against
  its own running mean is probably enough.
- Whether the read interpolation needs more than linear. A band is narrow, so linear interpolation's own low-pass
  is mild inside the band — but at speed 4 it is four times as mild, which may need a Hermite read on the top
  bands.
