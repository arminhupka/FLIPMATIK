#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>

#include "EffectNames.h"

// The guide behind the Effects guide page: what every card is for, in plain words, and one line for every knob
// it has. It is data rather than prose on screen so that the page can search it, and so that the editor suite
// can check it against the rack's own parameter list: a card that grows a knob without a line here, or a line
// here naming a knob that no longer exists, fails the build's tests rather than quietly going stale.
//
// The categories are the same words the cartridge shelf's search filters by, so "reverb" typed in either place
// finds the same cards. FLIPMATIK is the tag for the cards that do something no other plug-in does -- the ones
// that generate rather than treat -- which is what a producer is usually hunting for when they open the shelf.
namespace rack::guide
{

struct Knob
{
    const char* id;    // the parameter's own id, so the page can print the rack's name for it
    const char* says;  // what it does, in one line
};

struct Card
{
    size_t effect;         // its index in rack::modules
    const char* tags;      // comma-separated categories
    const char* says;      // what the card is for, in two or three sentences
    std::vector<Knob> knobs;
};

// A part of the rack that is not a card: the modulators, the patch bay, the dots on a card's dock bar.
struct Part
{
    const char* name;
    const char* tags;
    const char* says;
};

// Every category, in the order the shelf shows them as tags.
const juce::StringArray& categories();

const std::vector<Card>& cards();
const std::vector<Part>& parts();

// The categories of one card, split, for the chip beside its name.
juce::StringArray tagsOf(size_t effect);

// Does this card answer to the typed text -- its name, one of its categories, its own description or any of its
// knobs? The shelf's search and the guide's search are the same question asked of the same data.
bool matches(size_t effect, const juce::String& typed);

}
