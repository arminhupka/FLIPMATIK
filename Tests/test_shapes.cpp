// The ready-made shapes: that each one is a curve, that none of them quietly loses its tail, and that no two are
// the same.
//
// Most of this catalogue came across from Sonnet, and the ways a port like that goes wrong are all silent. A
// curve over the point budget is truncated rather than refused, so it loses its last steps and still draws. A
// level read off the wrong end of the axis inverts a gate, which still looks like a gate. An entry copied and not
// edited is a duplicate under a different name. None of those throw, so each is measured here instead.
#include <juce_core/juce_core.h>

#include "ShapeCurve.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
void check(bool ok, const std::string& complaint)
{
    if (!ok)
        throw std::runtime_error(complaint);
}

// A curve read at even intervals, which is how the modulation engine bakes it.
std::vector<float> sampled(const rack::ShapeCurve& curve, int points = 256)
{
    std::vector<float> out;
    out.reserve(static_cast<size_t>(points));
    for (int i = 0; i < points; ++i)
        out.push_back(curve.valueAt(static_cast<float>(i) / points));
    return out;
}
}

int main()
{
    using rack::ShapeCurve;
    try
    {
        const auto names = ShapeCurve::presetNames();
        const auto count = ShapeCurve::presetCount();
        check(names.size() == count, "the names and the curves disagree on how many shapes there are");
        check(count >= 60, "the catalogue is smaller than the port brought over: " + std::to_string(count));

        // SH-01  Every shape is a real curve inside the point budget. A curve over it is truncated rather than
        // refused, so this is the check that catches a sixteen-step gate losing its last bar.
        {
            int worst = 0;
            juce::String worstName;
            for (int i = 0; i < count; ++i)
            {
                const auto curve = ShapeCurve::preset(i);
                check(curve.size() >= 2, ("shape has no curve: " + names[i]).toStdString());
                check(curve.size() <= ShapeCurve::maxPoints,
                      ("shape is over the point budget: " + names[i] + " at " + juce::String(curve.size())).toStdString());
                if (curve.size() > worst) { worst = curve.size(); worstName = names[i]; }

                // Points run left to right and stay in range, or the baked table reads them out of order.
                const auto& all = curve.all();
                for (size_t k = 0; k < all.size(); ++k)
                {
                    check(all[k].t >= 0 && all[k].t <= 1, ("point outside the bar: " + names[i]).toStdString());
                    check(all[k].value >= 0 && all[k].value <= 1, ("point outside the range: " + names[i]).toStdString());
                    if (k > 0)
                        check(all[k].t >= all[k - 1].t, ("points out of order: " + names[i]).toStdString());
                }
            }
            std::cout << "SH-01  " << count << " shapes, all within the budget, worst " << worstName
                      << " at " << worst << " of " << ShapeCurve::maxPoints << "\n";
        }

        // SH-02  No two shapes are the same curve. This is what catches an entry copied and not edited, which is
        // the likeliest mistake in a table of sixty-seven written by hand.
        {
            std::vector<std::vector<float>> traces;
            for (int i = 0; i < count; ++i)
                traces.push_back(sampled(ShapeCurve::preset(i)));
            for (size_t i = 0; i < traces.size(); ++i)
                for (size_t j = 0; j < i; ++j)
                {
                    float worst = 0;
                    for (size_t k = 0; k < traces[i].size(); ++k)
                        worst = std::max(worst, std::abs(traces[i][k] - traces[j][k]));
                    check(worst > 1e-3f, ("two shapes draw the same curve: " + names[static_cast<int>(i)]
                                          + " and " + names[static_cast<int>(j)]).toStdString());
                }
            std::cout << "SH-02  no two of the " << count << " draw the same curve\n";
        }

        // SH-03  A shape moves. One that sits at a single level all bar would modulate nothing, which is a
        // plausible result of a generator called with the wrong argument.
        {
            int flattest = 0;
            juce::String flattestName;
            for (int i = 0; i < count; ++i)
            {
                const auto trace = sampled(ShapeCurve::preset(i));
                const auto least = *std::min_element(trace.begin(), trace.end());
                const auto most = *std::max_element(trace.begin(), trace.end());
                check(most - least > .05f, ("shape does not move: " + names[i]).toStdString());
                if (flattestName.isEmpty() || most - least < static_cast<float>(flattest) / 1000.f)
                {
                    flattest = static_cast<int>((most - least) * 1000);
                    flattestName = names[i];
                }
            }
            std::cout << "SH-03  every shape moves, flattest " << flattestName << " over "
                      << static_cast<float>(flattest) / 1000.f << "\n";
        }

        // SH-04  The gates are the right way up. This is the one the port could have got exactly backwards: the
        // two projects describe the vertical axis in opposite words, and a flipped gate is still a gate. Gate 1/8
        // opens on the eighth and shuts in its second half, so the first sixteenth must read high and the second
        // low -- and Pluck, which was here before the port, must agree with it.
        {
            const auto gate = ShapeCurve::preset(names.indexOf("Gate 1/8"));
            check(gate.valueAt(.03f) > .9f, "Gate 1/8 does not open on the eighth: " + std::to_string(gate.valueAt(.03f)));
            check(gate.valueAt(.1f) < .1f, "Gate 1/8 does not shut in the second half: " + std::to_string(gate.valueAt(.1f)));

            const auto pluck = ShapeCurve::preset(names.indexOf("Pluck"));
            check(pluck.valueAt(.05f) > .8f, "Pluck does not hit at its start");
            check(pluck.valueAt(.9f) < .2f, "Pluck does not decay");

            // Ported alongside them, and read off the same axis.
            const auto ported = ShapeCurve::preset(names.indexOf("Pluck 1/4"));
            check(ported.valueAt(.01f) > .8f, "the ported Pluck 1/4 is upside down at its attack: "
                                              + std::to_string(ported.valueAt(.01f)));
            check(ported.valueAt(.24f) < .2f, "the ported Pluck 1/4 does not decay: " + std::to_string(ported.valueAt(.24f)));

            const auto swell = ShapeCurve::preset(names.indexOf("Reverse Swell"));
            check(swell.valueAt(.01f) < .2f, "Reverse Swell does not start low");
            check(swell.valueAt(.24f) > .8f, "Reverse Swell does not climb into the beat");
            std::cout << "SH-04  gates, plucks and swells all read the same way up\n";
        }

        // SH-05  A gate's grid is its name. Counting the times Gate 1/4, 1/8 and 1/16 cross the middle says how
        // many chops they actually have, which is what a generator called with the wrong count would get wrong.
        {
            // Count the shuts, not every crossing. These curves open at t = 0, so there is no rising edge there
            // and the crossings are odd -- halving them loses a chop.
            const auto chops = [](const rack::ShapeCurve& curve)
            {
                const auto trace = sampled(curve, 4096);
                int shuts = 0;
                for (size_t i = 1; i < trace.size(); ++i)
                    if (trace[i - 1] >= .5f && trace[i] < .5f)
                        ++shuts;
                return shuts;
            };
            check(chops(ShapeCurve::preset(names.indexOf("Gate 1/4"))) == 4, "Gate 1/4 is not four chops");
            check(chops(ShapeCurve::preset(names.indexOf("Gate 1/8"))) == 8, "Gate 1/8 is not eight chops");
            check(chops(ShapeCurve::preset(names.indexOf("Gate 1/16"))) == 16, "Gate 1/16 is not sixteen chops");
            std::cout << "SH-05  the gates have the number of chops their names claim\n";
        }

        std::cout << "shape catalogue checks passed\n";
        return 0;
    }
    catch (const std::exception& problem)
    {
        std::cerr << "shape catalogue check failed: " << problem.what() << "\n";
        return 1;
    }
}
