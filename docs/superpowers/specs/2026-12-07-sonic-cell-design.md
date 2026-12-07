# SONIC CELL: what was built, what was chosen, what was left out

Implements `/Users/lbandy/Documents/SONIC_CELL_DSP_Component_Specification.md`. Cartridge index 22, parameter
prefix `cell_`, state version 18. The red card.

> **Superseded in part.** Seven faults were found in this build by reading it against its own promises, and six
> are fixed. Read `2026-12-07-sonic-cell-corrections.md` alongside this note: where the two disagree, the
> corrections note is what the code does.

This note covers only the places where the specification left a choice, and the places where it asked for
something this host could not give it. Everything else is as written there.

## Gates A to D are in. Gate E is not, on purpose.

The specification's roadmap puts anchored spectral transport (section 7) behind a gate: *"Do not expose unfinished
Transport mode in production UI"*, and *"Do not proceed until … audible advantage over gain-only engine"*. It is
not implemented and there is no mode for it. Two reasons beyond simply following the gate:

- The gain engine is **phase-preserving**. Every complex bin keeps its own frequency and phase and is multiplied by
  a real positive number. That is exactly why a piano chord stays that chord and a hi-hat stays on the beat — the
  properties the target genre cannot lose. Transport moves energy between bins, and the specification is candid
  that it needs peak tracking, collision handling and phase continuity to not sound broken.
- Transport's own section says it is existing published research, and that whether the combination is novel
  "must be investigated independently". There is nothing to gain by shipping its hardest part first.

If it is built later, nothing here has to change: it would be a fourth entry in the Mode list, which is append
only, with the gain engine as the documented fallback.

## Where the specification left a choice

### The window

2048 at 48 kHz, hop 512, Hann in and Hann out, overlap-adding to 1.5. The window is **scaled by sample rate**, so
it lasts the same ~43 ms at 44.1, 48, 88.2 and 96 kHz rather than halving in time when the rate doubles. Size is
fixed while playing, as the specification requires, and there is no quality switch, so the latency can never jump.

Latency is the window, 2048 samples at 48 kHz, reported to the rack's existing latency sum — the same machinery
the Prism, Convolution and Shifty cards already use, including `setPresent`, so a card that is in the rack but
powered off still accounts for its delay while it fades. It was measured with an impulse at three sample rates,
not derived from N and H; that is `cellLatencyIsWhatItSays` in the test suite.

### The channels share one decision, so they share one frame grid

The specification is explicit that stereo must use a shared gain field, because independent donor decisions per
channel make the image wobble. That forces something the other spectral cards do not do: **both channels are
transformed before anything is decided**, so the card cannot stagger its two channels across the hop the way
Prism does. Both FFTs land on the same sample. That is a real cost and it is deliberate; the alternative was a
wobbling stereo image.

Band power is the **mean of the per-channel powers**, never L+R summed. An antiphase pad cancels in a sum, and the
card would read a wide stereo mix as silence.

### Bands

32 overlapping triangular log bands from 40 Hz to just under Nyquist, normalised so the weights at any bin sum to
one. Because the bands overlap two at a time, each bin is stored with **the two bands it belongs to and their two
weights** rather than a full 32-wide weight row: the same arithmetic, sixteen times less of it, and the field is
read back out through the identical pair, so what the bins see is what the bands computed.

Bin 0 and DC are left out of the bands entirely. They carry no spectral shape worth transplanting and would drag
band 0 around.

### Events are folded into their steps as they arrive

The specification allows either a per-event frame staging buffer or on-the-fly aggregation. This does the latter:
each frame is added straight into one of the sixteen progress steps. There is therefore **no per-event frame
buffer at all** — nothing to size from the maximum sample rate, nothing to allocate, nothing to overrun on a long
note. Steps no frame landed in are filled from their nearest neighbour at commit time, so progress can be
interpolated anywhere.

### The donors are chosen three frames into an event

Not on its first sample. At the first sample the only descriptor available is the previous event's, which is what
the specification warns about; three frames in (~32 ms) the running shape is this event's. Until then the event
keeps whatever donors were already in use — the specification's "previous stable donor" — and with nothing in use
yet, there is nothing to keep, so the choice is made at once. One decision per event, latched.

The timbre donor and the motion donor are **drawn separately** from the same ranking with different salts, except
in Recombine mode where there is no motion to draw. Taking what a sound *is* from one event and how it *moves*
from another is the mechanism the specification calls non-negotiable.

### Crossfading donors

The specification asks for a 20–50 ms crossfade between donor fields. Rather than running two fields and mixing
them, the **field itself is one-pole smoothed** at about 25 ms. A new event's donors therefore arrive as a glide
in the field, which is the same audible result with one field instead of two, and it also smooths everything else
that moves — motion, progress, protection.

