# Parked idea: neural timbre transfer (for a separate plugin, not MELTIT)

Decision (Armin, 2026-11-27): liked concept #10 from the sound-mutation list, but it does not fit MELTIT's tape-rack
architecture. Kept here for a different plugin.

## What it is
A neural model (RAVE: encoder -> latent -> decoder; DDSP: network drives a harmonic + noise synth) trained on a target
sound re-synthesises the input in that timbre, keeping pitch / rhythm. Latent-space knobs give organic mutations.

## What already exists (checked via web search, 2026-11-27)
- Neutone (Qosmo): host plugin + open-source SDK for running RAVE / DDSP-style models in a DAW. Morpho listed ~$99; its
  own models are trained on audio Qosmo has rights to. https://qosmo.jp/en/r-and-d/neutone
- Magenta DDSP-VST: open-source DDSP plugin. https://magenta.tensorflow.org/ddsp-vst
- RAVE (IRCAM) + nn~ for Max/Pd. Model collection by the Intelligent Instruments Lab is CC-BY-NC-4.0, i.e. NOT shippable
  inside a paid product without permission. https://github.com/acids-ircam/RAVE
- Research: neural-codec morphing, arXiv 2607.12725.

## Open questions before any build
- License of every model we would ship (and of the Neutone SDK) - unverified.
- Latency and CPU: model must run off the audio thread; tens to hundreds of ms.
- Does a new plugin add anything over Neutone? Unique angle needed (e.g. own trained models, a cassette-themed model set).

## Cheap first step
Offline listening test: run available models on the same source clips as Tools/mutation-spike and judge whether it is worth it.
