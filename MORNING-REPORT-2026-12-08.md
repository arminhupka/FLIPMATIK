# FLIPMATIK — morning report, 8 December 2026

Everything below is local. **Nothing has been pushed to Armin's repository**, not to `main` and not
to a branch. Four commits sit on `feature/flipmatics-preset-category` waiting for your word.

The build you can open right now:

```
~/Library/Audio/Plug-Ins/VST3/FLIPMATIK LAB.vst3        (Release, signed, 8 Dec 04:15)
```

It is a separate bundle called **FLIPMATIK LAB** — your shipping FLIPMATIK is untouched, and
`COPY_PLUGIN_AFTER_BUILD` is still `FALSE`, so nothing installs itself behind your back.

**All seven test suites pass.** Transport, Voices, Pigment, Paradox, Moodring, Spectral, Editor.

---

## 1. Two new cards

### PARADOX — card 24

The pitch document, built. It swaps the jobs of a sound's dimensions: **a bar's rhythm becomes the
waveform of a new instrument, and the same bar's tone becomes the groove that plays it.** Move a hit
and the timbre changes. Brighten the loop and the groove changes.

- **Live Learn, zero latency.** It listens to whole phrases off the host transport — 1 beat, 2 beats,
  1 bar, 2 bars — and nothing has to be armed. The analysis sits *behind* the output, so the card is
  never late and needs no compensation anywhere in the rack.
- **Knobs:** Recast, Fold, Pulse, Weave, Mix, Pitch/Root, Capture, Envelope, Scan, Hold, Tilt, Trim.
- Two presets: *Paradox Hat Engine*, *Paradox Inside Out*.

Things worth knowing because they were decisions, not accidents:

- **An envelope is not a waveform.** The captured curve gets its mean removed *and* a linear ramp
  subtracted so its last sample lands exactly where its first starts. Without that second step the
  wavetable has a step in it, and a step is a buzz across the whole spectrum at every pitch.
- **One axis serves Fold and Nyquist**, with the lower of the two winning, so a glide up two octaves
  gets quietly duller instead of aliasing, and Fold never fights the anti-alias limit.
- **A held note teaches it nothing, and it says so.** A sustained sine's rectification ripple would
  otherwise be normalised up into a "waveform"; an absolute activity floor alongside the relative one
  means the lane gates sum to zero, `learned` stays false, and the screen reads `LEARNING`.
- **The first bar is a clean passthrough.** An earlier version output *silence* until it had learned.
  Fixed with a 30 ms `ready` fade that multiplies Recast.

Auditions (level-matched, 120 bpm, four swung hits a bar, root C2, Hold on), in
`/Users/lbandy/CLAUDE/FLIPMATIK/Auditions/2026-12-08/`:

```
paradox-dry.wav
paradox-a-only.wav                  Fold only
paradox-b-only.wav                  Pulse only, Carry envelope
paradox-a-plus-b.wav
paradox-a-plus-b-plus-weave.wav
paradox-manifest.txt
```

### MOODRING — card 25 — the invention

You asked me to research what producers actually find astonishing and then invent something, and to
ship it as a real card. This is it.

**MOODRING changes the chord's quality in real time and changes nothing else.** The third of a major
loop walks down a semitone and the loop is minor — while the tempo, the groove, the transients and
the drums stay exactly where they were.

Why this and not another filter-shaper-granulator: every tool that can do this today is an **offline
note editor** — Melodyne DNA, SpectraLayers, RipX, Samplab. Import, wait, drag notes, bounce. And the
entire creative-effects shelf you already own the equivalents of — Portal, Effectrix, Infiltrator,
ShaperBox — asks you to *draw* the pattern; none of them derive anything from the source. A real-time
insert that re-harmonises a loop is a hole in the market, not a variation on something in it.

- **Moods:** Minor, Major, Dorian, Phrygian, Lydian, Mixolydian, Harmonic, Suspend, Diminish, Augment.
- **Knobs:** Flip, Grip, Body, Sift, Mix, Mood, Key (Auto or named), Voices.
- Two presets: *Moodring Minor Key*, *Moodring Ghost Chord*.
- Latency 4096 samples, one whole window, reported to the host only while the card is in the path.

Two findings that made the card work, both of which cost real time:

- **"It stands above its neighbourhood" cannot find a note.** A chord's partials inflate each other's
  floor — an isolated sine reads ~12× its background, the third of a triad ~4× — and no threshold
  holds both. The discriminator that works is **frequency steadiness across frames**: a note holds its
  pitch, noise does not. It is cheaper than the box mean it replaced, and it comes with a free
  benefit — **a transient is not steady, so transients are never claimed and never moved.** That is
  why the drums stay put with no drum detection anywhere in the card.
