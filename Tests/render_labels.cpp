// A contact sheet of every cartridge label, drawn at the size the plugin draws it.
//
// The label art is the only part of the plugin that cannot be checked by measuring something: it either reads at
// a glance or it does not. The editor snapshots show whichever cards those tests happen to place, which is a
// handful of the thirty-four, so until now most labels could only be looked at by loading the plugin and
// dragging the card in. This writes them all to one PNG, under the same inner shadow, reflection and glint the
// real thing draws over them, which is what makes a thin or low-contrast label fail.
#include <juce_gui_basics/juce_gui_basics.h>

#include "EffectNames.h"
#include "RetroArt.h"

#include <iostream>

int main(int argc, char** argv)
{
    const juce::ScopedJuceInitialiser_GUI gui;
    const auto path = argc >= 2 ? juce::String(argv[1]) : juce::String("labels.png");

    constexpr int wide = 224, tall = 80, gap = 12, columns = 4, caption = 16;
    const auto rows = (static_cast<int>(rack::effectNames.size()) + columns - 1) / columns;
    juce::Image sheet(juce::Image::ARGB, columns * (wide + gap) + gap,
                      rows * (tall + gap + caption) + gap, true);
    juce::Graphics g(sheet);
    g.fillAll(juce::Colour(0xff131316));

    for (size_t i = 0; i < rack::effectNames.size(); ++i)
    {
        const auto column = static_cast<int>(i) % columns, row = static_cast<int>(i) / columns;
        const auto x = gap + column * (wide + gap), y = gap + row * (tall + gap + caption);
        rack::retro::label(g, juce::Rectangle<float>(static_cast<float>(x), static_cast<float>(y),
                                               static_cast<float>(wide), static_cast<float>(tall)), i);
        g.setColour(juce::Colours::white.withAlpha(.85f));
        g.setFont(juce::FontOptions(13.f));
        g.drawText(juce::String(static_cast<int>(i)) + "  " + rack::effectNames[i].name,
                   x, y + tall + 1, wide, caption, juce::Justification::centredLeft);
    }

    juce::File file = juce::File::getCurrentWorkingDirectory().getChildFile(path);
    auto stream = file.createOutputStream();
    if (stream == nullptr || !stream->openedOk())
    {
        std::cerr << "could not open " << path << '\n';
        return 1;
    }
    stream->setPosition(0);
    stream->truncate();
    juce::PNGImageFormat format;
    if (!format.writeImageToStream(sheet, *stream))
    {
        std::cerr << "could not write " << path << '\n';
        return 1;
    }
    std::cout << "wrote " << file.getFullPathName() << '\n';
    return 0;
}
