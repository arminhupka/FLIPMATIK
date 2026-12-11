#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

// The SHAPE modulation source's hand-drawn envelope (modelled on Sonnet's curve editor): points from left to right,
// each with a value from 0 (no change) to 1 (the route's full depth), joined by segments that can be bent.
namespace rack
{
struct ShapePoint
{
    float t = 0, value = 0;
    // How the segment starting at this point bends, -1..1: negative moves the change to its start (fast then slow),
    // positive to its end (slow then fast), zero is straight. Unused on the last point.
    float bend = 0;
    bool operator==(const ShapePoint&) const = default;
};

class ShapeCurve
{
public:
    static constexpr int maxPoints = 64;

    ShapeCurve() : ShapeCurve(preset(0)) {}

    // ---- the ready-made shapes --------------------------------------------------------------------------
    //
    // The first nine were here from the start; the rest come from Sonnet's shape library, which is where this
    // curve editor came from in the first place.
    //
    // The two projects describe the vertical axis in opposite words -- Sonnet calls its top "takes nothing away",
    // this one calls its top the route's full depth -- so the levels look like they want flipping on the way in.
    // They do not. Compare the curves the two call by the same name: Sonnet's Pluck opens at 1 and decays, and so
    // does the Pluck that was already here; its Reverse Swell climbs 0 to 1, and so does Swell. The prose
    // disagrees and the drawings agree, and it is the drawing a producer picks off the grid. Flipping them would
    // have turned every gate into its own inverse, which still looks like a gate.
    //
    // Sonnet's "Time" and "Repeat" groups are named for the tape engine they were drawn to drive, and their
    // levels encode its divisions -- Half Time 2x is a ramp to exactly 0.5 because 0.5 meant half speed there.
    // Here a shape is a route's depth over a bar and drives whatever it is patched to, so those names would
    // promise something this source does not do, with Taffy and WHIPLASH on the shelf actually doing it. They are
    // renamed for the curve they draw; the rest keep Sonnet's names.
    static juce::StringArray presetNames()
    {
        juce::StringArray names;
        for (const auto& entry : catalogue())
            names.add(entry.name);
        return names;
    }

    static ShapeCurve preset(int index)
    {
        const auto& all = catalogue();
        const auto& entry = all[static_cast<size_t>(juce::jlimit(0, static_cast<int>(all.size()) - 1, index))];
        ShapeCurve curve(entry.points);
        curve.tidy();
        return curve;
    }

    static int presetCount() { return static_cast<int>(catalogue().size()); }

    // The group each shape is filed under, for the menu that opens at the pointer: sixty-seven in one list is a
    // scroll, the same sixty-seven in ten groups is a choice.
    static juce::String presetGroup(int index)
    {
        const auto& all = catalogue();
        return all[static_cast<size_t>(juce::jlimit(0, static_cast<int>(all.size()) - 1, index))].group;
    }

private:
    struct Preset
    {
        const char* group;
        const char* name;
        std::vector<ShapePoint> points;
    };

    // Two points this close read as a jump rather than a slope.
    static constexpr float edge = .002f;

    // Open for `duty` of each step on an even grid, shut for the rest. Four points a step, and the budget is 64,
    // so a sixteen-step gate closes on its last step instead of repeating its opening level at t = 1 -- which is
    // the hold the player already does at the end of a curve.
    static std::vector<ShapePoint> evenGate(int steps, float duty)
    {
        std::vector<ShapePoint> p;
        for (int k = 0; k < steps; ++k)
        {
            const auto start = static_cast<float>(k) / static_cast<float>(steps);
            const auto length = 1.f / static_cast<float>(steps);
            p.push_back({ start, 1 });
            if (duty < 1)
            {
                p.push_back({ start + length * duty - edge, 1 });
                p.push_back({ start + length * duty, 0 });
            }
            p.push_back({ start + length - edge, duty < 1 ? 0.f : 1.f });
        }
        if (static_cast<int>(p.size()) < maxPoints)
            p.push_back({ 1, 1 });
        return p;
    }

