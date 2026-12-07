# Clutch: a compressor that bends the sound as it squeezes

Cartridge index 19, parameter prefix `compressor_`, hot cyan and sodium yellow on oxblood.

## Why not a plain compressor

The rack already has nineteen cards and none of them controls dynamics, so the gap is real — but a stock
threshold/ratio/attack/release box is the one plug-in every producer already owns four of. What makes a
compressor worth a cartridge here is that it is the only effect in the rack that already **measures how loud
the input is, moment by moment**. That measurement is a free, perfectly musical control signal, and an
ordinary compressor throws all of it away except for one multiply.

Clutch spends it four times over.

## The core

A feed-forward detector per channel, a quadratic soft knee, and a one-pole attack/release follower. Five
**Grip** characters on the header selector pick the detector's *law*, not its times — the Attack and Release
knobs stay in charge of those:

| Grip | Detector | Attack | Release | Knee | Notes |
|---|---|---|---|---|---|
| Vice | peak | ×1 | ×1 | ×1 | surgical, does what the knobs say |
| Glue | mean-square | ×1.6 | ×2.5 | ×2 | bus glue; slow, wide, forgiving |
| Snap | peak | ×0.25 | ×0.6 | ×1 | 20 ms hold before release, so transients survive |
| Breathe | mean-square | ×1 | ×1, slowed by how much it is holding | ×1 | opto-style; the more reduction, the slower it lets go |
| Slam | peak, **sensed after the gain stage** | ×0.15 | ×1 | ×0.1 | a feedback topology, so it squashes harder the harder it is already squashing |

Slam senses the signal *before* the makeup gain. A detector downstream of a gain the user sets is a loop whose
own gain the user sets, and it runs away.

## The four twists

### Lean — the reduction tilts the tone

`tiltDb = lean * min(reduction, 18) * 0.6`, applied as a complementary one-pole split at 700 Hz: the low half
goes down by half the tilt and the high half up by half, or the reverse. Negative Lean gets **darker the harder
it is squeezed**, positive gets brighter. At Lean 0 the split sums back to its input exactly, so the tilt
genuinely does nothing when it is off.

This is the thing a stock compressor cannot do. A loud passage does not just get quieter, it leans back; a
quiet one sits forward. It is how a tape machine or a driven bus behaves, and it only ever happens while the
card is working.

### Bloom — upward dynamics on the tail

A second, much slower detector (80 ms up, 400 ms down) lifts anything **below** the threshold by up to 12 dB,
scaled by Bloom. It is added in dB alongside the reduction, so the fast stage still holds the peaks: downward
and upward dynamics at once, which is what makes a dry 808 tail or a room mic bloom instead of just sitting
there. Gated at -60 dBFS so silence between phrases is left alone rather than being pumped up to full noise.

### Split — the detector splits, not the audio

Three detectors run: one on the whole band, one on the low side of the crossover, one on the high side. The
gain each half receives is `split * ownReduction + (1 - split) * linkedReduction`. At Split 0 both halves get
the same number, so the complementary split sums to the input exactly and the card is a plain full-band
compressor. Turned up, the kick stops ducking the hi-hats — the single most common complaint about putting a
compressor across an urban beat.

Note that the *audio* is never split into bands with different gains unless the detectors disagree, so there
is no crossover smearing to pay for when the control is at zero.

### Ghost — the squeeze comes back a division later

The reduction envelope is written to a ring buffer and read back one tempo division behind, then applied again
at `max(now, ghost * then)`. The squeeze from beat one returns on beat two, which turns the compressor into a
rhythmic element rather than a corrective one.

The envelope is kept **decimated**, one value per 32 samples. A gain envelope has no content remotely that
fast, and eight seconds of it costs 48 kB a channel instead of 1.5 MB.

## Defaults

Every twist defaults to 0 and `compressor_active` to off, so inserting Clutch and leaving it alone gives an
ordinary 4:1 compressor at -18 dB. Nothing about an existing session changes: the card is new, so no preset
refers to it.

## Numbering

Adding a twentieth module moves where the second copy of every cartridge starts (`cartridgeSlots =
modules * copies`, and an instance is `copy * modules + module`). Racks saved at state version 15 or earlier
are renumbered on load by the same rule the Pitch, Destructor and Tonewheel additions used; the state version
is now 16.
