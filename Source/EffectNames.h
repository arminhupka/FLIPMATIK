#pragma once

#include <array>

namespace rack
{
// Every cartridge's own name, printed on its label and used in its host parameter names ("Halo Decay").
// `prefix` is the parameter ID prefix, which keeps the original effect name: IDs never change with the names,
// so saved sessions and presets keep loading.
struct EffectName
{
    const char* name;
    const char* prefix;
};

inline constexpr std::array<EffectName, 15> effectNames {{
    { "Warbler", "tape" },
    { "Shiver", "tremolo" },
    { "Ember", "saturation" },
    { "Bitrot", "resampler" },
    { "Mirage", "chorus" },
    { "Echolot", "delay" },
    { "Rewind", "reverse" },
    { "Halo", "reverb" },
    { "Taffy", "stretch" },
    { "Camcorder", "vhs" },
    { "Swarm", "grain" },
    { "Prism", "spectral" },
    { "Postcard", "convolution" },
    { "Windharp", "resonator" },
    { "Choirbot", "vocoder" }
}};
}
