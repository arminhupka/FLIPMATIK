// TEMPORARY probe: how much of the dry the Destructor's Wet dot hands back.
#include <juce_audio_processors/juce_audio_processors.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();
namespace
{
using Signal = std::vector<float>;
constexpr double rate = 48000, tau = 6.283185307179586;
juce::RangedAudioParameter& findParameter(juce::AudioProcessor& p, const juce::String& id)
{
    for (auto* q : p.getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*>(q); r && r->paramID == id) return *r;
    throw std::runtime_error("missing " + id.toStdString());
}
void setParam(juce::AudioProcessor& p, const juce::String& id, float v)
{ auto& q = findParameter(p, id); q.setValueNotifyingHost(q.convertTo0to1(v)); }
Signal runPlugin(juce::AudioProcessor& p, const Signal& x)
{
    constexpr int block = 240;
    p.prepareToPlay(rate, block);
    juce::AudioBuffer<float> a(2, block); juce::MidiBuffer m;
    Signal y(x.size(), 0.0f);
    for (size_t s = 0; s + block <= x.size(); s += block)
    {
        for (int c = 0; c < 2; ++c) std::copy_n(x.begin() + (long) s, block, a.getWritePointer(c));
        p.processBlock(a, m);
        std::copy_n(a.getReadPointer(0), block, y.begin() + (long) s);
    }
    return y;
}
double magnitudeAt(const Signal& x, size_t from, size_t count, double hz)
{
    std::complex<double> sum;
    for (size_t i = 0; i < count; ++i)
        sum += (double) x[from + i] * std::polar(1.0, -tau * hz * (double) i / rate);
    return std::abs(sum) / (double) count;
}
Signal tone(double hz, double seconds)
{
    Signal y((size_t) (rate * seconds), 0.0f);
    for (size_t i = 0; i < y.size(); ++i)
        y[i] = (float) (.4 * std::sin(tau * hz * (double) i / rate));
    return y;
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI boot;
    const double probes[] = { 220.0, 725.0, 1450.0, 2900.0, 4350.0 };
    std::cout << std::fixed << std::setprecision(5);
    for (const auto hz : probes)
    {
        const auto x = tone(hz, 2.0);
        const auto from = (size_t) (rate * .8), count = (size_t) (rate * 1.0);
        const auto dry = magnitudeAt(x, from, count, hz);
        std::cout << hz << " Hz  input " << dry << "\n";
        for (const float mix : { 0.f, 25.f, 50.f, 100.f })
        {
            std::unique_ptr<juce::AudioProcessor> p(createPluginFilter());
            setParam(*p, "tape_active", 0);
            setParam(*p, "distortion_active", 1);
            setParam(*p, "distortion_drive", 60);
            setParam(*p, "distortion_mix", mix);
            setParam(*p, "distortion_dry_dot", 0);
            setParam(*p, "distortion_wet_dot", 100);
            const auto y = runPlugin(*p, x);
            const auto leak = magnitudeAt(y, from, count, hz);
            std::cout << "   mix " << std::setw(6) << mix << "  wet-only " << leak
                      << "   (" << (dry > 0 ? leak / dry : 0.0) << " of the input)\n";
        }
    }
    return 0;
}