    // The same, on a named pattern: on[i] says whether that step plays.
    static std::vector<ShapePoint> patternGate(const std::vector<bool>& on, float duty)
    {
        std::vector<ShapePoint> p;
        const auto steps = static_cast<int>(on.size());
        for (int k = 0; k < steps; ++k)
        {
            const auto start = static_cast<float>(k) / static_cast<float>(steps);
            const auto length = 1.f / static_cast<float>(steps);
            const auto level = on[static_cast<size_t>(k)] ? 1.f : 0.f;
            p.push_back({ start, level });
            // A duty of one holds the step all the way through, and the pair that shuts it would otherwise be
            // written at a point earlier than the pair that opened it.
            if (duty < 1)
            {
                p.push_back({ start + length * duty - edge, level });
                p.push_back({ start + length * duty, 0 });
            }
            p.push_back({ start + length - edge, duty < 1 ? 0.f : level });
        }
        if (static_cast<int>(p.size()) < maxPoints)
            p.push_back({ 1, on.front() ? 1.f : 0.f });
        return p;
    }

    // Down on the beat and back up over `recovery` of it: the sidechain shape.
    static std::vector<ShapePoint> pump(int beats, float floorLevel, float recovery, float bend)
    {
        std::vector<ShapePoint> p;
        for (int k = 0; k < beats; ++k)
        {
            const auto start = static_cast<float>(k) / static_cast<float>(beats);
            const auto length = 1.f / static_cast<float>(beats);
            p.push_back({ start, floorLevel, bend });
            p.push_back({ start + length * recovery, 1 });
            p.push_back({ start + length - edge, 1 });
        }
        p.push_back({ 1, floorLevel });
        return p;
    }

    // Hits on the beat and decays; its opposite swells into the beat and cuts.
    static std::vector<ShapePoint> plucks(int beats, float decayTo, float bend)
    {
        std::vector<ShapePoint> p;
        for (int k = 0; k < beats; ++k)
        {
            const auto start = static_cast<float>(k) / static_cast<float>(beats);
            p.push_back({ start, 1, bend });
            p.push_back({ start + 1.f / static_cast<float>(beats) - edge, decayTo });
        }
        p.push_back({ 1, 1 });
        return p;
    }

    static std::vector<ShapePoint> swells(int beats, float bend)
    {
        std::vector<ShapePoint> p;
        for (int k = 0; k < beats; ++k)
        {
            const auto start = static_cast<float>(k) / static_cast<float>(beats);
            p.push_back({ start, 0, bend });
            p.push_back({ start + 1.f / static_cast<float>(beats) - edge, 1 });
        }
        p.push_back({ 1, 0 });
        return p;
    }

    // Flat held levels on an even grid.
    static std::vector<ShapePoint> stepped(const std::vector<float>& levels)
    {
        std::vector<ShapePoint> p;
        const auto count = static_cast<int>(levels.size());
        for (int k = 0; k < count; ++k)
        {
            const auto start = static_cast<float>(k) / static_cast<float>(count);
            p.push_back({ start, levels[static_cast<size_t>(k)] });
            p.push_back({ start + 1.f / static_cast<float>(count) - edge, levels[static_cast<size_t>(k)] });
        }
        p.push_back({ 1, levels.front() });
        return p;
    }

    // Sonnet smooths its sine through the peaks and zeroes with Catmull-Rom. There is no smoothed segment here --
    // a point carries one bend, and one bend cannot be slow, fast, then slow again -- so the curve is sampled
    // instead, finely enough to read as round and coarsely enough to stay inside the point budget.
    static std::vector<ShapePoint> sine(int cycles)
    {
        std::vector<ShapePoint> p;
        const auto points = juce::jmin(maxPoints - 1, cycles * 12);
        for (int k = 0; k <= points; ++k)
        {
            const auto t = static_cast<float>(k) / static_cast<float>(points);
            p.push_back({ t, .5f + .5f * std::sin(juce::MathConstants<float>::twoPi * static_cast<float>(cycles) * t) });
        }
        return p;
    }

    static std::vector<ShapePoint> triangles(int cycles)
    {
        std::vector<ShapePoint> p;
        for (int k = 0; k < cycles; ++k)
        {
            const auto start = static_cast<float>(k) / static_cast<float>(cycles);
            p.push_back({ start, 0 });
            p.push_back({ start + .5f / static_cast<float>(cycles), 1 });
        }
        p.push_back({ 1, 0 });
        return p;
    }

