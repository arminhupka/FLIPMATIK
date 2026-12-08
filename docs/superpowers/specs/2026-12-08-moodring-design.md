# MOODRING — change the chord, change nothing else

## Why this one

The research question was: what do producers find genuinely astonishing, that they cannot already do?
The answer that survived was not an effect at all. It was an *edit* — "make this major loop minor" —
and every tool that can do it is an **offline note editor**: Melodyne DNA, SpectraLayers, RipX,
Samplab. You import the file, you wait for analysis, you drag notes, you bounce. The forum consensus
is blunt: you cannot transpose major to minor without actually rewriting the melody.

Meanwhile the whole creative-effects shelf — Portal, Effectrix, Infiltrator, ShaperBox — asks the
producer to **draw the pattern**. Nothing on that shelf derives anything from the source.

So: a real-time insert effect that changes a chord's *quality* and leaves everything else exactly
where it was. Same tempo. Same groove. Same drums. Same transients. One semitone moves and the loop
is minor.

## The mechanism

A 4096-point phase vocoder at 4× overlap (hop 1024), with the overlap and round-trip gain **measured**
with a unit impulse rather than assumed — the house pattern from `Spectral.h`:

```cpp
std::vector<float> probe(2 * moodWindow, 0.0f);
probe[0] = 1.0f;
fft->performRealOnlyForwardTransform(probe.data(), true);
fft->performRealOnlyInverseTransform(probe.data());
const auto roundTrip = std::abs(probe[0]) > 1e-9f ? 1.0f / probe[0] : 1.0f;
overlapScale = roundTrip * static_cast<float>(moodHop / (squared / moodWindow) / moodWindow);
```

### Finding the notes (the part that took three tries)

To move a note you must first know which bins are a note. The obvious test — "it stands above its
neighbourhood" — **cannot work**, and this was the most expensive thing learned building the card. A
chord's partials inflate each other's local floor: an isolated sine reads about 12× its background,
while the third of a triad reads about 4× its background. No single threshold holds both, and
widening or narrowing the box mean only trades one failure for the other.

The discriminator that does work is physical rather than statistical: **a note holds its frequency
from frame to frame and noise does not.**

```cpp
if (here <= c.mag[ks - 1] || here < c.mag[ks + 1] || here < overFrame
    || here < c.mean[ks] * overLocal
    || std::abs(c.inst[ks] - c.prevInst[ks]) > steadyBins * step)
    continue;
```

`Grip` is the steadiness tolerance. It is cheaper than the box mean it replaced, and it comes with a
free benefit: **a transient is not steady, so transients are never claimed and never moved.** That is
why the drums stay put without any drum detection at all.

### Moving it (the π that was invisible to reasoning)

Three attempts failed before a measurement explained why:

1. Splitting each source bin's complex value across fractional target bins — *worse* (0.156 → 0.039).
2. One phase accumulator per partial plus a rigid lobe translation — 0.174, still wrong.
3. A diagnostic probe inside the test, which showed the ratio-1 path was exact and the moved note sat
   at exactly the right frequency **at one sixth of its level**.

The cause: **adjacent bins of a Hann-windowed partial are π out of phase** (the window's linear-phase
term). Any interpolation or sharing of raw complex values across bins therefore cancels. The lobe has
to be rebuilt analytically — magnitude from the interpolated `|X|`, which is smooth and positive and
safe to interpolate; phase from one accumulator per partial plus the window's own alternation:

```cpp
c.acc[as] = wrap(c.acc[as] + ratio * c.inst[as]);
...
const auto level = std::lerp(c.mag[below], c.mag[below + 1], part) * gain;
const auto turn  = c.acc[as] - juce::MathConstants<float>::pi
                                   * (static_cast<float>(target) - landing);
c.outRe[target] += level * std::cos(turn);
c.outIm[target] += level * std::sin(turn);
```

That one change took the moved note from **17 % to 92 %** of its proper level.

### Deciding where it goes

The twelve pitch classes are read as a chroma, the root is found (or given), and each class's degree
is looked up in the chosen mood's table of semitone offsets. A class whose offset is zero is not
touched at all — not re-synthesised, not passed through the deposit path, nothing. Only the degrees
the mood actually claims move:

```
                              1   b2   2   b3   3   4  b5   5  b6   6  b7   7
Minor      { 0,  0,  0,  0, -1,  0,  0,  0,  0, -1,  0, -1 }
Major      { 0,  0,  0, +1,  0,  0,  0,  0, +1,  0, +1,  0 }
Suspend    { 0,  0,  0, +2,  0,  0,  0,  0,  0,  0,  0,  0 }
Diminish   { 0,  0,  0,  0, -1,  0,  0, -1,  0,  0,  0,  0 }
Augment    { 0,  0,  0,  0,  0,  0,  0, +1,  0,  0,  0,  0 }
```

…and Dorian, Phrygian, Lydian, Mixolydian, Harmonic besides. `Body` decides how much of a note's
upper partials travel with it rather than staying behind. `Sift` splits the output between the notes
it claimed and everything it did not claim, so the card can be used as a chord changer (`Sift` up) or
as a separator (`Sift` down).

Whether a frame may move anything is decided from the mood and `Flip` **before** any peak is examined,
so a frame that happens to find no note cannot quietly pass itself through whole and defeat `Sift`.

## The controls

| Knob | What it does |
| --- | --- |
| `Flip` | How far towards the new quality. 0 is the card's input exactly. |
| `Grip` | How steady a partial must be before the card will claim it as a note. |
| `Body` | How much of a note's timbre travels with it. |
| `Sift` | Notes against everything else. |
| `Mix` | The rack's own blend on top. |
| `Mood` | Minor, Major, Dorian, Phrygian, Lydian, Mixolydian, Harmonic, Suspend, Diminish, Augment. |
| `Key` | Auto (read from the material) or a named root. |
| `Voices` | How many partial stacks the card will track at once (up to 8). |

## Latency

**4096 samples**, one whole window, so every output sample has all four frames over it. Reported to
the host only while the card is in the signal path, and the card fades to its live input when it is
not — the same contract Prism and Postcard keep.

## What it cannot do, stated plainly

- **Two partials closer than about 12 Hz cannot be separated.** A dense chord voiced below C2 is one
  object to the card and moves as one object.
- **Inharmonic material has no fundamental to find** and is left in the residual. That is correct
  behaviour, not a failure, and it is why drums and noise survive untouched.
- It changes a chord's quality. It does not write a new melody, and it will not turn a single-note
  line into a chord.
