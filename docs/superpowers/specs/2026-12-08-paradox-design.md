# PARADOX — the card that swaps a sound's jobs

## What it is for

Every other card on the rack treats a sound's rhythm as rhythm and its tone as tone. PARADOX swaps
the two. A bar of the incoming material is measured along both axes at once, and then the axes are
exchanged: **the bar's rhythm becomes the waveform of a new instrument, and the same bar's tone
becomes the groove that plays it.**

So moving a hit inside the bar changes the *timbre* of what comes out, and brightening the source
changes the *groove*. That is the whole idea, and it is the reason the card is interesting rather
than merely another synthesiser: the producer's existing instinct — nudge the hat, filter the loop —
now reaches a place it has never reached before.

## The mechanism

### Capture (one phrase, Live Learn, zero latency)

The card listens to whole phrases. `Capture` chooses the length (1 beat, 2 beats, 1 bar, 2 bars) and
the phrase boundary comes from the host transport, so the capture is musically aligned and nothing
has to be armed or triggered. While nothing has been learned yet the card is a **clean passthrough**:
`ready` is a 30 ms smoother that is zero until the first phrase closes, and it multiplies `Recast`.
A card that had just been dropped in used to output silence for a bar; it now outputs its input.

Two measurements are taken over the phrase:

- **The rhythm, in three lanes.** Three complementary one-poles split the mono sum into low, mid and
  high so that `low + mid + high` is the input exactly. Each lane's envelope is accumulated into 256
  bins across the phrase. Those three 256-point curves are the phrase's rhythm.
- **The tone, over time.** A 2048-point analysis every 256 samples fills 64 bands, stored at 16
  snapshots across the phrase, so the card knows not only the average tone but how it moved.

### The rhythm becomes a waveform

Each lane's 256-point envelope curve is read as one cycle of a waveform. Two things have to be true
of a curve before it can be a waveform, and neither is true of an envelope:

1. **It must have no DC**, or the card emits a thump at the fundamental's period.
2. **Its ends must meet**, or the wavetable has a step in it and the step is a buzz across the whole
   spectrum, at every pitch.

Both are fixed in one pass. The mean is removed, and a linear ramp is subtracted so that the last
sample lands exactly where the first one starts:

```cpp
const auto drop = (shape[paradoxCycle - 1] - shape[0]) / (paradoxCycle - 1);
for (int j = 0; j < paradoxCycle; ++j)
    shape[js] -= static_cast<float>(shapeMean) + drop * static_cast<float>(j);
```

A mip pyramid of 8 levels is then built from the repaired cycle, each level with its top octave
removed.

### One axis for brightness and for Nyquist

`Fold` is a tone control: it chooses how much of the waveform's detail is heard. The mip level needed
to stay under Nyquist at the playing pitch is a *different* number. If those two were separate the
card would step in brightness every time a glide crossed a mip boundary. They are the same axis, and
the lower of the two wins:

```cpp
const auto allowed = juce::jmax(2.0f, static_cast<float>(sampleRate * .45) / juce::jmax(20.0f, hertz));
const auto byPitch = std::log2(allowed) - 1.0f;
const auto byFold  = folding * (paradoxDetail - 1);
return juce::jlimit(0.0f, paradoxDetail - 1.0f, juce::jmin(byFold, byPitch));
```

So a slide up two octaves gets quietly duller instead of aliasing, and `Fold` never fights it.

### The tone becomes the groove

The spectral profile is read along its band axis at a musical rate (`Scan`: 1x, 2x, 4x, 1/2x) while
the snapshot index walks the phrase. Frequency position stands in for time position. That read is
split into two musically different jobs:

- **`Pulse` is the common term.** The base-weighted mean of the three lanes' reads is the overall
  articulation, so `Pulse` is how hard the groove breathes.
- **`Weave` is the differential term.** Each lane's weight is pushed by its *own* read relative to
  that mean, bounded to two octaves of swing, so `Weave` is how far the three lanes come apart in
  time. Dividing the weights by the mean cannot cancel the groove, because the groove is carried by
  `articulation`, not by the weights.

At `Pulse 0` and `Weave 0` the learned data is not touched at all — a test asserts this, so the two
knobs cannot be the only thing making the card appear to work.

### Two gates that keep it honest

A sustained tone is not a rhythm, and a rectified sine has ripple that would normalise up into a
waveform. Two gates stop it, and both are needed:

```cpp
constexpr auto activityFloor = .08f;
const auto loudest = juce::jmax(raw[0], juce::jmax(raw[1], raw[2]));
laneGain[ls] = loudest > 1.0e-4f && raw[ls] > activityFloor && raw[ls] > .08f * loudest
                   ? raw[ls] / loudest : 0.0f;
```

The relative gate throws away lanes with nothing in them; the absolute floor throws away a lane whose
only content is its own ripple. With a steady sine in, the gates sum to zero and `learned` stays
false, so the card passes its input rather than inventing an instrument out of a held note.

## The controls

| Knob | What it does |
| --- | --- |
| `Recast` | How much of the new instrument replaces the source. 0 is the input exactly, whatever else is set. |
| `Fold` | The waveform's detail, sharing one axis with the anti-alias limit. |
| `Pulse` | How hard the spectral groove breathes. |
| `Weave` | How far the three lanes come apart in time. |
| `Mix` | The rack's own blend on top. |
| `Pitch` / `Root` | Root (a fixed note) or Follow (YIN, shared `PitchFollower`, with a 250 ms hold and a log-frequency glide so a fallback is a slide and not a jump). |
| `Capture` | Phrase length: 1 beat, 2 beats, 1 bar, 2 bars. |
| `Envelope` | Follow (the source's own level) or Carry (an onset hands the envelope a level and a bounded musical interval to hold it, so the groove can articulate in the source's gaps). |
| `Scan` | How fast the spectral read runs: 1x, 2x, 4x, 1/2x. |
| `Hold` | Freezes the learned phrase, so the instrument stops following the input. |
| `Tilt` / `Trim` | Lane balance low↔high, and output level. |

## Latency

**Zero.** The analysis is behind the output, not in front of it, which is what Live Learn buys: the
card is never late, and a phrase learned at bar 1 plays from bar 2 with no compensation anywhere.

## What it cannot do

- A phrase has to go by before anything is learned. The first bar is a passthrough, by design.
- A sustained pad with no rhythm in it teaches the card nothing, and it says so by staying out of the
  way (`LEARNING` on the screen) instead of guessing.
- `Carry` synthesises sustain from an onset's level; it never holds audio over from the source.