    static std::vector<ShapePoint> saw(int cycles, bool up)
    {
        std::vector<ShapePoint> p;
        for (int k = 0; k < cycles; ++k)
        {
            const auto start = static_cast<float>(k) / static_cast<float>(cycles);
            p.push_back({ start, up ? 0.f : 1.f });
            p.push_back({ start + 1.f / static_cast<float>(cycles) - edge, up ? 1.f : 0.f });
        }
        p.push_back({ 1, up ? 0.f : 1.f });
        return p;
    }

    // Wandering motion: the levels sampled smoothly rather than held, so it drifts instead of stepping.
    static std::vector<ShapePoint> drift(const std::vector<float>& levels)
    {
        std::vector<ShapePoint> p;
        const auto count = static_cast<int>(levels.size());
        for (int k = 0; k < count; ++k)
            p.push_back({ static_cast<float>(k) / static_cast<float>(count), levels[static_cast<size_t>(k)],
                          k % 2 == 0 ? .35f : -.35f });
        p.push_back({ 1, levels.front() });
        return p;
    }

    // Lengths and levels in order, each held flat: Sonnet's uneven steps.
    static std::vector<ShapePoint> holds(const std::vector<std::pair<float, float>>& runs)
    {
        std::vector<ShapePoint> p;
        float at = 0;
        for (const auto& [length, level] : runs)
        {
            p.push_back({ at, level });
            at += length;
            p.push_back({ at - edge, level });
        }
        p.push_back({ 1, runs.front().second });
        return p;
    }

