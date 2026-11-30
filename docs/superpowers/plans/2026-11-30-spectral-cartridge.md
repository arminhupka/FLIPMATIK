# Spectral Cartridge Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add a 12th rack cartridge, "Spectral", a single STFT card with six modes (Freeze, Smear, Drift, Warp, Sparse, Phase).

**Architecture:** A header-only DSP class `rack::SpectralMutator` in `Source/Dsp/Spectral.h`, with the same shape as `GranularCloud` (`prepare`, `beginBlock`, `setTargets`, per-frame `process`, `tailSeconds`, `picture`). It is wired into `RackProcessor.cpp` the way Grain was (active toggle, no slot parameter, runs last in legacy order), then into the editor (shelf, card art, spectrum screen). Algorithms are ported from the listening spike in `Tools/mutation-spike/main.cpp` (`spectral()`, `spectralDrift()`), with cleaner phase handling.

**Tech Stack:** C++20, JUCE 9 (`juce::dsp::FFT` is available, `juce_dsp` is linked), CMake/CTest, tests are native executables in `Tests/`.

**Spec:** `docs/superpowers/specs/2026-11-29-spectral-cartridge-design.md` (approved 2026-11-30). Spike for reference: `Tools/mutation-spike/`.

## Global Constraints

- Approved by Armin: one card, mode selector, six modes (Freeze, Smear, Drift, Warp, Sparse, Phase); featured knobs Mode, Amount, Size, Mix; extra knobs Tone and Rate (Freeze trigger division).
- Window sizes 1024 / 2048 / 4096 samples at 44.1 kHz (about 23 / 46 / 93 ms); scale window with sample rate so latency in ms stays constant.
- Real-time safe: no allocation, locking or file IO on the audio thread; all buffers sized for the maximum window in `prepare`.
- `editorModuleCount` goes 11 -> 12 and `moduleCount` must stay equal to it (`static_assert` in `RackProcessor.cpp:91`); `moduleCount * cartridgeCopies <= 32` and `cartridgeCopies * moduleCount + 1 <= slotMask` must still hold (24 and 25 of 31: fine).
- Saved sessions: `stateVersion` 7 -> 8; version 7 racks must load with cartridge numbering preserved (`withNewNumbering`, `RackProcessor.cpp:~700`).
- New modulation targets are appended at the end of the target enum and destination list so saved routes keep pointing at the same knobs (`Modulation.h:18-26`).
- GUI: top-down studio-lit hardware look, lamp top-left, long soft shadows, each card its own pedal finish (Armin's approved style; no perspective knobs). Verify by rendering through the editor test and looking at the PNG.
- **Deviation from the spec, call:** the spec says "report latency to the host". The rack has no latency mechanism (no `setLatencySamples`), cartridges move between slots at runtime, and Grain/Stretch behave the same way. Instead the dry signal inside the card is delayed by the same number of samples as the wet path, so Mix stays phase-aligned. Armin to confirm.

## Review Focus

1. **Sample rate and block size:** 44.1 / 96 / 192 kHz and 1-sample blocks must work; window length in ms constant (Task 1 test).
2. **Mode or Size changed while audio plays:** output stays finite, no burst louder than the input (Task 1 test).
3. **Silence, DC and very loud input (+12 dBFS):** output finite and bounded for every mode, including Freeze held for a long time and Drift (Task 1 test).
4. **Active toggled off/on mid-play and Mix = 0:** Mix 0 gives the dry signal exactly (delayed by latency), no pop on toggle (Task 1 and Task 2 tests).
5. **Old sessions and factory presets:** a v7 session with a custom rack order loads with the same order; presets that lack Spectral parameters leave Spectral inactive (Task 2 test).

---

### Task 1: SpectralMutator DSP engine

**Files:**
- Create: `Source/Dsp/Spectral.h`
- Create: `Tests/test_spectral.cpp`
- Modify: `Tests/CMakeLists.txt` (add target `MELTITSpectralTest`, test `MELTIT.Spectral`, same include/link block as the other tests)

**Interfaces:**
- Produces (namespace `rack`):
  ```cpp
  enum class SpectralMode { freeze, smear, drift, warp, sparse, phase };
  struct SpectralControls {
      int mode = 0;          // SpectralMode
      float amount = .5f;    // 0..1, meaning depends on mode (see spec table)
      int size = 1;          // 0,1,2 -> 1024,2048,4096 samples at 44.1 kHz
      float tone = .5f;      // 0..1, 0 = dark, .5 = flat, 1 = bright (post tilt)
      float mix = .5f;       // 0..1
      int division = 10;     // freeze trigger, same table as GranularCloud::divisionNames()
  };
  struct SpectrumPicture { std::array<float, 48> bars {}; bool active = false; };
  class SpectralMutator {
  public:
      void prepare(double sampleRate, SpectralControls);
      void beginBlock(SpectralControls, const juce::AudioPlayHead*);
      void setTargets(SpectralControls);
      void process(std::array<float, 2>& samples, int channelCount, float wet); // one frame in, one frame out
      int latencySamples() const;      // current window, dry path is delayed by this much
      double tailSeconds() const;
      SpectrumPicture picture() const; // 48 log-spaced magnitude bars, 0..1, for the card screen
  };
  ```
- Consumes: `beatsForDivision` and the division name table from `Granular.h`/`Effects.h` (same as Grain) for Freeze retrigger; fall back to 120 BPM when the host gives no tempo.

Mode behaviour (port from the spike, `Tools/mutation-spike/main.cpp`):
| Mode | Per-frame operation | `amount` |
|------|---------------------|----------|
| freeze | on each division boundary capture the magnitude spectrum; hold it with smoothed phase advance and small phase jitter, crossfade in/out over 2 frames | 0 = fast crossfade/jittery, 1 = smooth long hold |
| smear | peak-hold magnitude with per-frame decay | decay 0.80..0.995 |
| drift | output magnitude chases input in the log domain, rescaled to input frame energy | rate 0.15..0.005 (higher amount = slower) |
| warp | move bin k to k*ratio, keep max magnitude per target bin | ratio 0.5..2.5, 0.5 of amount = 1.0 |
| sparse | keep the loudest N bins | N 64..4 (higher amount = fewer) |
| phase | magnitudes kept; phase blended between zero (robot) and random (whisper) | 0 = robot, 1 = whisper |

- [ ] **Step 1: Write the failing tests in `Tests/test_spectral.cpp`** (plain `main`, throws on failure, prints OK, same style as `test_transport.cpp`). Tests, each with its assertion:
  - `identityIsDelayedInput`: Smear with `amount = 0`, `mix = 1`, 1 kHz sine, 44.1 kHz -> after the first window, output RMS within 1 dB of input RMS and `latencySamples() == 2048`.
  - `mixZeroIsDry`: any mode, `mix = 0` -> `out[n] == in[n - latencySamples()]` exactly for 4096 samples.
  - `freezeHoldsAfterInputStops`: Freeze, noise burst 0.5 s then digital silence -> RMS of the next 1 s is above 0.1 of the burst RMS; with `amount` 1 and 30 s of silence still finite and below 1.0.
  - `warpMovesPeak`: Warp ratio 2.0 (amount for 2.0), 1 kHz sine -> strongest bin of the output within 5% of 2 kHz.
  - `sparseReducesBins`: Sparse with 4 bins on white noise -> fewer than 12 bins above -40 dB of the peak in a late frame.
  - `finiteEverywhere`: for every mode, sizes 0..2, sample rates 44100/96000/192000, block sizes 1 and 1024, input amplitude 4.0 (+12 dBFS), DC input, and silence: every output sample `std::isfinite` and `abs <= 8`.
  - `modeAndSizeSwitchWhilePlaying`: switch mode and size every 5000 samples for 2 s of noise; all finite, peak output <= 2x input peak.
  - `windowMsConstantAcrossRates`: `latencySamples() / rate` equals 0.0464 s +-1 ms for size 1 at the three rates.
- [ ] **Step 2: Add the CMake target and run it to verify it fails**

  Run: `cmake --build build/windows-x64 --config Release --target MELTITSpectralTest` (fails: `Spectral.h` missing).
- [ ] **Step 3: Implement `SpectralMutator` in `Source/Dsp/Spectral.h`.** Use `juce::dsp::FFT` for sizes 1024/2048/4096 preallocated in `prepare`; hop = window/4; Hann analysis + synthesis with 1/1.5 normalisation (as in the spike); input and output rings per channel; dry delay line of `latencySamples()`; `wet` argument is the module's activation fade like other effects; Tone is a one-pole tilt on the output; size changes are applied at the next hop boundary and cross-fade over one hop; guard every frame with `std::isfinite` and clamp. Phase handling: where the spike advanced phase by bin-centre frequency, use the standard phase-vocoder instantaneous-frequency estimate for Freeze and Smear, tuned until freeze of a sine stays a stable sine (test `warpMovesPeak` style check on a frozen sine: peak stays within 1 bin).
- [ ] **Step 4: Run `MELTITSpectralTest` and verify all tests pass**

  Run: `ctest --preset windows-release -R MELTIT.Spectral --output-on-failure` -> `100% tests passed`.
- [ ] **Step 5: Commit** `git add Source/Dsp/Spectral.h Tests/test_spectral.cpp Tests/CMakeLists.txt && git commit -m "feat: add SpectralMutator DSP engine"`

---

### Task 2: Processor wiring, parameters, modulation, state migration

**Files:**
- Modify: `Source/RackProcessor.cpp` (parameter enum ~l.45, id array ~l.79, module enum l.88, prefixes l.94, active list l.97, bank member l.128, layout ~l.307-331, prepare l.401, beginBlock l.479, tail l.625, process switch l.1043, targets l.1078, legacy order l.1108, controls builder after `grainControls` l.1203, state version l.639/666/680, `withNewNumbering` comment ~l.703, `spectralPicture` override near l.899)
- Modify: `Source/Dsp/Modulation.h` (append `spectralAmountTarget, spectralToneTarget, spectralMixTarget` before `modTargetCount` l.26; append "Spectral Amount", "Spectral Tone", "Spectral Mix" to `destinations()` l.276)
- Modify: `Source/RackEditor.h` (`editorModuleCount = 12`; `virtual SpectrumPicture spectralPicture(int instance) const = 0;`; include `Spectral.h`)
- Modify: `Tests/test_spectral.cpp` (processor-level tests, uses `createPluginFilter()` like `test_transport.cpp`)

**Interfaces:**
- Consumes: Task 1 `SpectralMutator`, `SpectralControls`, `SpectrumPicture`.
- Produces: parameter ids `spectral_active` (bool, default off), `spectral_mode` (choice: Freeze, Smear, Drift, Warp, Sparse, Phase; default Smear), `spectral_amount` (0-100 %, default 50), `spectral_size` (choice 1024/2048/4096, default 2048), `spectral_tone` (0-100 %, default 50), `spectral_mix` (0-100 %, default 50), `spectral_rate` (choice, `GranularCloud::divisionNames()`, default 10); `spectralModule` enum value 11 (= index right after `grainModule`); modulation targets `rack::spectralAmountTarget`, `spectralToneTarget`, `spectralMixTarget`; `stateVersion` 8.

- [ ] **Step 1: Write failing processor tests in `Tests/test_spectral.cpp`:**
  - `parametersExist`: every id above is found by `setParameter`, including the `cart2_` copies.
  - `rackProcessesSpectral`: set `spectral_active=1`, `spectral_mode` Smear, `spectral_mix=100`, feed 1 s of noise at 48 kHz in 240-sample blocks -> output finite and different from the dry input.
  - `activeToggleNoPop`: toggle `spectral_active` every 0.25 s during a 1 kHz sine; max sample-to-sample jump <= 0.2.
  - `v7SessionLoads`: build a state with `stateVersion 7` and a custom `cartridgeOrder` containing second copies (copy a saved state via `getStateInformation` then patch `stateVersion` to 7); `setStateInformation` succeeds and `getStateInformation` roundtrip keeps the order of the first-copy modules.
  - `oldPresetLeavesSpectralOff`: load `Resources/Presets/3. BASIC FX/REVERSE/-OCTAVE 1-2.vstpreset` through the processor and assert `spectral_active == 0`.
- [ ] **Step 2: Run to verify they fail** (`ctest -R MELTIT.Spectral`: parameters missing).
- [ ] **Step 3: Implement the wiring** following Grain: add the ids to the enum and the id array in the same order; layout lines with `toggle`, `choice`, `number` helpers; `spectralModule` before `moduleCount` and its prefix `"spectral_"` / active id in the arrays at l.94/97; `rack::SpectralMutator spectralEffect` in the bank; `spectralControls(m, layer)` builder using `route(...)` for amount/tone/mix with the three new targets; hook `prepare`, `beginBlock`, `setTargets`, `process` (`case spectralModule`), tail; add `result[spectralModule] = spectralModule;` in legacy order; migration: `if (version < 8) order = withNewNumbering(order, version < 6 ? vhsModule : version < 7 ? grainModule : spectralModule);`, accept `version <= 8`, write `stateVersion` 8; implement `spectralPicture(int instance)` returning `banks[instance / moduleCount].spectralEffect.picture()`.
- [ ] **Step 4: Run tests** -> `ctest --preset windows-release -R "MELTIT.Spectral|MELTIT.Transport" --output-on-failure` all pass (Transport must still pass).
- [ ] **Step 5: Commit** `git commit -am "feat: wire Spectral cartridge into the rack processor"` (plus new files).

---

### Task 3: Preset tables and factory presets

**Files:**
- Modify: `Source/RackPresets.h` (`cartridgeIds` array size 11 -> 12 with `{ "spectral", "spectral_active" }` at l.~83-88; `generatorExtras()` array size 3 -> 6 with the presets below)
- Test: `Tests/test_spectral.cpp`

**Interfaces:**
- Consumes: parameter ids from Task 2.
- Produces: extra presets "Spectral Freeze Pad", "Spectral Glass Smear", "Spectral Drift Dream" in the same `Preset` format as "Grain Cloud" (tag index 4; Armin to adjust after listening). Values: Freeze Pad = mode 0, amount 70, size 2, rate division 8, mix 70; Glass Smear = mode 1, amount 85, size 1, tone 65, mix 60; Drift Dream = mode 2, amount 80, size 2, mix 80.

- [ ] **Step 1: Failing test `factoryPresetsLoad`:** every preset in `generatorExtras()` can be applied to the processor (`spectral_*` ids resolve) and renders 1 s of noise to finite output.
- [ ] **Step 2: Run, verify fail** (array size / missing ids).
- [ ] **Step 3: Implement** the two table edits above.
- [ ] **Step 4: Run** `ctest -R "MELTIT.Spectral|MELTIT.Editor"` -> pass (Editor test loads presets and must still pass).
- [ ] **Step 5: Commit** `git commit -am "feat: Spectral factory presets"`.

---

### Task 4: Editor registration and spectrum screen

**Files:**
- Modify: `Source/RackEditor.cpp` (`modules` l.88: add `{ "Spectral", "spectral" }`; knob id list l.158-161: add `spectral_amount`, `spectral_tone`, `spectral_mix`; tint switch l.959 add `case 11`; `featured` l.1514: `{{ "amount", "size", "tone", "mix" }}`; quick selector l.2124: `prefix.endsWith("spectral_") ? "mode"`; new class `SpectralScreen` modelled on `GrainScreen` l.1590; card ctor near l.2094 creates it; `setSpectralSource` like `setGrainSource` l.2223; layout l.2271 and member l.2402; shelf size l.7337; source hookup l.6827)
- Test: `Tests/test_editor.cpp`, `Tests/CMakeLists.txt` (one new PNG argument `editor-spectral.png`; add it at the END of the argument list so existing `argv[n]` indexes stay valid)

**Interfaces:**
- Consumes: `EditorModel::spectralPicture(int instance)` from Task 2; `rack::SpectrumPicture`.
- Produces: components with ids `spectral_cartridge` (shelf button), `spectral_screen`, `spectral_quick_mode`, and knobs `spectral_amount`, `spectral_size`, `spectral_tone`, `spectral_mix`.

- [ ] **Step 1: Write the failing editor test** (new section in `Tests/test_editor.cpp` after the Grain section ~l.585-610): drag `spectral_cartridge` onto `add_slot`; assert `spectral_active == 1`, controls `spectral_amount`, `spectral_size`, `spectral_tone`, `spectral_mix`, `spectral_quick_mode`, `spectral_screen` exist; change the quick selector and assert `spectral_mode` follows; snapshot to the new PNG argument.
- [ ] **Step 2: Run** `ctest -R MELTIT.Editor` -> fails (no spectral card).
- [ ] **Step 3: Implement** the editor pieces. `SpectralScreen` paints the 48 bars from `picture()` as a phosphor spectrum on a dark screen, with the mode name top-left and window size ms top-right (follow `GrainScreen`/`VhsScreen` for timer, repaint, accessibility title). Colour: ice-blue/violet to differ from Grain's gold/mint.
- [ ] **Step 4: Run** `ctest -R MELTIT.Editor` -> pass; open `editor-spectral.png` and check by eye that the card is aligned (knobs on shared lines, nothing clipped) before moving on.
- [ ] **Step 5: Commit** `git commit -am "feat: Spectral card in the editor"`.

---

### Task 5: Card artwork (RetroArt) and full verification

**Files:**
- Modify: `Source/RetroArt.cpp` (every site that switches on effect index 10 needs index 11: l.578 icon, l.618 names array (append "Spectral"), l.1707 cartridge face, l.1900 label lettering, l.1976 tile layout (reuse Grain's four-knobs-under-screen layout), l.1989 `cardScreen` (`e == 8 || e == 9 || e == 10 || e == 11`), l.2326 panel finish, l.2587 skirt/cap; check `safeEffect` l.64 and any `editorModuleCount`-sized arrays)
- Modify: `README.md` (add Spectral to the cartridge list if one exists)

**Interfaces:**
- Consumes: nothing new; relies on `editorModuleCount == 12`.
- Produces: distinct Spectral finish: ice-blue / violet metal under a smoked header, spectrum-bar motif.

- [ ] **Step 1: Failing check:** `ctest -R MELTIT.Editor` fails the new assertion added to the Task 4 test: `editor-spectral.png` is not identical to the Grain card render (compare image hashes of the two card regions) and the card art is not the default fallback (the default switch arm at `RetroArt.cpp:~1978` must not be used for effect 11).
- [ ] **Step 2: Implement** all switch sites above; keep top-down studio light (lamp top-left, long soft shadows).
- [ ] **Step 3: Run the full suite:** `cmake --build --preset windows-release` then `ctest --preset windows-release --output-on-failure` -> all pass (Transport, Editor, Spectral).
- [ ] **Step 4: Visual check:** build `MELTIT_Standalone`, or open the editor test PNGs, and verify the Spectral card next to Grain and VHS: header lettering, knob alignment, screen inset, shelf icon, cartridge cap.
- [ ] **Step 5: Commit** `git commit -am "feat: Spectral cartridge artwork"`.

---

## Self-Review (done by the author)

- **Spec coverage:** one card + six modes (Tasks 1-2), knobs Mode/Amount/Size/Tone/Mix/Rate (Task 2), live spectrum screen (Task 4), presets (Task 3), shelf/art (Tasks 4-5), state migration (Task 2), latency (Global Constraints deviation). Non-goals not planned.
- **Types:** `SpectralControls`, `SpectrumPicture`, `spectralPicture`, `spectralModule`, target names are used identically in Tasks 1-5.
- **Review Focus:** items 1-3 pinned in Task 1 tests, item 4 in Tasks 1-2, item 5 in Task 2.
- **Open for Armin:** confirm latency deviation; mode set is my proposal; factory preset values are first guesses.
