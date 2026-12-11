#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

// The seven reworked cartridge labels, drawn from the geometry they were delivered as: a 224 x 80 viewbox, a
// ground gradient, then four to six flat fills in draw order. No strokes, no bitmaps, no runtime assets.
//
// The numbers are the delivered ones exactly -- this is a transcription into the project's namespace and
// spelling, not a redrawing, and the rendered sheet is identical either side of that move. The scaling, the
// cartridge nameplate, and the grain, inner shadow, reflection and glint over the top all stay where they were:
// they are applied around this call, in label(), the same as for every other card.
namespace rack::retro::labelsV2
{
enum class Card
{
    sonicCell,
    timeDebt,
    ricochet,
    falseMemory,
    molting,
    azimuth,
    whiplash
};

// Draws `card` to fill `bounds`. The caller has already clipped to the label's rounded window.
inline void draw(juce::Graphics& g, juce::Rectangle<float> bounds, Card card)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.addTransform(juce::AffineTransform::scale(bounds.getWidth() / 224.f, bounds.getHeight() / 80.f)
                       .translated(bounds.getX(), bounds.getY()));

    const auto fill = [&g](juce::uint32 colour) { g.setColour(juce::Colour(colour)); };

    switch (card)
    {
        case Card::sonicCell:
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff7A1410), 0.f, 0.f,
                                                  juce::Colour(0xff140202), 0.f, 80.f, false));
            g.fillRect(0.f, 0.f, 224.f, 80.f);
            fill(0xffD94A31);
            {
                juce::Path p;
                p.startNewSubPath(-10.f, 24.f);
                p.lineTo(234.f, 24.f);
                p.lineTo(234.f, 55.f);
                p.lineTo(-10.f, 55.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xffFFC395);
            g.fillEllipse(12.f, 6.f, 66.f, 66.f);
            fill(0xffFFC395);
            g.fillEllipse(81.f, 6.f, 66.f, 66.f);
            fill(0xffFFC395);
            g.fillEllipse(150.f, 6.f, 66.f, 66.f);
            fill(0xff99251B);
            {
                juce::Path p;
                p.startNewSubPath(32.f, 21.f);
                p.lineTo(57.f, 21.f);
                p.lineTo(57.f, 45.f);
                p.lineTo(79.f, 45.f);
                p.lineTo(79.f, 57.f);
                p.lineTo(44.f, 57.f);
                p.lineTo(44.f, 33.f);
                p.lineTo(32.f, 33.f);
                p.closeSubPath();
                p.startNewSubPath(101.f, 21.f);
                p.lineTo(126.f, 21.f);
                p.lineTo(126.f, 45.f);
                p.lineTo(148.f, 45.f);
                p.lineTo(148.f, 57.f);
                p.lineTo(113.f, 57.f);
                p.lineTo(113.f, 33.f);
                p.lineTo(101.f, 33.f);
                p.closeSubPath();
                p.startNewSubPath(170.f, 21.f);
                p.lineTo(195.f, 21.f);
                p.lineTo(195.f, 45.f);
                p.lineTo(225.f, 45.f);
                p.lineTo(225.f, 57.f);
                p.lineTo(182.f, 57.f);
                p.lineTo(182.f, 33.f);
                p.lineTo(170.f, 33.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            break;

        case Card::timeDebt:
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff1B2A47), 0.f, 0.f,
                                                  juce::Colour(0xff070B14), 0.f, 80.f, false));
            g.fillRect(0.f, 0.f, 224.f, 80.f);
            fill(0xffB6BDED);
            {
                juce::Path p;
                p.startNewSubPath(-12.f, 10.f);
                p.lineTo(74.f, 10.f);
                p.lineTo(107.f, 65.f);
                p.lineTo(133.f, 10.f);
                p.lineTo(155.f, 65.f);
                p.lineTo(174.f, 10.f);
                p.lineTo(189.f, 65.f);
                p.lineTo(203.f, 10.f);
                p.lineTo(215.f, 65.f);
                p.lineTo(235.f, 10.f);
                p.lineTo(235.f, 76.f);
                p.lineTo(0.f, 76.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xff6779BF);
            {
                juce::Path p;
                p.startNewSubPath(-12.f, 10.f);
                p.lineTo(74.f, 10.f);
                p.lineTo(107.f, 65.f);
                p.lineTo(34.f, 65.f);
                p.closeSubPath();
                p.startNewSubPath(133.f, 10.f);
                p.lineTo(155.f, 65.f);
                p.lineTo(144.f, 65.f);
                p.lineTo(122.f, 34.f);
                p.closeSubPath();
                p.startNewSubPath(174.f, 10.f);
                p.lineTo(189.f, 65.f);
                p.lineTo(179.f, 65.f);
                p.lineTo(166.f, 34.f);
                p.closeSubPath();
                p.startNewSubPath(203.f, 10.f);
                p.lineTo(215.f, 65.f);
                p.lineTo(207.f, 65.f);
                p.lineTo(197.f, 34.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xffE7E0FF);
            {
                juce::Path p;
                p.startNewSubPath(-12.f, 10.f);
                p.lineTo(74.f, 10.f);
                p.lineTo(78.f, 17.f);
                p.lineTo(-12.f, 17.f);
                p.closeSubPath();
                p.startNewSubPath(107.f, 65.f);
                p.lineTo(133.f, 10.f);
                p.lineTo(136.f, 17.f);
                p.lineTo(114.f, 65.f);
                p.closeSubPath();
                p.startNewSubPath(155.f, 65.f);
                p.lineTo(174.f, 10.f);
                p.lineTo(177.f, 20.f);
                p.lineTo(161.f, 65.f);
                p.closeSubPath();
                p.startNewSubPath(189.f, 65.f);
                p.lineTo(203.f, 10.f);
                p.lineTo(206.f, 24.f);
                p.lineTo(195.f, 65.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            break;

        case Card::ricochet:
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff287D8F), 0.f, 0.f,
                                                  juce::Colour(0xff0B3543), 0.f, 80.f, false));
            g.fillRect(0.f, 0.f, 224.f, 80.f);
            fill(0xffA9EBDD);
            {
                juce::Path p;
                p.startNewSubPath(-8.f, 7.f);
                p.lineTo(65.f, 7.f);
                p.cubicTo(108.f, 7.f, 108.f, 65.f, 65.f, 65.f);
                p.lineTo(-8.f, 65.f);
                p.lineTo(-8.f, 49.f);
                p.lineTo(64.f, 49.f);
                p.cubicTo(84.f, 49.f, 84.f, 23.f, 64.f, 23.f);
                p.lineTo(-8.f, 23.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xffE0FFF0);
            {
                juce::Path p;
                p.startNewSubPath(232.f, 7.f);
                p.lineTo(158.f, 7.f);
                p.cubicTo(115.f, 7.f, 115.f, 65.f, 158.f, 65.f);
                p.lineTo(232.f, 65.f);
                p.lineTo(232.f, 49.f);
                p.lineTo(159.f, 49.f);
                p.cubicTo(139.f, 49.f, 139.f, 23.f, 159.f, 23.f);
                p.lineTo(232.f, 23.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xff54BFAE);
            {
                juce::Path p;
                p.startNewSubPath(69.f, 8.f);
                p.cubicTo(96.f, 10.f, 102.f, 32.f, 95.f, 47.f);
                p.lineTo(129.f, 47.f);
                p.cubicTo(122.f, 32.f, 128.f, 10.f, 155.f, 8.f);
                p.lineTo(155.f, 22.f);
                p.cubicTo(139.f, 24.f, 137.f, 38.f, 145.f, 49.f);
                p.lineTo(79.f, 49.f);
                p.cubicTo(87.f, 38.f, 85.f, 24.f, 69.f, 22.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            break;

        case Card::falseMemory:
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff8D7BA3), 0.f, 0.f,
                                                  juce::Colour(0xff2A2038), 0.f, 80.f, false));
            g.fillRect(0.f, 0.f, 224.f, 80.f);
            fill(0xffEAD9EC);
            {
                juce::Path p;
                p.startNewSubPath(-10.f, 38.f);
                p.cubicTo(-10.f, -4.f, 54.f, -4.f, 54.f, 38.f);
                p.lineTo(40.f, 38.f);
                p.cubicTo(40.f, 15.f, 4.f, 15.f, 4.f, 38.f);
                p.closeSubPath();
                p.startNewSubPath(63.f, 38.f);
                p.cubicTo(63.f, -4.f, 127.f, -4.f, 127.f, 38.f);
                p.lineTo(113.f, 38.f);
                p.cubicTo(113.f, 15.f, 77.f, 15.f, 77.f, 38.f);
                p.closeSubPath();
                p.startNewSubPath(136.f, 38.f);
                p.cubicTo(136.f, -4.f, 200.f, -4.f, 200.f, 38.f);
                p.lineTo(186.f, 38.f);
                p.cubicTo(186.f, 15.f, 150.f, 15.f, 150.f, 38.f);
                p.closeSubPath();
                p.startNewSubPath(209.f, 38.f);
                p.cubicTo(209.f, -4.f, 273.f, -4.f, 273.f, 38.f);
                p.lineTo(259.f, 38.f);
                p.cubicTo(259.f, 15.f, 223.f, 15.f, 223.f, 38.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xffBDA0D1);
            {
                juce::Path p;
                p.startNewSubPath(-10.f, 43.f);
                p.cubicTo(-10.f, 85.f, 54.f, 85.f, 54.f, 43.f);
                p.lineTo(40.f, 43.f);
                p.cubicTo(40.f, 66.f, 4.f, 66.f, 4.f, 43.f);
                p.closeSubPath();
                p.startNewSubPath(63.f, 43.f);
                p.cubicTo(63.f, 85.f, 127.f, 85.f, 127.f, 43.f);
                p.lineTo(113.f, 43.f);
                p.cubicTo(113.f, 66.f, 77.f, 66.f, 77.f, 43.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xffF6E9ED);
            {
                juce::Path p;
                p.startNewSubPath(148.f, 43.f);
                p.cubicTo(148.f, 85.f, 212.f, 85.f, 212.f, 43.f);
                p.lineTo(198.f, 43.f);
                p.cubicTo(198.f, 66.f, 162.f, 66.f, 162.f, 43.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xff694F7D);
            {
                juce::Path p;
                p.startNewSubPath(-8.f, 36.f);
                p.lineTo(232.f, 36.f);
                p.lineTo(232.f, 43.f);
                p.lineTo(-8.f, 43.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            break;

        case Card::molting:
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff278F73), 0.f, 0.f,
                                                  juce::Colour(0xff041813), 0.f, 80.f, false));
            g.fillRect(0.f, 0.f, 224.f, 80.f);
            fill(0xffD8F2BC);
            {
                juce::Path p;
                p.startNewSubPath(-8.f, 60.f);
                p.lineTo(44.f, 60.f);
                p.cubicTo(73.f, 60.f, 70.f, 9.f, 111.f, 9.f);
                p.lineTo(234.f, 9.f);
                p.lineTo(234.f, 24.f);
                p.lineTo(115.f, 24.f);
                p.cubicTo(87.f, 24.f, 88.f, 75.f, 50.f, 75.f);
                p.lineTo(-8.f, 75.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xffA2DB94);
            {
                juce::Path p;
                p.startNewSubPath(-8.f, 60.f);
                p.lineTo(62.f, 60.f);
                p.cubicTo(94.f, 60.f, 91.f, 27.f, 129.f, 27.f);
                p.lineTo(234.f, 27.f);
                p.lineTo(234.f, 42.f);
                p.lineTo(132.f, 42.f);
                p.cubicTo(107.f, 42.f, 108.f, 75.f, 70.f, 75.f);
                p.lineTo(-8.f, 75.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xff63BF87);
            {
                juce::Path p;
                p.startNewSubPath(-8.f, 60.f);
                p.lineTo(84.f, 60.f);
                p.cubicTo(114.f, 60.f, 115.f, 45.f, 149.f, 45.f);
                p.lineTo(234.f, 45.f);
                p.lineTo(234.f, 60.f);
                p.lineTo(151.f, 60.f);
                p.cubicTo(127.f, 60.f, 128.f, 75.f, 91.f, 75.f);
                p.lineTo(-8.f, 75.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xff2C986C);
            {
                juce::Path p;
                p.startNewSubPath(-8.f, 60.f);
                p.lineTo(234.f, 63.f);
                p.lineTo(234.f, 78.f);
                p.lineTo(-8.f, 75.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            break;

        case Card::azimuth:
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff1D1708), 0.f, 0.f,
                                                  juce::Colour(0xff090702), 0.f, 80.f, false));
            g.fillRect(0.f, 0.f, 224.f, 80.f);
            fill(0xffB78128);
            {
                juce::Path p;
                p.startNewSubPath(-12.f, 3.f);
                p.lineTo(88.f, 3.f);
                p.lineTo(118.f, 37.f);
                p.lineTo(234.f, 37.f);
                p.lineTo(234.f, 49.f);
                p.lineTo(109.f, 49.f);
                p.lineTo(79.f, 15.f);
                p.lineTo(-12.f, 15.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xffE1AC43);
            {
                juce::Path p;
                p.startNewSubPath(-12.f, 21.f);
                p.lineTo(79.f, 21.f);
                p.lineTo(109.f, 55.f);
                p.lineTo(234.f, 55.f);
                p.lineTo(234.f, 67.f);
                p.lineTo(100.f, 67.f);
                p.lineTo(70.f, 33.f);
                p.lineTo(-12.f, 33.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xffFFE29B);
            {
                juce::Path p;
                p.startNewSubPath(-12.f, 39.f);
                p.lineTo(70.f, 39.f);
                p.lineTo(100.f, 73.f);
                p.lineTo(234.f, 73.f);
                p.lineTo(234.f, 85.f);
                p.lineTo(91.f, 85.f);
                p.lineTo(61.f, 51.f);
                p.lineTo(-12.f, 51.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xffE1AC43);
            {
                juce::Path p;
                p.startNewSubPath(120.f, -10.f);
                p.lineTo(234.f, -10.f);
                p.lineTo(234.f, 2.f);
                p.lineTo(130.f, 2.f);
                p.lineTo(114.f, 20.f);
                p.lineTo(106.f, 11.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xffFFE29B);
            {
                juce::Path p;
                p.startNewSubPath(139.f, 8.f);
                p.lineTo(234.f, 8.f);
                p.lineTo(234.f, 20.f);
                p.lineTo(149.f, 20.f);
                p.lineTo(133.f, 38.f);
                p.lineTo(125.f, 29.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            break;

        case Card::whiplash:
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff2A1206), 0.f, 0.f,
                                                  juce::Colour(0xff0C0603), 0.f, 80.f, false));
            g.fillRect(0.f, 0.f, 224.f, 80.f);
            fill(0xffA84C1F);
            {
                juce::Path p;
                p.startNewSubPath(-10.f, 62.f);
                p.lineTo(148.f, -5.f);
                p.lineTo(111.f, 36.f);
                p.lineTo(234.f, 36.f);
                p.lineTo(234.f, 70.f);
                p.lineTo(76.f, 70.f);
                p.lineTo(103.f, 35.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xffED8D3C);
            {
                juce::Path p;
                p.startNewSubPath(-10.f, 50.f);
                p.lineTo(148.f, -17.f);
                p.lineTo(111.f, 24.f);
                p.lineTo(234.f, 24.f);
                p.lineTo(234.f, 58.f);
                p.lineTo(76.f, 58.f);
                p.lineTo(103.f, 23.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            fill(0xffFFD393);
            {
                juce::Path p;
                p.startNewSubPath(-10.f, 50.f);
                p.lineTo(148.f, -17.f);
                p.lineTo(111.f, 24.f);
                p.lineTo(234.f, 24.f);
                p.lineTo(234.f, 34.f);
                p.lineTo(91.f, 34.f);
                p.lineTo(111.f, 11.f);
                p.closeSubPath();
                g.fillPath(p);
            }
            break;

    }
}
}