    static const std::vector<Preset>& catalogue()
    {
        static const std::vector<Preset> all = []
        {
            std::vector<Preset> list;
            // The group a shape belongs to is whichever section it is written under, so the two cannot drift
            // apart the way a separate table of boundaries would.
            const char* group = "";
            const auto section = [&group](const char* name) { group = name; };
            const auto add = [&list, &group](const char* name, std::vector<ShapePoint> points)
            {
                list.push_back({ group, name, std::move(points) });
            };

            // The nine that were here first, in the places producers already know them by.
            section("FLIPMATIK");
            add("Pluck", { { 0, 0, -.8f }, { .04f, 1, -.7f }, { 1, 0 } });
            add("Swell", { { 0, 0, .6f }, { .85f, 1, -.4f }, { 1, 0 } });
            add("Ramp Up", { { 0, 0 }, { 1, 1 } });
            add("Ramp Down", { { 0, 1 }, { 1, 0 } });
            add("Triangle", { { 0, 0 }, { .5f, 1 }, { 1, 0 } });
            add("Pump", { { 0, 0, .7f }, { .25f, 1, 0 }, { .25f, 0, .7f }, { .5f, 1, 0 }, { .5f, 0, .7f },
                          { .75f, 1, 0 }, { .75f, 0, .7f }, { 1, 1 } });
            add("Gate 1/8", evenGate(8, .5f));
            add("Bounce", { { 0, 1, .6f }, { .3f, 0, -.6f }, { .5f, .6f, .6f }, { .7f, 0, -.6f }, { .82f, .3f, .6f },
                            { 1, 0 } });
            add("Stairs", stepped({ .25f, .5f, .75f, 1 }));

            // Basics
            section("Basics");
            add("Sine", sine(1));
            add("Square", evenGate(1, .5f));
            add("Exp Rise", { { 0, 0, .16f }, { 1, 1 } });
            add("Log Rise", { { 0, 0, -.16f }, { 1, 1 } });

            // Gates & rhythm
            section("Gates & Rhythm");
            add("Gate 1/4", evenGate(4, .5f));
            add("Gate 1/16", evenGate(16, .5f));
            add("Stabs 1/8", evenGate(8, .22f));
            add("Offbeat 1/8", patternGate({ false, true, false, true, false, true, false, true }, 1));
            add("Tresillo", patternGate({ true, false, false, true, false, false, true, false }, .7f));
            add("Trance Gate", patternGate({ true, false, true, true, false, true, true, false,
                                             true, false, true, false, true, true, false, true }, .8f));
            add("Half-Time Gate", evenGate(2, .6f));

            // Pump & duck
            section("Pump & Duck");
            add("Pump 1/4", pump(4, 0, .8f, -.12f));
            add("Pump 1/8", pump(8, 0, .8f, -.1f));
            add("Soft Pump", pump(4, .45f, .85f, -.08f));
            add("Hard Duck", pump(4, 0, .6f, .12f));
            add("Long Breath", pump(2, .1f, .9f, -.1f));

            // Risers & falls
            section("Risers & Falls");
            add("Riser", { { 0, 0, .18f }, { 1, 1 } });
            add("Stair Build", stepped({ 0, .14f, .28f, .43f, .57f, .71f, .86f, 1 }));
            add("Swell & Cut", { { 0, 0, .12f }, { .875f, 1 }, { .877f, 0 }, { 1, 0 } });
            add("Fall", { { 0, 1, -.16f }, { 1, 0 } });
            add("Drop Out", { { 0, 1 }, { .748f, 1 }, { .75f, 0 }, { 1, 0 } });
            add("Slow Fade", { { 0, 1, .05f }, { 1, 0 } });

            // LFO & motion
            section("LFO & Motion");
            add("Sine x2", sine(2));
            add("Sine x4", sine(4));
            add("Wobble", sine(8));
            add("Triangle x4", triangles(4));
            add("Saw Up x4", saw(4, true));
            add("Saw Down x4", saw(4, false));
            add("Drift", drift({ .55f, .9f, .35f, .7f, .15f, .8f, .5f, .95f }));
            add("Sample & Hold", stepped({ .7f, .2f, .95f, .45f, .1f, .8f, .55f, .3f,
                                           1, .4f, .65f, .05f, .85f, .25f, .6f, .9f }));

            // Envelopes
            section("Envelopes");
            add("Pluck 1/4", plucks(4, .05f, -.16f));
            add("Pluck 1/8", plucks(8, .1f, -.14f));
            add("Reverse Swell", swells(4, .16f));
            add("ADSR", { { 0, 0, -.08f }, { .08f, 1, -.1f }, { .25f, .6f }, { .75f, .6f, -.12f }, { 1, 0 } });
            add("Stutter Build", []
            {
                // Chops that speed up across the bar: two halves, then two, then four.
                std::vector<ShapePoint> p;
                const auto chop = [&p](float from, float to, int count)
                {
                    const auto length = (to - from) / static_cast<float>(count);
                    for (int k = 0; k < count; ++k)
                    {
                        const auto start = from + static_cast<float>(k) * length;
                        p.push_back({ start, 1 });
                        p.push_back({ start + length * .5f - edge, 1 });
                        p.push_back({ start + length * .5f, 0 });
                        p.push_back({ start + length - edge, 0 });
                    }
                };
                chop(0, .5f, 2);
                chop(.5f, .75f, 2);
                chop(.75f, 1, 4);
                p.push_back({ 1, 1 });
                return p;
            }());

            // Steps & arps
            section("Steps & Arps");
            add("Stairs Down", stepped({ 1, .67f, .33f, 0 }));
            add("Arp Up-Down", stepped({ 0, .33f, .67f, 1, .67f, .33f, 0, .33f }));
            add("Octave Jump", stepped({ 1, .5f, 1, .5f, 1, .5f, 1, .5f }));
            add("Broken Arp", stepped({ 0, .5f, 1, .5f, .25f, .75f, .25f, 1,
                                        0, .5f, .75f, .25f, 1, .5f, .75f, .25f }));

            // Sonnet's Time group, renamed for the curve each one draws.
            section("Time");
            add("Ramp To 2/3", { { 0, 1 }, { 1, .6667f } });
            add("Ramp To Half", { { 0, 1 }, { 1, .5f } });
            add("Ramp To Third", { { 0, 1 }, { 1, .3333f } });
            add("Ramp To Quarter", { { 0, 1 }, { 1, .25f } });
            add("Brake", { { 0, 1 }, { .5f, 1, .35f }, { 1, .75f } });
            add("Hold Then Drop", { { 0, 1 }, { .5f, 1 }, { 1, 0 } });
            add("Flutter 1/8", stepped({ 1, .875f, 1, .875f, 1, .875f, 1, .875f }));
            add("Flutter 1/16", stepped({ 1, .9375f, 1, .9375f, 1, .9375f, 1, .9375f,
                                          1, .9375f, 1, .9375f, 1, .9375f, 1, .9375f }));
            add("Tighten", { { 0, 1 }, { .625f - edge, 1 }, { .625f, .875f }, { .75f - edge, .875f },
                             { .75f, 1 }, { .8125f - edge, 1 }, { .8125f, .9375f }, { .875f - edge, .9375f },
                             { .875f, .875f }, { .9375f - edge, .875f }, { .9375f, .8125f }, { 1, .8125f } });
            add("Scrub", { { 0, 1, .3f }, { .125f, .85f, -.3f }, { .25f, 1, .3f }, { .375f, .85f, -.3f },
                           { .5f, 1, .3f }, { .625f, .85f, -.3f }, { .75f, 1, .3f }, { .875f, .85f, -.3f },
                           { 1, 1 } });
            add("Shimmer", sine(16));

            // Sonnet's Repeat group, likewise.
            section("Repeat");
            add("Climb Repeats", holds({ { .25f, 1 }, { .25f, .84f }, { .25f, .66f }, { .125f, .48f },
                                         { .0625f, .30f }, { .0625f, .10f } }));
            add("Fall Repeats", holds({ { .25f, 1 }, { .0625f, .10f }, { .0625f, .30f }, { .125f, .48f },
                                        { .25f, .66f }, { .25f, .84f } }));
            add("Chops 1/4", holds({ { .25f, 1 }, { .75f, .66f } }));
            add("Chops 1/8", holds({ { .25f, 1 }, { .75f, .48f } }));
            add("Chops 1/16", holds({ { .25f, 1 }, { .75f, .30f } }));
            add("Stutter Gate", stepped({ 1, .30f, 1, .30f }));
            add("Pattern A", stepped({ .48f, .48f, .30f, .66f }));
            add("Pattern B", stepped({ .66f, .30f, .30f, .48f }));

            return list;
        }();
        return all;
    }

public:
    int size() const { return static_cast<int>(points.size()); }
    const ShapePoint& point(int i) const { return points[static_cast<size_t>(i)]; }
    const std::vector<ShapePoint>& all() const { return points; }

