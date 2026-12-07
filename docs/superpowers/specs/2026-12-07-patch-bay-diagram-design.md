# The patch bay, drawn rather than described

**Date** 7 December 2026
**Status** built
**Files** `Source/RackEditor.cpp`, `Tests/test_editor.cpp`

## The problem

The bay did its job: two selectors a card, TAP (Off / A / B) and FEED (Main / A / B), and a Return knob a bus.
Everything you can patch, you could patch. And it was still confusing, twice over, because a column of combo boxes
is not a picture of where the sound goes — and "where does the sound go" is the only question anybody opens this
panel to ask.

The two explainer lines were definitions:

> TAP copies a card's wet output onto bus A or bus B.
> FEED makes a card listen to a bus instead of the card before it.

Both true, and neither any help, because they explain the controls rather than the result.

## What it does now

**The chain is a line.** A vertical spine runs down the list with a node on it for every card, in the order the
rack runs them, and a chevron between the nodes so which way the sound is going is never a guess.

**The buses are two rails** beside the spine, in their own colours, running the full height of the list and on out
of the scroll window and down into their Return knobs — so a tap plainly ends up *somewhere*, rather than at the
edge of a list.

**Every tap and every feed is a cable.** A tap leaves the card's output and is plugged into the rail; a feed leaves
the rail and is plugged into the card's input. Which end carries the plug is which end the signal arrives at.

**The spine breaks above any card that feeds from a bus**, drawn dashed and dim, because that card is not listening
to the card above it any more. That break is the one thing a column of combo boxes could never show, and it is the
whole of what FEED does.

## The explainer is the user's own example

A worked chain anybody can picture, in place of two definitions:

> Say the rack holds a Delay, then a Distortion, then a Clutch.
> **Delay TAP to A, Distortion FEED from A: only the repeats get distorted.**
> The Clutch is left on Main, so it still hears everything and compresses it.

The editor test seats exactly that rack — Delay tapping A, Distortion fed from A, Clutch on Main — so the panel's
snapshot is a picture of its own explainer, and all three states appear in it at once.

## The cables are the rack's cables

The rope — twenty Verlet points under gravity, held at both ends, given a little slack, resting on the deck, and
asleep once it has settled — was private to `PatchCables`, the modulation layer. It is now `namespace cord`, and
both layers draw through it: `cord::step`, `cord::ropePath`, `cord::strokeCable`, `cord::paintPlug`.

Two kinds of cable in one window that hung and shone differently would read as two unrelated ideas, when they are
the same idea carrying different things — one a control, one audio. The patch bay runs the ropes on its own 60 Hz
timer and repaints only while something is still moving, the same discipline the rack uses: a cable that crept
without being redrawn would leave its last frame behind.

The panel is 560 × 470 rather than 470 × 430, because the diagram is the panel's answer and should not be given
the leftovers.

## What this does not change

No parameter, no id, no choice index, no behaviour. `tap` and `feed` are the same two choices they always were,
still read by the rack in the same place. This is entirely the panel's drawing of them.
