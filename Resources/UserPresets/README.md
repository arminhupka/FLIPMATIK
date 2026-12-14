# User presets, for review

Fifteen presets saved from the plug-in, put here so they can be loaded and listened to. They are **not** part
of the shipped library and nothing installs them.

The built-in library is `Resources/Presets`, which CMake zips whole and bakes into the binary
(`file(GLOB_RECURSE ... Resources/Presets/*)` in `CMakeLists.txt`, then `juce_add_binary_data`). This folder sits
outside that glob on purpose: a preset here reaches nobody until it is moved into a category under
`Resources/Presets`, and the library version in `Source/PresetLibrary.h` is bumped so installed libraries pick
the new files up.

To try one, drop it in `Presets/User` inside the data directory and open it from the browser:

- macOS: `~/Library/Application Support/Producersources/FLIPMATIK/Presets/User`
- Windows: `%APPDATA%/Producersources/FLIPMATIK/Presets/User`

Saved against the state format on this branch, so they want a build of it; the 8-copies change altered what a
preset holds, which is why the later ones are about 200 KB against the earlier ones' 30 KB.
