# TODO (not an idea - agreed work): bypass button in the header, next to Tape Stop

Requested by the owner, 2026-12-04. Parked here so it is not lost when branches come and go.
**Do not close this until the button exists and the host's own bypass follows it.**

## What

A **bypass** button in the top-right of the header, sitting next to the existing Tape Stop key.
When engaged the plug-in passes audio through unprocessed.

## Where, exactly

| thing | where it is today |
|---|---|
| the Tape Stop button | `TransportKey stopKey` - `Source/RackEditor.cpp:8921` |
| its layout (top right) | `Source/RackEditor.cpp:7910` - `stopKey.setBounds(header.removeFromRight(72).reduced(0, 3))` |
| its parameter binding | `Source/RackEditor.cpp:7700` - `ButtonAttachment` on APVTS id `transport_stop` |
| the `TransportKey` class | `Source/RackEditor.cpp:4494` (draws START / STOP) |

The header lays out right-to-left with `removeFromRight`, so a second key goes in immediately
before or after the `stopKey` line depending on which side of Tape Stop it should sit.

## How

1. Add an APVTS bool parameter (suggested id `transport_bypass`) in `RackProcessor`, next to
   `transport_stop`. Do not rename existing parameter ids.
2. Add a `TransportKey`-style button and a `ButtonAttachment`, mirroring the three lines above.
   `TransportKey` hardcodes its START / STOP caption at `RackEditor.cpp:4542`, so it needs a
   caption pair passed in (or a small sibling class) rather than being reused as-is.
3. **Wire it to the host bypass.** The processor currently exposes none - there is no
   `getBypassParameter()` override and no bypass parameter anywhere. Override
   `AudioProcessor::getBypassParameter()` to return this parameter so the DAW's own bypass button
   and this one stay in sync, instead of fighting each other.
4. In `processBlock`, bypass must pass the dry signal through. Ramp in and out over a few
   milliseconds; a hard switch on a wet reverb/delay tail clicks. Keep reported latency
   consistent so the host's delay compensation does not jump.

## Careful: two unrelated things are called "bypass" in this repo

This feature has **nothing** to do with `rack::licenseGateBypassed` (`Source/RackEditor.h`), which
is the licence gate's test-only escape hatch and is compiled in solely when `BUILD_TESTING=ON`.
Do not name the new parameter or member anything that invites confusion with it, and never let the
audio bypass touch the licence gate - the gate must stay the first thing `processBlock` does.

## Done means

- Button visible next to Tape Stop, keyboard reachable, with a title set like the other controls.
- Toggling it in the plug-in moves the host's bypass, and vice versa.
- No click when toggled during a wet tail.
- A test in `Tests/` that proves bypassed output equals the input (within a ramp allowance).
