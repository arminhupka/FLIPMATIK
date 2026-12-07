# SONIC CELL — anchored spectral transport (brief section 4)

Status: design, 7 December 2026. Implements section 4 of
`FLIPMATIK_Sonic_Cell_and_Pigment_Implementation_Brief.md`. Builds on
`2026-12-07-sonic-cell-corrections.md` (SC-01..SC-07), which this takes as its baseline and does not revisit.

## Why the corrected engine was not enough

The corrected card is a **gain** engine. Every frame it computes a 32-band field in dB and multiplies the
recipient's bins by it (`applyField`, `binGain[k]`). A gain can emphasise what the recipient already has and it can
take away what it has too much of. It cannot put a partial where the recipient has none.

That is the same architectural ceiling Pigment's Colour engine had, and it has the same consequence: feed the card
two sounds whose spectra differ in *where* the energy sits rather than in *how much* of it there is, and the
difference the card can make is a tilt. "Sonic Cell doesn't do what's expected" is that ceiling, heard.

Transport removes the ceiling by **moving** the recipient's spectral content to where the donor's sits, instead of
reweighting it in place.

## The shape of the solution

Brief 4.4 asks for two prototypes. This builds **B, regional spectral transport**, and not A, tracked
upper-partial mapping. A needs stable partial identity across frames and degrades badly the moment the input stops
being cleanly monophonic; B is bounded, monotone, has no tracking state to lose, and degrades into "no movement"
rather than into warble. A remains open as a later mode; `SonicCellMode` is append-only.

The decisive design choice is that transport is **not a second branch**. There is no protected branch and moved
branch to recombine, because recombining two branches with different phase models is where comb filtering and
double-counted energy come from (brief 4.5). Instead there is one phase model for the whole frame and protection is
expressed as a **frequency ratio of exactly 1** over the protected region. Protection is then continuous by
construction, and the mix of protected and moved content cannot double any energy because no energy is ever
duplicated — each source bin is deposited exactly once, at a position the map chose for it.

```text
mean |X(k)| across channels
  -> movable mask (low anchors, attack, band support)
  -> recipient movable mass  R(b)        donor target mass  D(b)
  -> monotone cumulative-mass match, two-pointer sweep      -> warp u -> v
  -> displacement clamp (semitones), scaled by Transport x Mutation
  -> per-bin frequency ratio rho(k)
  -> phase vocoder: instantaneous frequency, peak regions, identity phase locking
  -> deposit at k*rho(k), two-bin interpolation, complex sum
  -> bounded per-band energy correction toward the intended distribution
  -> existing binGain field on top
```

At `Transport = 0` every `rho(k)` is 1, the vocoder is the identity transform, and what comes out is the corrected
gain engine sample for sample. That is the convergence the brief requires, and it is a property of the structure
rather than a crossfade that has to be tuned.

## The destination field

`R(b) = power[b] * movable[b]`, normalised. `D(b)` is the chosen donor's shape for this step, read through the same
`movable` mask and normalised the same way. Both are distributions over band index, and band index *is*
log-frequency: `buildBands` spaces the 34 band centres geometrically from 40 Hz to `0.47 * fs`, so one band is a
fixed frequency ratio and a displacement measured in bands is a displacement measured in semitones.

The match is the monotone transport plan between the two CDFs, found by a two-pointer sweep with linear
interpolation inside a band — O(bands), no optimiser, and monotone by construction, which is what guarantees two
source bins can never cross and therefore never collide in the wrong order.

## Displacement bounds and telemetry

`maxSemitones` runs from 2 (conservative) to 7 (creative) across the Transport control's travel, per brief 4.4.
Mass whose match wanted to go further than the bound is clipped, and the clipped fraction is published: a mapping
that is mostly clipped is not an exact match to the target distribution and the card says so rather than implying
otherwise. Mean absolute displacement in semitones is published alongside it. A transport mode sitting at zero
displacement frame after frame is visible, which is what brief 4.3 asks for when it says the fallback must be
observable.

## Protection

`movable[b]` falls to 0:

- below and around the strongest low anchor, smoothly over roughly a third of an octave, when Bass Protect is on or
  the frame reads as confidently tonal;
- in proportion to the existing attack protection, so displacement eases off through a transient and comes back
  after it, rather than smearing the attack;
- where `bandSupport` says the band holds nothing worth moving.

## Resynthesis

Per channel, per bin: instantaneous frequency from the phase advance since the previous frame, unwrapped against
the bin's own centre frequency. Peaks are picked from the **mean** magnitude across channels, so both channels get
the same peak structure and the same `rho`, and the stereo image cannot split. Within a peak's region of influence
the synthesis phase is the peak's accumulated phase plus the bin's analysis phase relative to the peak's — identity
phase locking, which keeps the local waveform shape intact and is what stops a warped frame sounding like a
chorus. Interchannel phase relationships survive because the same decisions drive both channels and each channel
propagates its own phase. No phase anywhere is random.

Energy: after deposit, each band's realised power is compared with the power the plan intended it to receive, and a
bounded correction (+/-12 dB) is applied. This is what catches the cancellation that two source bins landing in one
target bin would otherwise cause, and it is bounded so it can never become a gain stage of its own.

## Controls

Appended, never reordered:

- `SonicCellMode::transport` — a fourth mode, index 3. Existing sessions store 0, 1 or 2 and are untouched.
- `cell_transport` — Spectral movement amount. Registered last in `parameters()`, so no host-visible index moves.

Mutation stays "overall donor influence" and still scales the displacement, so Mutation 0 is still a delayed
identity in this mode as in every other. Distance still chooses the donor and is still not a volume. Punch still
sets how far displacement eases at an attack.

## What is deliberately not here

Tracked upper-partial transport (brief 4.4 option A), polyphonic per-note transport, and structured crossover
inheritance of contiguous regions (brief 4.6) beyond what the existing Evolve chain already does. Each is a mode of
its own and `SonicCellMode` has room for them.
