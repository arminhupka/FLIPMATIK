# FLIPMATIK — the fix list, then two new cards. 8 December 2026 (evening)

Everything is local on `feature/flipmatics-preset-category`. **Nothing pushed to Armin's repository.**

All nine suites pass (two of them new). The build to open:

```
~/Library/Audio/Plug-Ins/VST3/FLIPMATIK LAB.vst3
```

---

## Part one — the three things you reported

### Sonic Cell: Recombine, Motion and Evolve did nothing you could hear

Three separate causes, each measured rather than guessed at.

**The trust gate was a product.** A band's change was scaled by the donor's confidence *times* the
recipient's support. Two independent numbers around 0.5 multiply to 0.25, and with a third factor in the
Motion path it fell to roughly an eighth of what the knob asked for. Confidence is not a probability to be
compounded here — the question is "do both ends of this transfer know what they are talking about", and the
answer to that is the **weaker** of the two. It now takes the minimum.

**The modes differed by degree, not in kind.** Each mode was its predecessor plus a small extra term, so
turning the switch moved the sound a few percent. Motion now trades shape away as it adds movement, Transport
does the same trade from the other end, and Evolve stretches the accumulated drift (55 % further per pass
through the chain) instead of adding another thin layer.

**The envelope bypassed the bass taper.** The broadband envelope transfer was applied after the spectral
field, which meant Bass Protect never saw it: you were protecting the low end from one half of the card while
the other half moved it anyway. The envelope now rides inside the field.

Measured on the regression fixture: with Bass Protect off the envelope transfer moves the whole spectrum and
the lowest band stays put when it is on — neither was true before.

### Paradox: Follow Pitch tracked, but not accurately

The follower was the problem, not the pitch engine.

- **It only looked every 48 samples.** At 48 kHz that is a millisecond of latency on every decision, and on a
  fast line the estimate was always describing the note before. Now 16.
- **Its analysis window was fixed.** A window longer than the note it is looking at averages the new note with
  the old one. The window now shrinks to what has actually arrived since the last onset and grows back as the
  note sustains.
- **It had no idea a new note had started.** An onset detector (fast/slow envelope ratio, 24-sample
  refractory) now resets the window at each attack, so the first estimate of a note is made from that note's
  samples alone.
- **The glide smoothed across leaps.** A portamento is right for a step of a semitone and wrong for a step of
  a fifth — it turns every interval into a slide through the notes in between. Steps larger than two
  semitones now snap; smaller ones still glide.

The regression test renders a four-pass melody and measures passes one and two, because the first pass is the
card learning. It fails on the old follower.

### Pigment: Colour mode still did nothing

Two bugs, one of them a dimensional error I should have caught the first time.

**The normalisation divided by the arithmetic sum of the band profile.** Twelve band-pass filters sum in
*power*, not amplitude, so dividing by the sum of twelve roughly-equal weights over-corrected by up to
√12 — about 11 dB. A flat picture measured **20.9 dB below its own input**. The divisor is now the profile's
RMS, and the same fixture measures **+0.7 dB**. There is also a slow measured make-up trim (RMS in against
RMS out, bounded to ±12 dB, 80 ms) so no picture can be far off the level of the material it was given — the
same pattern that fixed Shifty's formant round trip, and for the same reason: a hard-coded compensation
constant cannot stand in for a quantity that depends on the material.

**With no photo loaded the card did nothing at all.** `PigmentDnaExchange::tryLoad` set `loaded = true`
unconditionally, so the no-photo path was unreachable. The flag now travels through the exchange, and with no
picture the card shapes a soft moving beam across the bands rather than passing the input through unchanged.

One assertion in the old Pigment test was itself the bug restated — it expected a one-band picture to come
out three times as loud as a flat one, which is exactly the over-correction. It has been replaced with
level-holding and no-photo-shaping assertions.

---

## Part two — TIME DEBT and RICOCHET

Both briefs are implemented as real cards: engine, screen, panel, presets, modulation targets, routing, state
version and tests. **Nothing is auditioned.** The presets are the starting points the briefs themselves list,
and the briefs say in as many words that they are hypotheses — I have entered them as hypotheses and labelled
them that way in the source. Whether either card is musically useful is your call, not mine.

### TIME DEBT

The card captures a phrase, then solves a schedule that holds one part of it open and makes the rest rush to
catch up, **landing on the boundary it started from**. The landing is not approximate: the solver works in
closed form on a normalised shape pair, so the borrowed samples and the repaid samples cancel exactly.

- `Borrow` asks for debt as a share of the feasible budget — feasible, because the solver clamps the request
  against the rate limits (0.25× to 4×) rather than attempting it and drifting.
- `Pressure` couples pitch and texture to how far behind the material has fallen. Three recipes: **Tension**
  rises with the debt, **Collapse** falls, **Whiplash** snaps hard the other way during the catch-up.
- `Repay` concentrates the catch-up inside its region; `Policy` is **Pour**, **Rush** or **Steps**.
- `Landing` reserves settling time at normal rate before the boundary. Anchored mode protects attacks; Fluid
  lets them move.
