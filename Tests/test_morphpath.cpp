// The XY pad's travelling path: the figures it draws and the controls that shape them.
//
// A Lissajous figure is easy to write and easy to get subtly wrong -- a phase that does nothing, a rotation that
// also scales, a size that clips instead of shrinking -- and none of those show up as a crash. Each claim the
// card's knobs make is checked here as a measurement on the trace itself.
#include <juce_core/juce_core.h>

#include "MorphPath.h"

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

// One whole turn of the path, finely enough sampled to measure.
std::vector<rack::morph::Point> trace(const rack::morph::Path& path, int points = 2048)
{
    std::vector<rack::morph::Point> out;
    out.reserve(static_cast<size_t>(points));
    for (int i = 0; i < points; ++i)
        out.push_back(rack::morph::at(path, static_cast<double>(i) / points));
    return out;
}

// The furthest either axis goes. The pad is a square, so this is what "inside it" means -- a figure eight
// touching (0.7, 0.7) is well inside the pad while being 1.41 from its centre.
double extentOf(const std::vector<rack::morph::Point>& t)
{
    double most = 0;
    for (const auto& p : t)
        most = std::max(most, std::max(std::abs(static_cast<double>(p.x)), std::abs(static_cast<double>(p.y))));
    return most;
}

// Distance from the centre, which is what Size means on a figure that is round.
double reachOf(const std::vector<rack::morph::Point>& t)
{
    double most = 0;
    for (const auto& p : t)
        most = std::max(most, std::sqrt(static_cast<double>(p.x) * p.x + static_cast<double>(p.y) * p.y));
    return most;
}

// How much of the pad the trace actually visits, as a coarse occupancy grid. A figure that doubles back on
// itself covers fewer cells than one that fills the square, which is what tells the ratios apart.
int cellsVisited(const std::vector<rack::morph::Point>& t, int grid = 24)
{
    std::vector<bool> seen(static_cast<size_t>(grid * grid), false);
    for (const auto& p : t)
    {
        const auto gx = juce::jlimit(0, grid - 1, static_cast<int>((p.x * .5f + .5f) * grid));
        const auto gy = juce::jlimit(0, grid - 1, static_cast<int>((p.y * .5f + .5f) * grid));
        seen[static_cast<size_t>(gy * grid + gx)] = true;
    }
    return static_cast<int>(std::count(seen.begin(), seen.end(), true));
}
}

