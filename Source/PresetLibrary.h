#pragma once

#include <juce_core/juce_core.h>
#include "FlipmatikPresets.h"

#include <array>
#include <utility>

namespace rack
{
// %APPDATA%/Producersources/FLIPMATIK (~/Library/Application Support/Producersources/FLIPMATIK on macOS).
// The plug-in was called MELTIT before: the first time FLIPMATIK runs, the MELTIT folder (with the presets the user
// saved there) moves to the new name, or is copied when it cannot be moved.
inline juce::File dataDirectory()
{
    auto base = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
   #if JUCE_MAC
    base = base.getChildFile("Application Support");
   #endif
    const auto vendor = base.getChildFile("Producersources");
    const auto current = vendor.getChildFile("FLIPMATIK");
    static const bool moved = [&]
    {
        const auto previous = vendor.getChildFile("MELTIT");
        if (current.exists() || !previous.isDirectory())
            return false;
        return previous.moveFileTo(current) || previous.copyDirectoryTo(current);
    }();
    juce::ignoreUnused(moved);
    return current;
}

// Bumped whenever Resources/Presets changes shape, so an installed library can be brought forward.
// 1 = the original "1. ESSENTIALS" / "2. CREATIVE FX" / "3. BASIC FX" layout.
// 2 = zero-padded categories ("002 ESSENTIALS") plus the new "001 FLIPMATICS".
// 3 = five more presets in "001 FLIPMATICS" (Copper Stutter, Glass Aquarium, Honey Trap, Moth Engine, Silk Undertow).
inline constexpr int presetLibraryVersion = 3;

// Categories that were renumbered in version 2. An installed library is renamed in place so the user's own
// edits and additions inside a category survive, instead of ending up duplicated beside a fresh copy.
inline constexpr std::array<std::pair<const char*, const char*>, 3> presetCategoryRenames {{
    { "1. ESSENTIALS",  "002 ESSENTIALS" },
    { "2. CREATIVE FX", "003 CREATIVE FX" },
    { "3. BASIC FX",    "004 BASIC FX" }
}};

// The preset library in the data directory. The presets are built into the plug-in; whenever the folder is
// missing or holds no presets, they are unpacked there. Existing files are never overwritten: an upgrade
// renames the categories it knows about and then copies in only the files that are not already present, so
// a user who edited or added presets keeps every one of them.
inline juce::File presetLibraryDirectory()
{
    static const auto directory = []
    {
        const auto root = dataDirectory();
        const auto target = root.getChildFile("Presets");
        const auto staging = root.getChildFile("Presets.unpacking");
        const auto marker = target.getChildFile(".library-version");

        // Unpacks the built-in library beside the target. Returns the "Presets" folder inside it, or a
        // nonexistent file if anything went wrong.
        const auto unpack = [&]
        {
            juce::MemoryInputStream stream(FlipmatikPresets::FlipmatikPresets_zip, FlipmatikPresets::FlipmatikPresets_zipSize, false);
            juce::ZipFile zip(stream);
            staging.deleteRecursively();
            if (zip.uncompressTo(staging, true).wasOk())
                return staging.getChildFile("Presets");
            return juce::File();
        };

        if (target.findChildFiles(juce::File::findFiles, true, "*.vstpreset").isEmpty())
        {
            // Nothing installed. Unpack beside the target and move it into place, so an interrupted run (a
            // host closing while the library is written) never leaves a half-filled folder that would pass
            // for a complete one.
            if (const auto fresh = unpack(); fresh.isDirectory())
            {
                target.deleteRecursively();
                fresh.moveFileTo(target);
            }
            staging.deleteRecursively();
        }
        else
        {
            // A library is already there. Bring it forward if it predates the current layout.
            const auto installed = marker.existsAsFile() ? marker.loadFileAsString().trim().getIntValue() : 1;
            if (installed < presetLibraryVersion)
            {
                for (const auto& [from, to] : presetCategoryRenames)
                {
                    const auto previous = target.getChildFile(from);
                    const auto renamed = target.getChildFile(to);
                    if (previous.isDirectory() && !renamed.exists())
                        previous.moveFileTo(renamed);
                }

                if (const auto fresh = unpack(); fresh.isDirectory())
                    for (const auto& file : fresh.findChildFiles(juce::File::findFiles, true, "*"))
                    {
                        const auto destination = target.getChildFile(file.getRelativePathFrom(fresh));
                        if (!destination.exists())
                        {
                            destination.getParentDirectory().createDirectory();
                            file.copyFileTo(destination);
                        }
                    }
            }
            staging.deleteRecursively();
        }

        target.createDirectory();
        marker.replaceWithText(juce::String(presetLibraryVersion));
        return target;
    }();
    return directory;
}
}
