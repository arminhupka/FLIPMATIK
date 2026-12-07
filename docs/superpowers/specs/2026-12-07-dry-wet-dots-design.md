# The D and W dots

Every card gains two small dots on its face, **D** and **W**, and two parameters behind them. They are levels, in
percent, both starting at 100.

## What they are

The rack already knows, exactly, what each card added to the sound. The audio loop keeps the frame as it arrived,
lets the card work on it in place, and the difference between the two is the card's contribution at whatever Mix
it is set to. That difference is what Tap sends to a bus.

The dots are levels on either side of that difference:

```text
out = before * Dry + (after - before) * Wet
```

At `Dry = 1, Wet = 1` this is `before + after - before`, which is `after`: the frame the card produced, unchanged.
So a session or preset saved before the dots existed sounds exactly as it did, with no migration and no version
bump. That is the whole reason for writing it as a difference rather than as a second mix stage.

## Why not just Mix

Mix is one knob with one value: it decides the balance between the untreated and treated sound. The dots are two
knobs with two values, so they can move independently.

- Modulating Mix moves the dry and the wet in opposite directions, always. One goes up as the other goes down.
- Modulating **W** alone lifts the treated sound without touching the untreated one, so a delay's repeats can pump
  while the dry stays put.
- Modulating **D** alone ducks the untreated sound while the treated one holds, which is a sidechain against
  yourself and sounds nothing like moving Mix.
- Both at once, from different modulators, is something Mix cannot express at all.

Mix still does what it always did. The dots sit outside it.

## Where they are

Two dots on the card face, under the knob row, labelled D and W. They are modulation link points like any knob's
dot, so a cable from an LFO, Envelope, Macro or the sequencer can drive either one from 0 to 100 %.

They are on the card, not in the panel, because they are performance controls: you reach for them while something
is playing, not while you are setting a card up.

## Tap

Tap takes the wet **at its dot's level**, before Dry and Wet are applied to the frame:

```text
bus += (after - before) * Wet
```

So pulling W down is heard on the bus as well as in the chain, which is what "W is the level of what this card
adds" has to mean for it to be worth anything. Dry does not reach the bus, because the bus never carried the dry
in the first place.

## Parameters

Two per module, 46 in all, registered after every other parameter so no existing host automation moves. Two
modulation targets per module, appended to ModTarget in the same order, with `dryDotTarget(module)` and
`wetDotTarget(module)` to find a card's pair; a static_assert holds the block contiguous.

Smoothed over 20 ms, the same as the other per-card levels, so a modulator at audio rate does not step.

## What this is not

It is not a replacement for the rack's own dry/wet, and it is not a second Mix. It is also not a gain stage: at
100 and 100 nothing is scaled at all, and the branch that applies them is skipped entirely when both are 1, so a
rack that never touches them costs nothing.
