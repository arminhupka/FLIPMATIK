# FLIPMATIK — your bug list, 8 December 2026 (afternoon)

Everything is local on `feature/flipmatics-preset-category`. **Nothing pushed to Armin's repository.**
All seven suites pass. The build to open:

```
~/Library/Audio/Plug-Ins/VST3/FLIPMATIK LAB.vst3     (Release, signed, 8 Dec 16:44)
```

---

## Fixed, with a test behind each

**Postcard's four blend knobs.** It carried a Dry and a Wet of its own from before the rack grew a level dot
on every card, so the panel showed Dry, Wet, Dry, Wet — and the host's automation list *and* the modulation
destination list each held two entries spelled identically. A host restoring automation by name picks
whichever came first. The dots are now **Dry Level / Wet Level** everywhere, the card's own pair is **Mix /
Dry** like every other card's, and Postcard's panel shows that pair alone. Its dots are still on the dock bar.

**Slurry and Tonewheel had the connectors and no knobs.** Those two lay their panels out by hand and the lists
were written before the dots existed. A tile left out of the list is never given bounds, so it was invisible.
Both now show Dry Level and Wet Level, in their own layout.

**Riptide, Paradox and Moodring printed their names in dark ink on a near-black header** — Riptide in its own
deep teal, the other two left to a default meant for another card. Each now prints in the pale half of its own
pair with a motif of its own. **Moodring's captions** went the same way: its plum body is dark enough that the
dark ink left every label a shade off its background, so it now uses the light ink. Both late cards' panels
were also coming up square-cornered, because the corner-radius table was two entries short again; a
`static_assert` now catches the next one.

**Pigment's panel opened on a photograph and a scrollbar.** The picture took the full width and nearly half
the height, so every knob was below the fold. It now stands in a column down the left at a little under a
third of the width, picture over bars, with all fourteen controls beside it in three rows and nothing to
scroll.

**Paradox and Moodring had card faces with no knobs on them.** The table of four face knobs per card is sized
from the module count but written out by hand, and the two late cards were never added. A missing entry is not
a build error, it is four null ids. Paradox now carries Recast, Fold, Pulse, Mix; Moodring carries Flip, Grip,
Body, Mix.

**The Destructor's Wet dot carried twice its input.** The card is late by sixteen and a half samples — its
half-band filters — and the rack did not know, so it subtracted a live input from a delayed output. That is a
comb filter, and what comes out of a comb is the dry. With the card's **Mix at zero**, doing nothing at all,
its Wet dot measured **1.995 of the input at 1450 Hz** and 1.96 at 4350 Hz, with the comb's null at 2900 Hz.
Now silent at Mix 0 at every pitch, and scaling linearly with Mix.

One test now makes that claim for *every* card at once: with a card's Mix at zero it adds nothing, so its Wet
dot must be silent. All twenty-one cards with a Mix pass. **Riptide and Sonic Cell were audited the same way
and are correct** — what you hear there is the card treating the whole signal, not dry leaking into the wet.

**The Sonic Cell's reload at the top of every loop.** It watches the transport so it can forget what it has
*learned* at a new take, which is right — but it also wiped the signal path: the input ring, the overlap-add
tail already due to be played, the frame clock and the vocoder's phase. Measured at a loop point, the card's
level fell from 0.165 to **0.0016** and took four tenths of a second to climb back. That is the reload. It now
forgets only what it had decided. The largest step across the loop also fell from 0.047 to 0.027, which is
below the 0.033 it makes while settled — so there is no click either.

**Evolve mode was bit-identical to Motion mode.** Its one ingredient Motion lacks is the generation chain, the
chain is gated on Evolve being above zero, and the Evolve knob **defaulted to zero**. Select the mode, change
nothing, and you were in Motion. Evolve now defaults to 50, and the two modes measure 0.245 apart against the
0.053 separating Recombine from Motion.

---

## Measured and deliberately not changed — these want your ear, not a constant picked in the dark

**Recombine and Motion are still 0.053 apart** — about half a decibel — while Transport sits 1.5 from all
three. This is *not* idle machinery: instrumented, the motion correction is trusted about as much as the shape
correction (0.329 against 0.349) and is worth 1.77 dB against the shape term's 3.17 dB. Two cheap repairs were
tried and **falsified by measurement**: drawing the motion donor from the whole bank (0.053 → 0.042) and
keeping it in Distance's window but never on the timbre donor's own cell (0.053 → 0.045). Both made Motion
sound *less* different from Recombine, because a motion donor further from the recipient carries a trajectory
the recipient has less support for. Separating the two modes means changing **how far a trajectory may move a
sound**, which changes how the card sounds.

**Pigment's Colour engine is not dead — it needs a photograph.** Measured at the engine, with an ordinary hue
histogram rather than the single-colour pictures the tests use: 0.96 from the dry, two different photographs
1.5 to 3.5 apart from each other, and every knob moving it (Depth 2.05, Drive 2.54, Resonance 0.70, Tilt 0.68,
Scan 0.64, Focus 0.63). **With no picture dropped, Depth does literally nothing** — Depth 0 and Depth 100 gave
identical renders, because Depth is how far the bands are shaped *by the picture* and a flat picture is
already flat. And Colour is inherently the subtler engine: it sits 0.94 from the dry where Material sits 2.72.
So: drop a photo on it and it will behave; the open question is whether Colour should do something audible
with no picture at all, which is a decision about what the card *is*.

**Material following the melody, and Paradox's pitch accuracy** are the same kind of question and I have not
touched either. Both have a working follower on clean notes; what they do on a real loop is an accuracy
problem, not a wiring one.

**Shifty's residual** (about 3 dB broadband, 6.5 dB an octave up) still needs peak-based resynthesis rather
than a patch — see `docs/superpowers/specs/2026-12-08-shifty-gain-staging.md`.

**The licence secret is still hard-coded** at `CMakeLists.txt:165`, in a committed file, pre-existing from
`4417111`. Moving it to an environment variable changes how you and Armin both build, so it is your call.

---

## Commits, all local

```
7c5b7bc tests: two assertions that had codified what was wrong
3983f44 tests: remove the throwaway probe and the panel-shot scaffolding
cf4a6a7 sonic cell: a forty-decibel hole at every loop point, and a mode that was another mode
6e36509 destructor: with its Mix at zero its Wet dot carried twice the input
bb2cd96 paradox and moodring: a card face with no knobs on it
dd9f308 panels: four of them could not be read, and one could not be reached
```

Design notes: `docs/superpowers/specs/2026-12-08-wet-dot-audit.md` and
`docs/superpowers/specs/2026-12-08-sonic-cell-modes.md`.
