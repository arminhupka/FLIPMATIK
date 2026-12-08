# SONIC CELL: the loop point, and what the four modes actually do — 8 December 2026

## The complaints

> recombine, motion, evolve > they dont change anything noticeable no matter how i change the parameters
> transport does something but not that useful
> also the sonic cell at the beginning of every loop clicks or plays difficultly you can feel like a reload
> in the beginning

Both were reproduced and measured through the whole plugin at 48 kHz. One was a bug and is fixed; the other
is partly a bug, now fixed, and partly a design limit, measured and left for a decision.

## 1. The loop point — fixed

The card watches the host transport so that it can forget what it has **learned** at the top of a take: a
donor bank full of the last take is not what the next one should be reshaped by. That is right. But `reset()`
also wiped the **signal path** — the input ring, the overlap-add tail that was already due to be played, the
frame clock, and the vocoder's phase history.

A host looping says nothing about the audio. The samples go on arriving one after the last, and the card's
output has to go on with them. Wiping the output tail drops it to silence in one sample; wiping the ring means
the next window is analysed from zeros.

Measured, with a five-tone pad running through the card at Mix 100 and the transport sent back to the top at
3 s:

| | level at the loop point | +0.05 s | +0.1 s | +0.4 s |
|---|---:|---:|---:|---:|
| before | **0.0016** | 0.122 | 0.127 | 0.161 |
| after | **0.147** | 0.130 | 0.121 | 0.152 |

It was holding 0.165. **A forty-decibel hole**, four tenths of a second long. That is the reload.

The largest sample-to-sample step across the loop point went from 0.047 to **0.027**, which is *below* the
0.033 the card makes while settled and below the pad's own 0.034 — so there is now no click either.

`reset()` now forgets only what the card had decided: its donor bank, the event it was in the middle of, its
duration and loudness estimates, its flux and level thresholds, its chosen donor. `position`, `nextFrame`, the
ring, the output tail and the vocoder's phase belong to the audio, and the audio has not jumped anywhere. They
are wiped in `prepare()` and nowhere else.

`verifyTheCellSurvivesALoop()` in `Tests/test_transport.cpp` makes both claims and was verified to fail
against the old `reset()` (0.0012 against the 0.165 it was holding).

## 2. The four modes — one fixed, one measured and left

Rendered a ten-second loop of four distinguishable hits a bar through each mode and compared the second half.
The figure is the RMS of the difference as a fraction of the first render's own RMS, so 1.0 means "as
different as the signal is loud".

**Before:**

| | Recombine | Motion | Evolve | Transport |
|---|---:|---:|---:|---:|
| Recombine | — | 0.053 | 0.053 | 1.568 |
| Motion | | — | **0.000** | 1.580 |
| Evolve | | | — | 1.580 |

**Evolve was bit-identical to Motion.** Evolve mode's one ingredient that Motion does not have is the
generation chain, and the chain is gated on `evolve > 0` — while the Evolve knob **defaulted to zero**. Select
the mode, change nothing, and you are in Motion mode. (Its second ingredient, the broadband envelope transfer,
is deliberately switched off whenever Bass Protect is on, and Bass Protect defaults on; that one is a stated
policy, not an oversight — a broadband move is by definition the same in every band, which is exactly what
Bass Protect promises will not happen in the low ones.)

A mode's own depth control cannot default to off. Evolve now defaults to 50.

**After:**

| | Recombine | Motion | Evolve | Transport |
|---|---:|---:|---:|---:|
| Recombine | — | 0.053 | **0.246** | 1.568 |
| Motion | | — | **0.245** | 1.580 |
| Evolve | | | — | 1.526 |

### What is left: Recombine and Motion are 0.05 apart

That is about half a decibel. The Motion knob end to end is worth 0.099 — under a decibel.

This is **not** because the motion machinery is idle. Instrumented, in Motion mode at Motion 100:

| | shape term | motion term |
|---|---:|---:|
| mean trust | 0.349 | 0.329 |
| mean raw difference | 11.64 dB | 7.36 dB |
| mean contribution to the field | 3.17 dB | 1.77 dB |

The motion correction is computed, is trusted about as much as the shape correction, and is worth more than
half as much in the field. It simply does not survive into the output as something you can hear, because both
terms are centred against the same confidence weights and the motion donor's trajectory is largely parallel to
the shape correction already being applied.

**Two cheap fixes were tried and falsified by measurement.** The motion donor is picked from the same narrow
window Distance opens around one quantile — `count / 8` wide, five cells out of sixteen — so it often lands on
the timbre donor's own cell, which is the one thing the card's own comment says must not happen. Both repairs
made Motion sound *less* different from Recombine, not more:

| motion-donor rule | Recombine vs Motion | motion term |
|---|---:|---:|
| as shipped (same window, may coincide) | **0.053** | 1.77 dB |
| drawn from the whole bank | 0.042 | 1.19 dB |
| same window, never the donor's own cell | 0.045 | 1.27 dB |

A motion donor further from the recipient carries a trajectory the recipient has less support for, so the
correction is trusted less and contributes less. Both were reverted.

Making Motion a mode you can pick out by ear therefore means changing **how much** the trajectory is allowed
to move the sound, not **which cell** it comes from — and that changes how the card sounds rather than fixing
something that is broken. It wants a decision and a listen, not a constant chosen in the dark. The same is
true of "Transport does something but not that useful": it is the mode that measures 1.5 away from everything
else, so it is certainly doing something; what it should do instead is a design question.