### Mode weights, stated explicitly

The specification says that if a mode enum is included, its weights must be written down. They are:

| Mode | static shape | donor motion | broadband envelope | generations |
|---|---|---|---|---|
| Recombine | 1 | 0 | 0 | 0 |
| Motion | 1 | the Motion knob | 0 | 0 |
| Evolve | 1 | the Motion knob | 0.25 × Motion | the Evolve knob |

So the mode says how far the card may go and the knobs say how much. Mutation = 0 is identity in all three.

**Broadband envelope transfer** is the one thing the specification offers that is nearly off: zero in the first
two modes and only a quarter of the way in Evolve. Transplanting one event's loudness contour onto another is the
fastest way to lose the groove, and trap and drill cannot spare it. It is reachable, at a bounded weight, for
people who want the card to breathe.

### Evolve

Four generations at the top of the knob, each blending at most 0.65 toward the next donor, renormalised at every
step. The chain is a deterministic sequence from the seed and the event number, the learned cells are never
written to, and the **waveform never goes round a loop** — it is all in feature space, applied in the one STFT
pass. The specification warns this simple recurrence may collapse toward an average; the renormalisation after
each generation is what keeps it from flattening, and `cellEvolutionStaysBounded` covers the level.

## Parameters

The specification's own table, with the names the rack uses: Mode, Mutation, Distance, Motion, Evolve, Punch,
Protect Bass, Bass Anchor, Memory, Freeze, Seed, Mix, plus the rack's own Tap and Feed. Four of them are on the
card's face — Mutation, Distance, Motion, Mix — and Mode is its header selector; the rest are in the inspector,
which is this rack's answer to "the internal DSP can expose more controls than the visible panel".

Mutation, Motion, Punch and Mix are smoothed over 20–30 ms. Distance, Evolve, Memory, Freeze and Seed are read
when an event starts, as the specification requires: a donor decision that moved under the event would be a
different card on every hop.

## State

Mode, every parameter and the seed are saved through the host's existing state. The **cell memory is ephemeral**
and starts empty on load, which is the specification's stated initial default. Frozen history is not recalled
across sessions. What this means in practice is worth being plain about: *the card's output depends on what it has
heard*, so an offline render is reproducible only from the same starting state and the same input — which is what
the test suite relies on, and what the specification says to document.

A transport jump clears the memory unless Freeze is on, in which case what was learned is kept. A bank full of the
last take is not what the next take should be reshaped by.

## What the tests actually check

Every one of these is in `Tests/test_spectral.cpp` and runs in the normal suite:

| Test | What it would catch |
|---|---|
| `cellReconstructsItsInput` | Mutation 0 is the input again, under −80 dB relative error |
| `cellLatencyIsWhatItSays` | an impulse comes out exactly `latencySamples()` later, at three sample rates, at full height |
| `cellMixZeroIsDelayedDry` | Mix 0 is the aligned dry signal with none of the wet path in it |
| `cellDependsOnWhatItHeard` | **the central claim**: a bright history and a dark history, same recipient, same settings, measurably different output — and identical at Mutation 0 |
| `cellDistanceChoosesADifferentDonor` | Distance changes *which* cell is used, not how much of it |
| `cellMotionIsNotTheStaticShape` | Motion does something the static transplant does not, at four times the margin |
| `cellFreezeStopsLearning` | Freeze stops commits without stopping processing |
| `cellEvolutionStaysBounded` | no level growth at any generation depth, nothing non-finite |
| `cellKeepsItsStereoTogether` | identical channels in, identical channels out |
| `cellSurvivesEverything` | silence, DC, over-scale impulses, full-scale square, denormals, every mode, every extreme |

## Not done, and why

- **Gate E, anchored spectral transport.** Gated by the specification itself; see the top of this note.
- **Harmonic/percussive separation** for a more selective attack mask. The causal flux gate is what the
  specification calls sufficient for a first engine, and HPSS is listed as an optional later aid.
- **Captured-loop mode.** Explicitly an optional future feature there, and it would be a different card: it needs
  access to audio that has not played yet.
- **Chroma in the donor distance.** The specification marks it optional and warns against it on noise-like
  material. Level, centroid, flatness and band shape are enough to order a bank, and none of them pretends to
  know what note anything is.
- **Visual telemetry beyond the card's screen.** The screen shows the cell strip, which of them this event is
  drawing on, and the gain field in dB. That is the specification's "small strip of recent cells", published as a
  fixed-size snapshot at the screen's own rate and never as mutable audio-thread memory.
