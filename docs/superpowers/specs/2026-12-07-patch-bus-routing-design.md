# Patch buses: taking one card's wet through another

## What the rack can do today

`RackProcessor::renderChainFrame` walks `activeOrder` and hands **one** `std::array<float, 2>`
to each card in turn. Every card modifies that frame in place, and each one ends with the same
shape:

```
y = x + k * (w - x)      // x the card's input, w what it would output at Mix 100 %,
                         // k the card's Mix knob times its power/entry fade
```

So the chain is strictly serial and single-path. There is no way to say "distort only the
echoes": putting Destructor after Echolot distorts the echoes *and* the dry together, and
turning Echolot's Mix up to isolate them loses the dry from the mix entirely.

## The design

Two **patch buses**, A and B, alongside the main path. Every cartridge gets two choices:

| Parameter | Choices | Default | Meaning |
|---|---|---|---|
| `<fx>_tap` | Off, A, B | Off | send what this card *adds* to that bus |
| `<fx>_feed` | Main, A, B | Main | read input from that bus instead of the main path, and write back to it |

and the rack gets two returns, `bus_a_return` and `bus_b_return` (0–200 %, default 100),
summed into the main frame at the end of the chain.

### Why the tap is a difference, not a second pass

What the user wants on the bus is the card's contribution with no dry in it. Running the card
a second time at Mix 100 % would double the cost of Prism, Postcard and Taffy, which is not
acceptable. Recovering `w` algebraically as `x + (y - x) / k` is free but needs `k`, and `k`
is a different knob on every card — some have no Mix knob at all (Warbler, Shiver, Bitrot,
Tonewheel) — and it is wrong for the latency-compensated cards, where the `x` inside the lerp
is the *delayed* dry rather than the incoming sample.

So the tap is simply

```
tapped = y - x
```

the card's output minus its input: exactly what the card added, at the Mix it is set to, for
every card, with no division, no per-card knowledge and no NaN to guard. For Echolot that is
the echoes alone. For Halo it is the tail alone. For Slurry it is the filtered signal minus
the dry, which is what "the wet" means for a filter.

The level it arrives at is the card's own Mix, which is the honest answer — the bus return
makes it up if more is wanted.

### Order and feedback

Both buses are cleared at the top of every frame, filled by taps as the chain runs, and
returned at the end. A card can therefore only feed from what a card **earlier in the chain**
tapped; feeding from a bus nothing has written yet reads silence. There is no path by which a
bus reaches its own input inside one frame, so no routing the user can dial up can ring.

A card whose `_feed` is a bus does not touch the main path at all: it reads the bus,
processes, and writes the bus back. Its own Mix and power fade still apply, inside the bus.

### The worked example

Echolot `tap = A`, Destructor `feed = A`, Destructor later in the chain than Echolot,
`bus_a_return = 100 %`:

- the main path carries dry + Echolot's echoes at Echolot's Mix, untouched;
- bus A carries the echoes alone;
- Destructor grinds bus A and nothing else;
- the ground-up echoes come back on top of the full mix.

Which is the thing that could not be done before.

## The two interfaces

**Routing matrix**, its own panel off the options button: one row per card in the rack, a Feed
selector and a Tap selector on each, and the two return levels along the bottom. This is the
complete, readable view and is where a complex patch gets built.

**On the main page**, every card's dock bar carries a small two-letter patch key showing its
tap and feed at a glance, lit in the bus's colour, and a cable is drawn between a card that
taps a bus and every card that feeds from it — the same lead machinery the modulation jacks
already use, in the bus colours rather than the source colours. Bus A is drawn in one colour,
bus B in the other, so a patch can be read without opening anything.

## Compatibility

`_tap` and `_feed` are new choices appended to the parameter list, defaulting to Off and Main,
so every preset and session loads with no routing and sounds exactly as before. The choice
lists must only ever be appended to, like every other choice in this plug-in: a saved session
stores the index.