    // Adds a point at (t, value) between its neighbours; returns its index, or -1 if the curve is full.
    int add(float t, float value)
    {
        if (size() >= maxPoints)
            return -1;
        t = juce::jlimit(0.f, 1.f, t);
        const auto at = std::upper_bound(points.begin(), points.end(), t, [](float x, const ShapePoint& p) { return x < p.t; });
        const auto index = static_cast<int>(at - points.begin());
        points.insert(at, { t, juce::jlimit(0.f, 1.f, value), 0 });
        tidy();
        return juce::jlimit(0, size() - 1, index);
    }

    // The first and last points stay: they hold the curve's ends.
    void remove(int i)
    {
        if (i > 0 && i < size() - 1)
            points.erase(points.begin() + i);
    }

    // Moves a point; it cannot pass its neighbours, and the ends stay at the left and right edges.
    void move(int i, float t, float value)
    {
        if (i < 0 || i >= size())
            return;
        auto& p = points[static_cast<size_t>(i)];
        p.value = juce::jlimit(0.f, 1.f, value);
        if (i == 0 || i == size() - 1)
            return;
        p.t = juce::jlimit(points[static_cast<size_t>(i - 1)].t, points[static_cast<size_t>(i + 1)].t, t);
    }

    void setBend(int segment, float bend)
    {
        if (segment >= 0 && segment < size() - 1)
            points[static_cast<size_t>(segment)].bend = juce::jlimit(-1.f, 1.f, bend);
    }

    // The curve's value at t (0..1).
    float valueAt(float t) const
    {
        t = juce::jlimit(0.f, 1.f, t);
        const auto after = std::upper_bound(points.begin(), points.end(), t, [](float x, const ShapePoint& p) { return x < p.t; });
        if (after == points.begin())
            return points.front().value;
        if (after == points.end())
            return points.back().value;
        const auto& a = *(after - 1);
        const auto& b = *after;
        const auto span = b.t - a.t;
        const auto u = span <= 0 ? 1.f : (t - a.t) / span;
        return a.value + (b.value - a.value) * warp(u, a.bend);
    }

