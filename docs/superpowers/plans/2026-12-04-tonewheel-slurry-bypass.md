# Tonewheel, Slurry and Bypass Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add the Tonewheel (EQ) and Slurry (filter) cartridges and a header BYPASS button to FLIPMATIK.

**Architecture:** Each cartridge follows the Destructor pattern end to end. Bypass is a smoothed parameter that crossfades the final output to the latency-aligned dry buffer; it never touches `transport`.

**Tech Stack:** JUCE/C++, CMake, Windows. Build: `cmake --build build/windows-x64 --config Release`.

**Spec:** `docs/superpowers/specs/2026-12-04-tonewheel-slurry-bypass-design.md`

## Global Constraints
- Repo `C:\Users\Armin\Documents\AI Projects\cassetone-sway-wt`, branch `main`. Do not commit or push without asking the user.
- New module enum entries and new `rack::ModTarget` entries go at the END. IDs and names: `eq_*`, `filter_*`, `global_bypass`; card names Tonewheel, Slurry.
- Module count 17 -> 19 (38 instances) stays under the 64-bit `leavingCartridges` limit; the 30-card rack limit is unchanged.
- Test targets: `FLIPMATIKTransportTest`, `FLIPMATIKSpectralTest`, `FLIPMATIKEditorTest`; all must pass.

## Review Focus
- Slurry at Resonance 100% and Cutoff at the extremes: must stay finite and bounded (no NaN; NaN gradients crash the D2D cache).
- Tonewheel with all Gains at 0 dB: must pass audio unchanged (within 0.1 dB).
- A session saved before this change (stateVersion 13): must load with identical audio routing, second copies renumbered.
- Bypass on while Tape Stop is off: output equals dry and the transport speed stays at 1.
- Bypass toggled during playback: no click (output step under a small bound).

---

### Task 1: Tonewheel DSP
**Files:** Create `Source/Dsp/Tonewheel.h`; Test `Tests/test_transport.cpp` (`verifyTonewheel`, called next to `verifyDestructor`).
**Interfaces:** Produces `rack::TonewheelControls` (lowGain, lowFreq, mid1Gain, mid1Freq, mid1Q, mid2Gain, mid2Freq, mid2Q, highGain, highFreq, output) and `rack::Tonewheel` with `prepare(double sampleRate, const TonewheelControls&)`, `setTargets(const TonewheelControls&)`, `process(std::array<float,2>& frame, int channels, float wet)`, matching `rack::Destructor`'s shape.
- [ ] Write `verifyTonewheel`: with `play<rack::Tonewheel>`, +12 dB Mid 1 at 1 kHz raises a 1 kHz tone by 11-13 dB; all Gains 0 dB passes a tone within 0.1 dB; low shelf +12 dB lifts 60 Hz and leaves 8 kHz within 1 dB.
- [ ] Run `FLIPMATIKTransportTest`; expect compile failure or FAIL.
- [ ] Implement the header: four RBJ biquads per channel, coefficients smoothed per sample; Output in dB.
- [ ] Run the test; expect PASS.

### Task 2: Slurry DSP
**Files:** Create `Source/Dsp/Slurry.h`; Test `Tests/test_transport.cpp` (`verifySlurry`).
**Interfaces:** Produces `rack::SlurryControls` (type 0-4 for LP12, LP24, HP, BP, Notch; cutoff Hz; resonance 0-1; drive 0-1; mix 0-1) and `rack::Slurry` with the same `prepare`/`setTargets`/`process` shape as Task 1.
- [ ] Write `verifySlurry`: LP at 500 Hz cuts a 5 kHz tone by over 20 dB and passes 100 Hz within 1 dB; HP the reverse; Notch at 1 kHz cuts 1 kHz by over 20 dB; Resonance 1.0 with white noise stays finite and under 8.0; Mix 0 passes input through.
- [ ] Run; expect FAIL.
- [ ] Implement a TPT state-variable filter with clamped resonance and a soft saturator before it for Drive; LP24 is two LP12 stages.
- [ ] Run; expect PASS.

### Task 3: Wire both cards into the processor
**Files:** Modify `Source/RackProcessor.cpp` (module enum near line 122 -> add `tonewheelModule, slurryModule` before `moduleCount`; `Parameter` enum and `parameterIds`; parameter layout near 504; `enabledParameters`; `banks`; `prepare` near 598; `setTargets` near 712 and 1592; `renderChainFrame` near 1544; controls structs near 1802; module map near 1629; stateVersion 13 -> 14 and the second-copy migration at 1015-1020); `Source/Dsp/Modulation.h` (append `tonewheel*`/`slurry*` targets after `destructorMixTarget` at line 32 and their names after line 402); `Source/EffectNames.h` (array size 19, add Tonewheel `eq` and Slurry `filter` with `about` text).
**Interfaces:** Consumes Tasks 1-2. Produces parameters `eq_active`, `eq_low_gain` ... `eq_output`, `filter_active`, `filter_type`, `filter_cutoff`, `filter_resonance`, `filter_drive`, `filter_mix` (second copies via `secondaryId`) and the module enum values above.
- [ ] Write a processor test in `Tests/test_transport.cpp`: a rack with only Tonewheel active at +12 dB Mid 1 gives the expected boost through the full processor; same for Slurry LP; a modulation route with `copy` = 1 on `slurryCutoffTarget` moves only the second copy.
- [ ] Run; expect FAIL.
- [ ] Implement the wiring following Destructor line for line; add the migration test beside the one at `Tests/test_spectral.cpp:484` (version 13 racks renumber second copies from 17 to 19).
- [ ] Run Transport and Spectral tests; expect PASS.

### Task 4: Editor cards
**Files:** Modify `Source/RackEditor.cpp` (card layout `case 16` area near line 978 -> add cases 17 and 18, `featured` knobs, `modulationKnobs`, shelf cards); Test `Tests/test_editor.cpp`.
**Interfaces:** Consumes Task 3's parameter IDs and mod targets.
- [ ] Write the editor test: both cards appear on the shelf, can be dropped into the rack, show their featured knobs, and a cable can be dropped on a Slurry Cutoff knob.
- [ ] Run `FLIPMATIKEditorTest`; expect FAIL.
- [ ] Implement the two cards, reusing the existing knob and selector widgets; no perspective knobs.
- [ ] Run; expect PASS.

### Task 5: Bypass
**Files:** Modify `Source/RackProcessor.cpp` (toggle `globalBypass` "Bypass", id `global_bypass`; a `juce::SmoothedValue<float> bypassLevel` ramped over 20 ms; in `processBlock`'s output loop at about line 856, scale the wet blend by `1 - bypassLevel`); `Source/RackEditor.cpp` (a `BypassKey` button near `TransportKey`, attached with `ButtonAttachment` to `global_bypass`, placed in the header beside `stopKey` at about line 8031); Tests in both test files.
**Interfaces:** Produces parameter `global_bypass` (bool, default off).
- [ ] Write the tests: with Bypass on, a processor with Echolot active outputs the dry input within 1e-4 after the ramp, and `transport` stays at normal speed (output not slowed); toggling mid-block never steps the output by more than 0.1; the editor shows a BYPASS button in the header that toggles the parameter.
- [ ] Run; expect FAIL.
- [ ] Implement as above; do not call `transport.setControls` with the bypass state.
- [ ] Run Transport, Spectral and Editor tests; expect all PASS.

### Task 6: Full verification
- [ ] `cmake --build build/windows-x64 --config Release` for all four targets; run the three test executables; start `FLIPMATIK_Standalone` and look at both cards and the header button.
- [ ] Report to the user; ask before any commit.