- **Adjacent bins of a Hann-windowed partial are π out of phase.** Three rounds of reasoning missed
  it; one measurement found it in a minute. Interpolating raw complex bin values across bins
  therefore *cancels*, which is why the moved note kept arriving at exactly the right frequency and
  one sixth of the right level. The lobe is now rebuilt analytically — magnitude from the interpolated
  `|X|`, phase from one accumulator per partial plus the window's own alternation. **17 % → 92 %.**

Auditions (C major seventh, plucked twice a second, Key C, Flip 100, Grip 50, Body 100, Sift 50), in
the same folder:

```
moodring-dry.wav
moodring-minor.wav        moodring-major.wav
moodring-dorian.wav       moodring-phrygian.wav
moodring-lydian.wav       moodring-mixolydian.wav
moodring-harmonic.wav     moodring-suspend.wav
moodring-diminish.wav     moodring-augment.wav
moodring-manifest.txt
```

**Its limits, stated up front so you are not surprised in a session:**

- Two partials closer than about **12 Hz** cannot be separated, so a dense chord voiced below C2 moves
  as one object.
- **Inharmonic material has no fundamental to find** and is left in the residual. That is correct, and
  it is exactly why drums survive untouched — but it also means it will not re-harmonise a noise bed.
- It changes a chord's *quality*. It does not write a new melody, and it will not turn a single-note
  line into a chord.

Design notes for both cards are in `docs/superpowers/specs/2026-12-08-paradox-design.md` and
`docs/superpowers/specs/2026-12-08-moodring-design.md`.

---

## 2. Three real bugs that only appeared once the cards were wired in

These were found by the suite after integration, and each is fixed at the place that will keep the
*next* card out of the same trap.

1. **Tape was in every non-custom rack three times.** `readOrder()` built its chain from a
   zero-initialised array, so the two new slots held `tapeModule` (index 0). Tape ran three times per
   sample — its wow-and-flutter line advancing three samples per audio sample — and the rack *showed*
   three Tape cartridges, so ejecting one left two. This is what broke both failing suites. Every slot
   now starts holding its own card, so this cannot recur.
2. **Every modulation cable past the dots pointed at the wrong knob.** `destinations()` named the
   dots by walking `effectNames`, which had grown to 25, while the contiguous dot-target run is still
   23 long. The name list ran four names ahead of the targets. Now bounded by `dottedInRun`, with the
   two late cards' pairs appended like their targets.
3. **Moodring delayed when it was out of the path.** It applied its 4096-sample window whether or not
   it was present, while the host was told its latency only *while* present. It now fades to its live
   input the way Prism and Postcard do.

State version is now 24, and sessions saved at versions 19 to 23 migrate their second-copy numbering
from 23 to 25. There is a test for that, and for both new cards' screens.

---

## 3. Carried over from earlier in the night — please read these four

- **Section 4 of the brief *was* built and shipped.** The SONIC CELL anchored spectral transport
  engine is in, at commits `a45d801` / `397976e` / `294f07d`, with its cost measured in the suite.
  If it looked missing, that is because the card now *opens* in the mode that can do the thing
  (`bbe0558`) and the old default is no longer what you land on.
- **Your earlier testing used a stale LAB build.** The bundle in your VST3 folder was dated 7 Dec
  21:13 at the time. It has been refreshed twice since, and the one installed now is 8 Dec 04:15.
  If anything you tried last night behaved oddly, try it again before we chase it.
- **83 modulation targets were silently unreachable** before the fix at `65c1057` / `c1dc39d` — the
  destination list was shorter than the target enum, so cables could not be patched to them at all.
  An unnamed target is now a build error, which is how bug 2 above was caught in four minutes rather
  than in a session.
- **Shifty is about 18 dB quieter than its input at Mix 100.** Dry-only RMS 0.282 against a card
  output of 0.035, measured. That is a gain-staging bug in Shifty, not in the new work, and I have not
  touched it — it is outside tonight's scope and fixing it changes how every existing Shifty patch
  sounds. It deserves a decision from you.

Two smaller notes:

- **Windharp's Strings and Pipe are still the closest pair of bodies.** The five shipped bodies were
  deliberately left alone so no existing patch changes under you; the new voices in `6d553b8` are
  their own instruments rather than edits of those five.
- **The licence secret is still hard-coded** at `CMakeLists.txt:165`, in a committed file, pre-existing
  from commit `4417111`. I have not changed it, because moving it to an environment variable or a
  build argument changes how you and Armin both build, and that is your call. It should not stay in
  the repository if the repository is ever made public.

---

## 4. What I did not do

- **No push, to anything.** Four commits are local, on `feature/flipmatics-preset-category`.
- **No install over the shipping plugin.** Only `FLIPMATIK LAB.vst3`.
- **No notarisation.** The LAB build is signed with your Developer ID and verifies, but it has not
  been through the notary — it does not need to be for your own machine.
- **No fix for Shifty's gain**, for the reason above.