int main()
{
    using namespace rack::morph;
    try
    {
        // MP-01  A circle is a circle: every point the same distance out, and that distance is Size.
        {
            Path circle; circle.xFreq = 1; circle.yFreq = 1; circle.phase = .25f; circle.size = .8f;
            const auto t = trace(circle);
            double least = 10, most = 0;
            for (const auto& p : t)
            {
                const auto r = std::sqrt(static_cast<double>(p.x) * p.x + static_cast<double>(p.y) * p.y);
                least = std::min(least, r); most = std::max(most, r);
            }
            check(most - least < 1e-4, "the circle is not round: " + std::to_string(most - least));
            check(std::abs(most - .8) < 1e-4, "the circle's reach is not Size: " + std::to_string(most));
            std::cout << "MP-01  circle round to " << (most - least) << ", reach " << most << "\n";
        }

        // MP-02  Phase is what opens a line into a circle. At zero the 1:1 figure is a straight diagonal, so
        // every point satisfies y = x; at a quarter turn it is the circle above. This is the one control whose
        // absence would leave two thirds of the catalogue drawing the same trace.
        {
            Path line; line.xFreq = 1; line.yFreq = 1; line.phase = 0; line.size = .8f;
            double worst = 0;
            for (const auto& p : trace(line))
                worst = std::max(worst, std::abs(static_cast<double>(p.x) - p.y));
            check(worst < 1e-4, "a zero phase did not draw a line: " + std::to_string(worst));

            const auto straight = cellsVisited(trace(line));
            Path round = line; round.phase = .25f;
            const auto open = cellsVisited(trace(round));
            check(open > straight * 2, "a quarter turn did not open the line: " + std::to_string(straight)
                                       + " against " + std::to_string(open));
            std::cout << "MP-02  line flat to " << worst << ", cells " << straight << " -> " << open << "\n";
        }

        // MP-03  Size scales and does not clip: half the Size is half the reach, and the shape is the same.
        {
            Path a; a.phase = .25f; a.size = 1.f;
            Path b = a; b.size = .5f;
            check(std::abs(reachOf(trace(a)) - 1.0) < 1e-4, "full size does not reach the edge");
            check(std::abs(reachOf(trace(b)) - .5) < 1e-4, "half size is not half the reach");
            const auto wide = trace(a), tight = trace(b);
            double worst = 0;
            for (size_t i = 0; i < wide.size(); ++i)
                worst = std::max(worst, std::abs(static_cast<double>(wide[i].x) * .5 - tight[i].x));
            check(worst < 1e-5, "shrinking changed the shape: " + std::to_string(worst));
            std::cout << "MP-03  size scales, shape held to " << worst << "\n";
        }

        // MP-04  Rotation turns and does not scale. A figure eight turned a quarter is the sideways eight, and
        // its reach is unchanged.
        {
            Path eight; eight.xFreq = 1; eight.yFreq = 2; eight.phase = 0; eight.size = .7f;
            Path turned = eight; turned.rotation = 90;
            check(std::abs(reachOf(trace(eight)) - reachOf(trace(turned))) < 1e-4, "rotation changed the reach");
            const auto was = trace(eight), now = trace(turned);
            double worst = 0;
            for (size_t i = 0; i < was.size(); ++i)
            {
                // A quarter turn anticlockwise sends (x, y) to (-y, x).
                worst = std::max(worst, std::abs(static_cast<double>(now[i].x) + was[i].y));
                worst = std::max(worst, std::abs(static_cast<double>(now[i].y) - was[i].x));
            }
            check(worst < 1e-4, "a quarter turn did not land where it should: " + std::to_string(worst));
            std::cout << "MP-04  rotation turns without scaling, to " << worst << "\n";
        }

        // MP-05  The frequencies do something: a higher ratio covers more of the pad than a circle does.
        {
            Path circle; circle.phase = .25f; circle.size = .9f;
            Path weave = circle; weave.xFreq = 5; weave.yFreq = 7;
            const auto plain = cellsVisited(trace(circle)), busy = cellsVisited(trace(weave, 8192));
            check(busy > plain * 2, "a 5:7 weave covered no more than a circle: " + std::to_string(plain)
                                    + " against " + std::to_string(busy));
            std::cout << "MP-05  circle covers " << plain << " cells, 5:7 weave " << busy << "\n";
        }

        // MP-06  Every figure in the catalogue draws something, stays inside the pad, and is distinct from the
        // one before it. The last is what catches a table entry copied and not edited.
        {
            std::vector<int> cover;
            for (size_t i = 0; i < figures.size(); ++i)
            {
                Path p;
                p.xFreq = figures[i].xFreq; p.yFreq = figures[i].yFreq; p.phase = figures[i].phase; p.size = 1.f;
                const auto t = trace(p, 4096);
                check(extentOf(t) <= 1.0 + 1e-5, std::string("figure left the pad: ") + figures[i].name);
                check(cellsVisited(t) > 8, std::string("figure drew almost nothing: ") + figures[i].name);
                cover.push_back(cellsVisited(t));

                for (size_t j = 0; j < i; ++j)
                {
                    Path q;
                    q.xFreq = figures[j].xFreq; q.yFreq = figures[j].yFreq; q.phase = figures[j].phase; q.size = 1.f;
                    const auto other = trace(q, 4096);
                    double worst = 0;
                    for (size_t k = 0; k < t.size(); ++k)
                        worst = std::max(worst, std::abs(static_cast<double>(t[k].x) - other[k].x)
                                              + std::abs(static_cast<double>(t[k].y) - other[k].y));
                    check(worst > 1e-3, std::string("two figures draw the same trace: ") + figures[i].name
                                        + " and " + figures[j].name);
                }
            }
            std::cout << "MP-06  " << figures.size() << " figures, all distinct, cover "
                      << *std::min_element(cover.begin(), cover.end()) << " to "
                      << *std::max_element(cover.begin(), cover.end()) << " cells\n";
        }

        // MP-07  The path closes. After one whole turn it is back where it started, so a figure synced to a bar
        // does not drift across the bar line.
        {
            for (const auto& figure : figures)
            {
                Path p;
                p.xFreq = figure.xFreq; p.yFreq = figure.yFreq; p.phase = figure.phase; p.size = .9f;
                const auto start = at(p, 0.0), round = at(p, 1.0), later = at(p, 97.0);
                check(std::abs(start.x - round.x) + std::abs(start.y - round.y) < 1e-5,
                      std::string("figure does not close on its turn: ") + figure.name);
                check(std::abs(start.x - later.x) + std::abs(start.y - later.y) < 1e-4,
                      std::string("figure drifts over many turns: ") + figure.name);
            }
            std::cout << "MP-07  every figure closes on its turn and holds over 97 of them\n";
        }

        std::cout << "morph path checks passed\n";
        return 0;
    }
    catch (const std::exception& problem)
    {
        std::cerr << "morph path check failed: " << problem.what() << "\n";
        return 1;
    }
}