    // Bend as a power curve: 1 + 4|bend| at the extremes.
    static float warp(float u, float bend)
    {
        u = juce::jlimit(0.f, 1.f, u);
        if (bend > 0)
            return std::pow(u, 1.f + 4.f * bend);
        if (bend < 0)
            return 1.f - std::pow(1.f - u, 1.f - 4.f * bend);
        return u;
    }

    // Saved in sessions as text: "t,value,bend;" per point.
    juce::String toText() const
    {
        juce::StringArray items;
        for (const auto& p : points)
            items.add(juce::String(p.t, 4) + "," + juce::String(p.value, 4) + "," + juce::String(p.bend, 3));
        return items.joinIntoString(";");
    }

    static ShapeCurve fromText(const juce::String& text)
    {
        ShapeCurve curve(std::vector<ShapePoint> {});
        for (const auto& item : juce::StringArray::fromTokens(text, ";", {}))
        {
            const auto fields = juce::StringArray::fromTokens(item, ",", {});
            if (fields.size() < 2 || curve.size() >= maxPoints)
                continue;
            const auto number = [](const juce::String& s) { const auto v = s.getFloatValue(); return std::isfinite(v) ? v : 0.f; };
            curve.points.push_back({ juce::jlimit(0.f, 1.f, number(fields[0])), juce::jlimit(0.f, 1.f, number(fields[1])),
                                     fields.size() > 2 ? juce::jlimit(-1.f, 1.f, number(fields[2])) : 0.f });
        }
        if (curve.size() < 2)
            return {};
        std::stable_sort(curve.points.begin(), curve.points.end(), [](const ShapePoint& a, const ShapePoint& b) { return a.t < b.t; });
        curve.tidy();
        return curve;
    }

    bool operator==(const ShapeCurve&) const = default;

private:
    explicit ShapeCurve(std::vector<ShapePoint> list) : points(std::move(list)) {}

    // The curve always spans the whole width: its first point sits at the left edge and its last at the right.
    void tidy()
    {
        if (points.empty())
            points = { { 0, 0 }, { 1, 0 } };
        if (points.size() == 1)
            points.push_back({ 1, points.front().value });
        points.front().t = 0;
        points.back().t = 1;
        points.back().bend = 0;
    }

    std::vector<ShapePoint> points;
};

// The curve as the audio thread plays it: the value at 256 even steps plus the end, read with linear interpolation.
using ShapeTable = std::array<float, 257>;

inline ShapeTable bake(const ShapeCurve& curve)
{
    ShapeTable table {};
    for (size_t i = 0; i < table.size(); ++i)
        table[i] = curve.valueAt(static_cast<float>(i) / 256.f);
    return table;
}

inline float lookUp(const ShapeTable& table, double phase)
{
    const auto x = juce::jlimit(0.0, 1.0, phase) * 256.0;
    const auto index = juce::jmin(255, static_cast<int>(x));
    const auto frac = static_cast<float>(x - index);
    return table[static_cast<size_t>(index)] + (table[static_cast<size_t>(index) + 1] - table[static_cast<size_t>(index)]) * frac;
}

// Hands a baked table from the message thread to the audio thread: a sequence lock over plain atomics, so the audio
// thread never waits; if it catches a write in progress it keeps the table it already has.
class ShapeTableExchange
{
public:
    ShapeTableExchange() { store(bake(ShapeCurve {})); }

    void store(const ShapeTable& table)
    {
        sequence.fetch_add(1, std::memory_order_acq_rel);
        for (size_t i = 0; i < values.size(); ++i)
            values[i].store(table[i], std::memory_order_relaxed);
        sequence.fetch_add(1, std::memory_order_release);
    }

    bool tryLoad(ShapeTable& table) const
    {
        const auto before = sequence.load(std::memory_order_acquire);
        if ((before & 1u) != 0)
            return false;
        ShapeTable read;
        for (size_t i = 0; i < values.size(); ++i)
            read[i] = values[i].load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (sequence.load(std::memory_order_relaxed) != before)
            return false;
        table = read;
        return true;
    }

private:
    std::array<std::atomic<float>, 257> values {};
    std::atomic<unsigned> sequence { 0 };
};
}
