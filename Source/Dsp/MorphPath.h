#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <cmath>

// The path the XY pad's handle travels when it is let go: a Lissajous figure, where X and Y are each a sine of
// the same turn counted at its own rate. Brought over from Sonnet's morph module, whose catalogue of ratios is
// below unchanged.
//
// The pad's own position stays the centre. A path orbits the point the producer dragged to rather than replacing
// it, so Size reads as the orbit's reach and letting the path go quiet leaves the pad exactly where it was left.
namespace rack::morph
{
struct Path
{
    // The orbit's reach, as a share of the pad's half-width: 1 touches the edge from the centre.
    float size = .45f;
    float rotation = 0;    // degrees, turning the whole figure
    // How far X runs ahead of Y, in turns. A quarter turn is what opens a straight line into a circle, which is
    // why so many of the figures below differ in nothing else.
    float phase = .25f;
    int xFreq = 1, yFreq = 1;
};

struct Point { float x = 0, y = 0; };

// Where the path is after `turns` whole turns. Only the fraction matters, so a clock may count up forever.
inline Point at(const Path& path, double turns) noexcept
{
    const auto u = static_cast<float>(turns - std::floor(turns));
    constexpr auto twoPi = juce::MathConstants<float>::twoPi;
    const auto x = std::sin(twoPi * (static_cast<float>(path.xFreq) * u + path.phase));
    const auto y = std::sin(twoPi * (static_cast<float>(path.yFreq) * u));
    const auto angle = juce::degreesToRadians(path.rotation);
    const auto c = std::cos(angle), s = std::sin(angle);
    const auto reach = juce::jlimit(0.f, 1.f, path.size);
    return { reach * (x * c - y * s), reach * (x * s + y * c) };
}

struct Figure
{
    const char* name;
    int xFreq, yFreq;
    float phase;
};

// Sonnet's catalogue, in its order. The ratio is the figure; the phase is what tells two readings of one ratio
// apart, because a quarter turn opens a trace that a zero phase draws flat. A ribbon and a weave on the same
// ratio are the same two frequencies seen from a different point in the turn.
inline constexpr std::array<Figure, 36> figures {{
    { "Circle",            1, 1, .25f }, { "Figure Eight",      1, 2, 0.f   },
    { "Knot 3:2",          3, 2, .25f }, { "Line",              1, 1, 0.f   },
    { "Sideways Eight",    2, 1, 0.f   }, { "Double Loop 1:2",   1, 2, .1f   },
    { "Double Loop 2:1",   2, 1, .25f }, { "Ribbon 2:3",        2, 3, 0.f   },
    { "Knot 2:3",          2, 3, .25f }, { "Ribbon 3:2",        3, 2, .1f   },
    { "Wave 1:3",          1, 3, 0.f   }, { "Triple Loop 1:3",   1, 3, .25f },
    { "Wave 3:1",          3, 1, 0.f   }, { "Triple Loop 3:1",   3, 1, .25f },
    { "Wave 1:4",          1, 4, 0.f   }, { "Quad Loop 1:4",     1, 4, .1f   },
    { "Wave 4:1",          4, 1, 0.f   }, { "Quad Loop 4:1",     4, 1, .25f },
    { "Ribbon 3:4",        3, 4, 0.f   }, { "Weave 3:4",         3, 4, .1f   },
    { "Ribbon 4:3",        4, 3, 0.f   }, { "Weave 4:3",         4, 3, .25f },
    { "Ribbon 2:5",        2, 5, 0.f   }, { "Weave 2:5",         2, 5, .25f },
    { "Ribbon 5:2",        5, 2, 0.f   }, { "Weave 5:2",         5, 2, .1f   },
    { "Ribbon 3:5",        3, 5, 0.f   }, { "Weave 3:5",         3, 5, .25f },
    { "Ribbon 5:3",        5, 3, 0.f   }, { "Weave 5:3",         5, 3, .25f },
    { "Ribbon 4:5",        4, 5, 0.f   }, { "Weave 4:5",         4, 5, .25f },
    { "Ribbon 5:4",        5, 4, 0.f   }, { "Weave 5:4",         5, 4, .1f   },
    { "Weave 5:7",         5, 7, .25f }, { "Weave 7:8",         7, 8, .25f }
}};

inline juce::StringArray figureNames()
{
    juce::StringArray names;
    for (const auto& figure : figures)
        names.add(figure.name);
    return names;
}
}
