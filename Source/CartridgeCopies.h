#pragma once

#include <juce_core/juce_core.h>

namespace rack
{
// How many copies of each effect the rack can hold. Copy 0 keeps the plain parameter ids; copy 1 keeps "cart2_" (so
// sessions and automation from the two-copy versions still find their parameters) and the rest follow as "cart3_",
// "cart4_" and so on. An instance is copy * effectCount + effect, which does not depend on this number.
inline constexpr int cartridgeCopies = 8;

// The prefix a copy's parameter ids and component ids carry: none for the first copy.
inline juce::String copyPrefix(int copy)
{
    return copy <= 0 ? juce::String() : "cart" + juce::String(copy + 1) + "_";
}

// Which copy an id belongs to, from its prefix.
inline int copyOfId(const juce::String& id)
{
    if (id.startsWith("cart"))
    {
        const auto digits = id.substring(4).initialSectionContainingOnly("0123456789");
        if (digits.isNotEmpty() && id.substring(4 + digits.length()).startsWith("_"))
            return juce::jlimit(1, cartridgeCopies - 1, digits.getIntValue() - 1);
    }
    return 0;
}

// The id without a copy prefix: "cart3_grain_size" -> "grain_size".
inline juce::String withoutCopyPrefix(const juce::String& id)
{
    return id.substring(copyPrefix(copyOfId(id)).length());
}

// What a copy's parameter names end with: nothing for the first copy, " 2", " 3" and so on after it.
inline juce::String copySuffix(int copy)
{
    return copy <= 0 ? juce::String() : " " + juce::String(copy + 1);
}
}
