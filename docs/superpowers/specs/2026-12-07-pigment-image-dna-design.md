# Pigment: a photograph as a sound

Cartridge index 21, parameter prefix `pigment_`. The only multicolour card in the rack.

## The idea, and the part that is easy to get wrong

Drop a photo on the card and it changes the sound. The trap is that this is the kind of feature that
ends up being a random-number generator with a picture on the front: load an image, hash it, jiggle
some knobs. Nobody can hear the photograph in that, so nobody uses it twice.

For this to be worth having, two things have to be true:

1. **The same photo must always give the same sound**, on any machine, in any session.
2. **A listener must be able to reason about the mapping.** Looking at the picture, they should be
   able to guess roughly what it will do, and be right.

So the image is reduced to an explicit, documented **DNA**, and every part of it drives one thing.

## The DNA

| Field | How it is measured | What it drives |
|---|---|---|
| `hue[12]` | the image's hue histogram, each pixel weighted by its saturation and its luminance | which of twelve bands ring, and how loudly |
| `scan[32]` | mean luminance of each of 32 columns, left to right | a window that sweeps the bands in time |
| `brightness` | mean luminance | where the whole band profile sits |
| `saturation` | mean saturation | how sharply the bands ring (their Q) |
| `contrast` | standard deviation of luminance | drive into the bank |
| `edges` | share of pixels whose luminance differs sharply from the next | how much the scan steps between columns rather than gliding |
| `accent` | the dominant saturated colour | the card's screen, so it takes on the photo's colour |

### Red is low, violet is high

The hue wheel is mapped to the audio band the way light maps to wavelength: **red, the longest
wavelength, drives the lowest band; violet, the shortest, drives the highest.** Twelve bands, log
spaced from 80 Hz to 10 kHz.

This is the whole reason a listener can predict the result. A warm orange sunset rings low and thick.
A cold blue-green photograph rings high and glassy. A red-and-cyan photograph rings at both ends with
a hole in the middle. None of that needs explaining once it is heard once.

### The scan is what makes it an instrument rather than an EQ

`scan[32]` is the picture's luminance read left to right. A position moves through it at a tempo
division, and the column's brightness picks a **centre band**: a dark column rings the low bands, a
bright column rings the high ones. So the photograph is played — a skyline becomes a sequence of
resonances in the shape of its skyline, in time with the track.

`Scan` blends between the whole hue profile ringing at once (0) and only the column's band ringing
(1). `Focus` sets how narrow that window is. `edges` decides whether the position glides between
columns or steps, so a hard-edged graphic plays as a sequencer and a soft gradient as a sweep.

## What is stored

The **DNA, not the file path**. It is about 50 numbers, written into the session as text next to
`shapeCurve`, which means:

- a session opened on another machine sounds right with no missing-file dialogue;
- moving or deleting the photo afterwards does not break the session;
- the plug-in never holds a file handle or a bitmap it does not need.

The image is read once, on the drop, by the editor — image decoding is a UI job and has no business
on the audio thread. The editor hands the processor the finished DNA, exactly as the SHAPE curve is
handed over today.

## The screen

Twelve bars in their own hues, at the heights the DNA gives them, washed with the photo's dominant
colour, and the scan position running across them. That is the DNA itself drawn, so it is always
what is actually being heard — including after a session reload, when the original file may be long
gone.

## Deliberately not done yet

- **The DNA as a modulation source.** The strongest version of this feature is an `IMAGE` jack
  beside LFO 1, LFO 2 and MACRO, so the scan could drive any knob in the rack rather than only this
  card. That is the obvious next step and would not change anything written here.
- **Showing the photo itself** on the screen while it is still on disk. The DNA bars are honest at
  all times; a thumbnail would be prettier but would disagree with the sound after a reload.

## Numbering

A twenty-first module again moves where the second copy of each cartridge starts, so the state
version goes to 17 and racks saved at 16 are renumbered on load by the same rule as every cartridge
added before it.
