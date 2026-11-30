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

    static juce::StringArray presetNames()
    {
        return { "Pluck", "Swell", "Ramp Up", "Ramp Down", "Triangle", "Pump", "Gate 1/8", "Bounce", "Stairs" };
    }

    static ShapeCurve preset(int index)
    {
        ShapeCurve curve(std::vector<ShapePoint> {});
        auto& p = curve.points;
        switch (index)
        {
            case 1: p = { { 0, 0, .6f }, { .85f, 1, -.4f }, { 1, 0 } }; break;
            case 2: p = { { 0, 0 }, { 1, 1 } }; break;
            case 3: p = { { 0, 1 }, { 1, 0 } }; break;
            case 4: p = { { 0, 0 }, { .5f, 1 }, { 1, 0 } }; break;
            case 5: p = { { 0, 0, .7f }, { .25f, 1, 0 }, { .25f, 0, .7f }, { .5f, 1, 0 }, { .5f, 0, .7f }, { .75f, 1, 0 },
                          { .75f, 0, .7f }, { 1, 1 } };
                    break;
            case 6:
                // Open for the first half of every eighth, shut for the second.
                for (int i = 0; i < 8; ++i)
                {
                    const auto start = static_cast<float>(i) / 8.f;
                    p.push_back({ start, 1 });
                    p.push_back({ start + .0625f, 1 });
                    p.push_back({ start + .0625f, 0 });
                    p.push_back({ start + .125f, 0 });
                }
                break;
            case 7: p = { { 0, 1, .6f }, { .3f, 0, -.6f }, { .5f, .6f, .6f }, { .7f, 0, -.6f }, { .82f, .3f, .6f }, { 1, 0 } }; break;
            case 8:
                for (int i = 0; i < 4; ++i)
                {
                    p.push_back({ static_cast<float>(i) / 4.f, static_cast<float>(i + 1) / 4.f });
                    p.push_back({ static_cast<float>(i + 1) / 4.f, static_cast<float>(i + 1) / 4.f });
                }
                break;
            default: p = { { 0, 0, -.8f }, { .04f, 1, -.7f }, { 1, 0 } }; break;
        }
        curve.tidy();
        return curve;
    }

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
