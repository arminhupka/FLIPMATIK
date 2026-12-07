// Tests owned by the pigment work. A file of its own so two sessions can add tests at the same time without
// standing on each other in test_spectral.cpp.
#include <juce_audio_processors/juce_audio_processors.h>

#include "EffectNames.h"
#include "Pigment.h"
#include "Resonator.h"
#include "Vocoder.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
using Signal = std::vector<float>;

void check(bool condition, const std::string& message)
{
    if (!condition)
        throw std::runtime_error(message);
}

Signal noise(size_t count, float level, unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> spread(-level, level);
    Signal y(count);
    for (auto& sample : y)
        sample = spread(random);
    return y;
}

// One bin of a DFT, at an exact frequency rather than a bin centre.
double magnitudeAt(const Signal& x, size_t from, size_t count, double hz, double rate)
{
    std::complex<double> sum;
    for (size_t i = 0; i < count; ++i)
        sum += static_cast<double>(x[from + i])
             * std::polar(1.0, -6.283185307179586 * hz * static_cast<double>(i) / rate);
    return std::abs(sum);
}
}

int main(int, char**)
{
    juce::ScopedJuceInitialiser_GUI juce;
    try
    {
        (void) &magnitudeAt;
        (void) &noise;
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
    std::cout << "pigment tests OK\n";
    return 0;
}