- `Lock` keeps the accepted plan so turning a knob does not replan under you.

**Measured:** 64,800 plans across every combination of length, borrow, repay, landing, policy, mode and seed.
Worst landing error **0.0156 samples**. Deepest debt 35.5 % of the phrase. Rates stayed inside 0.25–4.0.
Borrow at zero is bit-identical to a straight replay; Mix at zero is the aligned dry exactly. The plan is
identical at 16, 240 and 1024 samples a block. An impossible request (38,400 samples of debt in a phrase with
no room) is reduced deterministically to 3,000 rather than teleporting the endpoint.

### RICOCHET

The card keeps the events it hears in a 16-slot bank and launches them as particles on a line. When two
particles meet they **exchange behaviour** — not just position. Four dimensions change hands: how fast each
runs through its own recording and in which direction, the relative pitch contour, the articulation envelope,
and a bounded spectral tilt. A hit comes back as a sustain and a sustain comes back articulated.

- `Collision` is how much of each other's behaviour a pair trades. At zero the particles replay untouched,
  which is the baseline everything else is heard against.
- `Instability` varies the recipe and can send a voice backwards through its own recording. It is **not**
  output gain.
- `Interval` optionally quantises the pitch exchange to octaves, fifths, minor thirds or tritones.
- `Freeze Bank` keeps the captured material; `Lock Recipe` freezes the rule and seed.

**Measured:** the exchange rule is tested directly as arithmetic (1.2 and −0.4 become −0.328 and 0.984). The
exchange uses pre-collision snapshots, so either update order gives the same result to the sample. 48
collisions and identical output at 16, 240 and 1024 samples a block. An antiphase stereo fixture is still
heard as 16 events, not as silence. Population bounds the voices at 1 and 8.

Two bugs worth naming.

The pair cooldown was a countdown, and two particles that stayed overlapped re-collided every six ticks —
**1,446 collisions in 8.2 seconds**, which is not a collision, it is a texture. It is now a latch cleared
only by separation hysteresis: **62**.

**The card was a generator, not an effect.** It plays its own bank rather than its input, and nothing in the
launch gate referred to the input at all — so it relaunched particles forever and would have droned through
every silent bar of a mix. Measured at 0.027 RMS and a 0.22 peak after two seconds of digital silence.
Launching now stops half a second after the input goes quiet; voices in flight run out their own lives, so
the field still carries across the gaps inside a groove, which is the point of the card. Silence in now gives
exactly zero out, and the 62 collisions on real material are unchanged — the gate costs nothing where the
card is meant to work. I found this because the brief asks for it and my first suite did not check it.

---

## Integration, and the trap in it

Both cards are appended everywhere — effect names, parameter enum, module enum, modulation targets, routing
tables, presets. No existing index moves, so a saved session keeps pointing at the cards it was pointing at.

The one place this was nearly wrong: `rack::dryDotTarget()` finds a late card's two level dots by **counting
on** from Paradox's, because the original contiguous run cannot be extended without re-pointing every cable
already drawn. Appending the new cards' *knob* targets before their *dot* targets would have satisfied the
existing contiguity assert and still sent both cards' dots to the wrong parameter. The dots are appended
first, and each late card's mapping is now pinned by a named `static_assert` rather than left to a span check.

State version is 25. A version-24 session is migrated and there is a test for it.

**The one that bit me, and what it cost.** The version a session is *saved* as and the newest version the
restore will *accept* were two separate literals. I raised the first to 25 and left the second at 24, so
`restoreState` rejected every session the build had just saved — returned false, restored nothing, opened an
empty rack. It did not announce itself: it surfaced as three unrelated-looking failures in three other suites
("the Resampler's knobs reset", "a stored Pigment Follow was overwritten", "stale eject changed the restored
rack"), none of which mentions state versions. There is now a test that saves a session with this build and
reopens it, and the ceiling carries a comment saying it has to move with the other one.

A smaller one of the same shape: `hasHeader()` is a hand-written list of which cards draw a header band, and
a card missing from it has its control layout stretched up from y = 44 to y = 16 — straight through the
screen area. Both new cards draw a header and neither was on the list, so both had a knob sitting on their
own screen. The editor suite's overlap check caught it.

The migration tests had hard-coded the old module count in nine places, so adding a card broke them for the
wrong reason — they now compute the expectation from today's count and the version's own historical count, so
the next card will not do this again.

---

## What I have not done

- **No audition.** Neither new card has been heard on real material. The briefs ask for 8–12 authorized
  sources, level-matched ablations and a producer judgement; none of that is mine to make.
- **TIME DEBT does not persist its accepted plan across a session save.** It re-learns on the next phrase.
  The brief asks for deterministic recall; `Lock` covers it within a session only.
- **Shifty still loses about 3 dB broadband and 6.5 dB an octave up.** Reported earlier, still open.
- **The licence secret is still hard-coded at `CMakeLists.txt:165`** (pre-existing, from `4417111`). It
  belongs in an environment variable or on the cmake command line, not in the repository. Your call.
