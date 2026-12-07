# Prism Smear: what it is today, what it is missing

## What Smear does now

Smear is one of the six modes of the Prism (spectral) cartridge. It is a **per-bin peak hold with
exponential release**, run inside the STFT loop in `Source/Dsp/Spectral.h`:

```
if (mag[k] >= held[k] * decay)      // a louder bin recaptures the hold
{ held[k] = mag[k]; acc[k] = ph[k]; adv[k] = inst[k]; }
else                                 // otherwise the hold bleeds away
{ held[k] *= decay; acc[k] = wrap(acc[k] + adv[k]); }
```

`Amount` maps to one number, `decay = .80 + .195 * amount`, so the whole spectrum releases at the
same speed (roughly 25 ms at 0, several seconds at 1). While a bin is releasing, its phase keeps
advancing at the rate it was captured with, which is what makes the tail sing instead of buzz.

## The three limits worth fixing

**1. One decay for the whole spectrum.** The low end holds for exactly as long as the air does. On
anything with a kick or an 808 in it — i.e. almost everything this plug-in gets pointed at — a long
Smear turns into a wall of low-mid mud long before the top end gets interesting. Producers end up
EQing the card's output rather than using it.

**2. The smear only runs in time, never across frequency.** Each bin holds in its own lane, so a
pitched note smears into a longer pitched note. There is no way to turn it into a band, a cloud, or
a wash. The name promises a frequency-axis smear the DSP never does.

**3. The tail has no content of its own.** It is strictly a decaying copy of what came in. Nothing
can grow in it.

## The three controls added

All three default to the value that reproduces today's output exactly, so every existing preset and
saved session plays back unchanged.

| Control | Range | Default | What it does |
|---|---|---|---|
| `spectral_smear_tilt` | -100…100 % | 0 | Makes the release time depend on frequency |
| `spectral_smear_blur` | 0…100 % | 0 | Spreads the held magnitudes across neighbouring bins |
| `spectral_smear_shimmer` | 0…100 % | 0 | Folds an octave-up copy of the tail back into the tail |

### Tilt

The release is an exponential, `held *= decay`, so the hold time is `-1 / ln(decay)` hops. Scaling
the *exponent* per bin scales the hold time per bin:

```
decay[k] = exp(ln(decay) * s[k]),  s[k] = pow(4, -tilt * (u[k] - .5) * 2)
```

`u[k]` is the bin's position on a log frequency axis from 40 Hz to 18 kHz, the same axis the card's
screen draws, clamped to 0…1. At `tilt = 0`, `s[k] == 1` for every bin and the expression collapses
to today's single decay. At `tilt = +1` the top of the band holds four times longer than the middle
and the bottom four times shorter: the low end stays tight and percussive while the air turns into a
long shimmer. At `tilt = -1` it is the other way round — a sub drone under a dry top.

`u[k]` is cheap but not free (a `log`), so it is precomputed once per bin in `Engine::restart`,
where `n` and the sample rate are both already known.

### Blur

After the hold loop, the held magnitudes get `passes` rounds of a three-tap `[a, 1-2a, a]` kernel.
Phases are left alone: they are already the accumulated, advancing ones, so a diffuse magnitude over
singing phases is what turns a held note into a band of cloud rather than a chorus of it. `a` runs
to .25 (the point where the kernel stops being a smoother and starts being a comb) and the pass
count to 4, so the widest setting spreads energy over roughly ±8 bins.

At `blur = 0` the loop is skipped entirely — not merely a no-op kernel, so there is no rounding
drift against the old output.

### Shimmer

During release only, bin `k` receives `held[k / 2] * shimmer * .7`, an octave-up copy of the tail.
It is added to the magnitude and the bin keeps its own accumulated phase, which is the right
approximation here: the tail's phases are already synthetic, so the added partial lands as a tone at
the bin's frequency rather than as a transient. The attack is untouched — only bins that are
releasing get the fold — so the dry hit stays clean and the shimmer grows behind it.

## What is deliberately not changed

- The `Amount` knob still means the base decay. No preset's Smear changes meaning.
- Modes other than Smear read none of the three.
- `publishTail()` already reports a four-second tail for Smear; tilt can lengthen the top end past
  that, but the reported tail is a release-time hint for the host, not a correctness bound.
