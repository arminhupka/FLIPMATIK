// TEMPORARY probe: do the Sonic Cell's first three modes do anything?
#include <juce_audio_processors/juce_audio_processors.h>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>
#include <vector>
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();
namespace
{
using Signal = std::vector<float>;
constexpr double rate = 48000, tau = 6.283185307179586;
constexpr int block = 240;
juce::RangedAudioParameter& findParameter(juce::AudioProcessor& p, const juce::String& id)
{
    for (auto* q : p.getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*>(q); r && r->paramID == id) return *r;
    throw std::runtime_error("missing " + id.toStdString());
}
void setParam(juce::AudioProcessor& p, const juce::String& id, float v)
{ auto& q = findParameter(p, id); q.setValueNotifyingHost(q.convertTo0to1(v)); }

// Eight seconds of a loop with real events in it: four hits a bar, each a different instrument, so the card
// has a bank of distinguishable cells to draw on.
Signal loop(double seconds)
{
    Signal y(static_cast<size_t>(rate * seconds), 0.0f);
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> noise(-1.f, 1.f);
    const double carriers[4] = { 90.0, 1800.0, 420.0, 2600.0 };
    const double decays[4] = { 14.0, 40.0, 9.0, 26.0 };
    const double noisy[4] = { .05, .85, .12, .55 };
    int hit = 0;
    for (double at = 0; at < seconds; at += .5, ++hit)
    {
        const auto which = static_cast<size_t>(hit % 4);
        const auto begin = static_cast<size_t>(at * rate);
        for (size_t i = 0; i < static_cast<size_t>(rate * .45) && begin + i < y.size(); ++i)
        {
            const auto t = static_cast<double>(i) / rate;
            const auto env = std::exp(-decays[which] * t);
            const auto tone = std::sin(tau * carriers[which] * t) * (1.0 - noisy[which]);
            const auto hiss = static_cast<double>(noise(rng)) * noisy[which];
            y[begin + i] += static_cast<float>(.5 * env * (tone + hiss));
        }
    }
    return y;
}

Signal run(const Signal& x, int mode, const std::vector<std::pair<const char*, float>>& knobs)
{
    std::unique_ptr<juce::AudioProcessor> p(createPluginFilter());
    setParam(*p, "tape_active", 0);
    setParam(*p, "cell_active", 1);
    setParam(*p, "cell_mix", 100);
    setParam(*p, "cell_mode", static_cast<float>(mode));
    for (const auto& [id, v] : knobs) setParam(*p, id, v);
    p->prepareToPlay(rate, block);
    juce::AudioBuffer<float> a(2, block); juce::MidiBuffer m;
    Signal y(x.size(), 0.0f);
    for (size_t s = 0; s + block <= x.size(); s += block)
    {
        for (int c = 0; c < 2; ++c) std::copy_n(x.begin() + static_cast<long>(s), block, a.getWritePointer(c));
        p->processBlock(a, m);
        std::copy_n(a.getReadPointer(0), block, y.begin() + static_cast<long>(s));
    }
    return y;
}

// How different two renders are, as a fraction of the first one's own level, over the last half of the run.
double difference(const Signal& a, const Signal& b)
{
    const auto from = a.size() / 2;
    auto diff = 0.0, level = 0.0;
    for (size_t i = from; i < a.size(); ++i)
    {
        const auto d = static_cast<double>(a[i]) - b[i];
        diff += d * d;
        level += static_cast<double>(a[i]) * a[i];
    }
    return level > 1e-12 ? std::sqrt(diff / level) : 0.0;
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI boot;
    std::cout << std::fixed << std::setprecision(4);
    const auto x = loop(10.0);
    const char* names[4] = { "Recombine", "Motion", "Evolve", "Transport" };

    // 1. Does each mode change the sound at all?
    std::cout << "-- each mode against the dry --\n";
    Signal rendered[4];
    for (int mode = 0; mode < 4; ++mode)
    {
        rendered[mode] = run(x, mode, {});
        std::cout << "  " << names[mode] << ": " << difference(x, rendered[mode]) << " of the dry\n";
    }
    std::cout << "-- the modes against one another --\n";
    for (int a = 0; a < 4; ++a)
        for (int b = a + 1; b < 4; ++b)
            std::cout << "  " << names[a] << " vs " << names[b] << ": "
                      << difference(rendered[a], rendered[b]) << "\n";

    // 2. Does each mode's own knob move it?
    std::cout << "-- each mode's own knob, low against high --\n";
    const struct { int mode; const char* knob; } sweeps[] = {
        { 0, "cell_mutation" }, { 0, "cell_distance" },
        { 1, "cell_motion" }, { 1, "cell_mutation" },
        { 2, "cell_evolve" }, { 2, "cell_mutation" },
        { 3, "cell_transport" },
    };
    for (const auto& s : sweeps)
    {
        const auto low = run(x, s.mode, {{ s.knob, 0.f }});
        const auto high = run(x, s.mode, {{ s.knob, 100.f }});
        std::cout << "  " << names[s.mode] << " / " << s.knob << ": " << difference(low, high)
                  << "   (at 0 it is " << difference(x, low) << " from the dry, at 100 "
                  << difference(x, high) << ")\n";
    }
    return 0;
}
