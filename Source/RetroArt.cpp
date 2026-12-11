#include <optional>
#include "RetroArt.h"
#include "CartridgeArt.h"
#include "EffectNames.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <tuple>
#include <utility>

namespace rack::retro
{
namespace
{
using juce::Colour;
namespace Colours = juce::Colours;
using juce::ColourGradient;
using juce::Path;
using Point = juce::Point<float>;
using juce::MathConstants;

constexpr float twoPi = MathConstants<float>::twoPi;
constexpr float pi = MathConstants<float>::pi;

juce::Font withTypeface(const juce::Typeface::Ptr& typeface, float size)
{
    return typeface != nullptr ? juce::Font(juce::FontOptions(typeface).withHeight(size))
                               : juce::Font(juce::FontOptions(size));
}

struct Theme
{
    Colour face, inspector;
};

// Panel colours follow the original hand-painted finishes.
constexpr std::array<juce::uint32, 34> faceColours {
    0xffc8b38c, 0xff8a3a2c, 0xff9c7040, 0xff44515b, 0xffc2581c, 0xff4e3444, 0xff5a613d, 0xff3c5a5f, 0xff2d2b52,
    0xff2b2e33, 0xff1f4a3b, 0xff2b2a5c, 0xff5b2e1c, 0xffd8c8a2, 0xff1f3d4a, 0xff4b1d3f, 0xff1b1b1f, 0xff4a2f1e, 0xff26361a,
    0xff53121f, 0xff14161c, 0xffa81c14, 0xff7fae9f,
    0xffb9c43a, 0xff5b2a6e,
    0xff1a2742, 0xff2f7f99,
    0xff6a5a7a, 0xff1d6b5a,
    0xff5a2414, 0xff20405c,
    0xff3a3f5c, 0xff6b5520,
    // Whiplash: a hot rust, because the card is a thing that runs at you.
    0xff6b3318 };
// Which ink a card's captions are printed in, and the proof that they can be read. A card's panel colour is
// chosen for the card; the ink is then chosen for the panel, and getting that second choice wrong does not
// crash anything or fail any test -- it just leaves every caption on the card a shade off its own background.
// It has happened three times now: Moodring's plum, then TIME DEBT's midnight and RICOCHET's steel, then
// FERAL's rust and ALLOY's navy. So the choice is made from the panel colour rather than remembered, and the
// contrast is asserted for every card at BUILD time.
//
// Perceived brightness is BT.601 on the gamma-encoded values, which is the cheap integer form and good enough
// for a yes/no decision about two fixed colours.
constexpr int brightnessOf(juce::uint32 argb)
{
    const auto r = static_cast<int>((argb >> 16) & 0xff);
    const auto g = static_cast<int>((argb >> 8) & 0xff);
    const auto b = static_cast<int>(argb & 0xff);
    return (299 * r + 587 * g + 114 * b) / 1000;
}
constexpr juce::uint32 creamArgb = 0xfff6ddb4, inkArgb = 0xff162631;
// std::abs is not usable in a constant expression before C++23, and this check has to run at build time.
constexpr int apart(int a, int b) { return a > b ? a - b : b - a; }
// Which of the two inks each card prints its captions in. It is a design choice and not purely a calculation
// -- Ember and Chorus are mid-browns that read either way and have always been on the dark ink -- so the
// choice is written down, and what the build checks is that the choice is READABLE.
constexpr std::array<bool, faceColours.size()> creamInk {
    false, true,  false, true,  false, true,  true,  true,  true,
    true,  true,  true,  true,  false, true,  true,  true,  true,  true,
    true,  true,  true,  false, false, true,  true,  true,
    true,  true,
    true,  true,
    true,  true,
    true };
constexpr int inkContrast(size_t card)
{
    return apart(brightnessOf(faceColours[card]), brightnessOf(creamInk[card] ? creamArgb : inkArgb));
}
constexpr bool everyCardCanBeRead()
{
    for (size_t i = 0; i < faceColours.size(); ++i)
        if (inkContrast(i) < 70)
            return false;
    return true;
}
static_assert(everyCardCanBeRead(),
              "A card's captions cannot be read on its own panel. Either flip its entry in creamInk, or pick "
              "a lighter or darker panel for it in faceColours.");

constexpr std::array<juce::uint32, 34> inspectorColours {
    0xff4c443f, 0xff4d393a, 0xff4a3c31, 0xff384044, 0xff4f3e30, 0xff403742, 0xff3e4238, 0xff2f4044, 0xff2c2a42,
    0xff2a2d31, 0xff233a32, 0xff29284a, 0xff3e2a22, 0xff4a4237, 0xff22343c, 0xff3a2233, 0xff2a2224, 0xff33221a, 0xff1d2a14,
    0xff3a2026, 0xff1f2230, 0xff472220, 0xff3c4f48,
    0xff3f4420, 0xff3a2642,
    0xff252a3a, 0xff28434c,
    0xff352e3f, 0xff1e3a34,
    0xff3a2318, 0xff23323f,
    0xff2e3348, 0xff423a24,
    0xff4a2a16 };
// Both colour tables are sized from faceColours, so widening them for a new card leaves a ZERO at the end
// rather than a build error -- and a zero is transparent, not wrong-looking, so the card's panel simply has no
// colour and its name goes almost invisible against the metal behind it. That is exactly what happened to Sway
// and then to Azimuth. An alpha check catches it at build time, where a missing entry belongs.
constexpr bool everyCardHasBothColours()
{
    for (size_t i = 0; i < faceColours.size(); ++i)
        if ((faceColours[i] >> 24) != 0xff || (inspectorColours[i] >> 24) != 0xff)
            return false;
    return true;
}
static_assert(everyCardHasBothColours(),
              "A card has no panel colour or no inspector colour: the table was widened but the value was never "
              "added, so the entry is a transparent zero. Append one to BOTH faceColours and inspectorColours.");
// Paradox's acid oscilloscope yellow over its own ink, and Moodring's plum and the glow it turns to.
const Colour paradoxAcid { 0xffe4f05c };
const Colour paradoxInk { 0xff23280f };
const Colour moodPlum { 0xff3c1550 };
// TIME DEBT's ledger brass over its midnight ink, and RICOCHET's spark over its own deep teal.
const Colour debtBrass { 0xffe3a63a };
const Colour debtInk { 0xff0d1322 };
const Colour ricochetSpark { 0xffff8a3c };
const Colour ricochetDeep { 0xff0b2a32 };
const Colour moodGlow { 0xffeab6ff };
// FALSE MEMORY's pale lilac over its own violet ink, and MOLTING's chitin amber over its shell green. Neither
// pair is any other card's: nothing else in the rack is a dusty violet and nothing else is this green.
const Colour memoryLilac { 0xffe6c9f2 };
const Colour memoryInk { 0xff1b1424 };
const Colour moltAmber { 0xffe4b94c };
const Colour moltShell { 0xff07231d };
// FERAL's ember over its own rust, and ALLOY's steel over its deep navy. Neither pair belongs to another card:
// nothing else in the rack is this hot an orange and nothing else is this cold a blue.
const Colour feralEmber { 0xffe8713a };
const Colour feralRust { 0xff21100a };
const Colour alloySteel { 0xff86c8e8};
const Colour alloyNavy { 0xff0d1a2a };
// Sway: a cold centre line and a warmer light at the edges, which is the card read at a glance -- the middle
// is where the sound is anchored, the sides are how far either way it is allowed to go.
const Colour swayCentre { 0xffd6dcff };
const Colour swayEdge { 0xff5f7bd8 };
// Azimuth: brass and its lit face. An instrument, not a mix control -- the card is named for the angle a
// sextant reads, and it is the one card in the rack you set by looking at something.
const Colour azimuthBrass { 0xffd9a94e };
const Colour whipEmber { 0xff8a4a1c }, whipFlare { 0xffffc87a };
const Colour azimuthFace { 0xff7fe6c4 };

// The VHS sleeve's rainbow, red through blue.
constexpr std::array<juce::uint32, 5> vhsRainbow { 0xffe8362f, 0xfff28c1c, 0xfff5cf1d, 0xff3fb24c, 0xff2c7fd6 };
const Colour stretchAmber { 0xffffb347 };
// The Grain card's gold metal flake and its screen's phosphor.
const Colour grainGold { 0xffe6c15a };
const Colour grainMint { 0xff8ff5c4 };
// The Spectral card's ice blue and violet.
const Colour spectralIce { 0xff9fe3ff };
const Colour spectralViolet { 0xff7a5cf0 };
// The Convolution card's burnished copper and the warm glow of its screen.
const Colour convolutionCopper { 0xffc8743c };
const Colour convolutionGlow { 0xffffc48a };
// The Resonator card's brass strings on ivory, and the Vocoder card's orange and amber bands on teal.
const Colour resonatorBrass { 0xffc99a3e };
const Colour resonatorWalnut { 0xff3a281c };
const Colour vocoderOrange { 0xffff8a3d };
const Colour vocoderAmber { 0xffffc36b };
// The Pitch card's hot pink and blush on plum.
const Colour pitchPink { 0xffff4fa3 };
const Colour pitchBlush { 0xffffb3d9 };
// The Distortion card's blood red and hot orange on black.
const Colour destructorRed { 0xffe0283c };
const Colour destructorFire { 0xffff6a3d };
// The Tonewheel card's amber and ivory on walnut, and the Slurry card's acid lime on swamp green.
const Colour tonewheelAmber { 0xffffb347 };
const Colour tonewheelIvory { 0xfff2e6c8 };
const Colour slurryLime { 0xffb6e04a };
const Colour slurryMoss { 0xff5e8a2a };
// The Clutch card's hot cyan and sodium yellow on oxblood. Neither accent is used by any other card, and no other
// face is a deep maroon, so the compressor is told apart at a glance in a full rack.
const Colour clutchCyan { 0xff2ff0d8 };
const Colour clutchSodium { 0xfff5d76b };
const Colour clutchOxblood { 0xff6e1a2a };
// Pigment has no accent of its own: it is the only multicolour card in the rack, and its ornaments are the hue
// wheel itself, drawn in the same order the DSP maps it, red at the low end and magenta at the high. Its face is
// the darkest in the rack, an ink blue-black, so the colours on it read as light rather than as paint.
// SONIC CELL is the red card: a bright scarlet face, brighter than any other in the rack, with bone white and a
// hot coral for its ink. The card was specified as red, and nothing else in the rack is this red.
const Colour cellScarlet { 0xffa81c14 };
const Colour cellCoral { 0xffff6a52 };
const Colour cellBone { 0xfff3e7dc };
// Riptide's sea foam. The only pale green face in the rack, and the only light face with a dark header, so it
// reads as a different family of card at a glance rather than as another dark one.
const Colour riptideDeep { 0xff0d3b36 };
const Colour riptideSurf { 0xffd8fff4 };

Colour spectrumColour(float u, float brightness = 1.f)
{
    return Colour::fromHSV(juce::jlimit(0.f, .999f, u) * .92f, .78f, juce::jlimit(0.f, 1.f, brightness), 1.f);
}

// Cards with a quick selector keep a header strip for it; the others give the whole face to their controls.
bool hasHeader(size_t effect)
{
    return effect == 0 || effect == 4 || effect == 5 || effect == 7 || effect == 8 || effect == 9 || effect == 10 || effect == 11
        || effect == 12 || effect == 13 || effect == 14 || effect == 15 || effect == 16 || effect == 18
        || effect == 19 || effect == 20 || effect == 21 || effect == 22 || effect == 23 || effect == 24
        || effect == 25 || effect == 26 || effect == 27 || effect == 28 || effect == 29 || effect == 30
        || effect == 31 || effect == 32 || effect == 33;
}
// Every card whose face art draws a header band belongs in the list above, and a card left out of it is not a
// cosmetic matter: cardLayout stretches a headerless card's controls up from y = 44 to y = 16, which walks them
// straight through the screen area cardScreen reserves. TIME DEBT and RICOCHET both draw a header, and both
// were missing here; the editor suite's overlap check is what caught it. Sway and Azimuth were the next two:
// both draw a header in their face art and neither was listed, so their knobs were being stretched up over the
// band the art had already painted. The same check caught it the moment they were given screens.

// Card layouts are written for controls between y = 44 and 226. Cards without a header stretch that range
// up to y = 16, so their controls and ornaments grow into the space.
float stretchedY(size_t effect, float y)
{
    constexpr float top = 44.f, bottom = 226.f, headerlessTop = 16.f;
    if (hasHeader(effect) || y < top)
        return y;
    return headerlessTop + (y - top) * (bottom - headerlessTop) / (bottom - top);
}

size_t safeEffect(size_t effect)
{
    constexpr size_t graphiteBlue = 3;
    return effect < faceColours.size() ? effect : graphiteBlue;
}

const juce::Image& grainImage()
{
    const juce::SharedResourcePointer<Grain> grain;
    return grain->image;
}

void grain(juce::Graphics& g, const Path& shape, float strength)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.setTiledImageFill(grainImage(), 0, 0, strength);
    g.fillPath(shape);
}

Path rounded(AreaF area, float radius)
{
    Path path;
    path.addRoundedRectangle(area, radius);
    return path;
}

Point polar(Point centre, float radius, float angle)
{
    return { centre.x + radius * std::sin(angle), centre.y - radius * std::cos(angle) };
}

void verticalFill(juce::Graphics& g, AreaF area, Colour top, Colour bottom)
{
    g.setGradientFill(ColourGradient(top, area.getX(), area.getY(), bottom, area.getX(), area.getBottom(), false));
}

void topHighlight(juce::Graphics& g, AreaF area, float radius, float alpha)
{
    g.setColour(Colours::white.withAlpha(alpha));
    g.drawLine(area.getX() + radius, area.getY() + 1.f, area.getRight() - radius, area.getY() + 1.f, 1.f);
}

// Height of the side wall of a raised part.
float wall(AreaF area)
{
    return juce::jlimit(1.f, 5.f, area.getHeight() * .07f);
}

// Raised part lit from the top left: contact shadow, a visible side wall and a bevelled, convex face.
void raised(juce::Graphics& g, AreaF area, float radius, Colour top, Colour bottom, float highlight = .12f)
{
    const auto face = area.withTrimmedBottom(wall(area));
    g.setColour(Colours::black.withAlpha(.18f));
    g.fillRoundedRectangle(area.translated(2.f, 3.5f).expanded(1.5f), radius + 1.5f);
    g.setColour(Colours::black.withAlpha(.35f));
    g.fillRoundedRectangle(area.translated(1.f, 1.5f), radius);

    verticalFill(g, area, bottom.darker(.35f), bottom.darker(1.1f));
    g.fillRoundedRectangle(area, radius);

    verticalFill(g, face, top, bottom);
    g.fillRoundedRectangle(face, radius);
    g.setGradientFill(ColourGradient(Colours::white.withAlpha(highlight * .45f), 0, face.getY(),
                                     Colours::transparentWhite, 0, face.getY() + face.getHeight() * .55f, false));
    g.fillRoundedRectangle(face.reduced(1.f), radius);

    // Chamfer: lit along the top-left edge, shaded along the bottom-right edge.
    g.setGradientFill(ColourGradient(Colours::white.withAlpha(juce::jmin(.7f, highlight * 2.4f)), face.getX(), face.getY(),
                                     Colours::black.withAlpha(.3f), face.getX() + face.getWidth() * .3f, face.getBottom(), false));
    g.drawRoundedRectangle(face.reduced(1.f), juce::jmax(0.f, radius - 1.f), 1.3f);
    g.setColour(Colours::black.withAlpha(.9f));
    g.drawRoundedRectangle(area.reduced(.5f), radius, 1.f);
}

// Sunken well: deep inner shadow under the top and left edges and a lit lower lip.
void recess(juce::Graphics& g, AreaF area, float radius, Colour fill, float lip = .08f)
{
    g.setColour(Colours::white.withAlpha(lip));
    g.drawLine(area.getX() + radius, area.getBottom() + .7f, area.getRight() - radius, area.getBottom() + .7f, 1.2f);
    g.setColour(fill);
    g.fillRoundedRectangle(area, radius);
    const auto depth = juce::jmin(13.f, area.getHeight() * .5f);
    g.setGradientFill(ColourGradient(Colours::black.withAlpha(.78f), 0, area.getY(),
                                     Colours::transparentBlack, 0, area.getY() + depth, false));
    g.fillRoundedRectangle(area, radius);
    const auto side = juce::jmin(depth * .6f, area.getWidth() * .3f);
    g.setGradientFill(ColourGradient(Colours::black.withAlpha(.42f), area.getX(), 0,
                                     Colours::transparentBlack, area.getX() + side, 0, false));
    g.fillRoundedRectangle(area, radius);
    g.setGradientFill(ColourGradient(Colours::transparentBlack, area.getRight() - side * .6f, 0,
                                     Colours::black.withAlpha(.22f), area.getRight(), 0, false));
    g.fillRoundedRectangle(area, radius);
    g.setGradientFill(ColourGradient(Colours::transparentWhite, 0, area.getBottom() - depth * .6f,
                                     Colours::white.withAlpha(.04f), 0, area.getBottom(), false));
    g.fillRoundedRectangle(area, radius);
    g.setColour(Colours::black.withAlpha(.9f));
    g.drawRoundedRectangle(area.reduced(.5f), radius, 1.f);
}

void screw(juce::Graphics& g, Point centre, float radius, float turn = .5f)
{
    const AreaF head(centre.x - radius, centre.y - radius, radius * 2, radius * 2);
    g.setColour(Colours::black.withAlpha(.5f));
    g.fillEllipse(head.translated(0, radius * .25f).expanded(radius * .15f));
    g.setGradientFill(ColourGradient(Colour(0xffb8bcc0), head.getX(), head.getY(),
                                     Colour(0xff2f3337), head.getRight(), head.getBottom(), false));
    g.fillEllipse(head);
    g.setColour(Colours::black.withAlpha(.75f));
    g.drawEllipse(head, .8f);
    g.setColour(Colour(0xff111315));
    g.drawLine(juce::Line<float>(polar(centre, radius * .72f, turn), polar(centre, radius * .72f, turn + MathConstants<float>::pi)),
               juce::jmax(1.f, radius * .32f));
}

// A magnifier drawn rather than set from a font: an icon that is a glyph goes wrong on a machine that has
// not got the font, and every other mark on this surface is drawn.
void magnifier(juce::Graphics& g, AreaF area, Colour ink, float weight)
{
    const auto side = juce::jmin(area.getWidth(), area.getHeight());
    const auto glass = AreaF(side, side).withCentre(area.getCentre());
    const auto lens = AreaF(side * .72f, side * .72f).withPosition(glass.getPosition());
    g.setColour(ink);
    g.drawEllipse(lens.reduced(weight * .5f), weight);
    const auto handle = lens.getCentre() + Point(lens.getWidth(), lens.getHeight()) * .34f;
    g.drawLine({ handle, Point(glass.getRight(), glass.getBottom()) }, weight * 1.2f);
}

void grille(juce::Graphics& g, AreaF area, int lines)
{
    const auto pitch = area.getHeight() / static_cast<float>(lines);
    for (int i = 0; i < lines; ++i)
    {
        const auto y = area.getY() + pitch * (i + .5f);
        g.setColour(Colours::black.withAlpha(.75f));
        g.fillRoundedRectangle(area.getX(), y - pitch * .28f, area.getWidth(), pitch * .5f, pitch * .25f);
        g.setColour(Colours::white.withAlpha(.13f));
        g.drawLine(area.getX() + 1, y + pitch * .3f, area.getRight() - 1, y + pitch * .3f, .7f);
    }
}

// Three slanted bands from the 70s and 80s tape packaging.
Path stripePath(AreaF band, float slant, size_t i)
{
    const auto width = band.getWidth() / 3.f;
    const auto x = band.getX() + width * static_cast<float>(i);
    Path stripe;
    stripe.startNewSubPath(x + slant, band.getY());
    stripe.lineTo(x + width + slant + .6f, band.getY());
    stripe.lineTo(x + width + .6f, band.getBottom());
    stripe.lineTo(x, band.getBottom());
    stripe.closeSubPath();
    return stripe;
}

const std::array<Colour, 3>& stripeColours()
{
    static const std::array<Colour, 3> colours { palette::stripeYellow, palette::stripeOrange, palette::stripeRed };
    return colours;
}

void stripes(juce::Graphics& g, AreaF band, float slant, float shadowAlpha = 0)
{
    for (size_t i = 0; i < 3; ++i)
    {
        g.setColour(shadowAlpha > 0 ? Colours::black.withAlpha(shadowAlpha) : stripeColours()[i]);
        g.fillPath(stripePath(band, slant, i));
    }
}

void italicText(juce::Graphics& g, const juce::String& text, const juce::Font& typeface, AreaF area,
                juce::Justification justification, Colour colour)
{
    juce::GlyphArrangement glyphs;
    glyphs.addFittedText(typeface, text, area.getX(), area.getY(), area.getWidth(), area.getHeight(),
                         justification, 1, .7f);
    Path outline;
    glyphs.createPath(outline);
    const auto centre = area.getCentre();
    outline.applyTransform(juce::AffineTransform::translation(-centre.x, -centre.y)
                               .sheared(-.2f, 0)
                               .translated(centre.x, centre.y));
    g.setColour(colour);
    g.fillPath(outline);
}

void centredText(juce::Graphics& g, const juce::String& text, const juce::Font& typeface, AreaF area, Colour colour)
{
    g.setColour(colour);
    g.setFont(typeface);
    g.drawFittedText(text, area.toNearestInt(), juce::Justification::centred, 1, .8f);
}

AreaF fit(AreaF available, float aspect)
{
    const auto width = juce::jmin(available.getWidth(), available.getHeight() * aspect);
    return available.withSizeKeepingCentre(width, width / aspect);
}

// ---------------------------------------------------------------- knobs
// Studio-lit hardware seen from straight above; the lamp sits above the upper-left corner.

AreaF circle(Point centre, float radius)
{
    return { centre.x - radius, centre.y - radius, radius * 2, radius * 2 };
}

// Dark ring where a part meets the panel. The long cast shadow is painted beneath the whole tile (knobShadow).
void contactShadow(juce::Graphics& g, Point centre, float radius)
{
    ColourGradient contact(Colours::black.withAlpha(.75f), centre.x, centre.y, Colours::transparentBlack,
                           centre.x + radius * 1.16f, centre.y, true);
    contact.addColour(.85, Colours::black.withAlpha(.65f));
    g.setGradientFill(contact);
    g.fillEllipse(circle(centre.translated(radius * .02f, radius * .05f), radius * 1.16f));
}

// Narrow chamfer around a round edge: catches the lamp on the upper left, falls into shade on the lower right.
void chamfer(juce::Graphics& g, Point centre, float radius, Colour base)
{
    g.setGradientFill(ColourGradient(base.interpolatedWith(Colours::white, .3f), centre.x - radius * .7f, centre.y - radius * .7f,
                                     base.darker(.9f), centre.x + radius * .7f, centre.y + radius * .7f, false));
    g.fillEllipse(circle(centre, radius));
    g.setColour(Colours::black.withAlpha(.5f));
    g.drawEllipse(circle(centre, radius - .35f), .7f);
}

// Matte moulded or anodised face with a broad, faint reflection of the lamp.
void matte(juce::Graphics& g, Point centre, float radius, Colour base, bool dished = false)
{
    const auto lit = base.interpolatedWith(Colours::white, .08f), shade = base.darker(.3f);
    g.setGradientFill(ColourGradient(dished ? shade : lit, centre.x - radius * .55f, centre.y - radius * .65f,
                                     dished ? lit : shade, centre.x + radius * .6f, centre.y + radius * .8f, false));
    g.fillEllipse(circle(centre, radius));
    const auto spot = centre.translated(-radius * .3f, -radius * .38f);
    g.setGradientFill(ColourGradient(Colours::white.withAlpha(dished ? .02f : .07f), spot.x, spot.y,
                                     Colours::transparentWhite, spot.x + radius * .9f, spot.y, true));
    g.fillEllipse(circle(centre, radius));
}

// Light caught by the rounded rim on the side facing the lamp.
void edgeLight(juce::Graphics& g, Point centre, float radius, float strength = 1.f)
{
    Path arc;
    arc.addCentredArc(centre.x, centre.y, radius - .8f, radius - .8f, 0, -2.5f, -.35f, true);
    g.setColour(Colours::white.withAlpha(.22f * strength));
    g.strokePath(arc, juce::PathStrokeType(1.1f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    Path glint;
    glint.addCentredArc(centre.x, centre.y, radius - .8f, radius - .8f, 0, -1.75f, -1.05f, true);
    g.setColour(Colours::white.withAlpha(.3f * strength));
    g.strokePath(glint, juce::PathStrokeType(1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

// Turned metal: a smooth conical sheen with two opposite streaks and fine lathe rings.
void turned(juce::Graphics& g, Point centre, float radius, Colour dark, Colour light, float contrast = 1.f)
{
    const auto disc = circle(centre, radius);
    constexpr int wedges = 180;
    constexpr float step = twoPi / wedges;
    constexpr float streak = -.78f; // Upper left, towards the lamp.
    g.setColour(dark.interpolatedWith(light, .4f));
    g.fillEllipse(disc);
    for (int i = 0; i < wedges; ++i)
    {
        const auto a = step * static_cast<float>(i);
        const auto mid = a + step * .5f;
        auto t = .5f + .5f * std::cos(2.f * (mid - streak));
        t = std::pow(t, 2.4f);
        const auto ripple = .5f + .5f * std::cos(6.f * mid + 1.3f);
        const auto value = juce::jlimit(0.f, 1.f, .22f + contrast * (.66f * t + .1f * ripple - .1f));
        Path wedge;
        wedge.addPieSegment(disc, a, a + step * 1.7f, 0);
        g.setColour(dark.interpolatedWith(light, value));
        g.fillPath(wedge);
    }
    for (float ring = radius - .9f; ring > 1.2f; ring -= 1.15f)
    {
        g.setColour((static_cast<int>(ring * 2.f) % 2 == 0 ? Colours::white : Colours::black).withAlpha(.035f));
        g.drawEllipse(circle(centre, ring), .5f);
    }
    g.setGradientFill(ColourGradient(Colours::transparentBlack, centre.x, centre.y,
                                     Colours::black.withAlpha(.2f), centre.x + radius, centre.y, true));
    g.fillEllipse(disc);
}

// Shadow a raised cap throws onto the part beneath it.
void capShadow(juce::Graphics& g, Point centre, float radius)
{
    const auto s = centre.translated(radius * .12f, radius * .18f);
    ColourGradient shade(Colours::black.withAlpha(.65f), s.x, s.y, Colours::transparentBlack, s.x + radius * 1.35f, s.y, true);
    shade.addColour(.7, Colours::black.withAlpha(.4f));
    g.setGradientFill(shade);
    g.fillEllipse(circle(s, radius * 1.35f));
}

// Thin painted index line, slightly sunk into the surface.
void indexLine(juce::Graphics& g, Point centre, float angle, float from, float to, float width, Colour colour)
{
    Path line;
    line.startNewSubPath(polar(centre, from, angle));
    line.lineTo(polar(centre, to, angle));
    const juce::PathStrokeType stroke(width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    g.setColour(Colours::black.withAlpha(.35f));
    g.strokePath(line, stroke, juce::AffineTransform::translation(.4f, .6f));
    g.setColour(colour);
    g.strokePath(line, stroke);
}

void indexDot(juce::Graphics& g, Point centre, float angle, float distance, float size, Colour colour)
{
    const auto at = polar(centre, distance, angle);
    g.setColour(Colours::black.withAlpha(.35f));
    g.fillEllipse(circle(at.translated(.4f, .6f), size));
    g.setColour(colour);
    g.fillEllipse(circle(at, size));
    g.setColour(Colours::white.withAlpha(.5f));
    g.fillEllipse(circle(at.translated(-size * .3f, -size * .3f), size * .35f));
}

void dome(juce::Graphics& g, Point centre, float radius, Colour light, Colour dark)
{
    g.setGradientFill(ColourGradient(light, centre.x - radius * .3f, centre.y - radius * .5f,
                                     dark, centre.x + radius * .45f, centre.y + radius, true));
    g.fillEllipse(circle(centre, radius));
}

// A skirt with flat sides -- a nut, a bolt head -- instead of a round one. `sides` of them, turned with the
// knob, lit from the upper left like every other edge on this panel.
void facetedSkirt(juce::Graphics& g, Point centre, float radius, int sides, float angle, Colour base)
{
    Path shape;
    for (int i = 0; i < sides; ++i)
    {
        const auto a = angle + twoPi * static_cast<float>(i) / static_cast<float>(sides);
        const auto p = polar(centre, radius, a);
        if (i == 0)
            shape.startNewSubPath(p);
        else
            shape.lineTo(p);
    }
    shape.closeSubPath();
    g.setGradientFill(ColourGradient(base.interpolatedWith(Colours::white, .34f),
                                     centre.x - radius * .7f, centre.y - radius * .7f,
                                     base.darker(.95f), centre.x + radius * .7f, centre.y + radius * .7f, false));
    g.fillPath(shape);
    // Each flat catches its own amount of light, which is what makes it read as faceted rather than as a
    // polygon filled with a gradient.
    for (int i = 0; i < sides; ++i)
    {
        const auto a0 = angle + twoPi * static_cast<float>(i) / static_cast<float>(sides);
        const auto a1 = angle + twoPi * static_cast<float>(i + 1) / static_cast<float>(sides);
        const auto facing = .5f + .5f * std::cos((a0 + a1) * .5f + 2.4f);
        g.setColour(Colours::white.withAlpha(.05f + .11f * facing));
        g.drawLine(juce::Line<float>(polar(centre, radius, a0), polar(centre, radius, a1)), 1.f);
    }
    g.setColour(Colours::black.withAlpha(.5f));
    g.strokePath(shape, juce::PathStrokeType(.8f));
}

// A rim of shallow lobes, like the edge of a scalloped dial or a wave seen from above.
void scallopedSkirt(juce::Graphics& g, Point centre, float radius, int lobes, float angle, Colour base)
{
    Path shape;
    constexpr int steps = 240;
    for (int i = 0; i <= steps; ++i)
    {
        const auto a = angle + twoPi * static_cast<float>(i) / steps;
        const auto wave = radius * (.9f + .1f * std::cos(static_cast<float>(lobes) * (a - angle)));
        const auto p = polar(centre, wave, a);
        if (i == 0)
            shape.startNewSubPath(p);
        else
            shape.lineTo(p);
    }
    shape.closeSubPath();
    g.setGradientFill(ColourGradient(base.interpolatedWith(Colours::white, .3f),
                                     centre.x - radius * .7f, centre.y - radius * .7f,
                                     base.darker(.9f), centre.x + radius * .7f, centre.y + radius * .7f, false));
    g.fillPath(shape);
    g.setColour(Colours::black.withAlpha(.45f));
    g.strokePath(shape, juce::PathStrokeType(.8f));
}

// A fine milled edge, as on a watch crown: many shallow teeth rather than the deep knurl of a chrome dome.
void milledEdge(juce::Graphics& g, Point centre, float radius, float angle, int teeth, float depth)
{
    for (int i = 0; i < teeth; ++i)
    {
        const auto a = angle + twoPi * static_cast<float>(i) / static_cast<float>(teeth);
        const auto facing = .5f + .5f * std::cos(a + .8f);
        g.setColour(i % 2 == 0 ? Colours::white.withAlpha(.06f + .16f * facing) : Colours::black.withAlpha(.4f));
        g.drawLine(juce::Line<float>(polar(centre, radius * (1.f - depth), a), polar(centre, radius, a)), .9f);
    }
}

// Polished dome: tight highlight towards the lamp, dark horizon band and light bounced up from the panel.
void chromeDome(juce::Graphics& g, Point centre, float radius)
{
    const auto hot = centre.translated(-radius * .35f, -radius * .4f);
    ColourGradient metal(Colour(0xfffdfdfd), hot.x, hot.y, Colour(0xffb9bcc0), hot.x + radius * 1.6f, hot.y, true);
    metal.addColour(.12, Colour(0xffe9ebed));
    metal.addColour(.45, Colour(0xff8c9095));
    metal.addColour(.72, Colour(0xff3f4245));
    metal.addColour(.88, Colour(0xff8d9196));
    g.setGradientFill(metal);
    g.fillEllipse(circle(centre, radius));
}

// ---------------------------------------------------------------- cartridge label art

void labelArt(juce::Graphics& g, AreaF a, size_t effect)
{
    const auto at = [a](float x, float y) { return Point(a.getX() + a.getWidth() * x, a.getY() + a.getHeight() * y); };
    const auto h = a.getHeight();
    const auto stroke = [&g](const Path& path, float width, Colour colour)
    {
        g.setColour(colour);
        g.strokePath(path, juce::PathStrokeType(width, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
    };
    const auto band = [&](float y0, float y1, float thickness, Colour colour)
    {
        Path p;
        p.startNewSubPath(at(-.1f, y0));
        p.lineTo(at(1.1f, y1));
        stroke(p, thickness * h, colour);
    };

    switch (effect)
    {
        case 0: // Tape: sunset bands and two reels.
        {
            verticalFill(g, a, Colour(0xfffde3bd), Colour(0xfffbb978));
            g.fillRect(a);
            band(.98f, .40f, .10f, Colour(0xfff2580b));
            band(1.12f, .54f, .09f, Colour(0xfffc8700));
            band(.84f, .26f, .05f, Colour(0xfff6a03c));
            band(1.26f, .68f, .08f, Colour(0xffc94a12));
            for (const auto& [x, y, w] : { std::tuple { .36f, .36f, .40f }, std::tuple { .72f, .60f, .34f } })
            {
                const AreaF reel(at(x - w * .5f, y - w * .42f), at(x + w * .5f, y + w * .42f));
                g.setColour(Colour(0xffc94a12).withAlpha(.6f));
                g.drawEllipse(reel.expanded(1.5f), h * .085f);
                g.setColour(Colour(0xffffe6c6));
                g.drawEllipse(reel, h * .06f);
            }
            break;
        }
        case 1: // Tremolo: green oscilloscope.
        {
            g.setColour(Colour(0xff0b1515));
            g.fillRect(a);
            for (auto y : { .2f, .8f })
            {
                Path rail;
                rail.startNewSubPath(at(0, y));
                rail.lineTo(at(1, y));
                stroke(rail, h * .035f, Colour(0xff2f7f5c));
            }
            for (int layer = 0; layer < 2; ++layer)
            {
                Path wave;
                const auto offset = layer * .07f;
                for (int i = 0; i <= 12; ++i)
                {
                    const auto p = at(-.04f + i * .09f, (i % 2 == 0 ? .34f : .66f) + offset);
                    i == 0 ? wave.startNewSubPath(p) : wave.lineTo(p);
                }
                stroke(wave, h * .05f, layer == 0 ? Colour(0xff6be0a6) : Colour(0xff2b6c50));
            }
            break;
        }
        case 2: // Saturation: purple S-curve bands.
        {
            g.setColour(Colour(0xfff9d8ae));
            g.fillRect(a);
            const std::array<Colour, 4> colours { Colour(0xffc9a0dc), Colour(0xff9b49c0), Colour(0xff7a1aa0), Colour(0xff4e0a6e) };
            for (size_t k = 0; k < colours.size(); ++k)
            {
                Path curve;
                const auto lift = k * .11f;
                for (int i = 0; i <= 40; ++i)
                {
                    const auto x = -.05f + i * 1.1f / 40.f;
                    const auto t = juce::jlimit(0.f, 1.f, (x - .25f) / .45f);
                    const auto s = t * t * (3 - 2 * t);
                    const auto p = at(x, .86f - lift - .4f * s);
                    i == 0 ? curve.startNewSubPath(p) : curve.lineTo(p);
                }
                stroke(curve, h * .1f, colours[k]);
            }
            break;
        }
        case 3: // Resampler: stepped square wave.
        {
            g.setColour(Colour(0xff131717));
            g.fillRect(a);
            for (int layer = 1; layer >= 0; --layer)
            {
                Path steps;
                for (int i = 0; i <= 9; ++i)
                {
                    const auto y = (i % 2 == 0 ? .58f : .36f) + layer * .1f;
                    const auto x0 = -.05f + i * .12f;
                    i == 0 ? steps.startNewSubPath(at(x0, y)) : steps.lineTo(at(x0, y));
                    steps.lineTo(at(x0 + .12f, y));
                }
                stroke(steps, h * .075f, layer == 0 ? Colour(0xfffbc502) : Colour(0xff9f630e));
            }
            break;
        }
        case 4: // Chorus: doubled cyan traces.
        {
            verticalFill(g, a, Colour(0xff0a5cab), Colour(0xff032a58));
            g.fillRect(a);
            const std::array<Colour, 3> colours { Colour(0xfff3e6d0), Colour(0xff00c4eb), Colour(0xff7fe3f5) };
            for (size_t k = 0; k < colours.size(); ++k)
            {
                const auto o = k * .14f;
                Path trace;
                trace.startNewSubPath(at(-.1f, .62f + o));
                trace.lineTo(at(.32f + o * .4f, .62f + o));
                trace.lineTo(at(.52f + o * .4f, .30f + o));
                trace.lineTo(at(1.1f, .30f + o));
                stroke(trace, h * .055f, colours[k]);
            }
            break;
        }
        case 5: // Delay: receding echoes.
        {
            verticalFill(g, a, Colour(0xff0d46d8), Colour(0xff031f6c));
            g.fillRect(a);
            for (int i = 0; i < 9; ++i)
            {
                const auto x = .04f + i * .11f;
                const auto top = .16f + i * .025f;
                const auto bottom = .62f - i * .03f;
                Path dash;
                dash.startNewSubPath(at(x + .05f, top));
                dash.lineTo(at(x + .1f, top));
                dash.lineTo(at(x + .05f, bottom));
                dash.lineTo(at(x, bottom));
                dash.closeSubPath();
                g.setColour(i % 2 == 0 ? Colour(0xfff7731c) : Colour(0xffffad42));
                g.fillPath(dash);
            }
            band(.92f, .78f, .05f, Colour(0xff4f7bff));
            break;
        }
        case 6: // Reverse: chevrons running backwards.
        {
            g.setColour(Colour(0xfffbe4d0));
            g.fillRect(a);
            for (int i = -1; i < 6; ++i)
            {
                const auto x = .02f + i * .2f;
                Path chevron;
                chevron.startNewSubPath(at(x + .16f, .12f));
                chevron.lineTo(at(x, .5f));
                chevron.lineTo(at(x + .16f, .88f));
                stroke(chevron, a.getWidth() * .06f, i % 2 == 0 ? Colour(0xffe9505a) : Colour(0xff9a1418));
            }
            break;
        }
        case 8: // Stretch: a wave whose cycles grow longer as time slows down, over the LIVE rail.
        {
            verticalFill(g, a, Colour(0xff201e44), Colour(0xff0c0b1f));
            g.fillRect(a);
            Path rail;
            rail.startNewSubPath(at(-.1f, .86f));
            rail.lineTo(at(1.1f, .86f));
            stroke(rail, h * .035f, Colour(0xff5a55a6));
            for (int layer = 1; layer >= 0; --layer)
            {
                Path wave;
                for (int i = 0; i <= 160; ++i)
                {
                    const auto x = -.05f + static_cast<float>(i) * 1.1f / 160.f;
                    const auto t = juce::jmax(0.f, x);
                    const auto cycles = 5.f * std::log1p(4.f * t) / std::log1p(4.f);
                    const auto p = at(x, .46f + .27f * std::sin(cycles * MathConstants<float>::twoPi) + layer * .07f);
                    i == 0 ? wave.startNewSubPath(p) : wave.lineTo(p);
                }
                stroke(wave, h * .06f, layer == 0 ? stretchAmber : Colour(0xff7b55d6));
            }
            break;
        }
        case 9: // VHS: a black sleeve with the rainbow running across it and video scan lines.
        {
            verticalFill(g, a, Colour(0xff15161a), Colour(0xff050506));
            g.fillRect(a);
            for (size_t k = 0; k < vhsRainbow.size(); ++k)
                band(.95f - static_cast<float>(k) * .11f, .2f - static_cast<float>(k) * .11f, .1f, Colour(vhsRainbow[k]));
            g.setColour(Colours::black.withAlpha(.25f));
            for (auto y = a.getY(); y < a.getBottom(); y += 2.f)
                g.fillRect(a.getX(), y, a.getWidth(), .8f);
            break;
        }
        case 10: // Grain: a cloud of particles of every size, densest in the middle, drifting off to the right.
        {
            verticalFill(g, a, Colour(0xff163a2e), Colour(0xff07140f));
            g.fillRect(a);
            juce::Random scatter(0x6a41);
            for (int i = 0; i < 70; ++i)
            {
                const auto spread = scatter.nextFloat() + scatter.nextFloat() - 1.f;
                const auto x = juce::jlimit(-.05f, 1.05f, .45f + .48f * spread + .25f * scatter.nextFloat() * scatter.nextFloat());
                const auto y = .5f + .45f * (scatter.nextFloat() + scatter.nextFloat() - 1.f);
                const auto size = h * (.03f + .11f * scatter.nextFloat() * scatter.nextFloat());
                const auto colour = i % 5 == 0 ? palette::cream : i % 2 == 0 ? grainGold : grainMint;
                g.setColour(colour.withAlpha(.25f));
                g.fillEllipse(circle(at(x, y), size * 1.9f));
                g.setColour(colour.withAlpha(.55f + .4f * scatter.nextFloat()));
                g.fillEllipse(circle(at(x, y), size));
            }
            break;
        }
        case 11: // Spectral: a field of spectrum bars standing in the dark, ice blue over violet.
        {
            verticalFill(g, a, Colour(0xff1b1844), Colour(0xff08071a));
            g.fillRect(a);
            juce::Random bars(0x5be7);
            constexpr int count = 14;
            for (int i = 0; i < count; ++i)
            {
                const auto u = static_cast<float>(i) / (count - 1);
                const auto height = a.getHeight() * (.16f + .62f * bars.nextFloat() * (1.f - .35f * u));
                const AreaF bar(a.getX() + a.getWidth() * (.05f + .9f * u) - a.getWidth() * .02f, a.getBottom() - height - a.getHeight() * .08f,
                                a.getWidth() * .05f, height);
                g.setGradientFill(ColourGradient(spectralIce, 0, bar.getY(), spectralViolet, 0, bar.getBottom(), false));
                g.fillRect(bar);
            }
            break;
        }
        case 12: // Convolution: one sharp impulse and the ragged tail it leaves, copper on near-black.
        {
            verticalFill(g, a, Colour(0xff2a140c), Colour(0xff0d0604));
            g.fillRect(a);
            juce::Random tail(0xc017);
            constexpr int count = 34;
            const auto floor = a.getBottom() - a.getHeight() * .12f;
            for (int i = 0; i < count; ++i)
            {
                const auto u = static_cast<float>(i) / (count - 1);
                const auto envelope = i == 0 ? 1.f : std::exp(-3.2f * u) * (.45f + .55f * tail.nextFloat());
                const auto height = a.getHeight() * .78f * envelope;
                const auto x = a.getX() + a.getWidth() * (.08f + .86f * u);
                g.setGradientFill(ColourGradient(convolutionGlow, 0, floor - height, convolutionCopper.withAlpha(.6f), 0, floor, false));
                g.fillRect(AreaF(x, floor - height, i == 0 ? a.getWidth() * .03f : a.getWidth() * .014f, height));
            }
            break;
        }
        case 13: // Resonator: brass strings of every length across ivory, the shortest still trembling.
        {
            verticalFill(g, a, Colour(0xffeee2c4), Colour(0xffcdb98d));
            g.fillRect(a);
            constexpr int count = 9;
            for (int i = 0; i < count; ++i)
            {
                const auto u = static_cast<float>(i) / (count - 1);
                const auto x = a.getX() + a.getWidth() * (.1f + .8f * u);
                const auto top = a.getY() + a.getHeight() * (.12f + .45f * u);
                const auto bottom = a.getBottom() - a.getHeight() * .12f;
                juce::Path string;
                string.startNewSubPath(x, top);
                string.quadraticTo(x + (i % 2 == 0 ? 1.f : -1.f) * a.getWidth() * .02f * u, (top + bottom) * .5f, x, bottom);
                g.setColour(Colours::black.withAlpha(.25f));
                g.strokePath(string, juce::PathStrokeType(h * .02f), juce::AffineTransform::translation(1.f, 1.5f));
                g.setColour(resonatorBrass);
                g.strokePath(string, juce::PathStrokeType(h * .02f));
                g.setColour(resonatorWalnut);
                g.fillEllipse(circle(Point { x, top }, h * .025f));
            }
            break;
        }
        case 14: // Vocoder: a row of orange bands rising and falling like a mouth shaping a word, on teal.
        {
            verticalFill(g, a, Colour(0xff163039), Colour(0xff071216));
            g.fillRect(a);
            constexpr int count = 15;
            for (int i = 0; i < count; ++i)
            {
                const auto u = static_cast<float>(i) / (count - 1);
                // sin(pi) comes out a hair below zero in float, and a negative number to the power 1.5 is NaN; a NaN
                // gradient corrupts JUCE's Direct2D gradient cache (it crashed Studio One), so the sine is kept >= 0.
                const auto arch = std::max(0.f, std::sin(juce::MathConstants<float>::pi * (.15f + .85f * u)));
                const auto shape = .25f + .65f * std::pow(arch, 1.5f) * (.7f + .3f * std::cos(9.f * u));
                const auto height = a.getHeight() * .8f * shape;
                const AreaF bar(a.getX() + a.getWidth() * (.06f + .88f * u) - a.getWidth() * .02f, a.getCentreY() - height * .5f,
                                a.getWidth() * .04f, height);
                g.setGradientFill(ColourGradient(vocoderAmber, 0, bar.getCentreY(), vocoderOrange.withAlpha(.7f), 0, bar.getY(), true));
                g.fillRect(bar);
            }
            break;
        }
        case 17: // Tonewheel: four ivory faders at different heights over a glowing amber curve, on walnut.
        {
            verticalFill(g, a, Colour(0xff3a2416), Colour(0xff160d07));
            g.fillRect(a);
            juce::Path curve;
            constexpr int fader = 4;
            for (int i = 0; i < fader; ++i)
            {
                const auto x = a.getX() + a.getWidth() * (.2f + .2f * static_cast<float>(i));
                const auto level = .5f + .28f * std::sin(1.9f * static_cast<float>(i) + .6f);
                const auto y = a.getY() + a.getHeight() * (1.f - level);
                g.setColour(Colours::black.withAlpha(.5f));
                g.fillRect(AreaF(x - h * .012f, a.getY() + h * .12f, h * .024f, h * .76f));
                g.setColour(tonewheelIvory);
                g.fillRoundedRectangle(AreaF(x - h * .07f, y - h * .035f, h * .14f, h * .07f), h * .015f);
                i == 0 ? curve.startNewSubPath(x, y) : curve.lineTo(x, y);
            }
            g.setColour(tonewheelAmber.withAlpha(.3f));
            g.strokePath(curve, juce::PathStrokeType(h * .07f, juce::PathStrokeType::curved));
            g.setColour(tonewheelAmber);
            g.strokePath(curve, juce::PathStrokeType(h * .028f, juce::PathStrokeType::curved));
            break;
        }
        case 18: // Slurry: a lime resonance peak with a bubbling blob under it, on swamp green.
        {
            verticalFill(g, a, Colour(0xff1f3014), Colour(0xff070d04));
            g.fillRect(a);
            juce::Path peak;
            constexpr int samples = 80;
            for (int i = 0; i <= samples; ++i)
            {
                const auto u = static_cast<float>(i) / samples;
                const auto bump = std::exp(-std::pow((u - .62f) / .07f, 2.f));
                const auto y = a.getBottom() - a.getHeight() * (.2f + .12f * (1.f - u) + .5f * bump);
                const Point p(a.getX() + a.getWidth() * (.05f + .9f * u), y);
                i == 0 ? peak.startNewSubPath(p) : peak.lineTo(p);
            }
            auto fill = peak;
            fill.lineTo(a.getRight() - a.getWidth() * .05f, a.getBottom());
            fill.lineTo(a.getX() + a.getWidth() * .05f, a.getBottom());
            fill.closeSubPath();
            g.setColour(slurryMoss.withAlpha(.45f));
            g.fillPath(fill);
            g.setColour(slurryLime.withAlpha(.3f));
            g.strokePath(peak, juce::PathStrokeType(h * .07f));
            g.setColour(slurryLime);
            g.strokePath(peak, juce::PathStrokeType(h * .028f));
            for (int i = 0; i < 5; ++i)
            {
                g.setColour(slurryLime.withAlpha(.5f));
                const auto radius = h * (.02f + .012f * static_cast<float>(i % 3));
                g.drawEllipse(circle(at(.14f + .15f * static_cast<float>(i), .78f - .09f * static_cast<float>(i % 2)), radius), h * .01f);
            }
            break;
        }
        case 19: // Clutch: a waveform squeezed from loud peaks into a flat band, under a cyan envelope, on oxblood.
        {
            verticalFill(g, a, Colour(0xff3d0e18), Colour(0xff100407));
            g.fillRect(a);
            juce::Path wave, envelope;
            constexpr int samples = 140;
            for (int i = 0; i <= samples; ++i)
            {
                const auto u = static_cast<float>(i) / samples;
                // The envelope the compressor imposes: wide open at the left, clamped shut by the right.
                const auto hold = .46f * (1.f - .78f * u * u);
                const auto carrier = std::sin(u * 26.f) * std::sin(u * 3.1f);
                const Point top(a.getX() + a.getWidth() * (.04f + .92f * u), a.getCentreY() - a.getHeight() * hold);
                i == 0 ? envelope.startNewSubPath(top) : envelope.lineTo(top);
                const Point p(top.x, a.getCentreY() - a.getHeight() * hold * carrier);
                i == 0 ? wave.startNewSubPath(p) : wave.lineTo(p);
            }
            g.setColour(clutchSodium.withAlpha(.85f));
            g.strokePath(wave, juce::PathStrokeType(h * .018f));
            g.setColour(clutchCyan.withAlpha(.35f));
            g.strokePath(envelope, juce::PathStrokeType(h * .06f, juce::PathStrokeType::curved));
            g.setColour(clutchCyan);
            g.strokePath(envelope, juce::PathStrokeType(h * .024f, juce::PathStrokeType::curved));
            // The mirror of it, so the clamp reads as symmetrical. Built as its own path rather than by transforming
            // the context, which would leave the flip in place for whatever is drawn next.
            auto mirrored = envelope;
            mirrored.applyTransform(juce::AffineTransform::verticalFlip(0).translated(0, a.getCentreY() * 2.f));
            g.setColour(clutchCyan.withAlpha(.5f));
            g.strokePath(mirrored, juce::PathStrokeType(h * .018f, juce::PathStrokeType::curved));
            break;
        }
        case 23: // Paradox: the same bar read two ways -- a grid of hits on one side, a waveform on the other.
        {
            const auto w = a.getWidth();
            verticalFill(g, a, Colour(0xff39441a), Colour(0xff090c03));
            g.fillRect(a);
            // A faint grid over the whole card: the bar everything here is measured against.
            for (int step = 1; step < 8; ++step)
            {
                g.setColour(paradoxAcid.withAlpha(step % 2 == 0 ? .1f : .05f));
                const auto x = at(static_cast<float>(step) / 8.f, 0).x;
                g.drawLine(x, a.getY(), x, a.getBottom(), .8f);
            }
            // The disc the card lives on, with the two readings meeting down its middle.
            const auto middle = at(.58f, .46f);
            const auto radius = h * .4f;
            g.setColour(paradoxInk.withAlpha(.9f));
            g.fillEllipse(circle(middle, radius));
            {
                // The left half: the bar as the hits it is made of, each one a column of its own height.
                juce::Graphics::ScopedSaveState held(g);
                g.reduceClipRegion(AreaF(middle.x - radius, middle.y - radius, radius, radius * 2.f).toNearestInt());
                constexpr std::array hits { .1f, .34f, .5f, .72f, .86f };
                for (size_t hit = 0; hit < hits.size(); ++hit)
                {
                    const auto x = middle.x - radius + radius * hits[hit];
                    const auto tall = radius * (hit % 2 == 0 ? 1.3f : .8f);
                    g.setColour(paradoxAcid.withAlpha(hit % 2 == 0 ? .9f : .5f));
                    g.fillRect(AreaF(x, middle.y - tall * .5f, juce::jmax(1.2f, w * .012f), tall));
                }
            }
            {
                // The right half: the same thing traversed once a cycle instead of once a bar.
                juce::Graphics::ScopedSaveState held(g);
                g.reduceClipRegion(AreaF(middle.x, middle.y - radius, radius, radius * 2.f).toNearestInt());
                Path wave;
                for (int i = 0; i <= 72; ++i)
                {
                    const auto u = static_cast<float>(i) / 72.f;
                    const auto turn = u * 3.f * twoPi;
                    const auto y = middle.y - (std::sin(turn) * .5f + std::sin(turn * 2.f) * .3f
                                               + std::sin(turn * 3.f) * .2f) * radius * .8f;
                    const auto x = middle.x + radius * u;
                    i == 0 ? wave.startNewSubPath(x, y) : wave.lineTo(x, y);
                }
                g.setColour(paradoxAcid);
                g.strokePath(wave, juce::PathStrokeType(juce::jmax(1.3f, h * .03f), juce::PathStrokeType::curved));
            }
            g.setColour(paradoxAcid.withAlpha(.6f));
            g.drawEllipse(circle(middle, radius), juce::jmax(1.f, h * .022f));
            g.drawLine(middle.x, middle.y - radius, middle.x, middle.y + radius, juce::jmax(.8f, h * .014f));
            break;
        }
        case 25: // TIME DEBT: a bar held open, the rest of it crowded to catch up, landing on the same boundary.
        {
            verticalFill(g, a, Colour(0xff1b2a47), Colour(0xff070b14));
            g.fillRect(a);
            const auto left = a.getX() + a.getWidth() * .12f;
            const auto right = a.getRight() - a.getWidth() * .12f;
            const auto base = a.getY() + a.getHeight() * .72f;
            // The boundary the phrase has to land on. It is drawn first because everything else answers to it.
            g.setColour(debtBrass.withAlpha(.85f));
            g.drawLine(right, a.getY() + a.getHeight() * .12f, right, a.getBottom() - a.getHeight() * .1f, 1.8f);
            g.setColour(debtBrass.withAlpha(.3f));
            g.drawLine(left, base, right, base, 1.f);
            // Even beats above the line: where the material would have fallen untouched.
            for (int i = 0; i <= 8; ++i)
            {
                const auto x = left + (right - left) * static_cast<float>(i) / 8.f;
                g.setColour(debtBrass.withAlpha(.22f));
                g.fillRect(AreaF(x - .6f, a.getY() + a.getHeight() * .14f, 1.2f, a.getHeight() * .1f));
            }
            // The same eight beats as the card actually plays them: stretched out, then crowded up.
            juce::Path owed;
            owed.startNewSubPath(left, base);
            for (int i = 0; i <= 8; ++i)
            {
                const auto t = static_cast<float>(i) / 8.f;
                // The schedule: slower than real time to .55, then fast enough to arrive exactly at 1.
                const auto played = t < .55f ? t * .52f : .286f + (t - .55f) * 1.587f;
                const auto x = left + (right - left) * juce::jmin(1.f, played);
                const auto debt = juce::jmax(0.f, t - juce::jmin(1.f, played));
                g.setColour(debtBrass.withAlpha(.55f + .45f * juce::jmin(1.f, debt * 3.f)));
                g.fillRect(AreaF(x - .9f, base - a.getHeight() * .3f, 1.8f, a.getHeight() * .3f));
                owed.lineTo(x, base + a.getHeight() * .18f * juce::jmin(1.f, debt * 3.f));
            }
            owed.lineTo(right, base);
            owed.closeSubPath();
            // The debt itself, the area between what was promised and what has been played.
            g.setColour(debtBrass.withAlpha(.18f));
            g.fillPath(owed);
            g.setColour(debtBrass.withAlpha(.7f));
            g.strokePath(owed, juce::PathStrokeType(1.2f));
            break;
        }
        case 26: // RICOCHET: two trails that meet once and leave with each other's behaviour.
        {
            // The label is small and sits behind an inner shadow, a top reflection and a diagonal glint, so a
            // picture made of thin low-alpha strokes disappears into it -- which is exactly what the first
            // version of this did. Everything here is sized from the area rather than in fixed pixels, drawn at
            // full alpha, and carries real mass: a pale ground, a dark line, solid particles and a flash with a
            // halo. It has to read at the cartridge's label size, not only on the panel.
            const auto w = a.getWidth(), h = a.getHeight();
            const auto unit = juce::jmax(1.2f, juce::jmin(w, h) * .055f);
            verticalFill(g, a, Colour(0xff4fb3c9), Colour(0xff10505f));
            g.fillRect(a);

            const auto meet = Point(a.getCentreX() + w * .04f, a.getCentreY());
            const auto reach = w * .42f;
            const auto rise = h * .3f;

            // The line the particles run on, dark against the pale ground.
            g.setColour(ricochetDeep);
            g.drawLine(a.getX() + w * .06f, meet.y, a.getRight() - w * .06f, meet.y, unit * .7f);

            for (int side = 0; side < 2; ++side)
            {
                const auto sign = side == 0 ? -1.f : 1.f;
                // Incoming, in the dark ink: one running flat and one steep.
                juce::Path in;
                in.startNewSubPath(meet.x - reach, meet.y + sign * rise);
                in.lineTo(meet.x, meet.y);
                g.setColour(ricochetDeep);
                g.strokePath(in, juce::PathStrokeType(side == 0 ? unit * 1.5f : unit * .8f,
                                                      juce::PathStrokeType::curved,
                                                      juce::PathStrokeType::rounded));
                // Leaving with the other one's step, in the spark: the exchange, not a reflection. The thick
                // trail goes out thin and the thin one goes out thick, which is the whole rule in one picture.
                juce::Path out;
                out.startNewSubPath(meet.x, meet.y);
                for (int k = 1; k <= 7; ++k)
                {
                    const auto t = static_cast<float>(k) / 7.f;
                    out.lineTo(meet.x + reach * t, meet.y - sign * rise * t * (side == 0 ? 1.f : .45f));
                }
                g.setColour(ricochetSpark);
                g.strokePath(out, juce::PathStrokeType(side == 0 ? unit * .8f : unit * 1.5f,
                                                       juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));
                // A solid particle at each end, so the picture has weight away from the centre.
                const auto before = Point(meet.x - reach, meet.y + sign * rise);
                const auto after = Point(meet.x + reach, meet.y - sign * rise * (side == 0 ? 1.f : .45f));
                g.setColour(ricochetDeep);
                g.fillEllipse(before.x - unit, before.y - unit, unit * 2.f, unit * 2.f);
                g.setColour(ricochetSpark);
                g.fillEllipse(after.x - unit * 1.2f, after.y - unit * 1.2f, unit * 2.4f, unit * 2.4f);
            }

            // The collision: a halo, a dark ring to hold it off the ground, and a solid flash.
            g.setColour(ricochetSpark.withAlpha(.45f));
            g.fillEllipse(meet.x - unit * 3.4f, meet.y - unit * 3.4f, unit * 6.8f, unit * 6.8f);
            g.setColour(ricochetDeep);
            g.fillEllipse(meet.x - unit * 2.f, meet.y - unit * 2.f, unit * 4.f, unit * 4.f);
            g.setColour(Colour(0xfffff0d8));
            g.fillEllipse(meet.x - unit * 1.3f, meet.y - unit * 1.3f, unit * 2.6f, unit * 2.6f);
            break;
        }
        case 27: // FALSE MEMORY: a remembered phrase -- marks moved off their own ghosts, with one gone.
        {
            // Sized from the area and drawn at full alpha for the same reason RICOCHET's is: this picture also
            // has to read at the cartridge label's size, under an inner shadow and a diagonal glint.
            const auto w = a.getWidth(), h = a.getHeight();
            const auto unit = juce::jmax(1.2f, juce::jmin(w, h) * .055f);
            verticalFill(g, a, Colour(0xff8d7ba3), Colour(0xff2a2038));
            g.fillRect(a);

            const auto line = a.getCentreY() + h * .16f;
            g.setColour(memoryInk);
            g.drawLine(a.getX() + w * .08f, line, a.getRight() - w * .08f, line, unit * .6f);

            // Five places in the phrase. Three are remembered where they were, one has moved and one is gone;
            // every original place is still marked, which is what makes it a memory of this phrase and not
            // another one. The pattern is fixed, not random: the label has to look the same on every card.
            constexpr std::array<float, 5> places { .14f, .32f, .5f, .68f, .86f };
            constexpr std::array<float, 5> shift { 0.f, .07f, 0.f, -.05f, 0.f };
            constexpr std::array<float, 5> height { .52f, .78f, .34f, .62f, 0.f };
            for (size_t i = 0; i < places.size(); ++i)
            {
                const auto was = a.getX() + w * (.1f + places[i] * .8f);
                // The place it came from: a faint upright, always drawn.
                g.setColour(memoryInk.withAlpha(.55f));
                g.drawLine(was, line - h * .3f, was, line, unit * .45f);
                if (height[i] <= 0.f)
                    continue;   // forgotten: the ghost is all there is
                const auto now = was + shift[i] * w;
                const auto top = line - h * .42f * height[i] - h * .08f;
                if (shift[i] != 0.f)
                {
                    g.setColour(memoryLilac.withAlpha(.35f));
                    g.fillRect(AreaF(was - unit * .6f, top, unit * 1.2f, line - top));
                }
                g.setColour(memoryLilac);
                g.fillRect(AreaF(now - unit * .75f, top, unit * 1.5f, line - top));
                g.setColour(Colour(0xfffff0d8));
                g.fillEllipse(now - unit * .9f, top - unit * .9f, unit * 1.8f, unit * 1.8f);
            }
            break;
        }
        case 28: // MOLTING: the husks it split out of, and the one wearing the sound now.
        {
            const auto w = a.getWidth();
            verticalFill(g, a, Colour(0xff35b096), Colour(0xff041813));
            g.fillRect(a);
            // Warm light from the right, where the new one stands: that is the thing that is alive now.
            const auto lamp = at(.82f, .4f);
            g.setGradientFill(ColourGradient(moltAmber.withAlpha(.34f), lamp.x, lamp.y,
                                             Colours::transparentBlack, lamp.x + h * .9f, lamp.y, true));
            g.fillRect(a);
            const auto floorY = a.getCentreY() + a.getHeight() * .12f;
            g.setColour(moltShell.withAlpha(.85f));
            g.fillRect(AreaF(a.getX() + w * .2f, floorY, w * .8f, juce::jmax(1.2f, h * .028f)));
            // One shell, three times over: each further along the line, taller and narrower than the last.
            // The shape is a carapace -- round at the back, drawn to a point at the head.
            const auto shell = [&](Point foot, float tall, float wide)
            {
                Path body;
                body.startNewSubPath(foot.x, foot.y);
                body.quadraticTo(foot.x - wide * 1.25f, foot.y - tall * .35f, foot.x - wide * .78f, foot.y - tall * .78f);
                body.quadraticTo(foot.x - wide * .42f, foot.y - tall * 1.1f, foot.x, foot.y - tall * 1.12f);
                body.quadraticTo(foot.x + wide * .42f, foot.y - tall * 1.1f, foot.x + wide * .78f, foot.y - tall * .78f);
                body.quadraticTo(foot.x + wide * 1.25f, foot.y - tall * .35f, foot.x, foot.y);
                body.closeSubPath();
                return body;
            };
            for (int stage = 0; stage < 3; ++stage)
            {
                const auto u = static_cast<float>(stage) * .5f;
                const auto foot = Point(a.getX() + w * (.33f + .25f * static_cast<float>(stage)), floorY);
                const auto tall = h * (.4f + .2f * u), wide = h * (.23f - .02f * u);
                const auto body = shell(foot, tall, wide);
                if (stage < 2)
                {
                    // Shed: an empty outline, split down the back where it climbed out.
                    g.setColour(moltShell.withAlpha(.8f));
                    g.strokePath(body, juce::PathStrokeType(juce::jmax(1.1f, h * .032f)));
                    g.setColour(Colour(0xff8ddcc6).withAlpha(.4f));
                    g.drawLine(foot.x, foot.y - tall * .25f, foot.x, foot.y - tall * .95f,
                               juce::jmax(1.f, h * .028f));
                    continue;
                }
                // The living one: filled, banded, with its back seam still bright from the split.
                g.setColour(moltShell.withAlpha(.7f));
                g.fillPath(shell(foot.translated(0, h * .02f), tall * 1.06f, wide * 1.12f));
                g.setColour(moltAmber);
                g.fillPath(body);
                for (int segment = 1; segment < 4; ++segment)
                {
                    const auto y = foot.y - tall * (.22f + .22f * static_cast<float>(segment));
                    const auto half = wide * (.95f - .14f * static_cast<float>(segment));
                    g.setColour(Colour(0xff7d4f0c).withAlpha(.4f));
                    g.drawLine(foot.x - half, y, foot.x + half, y, juce::jmax(.9f, h * .022f));
                }
                g.setColour(Colour(0xfffff3d8));
                g.drawLine(foot.x - wide * .18f, foot.y - tall * .35f, foot.x - wide * .18f, foot.y - tall * 1.f,
                           juce::jmax(1.f, h * .026f));
                g.fillEllipse(circle(Point(foot.x - wide * .25f, foot.y - tall * .98f), h * .035f));
            }
            break;
        }
        case 29: // FERAL: three coupled nodes driven off their rest positions, with one coupling let go.
        {
            const auto w = a.getWidth();
            verticalFill(g, a, Colour(0xffa8471c), Colour(0xff150803));
            g.fillRect(a);
            // The heat it is being driven with: a low sun the whole lattice sits in front of.
            const auto heat = at(.62f, .5f);
            g.setColour(Colour(0xffffb067).withAlpha(.3f));
            g.fillEllipse(circle(heat, h * .5f));
            g.setGradientFill(ColourGradient(Colour(0xffffd9a8).withAlpha(.35f), heat.x, heat.y,
                                             Colours::transparentBlack, heat.x + h * .9f, heat.y, true));
            g.fillRect(a);
            const auto unit = juce::jmax(1.2f, juce::jmin(w, h) * .055f);
            const std::array<Point, 3> rest {
                Point { a.getX() + w * .3f, a.getCentreY() + h * .06f },
                Point { a.getCentreX() + w * .08f, a.getCentreY() - h * .32f },
                Point { a.getRight() - w * .2f, a.getCentreY() + h * .12f }
            };
            // Where they actually are. Fixed, not random: every card has to print the same.
            const std::array<Point, 3> now {
                rest[0].translated(-w * .05f, h * .05f),
                rest[1].translated(w * .06f, -h * .04f),
                rest[2].translated(w * .03f, h * .07f)
            };
            g.setColour(feralRust.withAlpha(.8f));
            for (const auto& node : rest)
                g.drawEllipse(circle(node, unit * 1.2f), unit * .4f);
            for (const auto pair : { std::pair { 0, 1 }, std::pair { 0, 2 }, std::pair { 1, 2 } })
            {
                const auto from = now[static_cast<size_t>(pair.first)];
                const auto to = now[static_cast<size_t>(pair.second)];
                if (pair.first == 1 && pair.second == 2)
                {
                    // Let go: drawn as the two stubs it left, with the snap still in the air between them.
                    const auto along = (to - from) * .32f;
                    g.setColour(feralEmber.withAlpha(.4f));
                    g.drawLine({ from, from + along }, unit * .5f);
                    g.drawLine({ to, to - along }, unit * .5f);
                    Path snap;
                    const auto mid = (from + to) * .5f;
                    snap.startNewSubPath(from + along);
                    snap.lineTo(mid.translated(0, -unit * .9f));
                    snap.lineTo(mid.translated(unit * .5f, unit * .6f));
                    snap.lineTo(to - along);
                    g.setColour(Colour(0xffffe2b8).withAlpha(.75f));
                    g.strokePath(snap, juce::PathStrokeType(unit * .3f));
                    continue;
                }
                // A coupling that holds, drawn under tension: dark core, lit edge.
                g.setColour(feralRust);
                g.drawLine({ from, to }, unit * .85f);
                g.setColour(feralEmber.withAlpha(.9f));
                g.drawLine({ from, to }, unit * .45f);
            }
            for (size_t i = 0; i < now.size(); ++i)
            {
                const auto size = unit * (1.5f + (i == 1 ? .55f : 0.f));
                g.setColour(feralRust);
                g.fillEllipse(circle(now[i], size * 1.35f));
                g.setColour(feralEmber);
                g.fillEllipse(circle(now[i], size));
                g.setColour(Colour(0xfffff0d8));
                g.fillEllipse(circle(now[i].translated(-size * .2f, -size * .25f), size * .42f));
                // How far it has been pushed, as a thin line back to where it belongs.
                g.setColour(Colour(0xffffd9a8).withAlpha(.3f));
                g.drawLine({ rest[i], now[i] }, unit * .22f);
            }
            break;
        }
        case 30: // ALLOY: two metals meeting on one seam, and the bright thing that happens where they do.
        {
            const auto w = a.getWidth();
            verticalFill(g, a, Colour(0xff356a92), Colour(0xff050b14));
            g.fillRect(a);
            const auto seam = at(.58f, .44f);
            const auto radius = h * .4f;
            // The two metals, as the halves of one disc: cold on the left, warm on the right.
            for (int half = 0; half < 2; ++half)
            {
                Path side;
                side.addCentredArc(seam.x, seam.y, radius, radius, 0,
                                   half == 0 ? -pi : 0.f, half == 0 ? 0.f : pi, true);
                side.closeSubPath();
                const auto cold = half == 0;
                g.setGradientFill(ColourGradient(cold ? Colour(0xffbfe4f8) : Colour(0xffffd7a0),
                                                 seam.x - radius * .4f, seam.y - radius * .6f,
                                                 cold ? Colour(0xff17364f) : Colour(0xff5e3b12),
                                                 seam.x + radius * .5f, seam.y + radius * .7f, false));
                g.fillPath(side);
            }
            // What happens on the seam: a bright line, and the light it throws either side of it.
            g.setGradientFill(ColourGradient(Colour(0xffe8f6ff).withAlpha(.55f), seam.x, seam.y,
                                             Colours::transparentBlack, seam.x + radius * 1.5f, seam.y, true));
            g.fillRect(a);
            g.setColour(Colour(0xffe8f6ff));
            g.drawLine(seam.x, seam.y - radius, seam.x, seam.y + radius, juce::jmax(1.2f, h * .028f));
            g.setColour(alloySteel.withAlpha(.75f));
            g.drawEllipse(circle(seam, radius), juce::jmax(1.f, h * .024f));
            // The pairs that feed it: two bars on either side, leaning in towards the seam.
            for (int side = 0; side < 2; ++side)
            {
                for (int bar = 0; bar < 2; ++bar)
                {
                    const auto x = at(side == 0 ? .08f + .07f * static_cast<float>(bar)
                                                : .95f - .06f * static_cast<float>(bar), 0).x;
                    const auto tall = h * (bar == 0 ? .42f : .26f);
                    const auto top = side == 0 ? a.getY() + h * .1f : seam.y - tall * .5f;
                    g.setColour((side == 0 ? alloySteel : Colour(0xffffc27a)).withAlpha(bar == 0 ? .8f : .45f));
                    g.fillRoundedRectangle(AreaF(x - w * .011f, top, w * .022f, tall), w * .011f);
                }
                Path lean;
                const auto from = at(side == 0 ? .17f : .87f, side == 0 ? .2f : .44f);
                lean.startNewSubPath(from);
                lean.quadraticTo(at(side == 0 ? .34f : .74f, .1f).x, at(0, .1f).y,
                                 seam.x + (side == 0 ? -radius * .2f : radius * .2f), seam.y - radius * .75f);
                g.setColour((side == 0 ? alloySteel : Colour(0xffffc27a)).withAlpha(.45f));
                g.strokePath(lean, juce::PathStrokeType(juce::jmax(1.f, h * .022f), juce::PathStrokeType::curved));
            }
            break;
        }
        case 24: // Moodring: a stone that holds a chord, with its third stepped down and still lit.
        {
            const auto w = a.getWidth();
            verticalFill(g, a, Colour(0xff4a1668), Colour(0xff0b0310));
            g.fillRect(a);
            const auto stone = at(.58f, .46f);
            // The light the stone throws, first, so everything after it sits inside the glow.
            g.setGradientFill(ColourGradient(moodGlow.withAlpha(.4f), stone.x, stone.y,
                                             Colours::transparentBlack, stone.x + h * .9f, stone.y, true));
            g.fillRect(a);
            // Its setting: two rings, the outer one broken where the third stepped out.
            for (int ring = 0; ring < 2; ++ring)
            {
                Path band;
                const auto rr = h * (.44f - .09f * static_cast<float>(ring));
                band.addCentredArc(stone.x, stone.y, rr, rr, 0, ring == 0 ? -2.3f : -pi, ring == 0 ? 2.6f : pi, true);
                g.setColour(moodGlow.withAlpha(ring == 0 ? .3f : .18f));
                g.strokePath(band, juce::PathStrokeType(h * .024f));
            }
            // The stone itself: eight facets, lit around towards the lamp.
            for (int facet = 0; facet < 8; ++facet)
            {
                const auto a0 = twoPi * static_cast<float>(facet) / 8.f - .4f;
                const auto a1 = twoPi * static_cast<float>(facet + 1) / 8.f - .4f;
                Path wedge;
                wedge.startNewSubPath(stone);
                wedge.lineTo(polar(stone, h * .3f, a0));
                wedge.lineTo(polar(stone, h * .3f, a1));
                wedge.closeSubPath();
                const auto facing = .5f + .5f * std::cos((a0 + a1) * .5f + 2.2f);
                g.setColour(Colour(0xff5d1a7e).interpolatedWith(moodGlow, .2f + .65f * facing));
                g.fillPath(wedge);
            }
            g.setColour(Colours::white.withAlpha(.6f));
            g.fillEllipse(circle(stone.translated(-h * .08f, -h * .1f), h * .05f));
            // The chord it is holding: root and fifth where they were, the third stepped down and still lit.
            // The chord it is holding, in a column clear of the name plate: root and fifth where they were,
            // the third stepped down a notch and lit, with the step drawn behind it.
            const auto dot = h * .06f;
            const auto was = at(.91f, .46f);
            g.setColour(moodGlow.withAlpha(.35f));
            g.drawEllipse(circle(was, dot), h * .016f);
            for (const auto& [y, lit] : { std::pair { .2f, false }, std::pair { .62f, true },
                                          std::pair { .86f, false } })
            {
                const auto p = at(.91f, y);
                g.setColour(moodGlow.withAlpha(lit ? .95f : .5f));
                g.fillEllipse(circle(p, dot));
            }
            g.setColour(moodGlow.withAlpha(.45f));
            g.drawLine(was.x, was.y + dot, at(.91f, .62f).x, at(0, .62f).y - dot, h * .02f);
            // Two stave lines at the top, so the column reads as pitch rather than as three lamps.
            for (auto y : { .2f, .86f })
            {
                g.setColour(moodGlow.withAlpha(.16f));
                g.drawLine(at(.66f, y).x, at(0, y).y, at(.98f, y).x, at(0, y).y, h * .014f);
            }
            break;
        }
        case 22: // Riptide: one wavefront pulled into bands that have slid apart, three of them running back.
        {
            const auto w = a.getWidth();
            verticalFill(g, a, Colour(0xffbfe3d8), Colour(0xff2f5f58));
            g.fillRect(a);
            // A low sun behind the water: the one thing every band here is a slice of.
            const auto sun = at(.5f, .82f);
            g.setColour(Colour(0xffeafff8).withAlpha(.4f));
            g.fillEllipse(circle(sun, h * .55f));
            g.setGradientFill(ColourGradient(riptideDeep.withAlpha(0.f), sun.x, sun.y - h * .6f,
                                             riptideDeep.withAlpha(.4f), sun.x, a.getBottom(), false));
            g.fillRect(a);
            constexpr std::array slide { 0.f, .09f, .2f, .32f, .41f, .35f, .21f, .05f, -.13f, -.27f, -.35f, -.31f };
            const auto rows = static_cast<int>(slide.size());
            const auto row = a.getHeight() * .66f / static_cast<float>(rows);
            for (int r = 0; r < rows; ++r)
            {
                const auto drift = slide[static_cast<size_t>(r)];
                const auto backwards = r >= rows - 3;
                const auto bar = AreaF(a.getCentreX() - w * .22f + drift * w * .5f,
                                       a.getY() + a.getHeight() * .05f + row * static_cast<float>(r),
                                       w * .44f, row * .6f);
                g.setColour((backwards ? riptideSurf : riptideDeep).withAlpha(backwards ? .92f
                                                                                        : .45f + .35f * std::abs(drift)));
                g.fillRoundedRectangle(bar, bar.getHeight() * .5f);
                if (backwards)
                {
                    // A band running the other way gets an arrowhead, so the reversal shows at a glance.
                    Path head;
                    head.addTriangle(bar.getX() - row * .6f, bar.getCentreY(), bar.getX() + row * .1f, bar.getY(),
                                     bar.getX() + row * .1f, bar.getBottom());
                    g.fillPath(head);
                }
                else
                {
                    // Foam on the leading edge of the ones still going forwards.
                    g.setColour(riptideSurf.withAlpha(.45f));
                    g.fillRoundedRectangle(bar.withWidth(row * .55f).withX(bar.getRight() - row * .55f),
                                           bar.getHeight() * .5f);
                }
            }
            break;
        }
        case 21: // Sonic Cell: one cell lending its character to another, with the row it learned from below.
        {
            const auto w = a.getWidth();
            verticalFill(g, a, Colour(0xff7a1410), Colour(0xff140202));
            g.fillRect(a);
            // A hot core behind everything, so the card glows from the middle out rather than reading flat.
            const auto glow = at(.34f, .42f);
            g.setGradientFill(ColourGradient(cellCoral.withAlpha(.45f), glow.x, glow.y,
                                             Colours::transparentBlack, glow.x + w * .42f, glow.y, true));
            g.fillRect(a);
            // Rings around the donor: a cell under a lens.
            for (int ring = 1; ring <= 3; ++ring)
            {
                g.setColour(cellBone.withAlpha(.14f - .03f * static_cast<float>(ring)));
                g.drawEllipse(circle(glow, h * (.24f + .15f * static_cast<float>(ring))), h * .02f);
            }
            g.setColour(cellBone);
            g.fillEllipse(circle(glow, h * .2f));
            g.setColour(cellScarlet);
            g.fillEllipse(circle(glow.translated(h * .04f, -h * .03f), h * .1f));
            g.setColour(cellCoral);
            g.fillEllipse(circle(glow.translated(h * .04f, -h * .03f), h * .055f));
            // What it lends its character to: a smaller cell to the right, and the arc that carries it across.
            const auto taker = at(.82f, .34f);
            Path carry;
            carry.startNewSubPath(glow.translated(h * .2f, -h * .06f));
            carry.quadraticTo(at(.6f, .02f).x, at(.6f, .02f).y, taker.x - h * .13f, taker.y);
            g.setColour(cellCoral.withAlpha(.85f));
            g.strokePath(carry, juce::PathStrokeType(h * .035f, juce::PathStrokeType::curved,
                                                     juce::PathStrokeType::rounded));
            g.setColour(cellBone.withAlpha(.9f));
            g.fillEllipse(circle(taker, h * .13f));
            g.setColour(cellCoral.withAlpha(.9f));
            g.fillEllipse(circle(taker, h * .055f));
            // The row it learned from, as a strip of ticks along the floor, the donor's tick lit.
            for (int tick = 0; tick < 9; ++tick)
            {
                const auto u = static_cast<float>(tick) / 8.f;
                const auto tall = h * (.05f + .11f * std::abs(std::sin(u * 7.f)));
                g.setColour(cellCoral.withAlpha(tick == 2 ? .95f : .3f));
                g.fillRect(AreaF(at(.5f + u * .44f, .92f).x, at(0, .92f).y - tall, w * .014f, tall));
            }
            break;
        }
        case 20: // Pigment: a photograph's twelve hues standing as bars, with the scan window over them, on ink.
        {
            verticalFill(g, a, Colour(0xff1b1f2a), Colour(0xff06070a));
            g.fillRect(a);
            // A made-up DNA, so the label shows the card doing its one trick: a warm picture whose reds ring low.
            constexpr std::array heights { .34f, .62f, .88f, .7f, .44f, .26f, .2f, .3f, .52f, .4f, .24f, .16f };
            const auto step = a.getWidth() * .072f;
            const auto left = a.getCentreX() - step * 6.f + step * .5f;
            for (int k = 0; k < 12; ++k)
            {
                const auto u = static_cast<float>(k) / 11.f;
                const auto bar = AreaF(left + step * static_cast<float>(k) - step * .32f,
                                       a.getBottom() - a.getHeight() * (.08f + heights[static_cast<size_t>(k)] * .74f),
                                       step * .64f, a.getHeight() * heights[static_cast<size_t>(k)] * .74f);
                g.setColour(spectrumColour(u, .4f));
                g.fillRect(bar.withY(a.getBottom() - a.getHeight() * .08f - bar.getHeight()).expanded(1.2f, 0));
                g.setColour(spectrumColour(u));
                g.fillRect(bar);
                g.setColour(spectrumColour(u, 1.f).withAlpha(.55f));
                g.fillEllipse(circle(Point(bar.getCentreX(), bar.getY()), step * .22f));
            }
            // The scanning window: a soft band sitting over the bars it is lifting at this instant.
            const auto window = AreaF(left + step * 1.4f, a.getY() + a.getHeight() * .1f, step * 3.4f, a.getHeight() * .84f);
            g.setGradientFill(ColourGradient(Colours::white.withAlpha(.22f), window.getCentreX(), 0,
                                             Colours::transparentWhite, window.getRight(), 0, false));
            g.fillRect(window);
            g.setColour(Colours::white.withAlpha(.5f));
            g.fillRect(AreaF(window.getCentreX() - .7f, window.getY(), 1.4f, window.getHeight()));
            break;
        }
        case 16: // Distortion: a sine driven into a hard-clipped square, red on black, with the flat tops glowing.
        {
            verticalFill(g, a, Colour(0xff1a1a1d), Colour(0xff050506));
            g.fillRect(a);
            juce::Path wave, clipped;
            constexpr int samples = 80;
            for (int i = 0; i <= samples; ++i)
            {
                const auto u = static_cast<float>(i) / samples;
                const auto x = a.getX() + a.getWidth() * (.06f + .88f * u);
                const auto raw = std::sin(juce::MathConstants<float>::twoPi * 2.f * u);
                const Point p(x, a.getCentreY() - a.getHeight() * .34f * raw);
                const Point q(x, a.getCentreY() - a.getHeight() * .34f * juce::jlimit(-.62f, .62f, raw * 2.4f));
                i == 0 ? wave.startNewSubPath(p) : wave.lineTo(p);
                i == 0 ? clipped.startNewSubPath(q) : clipped.lineTo(q);
            }
            g.setColour(destructorRed.withAlpha(.28f));
            g.strokePath(wave, juce::PathStrokeType(h * .018f));
            g.setColour(destructorFire.withAlpha(.35f));
            g.strokePath(clipped, juce::PathStrokeType(h * .06f));
            g.setColour(destructorRed);
            g.strokePath(clipped, juce::PathStrokeType(h * .028f));
            break;
        }
        case 15: // Pitch: a staircase of pink bars and the same staircase lifted a step, on plum.
        {
            verticalFill(g, a, Colour(0xff2f1228), Colour(0xff12060f));
            g.fillRect(a);
            constexpr int count = 8;
            for (int i = 0; i < count; ++i)
            {
                const auto u = static_cast<float>(i) / (count - 1);
                const auto x = a.getX() + a.getWidth() * (.09f + .8f * u);
                const auto width = a.getWidth() * .07f;
                const auto base = a.getBottom() - a.getHeight() * .1f;
                const auto low = a.getHeight() * (.12f + .3f * u);
                g.setColour(pitchBlush.withAlpha(.35f));
                g.fillRect(AreaF(x, base - low, width, low));
                const auto lifted = a.getHeight() * (.2f + .32f * u);
                g.setGradientFill(ColourGradient(pitchBlush, 0, base - low - lifted, pitchPink, 0, base - low, false));
                g.fillRect(AreaF(x, base - low - lifted - a.getHeight() * .04f, width, lifted));
            }
            break;
        }
        case 31: // Sway: a sound standing off to one side of the field, and the field opening out from it.
        {
            // Sway had no label of its own and so fell through to Halo's nested rooms, which is the one card in
            // the rack whose picture is ALSO concentric. Two cards wearing one picture is worse than a plain
            // label, so these arcs sit on a baseline and run off both edges: a field seen from the front, not a
            // room seen into. They are sized against the label's HEIGHT, not its width -- a label is about five
            // times wider than it is tall, so arcs measured in widths come out as one pale blob.
            verticalFill(g, a, Colour(0xff1b2142), Colour(0xff0a0d1c));
            g.fillRect(a);
            // The post stands right of centre, clear of the name plate every label carries bottom-left. A pan
            // control pictured dead centre says nothing about what the knob is for.
            const auto post = at(.58f, .90f);
            // Brightest where the sound stands, fading as it spreads. Drawn widest first so the near ones land
            // on top.
            const std::array<Colour, 4> spread { Colour(0xff283262), Colour(0xff46579f),
                                                 Colour(0xff7b92e4), Colour(0xffc3cdff) };
            for (int k = static_cast<int>(spread.size()) - 1; k >= 0; --k)
            {
                const auto step = static_cast<float>(k);
                Path dome;
                dome.addCentredArc(post.x, post.y, h * (.42f + .74f * step), h * (.20f + .20f * step), 0.f,
                                   -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
                dome.closeSubPath();
                g.setColour(spread[spread.size() - 1 - static_cast<size_t>(k)]);
                g.fillPath(dome);
            }
            // The post itself, rising clear of the innermost arc so the head reads against it.
            const auto top = post.y - h * .62f;
            g.setColour(Colour(0xff0a0d1c).withAlpha(.55f));
            g.fillRect(AreaF(post.x - h * .035f, top, h * .07f, post.y - top));
            g.setColour(Colour(0xfff2f4ff));
            g.fillRect(AreaF(post.x - h * .018f, top, h * .036f, post.y - top));
            g.fillEllipse(post.x - h * .075f, top - h * .075f, h * .15f, h * .15f);
            // The ruler it stands on: the field it can be moved along, running the full width of the label.
            g.setColour(Colour(0xff0a0d1c));
            g.fillRect(AreaF(a.getX(), post.y, a.getWidth(), a.getBottom() - post.y));
            g.setColour(Colour(0xff7b92e4));
            g.fillRect(AreaF(a.getX(), post.y - h * .018f, a.getWidth(), h * .036f));
            g.setColour(Colour(0xffc3cdff).withAlpha(.7f));
            for (int tick = 0; tick <= 8; ++tick)
            {
                const auto x = at(.06f + .11f * static_cast<float>(tick), 0.f).x;
                g.fillRect(AreaF(x - h * .013f, post.y + h * .025f, h * .026f,
                                 h * (tick % 4 == 0 ? .055f : .032f)));
            }
            break;
        }
        case 32: // Azimuth: a goniometer face, with the trace leaning because the image has been turned.
        {
            // The vector display is the imager's own picture, and no other card in the rack is read by looking
            // at something, so nothing here has to be invented to keep it distinct.
            verticalFill(g, a, Colour(0xff1d1708), Colour(0xff090702));
            g.fillRect(a);
            const auto eye = at(.58f, .5f);
            const auto reach = h * .42f;
            // The diamond: L and R on the two diagonals, mono up the middle, out-of-phase across it.
            Path frame;
            frame.startNewSubPath(eye.x, eye.y - reach);
            frame.lineTo(eye.x + reach, eye.y);
            frame.lineTo(eye.x, eye.y + reach);
            frame.lineTo(eye.x - reach, eye.y);
            frame.closeSubPath();
            g.setColour(Colour(0xff2a2113));
            g.fillPath(frame);
            stroke(frame, h * .022f, azimuthBrass.withAlpha(.75f));
            g.setColour(azimuthBrass.withAlpha(.35f));
            g.drawLine(eye.x - reach, eye.y, eye.x + reach, eye.y, h * .014f);
            g.drawLine(eye.x, eye.y - reach, eye.x, eye.y + reach, h * .014f);
            // The trace, leaning off the vertical: a stereo image that has been turned, which is the card's
            // first knob doing the one thing a pan cannot.
            const auto lean = .42f;
            const auto along = juce::Point<float>(std::sin(lean), -std::cos(lean));
            const auto across = juce::Point<float>(along.y, -along.x);
            for (int ring = 3; ring >= 0; --ring)
            {
                const auto step = static_cast<float>(ring);
                const auto longAxis = reach * (.30f + .20f * step);
                const auto shortAxis = reach * (.10f + .11f * step);
                Path trace;
                for (int point = 0; point <= 36; ++point)
                {
                    const auto t = juce::MathConstants<float>::twoPi * static_cast<float>(point) / 36.f;
                    const auto p = eye + along * (std::cos(t) * longAxis) + across * (std::sin(t) * shortAxis);
                    if (point == 0) trace.startNewSubPath(p); else trace.lineTo(p);
                }
                trace.closeSubPath();
                g.setColour(azimuthFace.withAlpha(.16f + .22f * (3.f - step)));
                g.fillPath(trace);
            }
            g.setColour(Colour(0xffeafff6));
            g.fillEllipse(eye.x - h * .035f, eye.y - h * .035f, h * .07f, h * .07f);
            break;
        }
        case 33: // Whiplash: the head thrown back down the bar, and the run it makes catching up.
        {
            // The whole card in one picture: a bar laid out left to right, a head dropped back into it, and
            // the streaks it leaves rushing to catch the downbeat on the right. Nothing here is concentric or
            // vertical, so it cannot be confused with Taffy's pull or with any of the field pictures.
            verticalFill(g, a, Colour(0xff2a1206), Colour(0xff0c0603));
            g.fillRect(a);
            const auto line = at(0.f, .62f).y;
            // The bar itself, with its beats marked. The downbeat on the right is where every run is aimed.
            g.setColour(Colour(0xff50270f));
            g.fillRect(AreaF(a.getX(), line - h * .025f, a.getWidth(), h * .05f));
            for (int beat = 0; beat <= 4; ++beat)
            {
                const auto x = a.getX() + a.getWidth() * (.12f + .2f * static_cast<float>(beat));
                const auto tall = beat == 4 ? .34f : .17f;
                g.setColour(beat == 4 ? Colour(0xffffd9a0) : Colour(0xff8a4a1c));
                g.fillRect(AreaF(x - h * .016f, line - h * tall, h * .032f, h * tall));
            }
            // The throw back: an arc from the downbeat into the past, which is the move no stretcher makes.
            Path thrown;
            const auto from = at(.92f, .62f), to = at(.30f, .62f);
            thrown.startNewSubPath(from);
            thrown.quadraticTo(Point((from.x + to.x) * .5f, line - h * .78f), to);
            g.setColour(Colour(0xff8a4a1c));
            g.strokePath(thrown, juce::PathStrokeType(h * .035f));
            // The rush itself: streaks leaving the head, lengthening and brightening as they gather speed.
            const std::array<Colour, 4> heat { Colour(0xff6b3318), Colour(0xffb5591f),
                                               Colour(0xffe8903a), Colour(0xffffe2b4) };
            for (int streak = 0; streak < 4; ++streak)
            {
                const auto u = static_cast<float>(streak) / 3.f;
                const auto startX = to.x + a.getWidth() * (.03f + .13f * u);
                const auto run = a.getWidth() * (.10f + .22f * u);
                const auto thick = h * (.028f + .030f * u);
                g.setColour(heat[static_cast<size_t>(streak)]);
                g.fillRect(AreaF(startX, line - h * (.17f - .09f * u), run, thick));
            }
            // The head, on the left where it was dropped, leaning into the run.
            g.setColour(Colour(0xff0c0603).withAlpha(.6f));
            g.fillRect(AreaF(to.x - h * .045f, line - h * .40f, h * .09f, h * .52f));
            g.setColour(Colour(0xfffff2dc));
            g.fillRect(AreaF(to.x - h * .022f, line - h * .40f, h * .044f, h * .52f));
            g.fillEllipse(to.x - h * .085f, line - h * .49f, h * .17f, h * .17f);
            break;
        }
        default: // Reverb: nested rooms fading into the distance.
        {
            g.setColour(Colour(0xfffcd7ae));
            g.fillRect(a);
            const std::array<Colour, 5> colours { Colour(0xfff19bb7), Colour(0xffc2307a), Colour(0xff932489),
                                                  Colour(0xff4b1f6e), Colour(0xff0d0a33) };
            for (size_t k = 0; k < colours.size(); ++k)
            {
                const auto inset = static_cast<float>(k + 1);
                const AreaF room(at(.1f + inset * .07f, .1f + inset * .1f), at(1.4f, 1.6f));
                g.setColour(colours[k]);
                g.fillRoundedRectangle(room, h * .28f);
            }
            break;
        }
    }
}

const char* effectName(size_t effect) { return effectNames[safeEffect(effect)].name; }

// Grey injection-moulded shell shared by seated and shelf cartridges.
void shell(juce::Graphics& g, AreaF area, float topFraction)
{
    const auto radius = area.getHeight() * .07f;
    raised(g, area, radius, Colour(0xff9a9ea3), Colour(0xff45494d), .3f);
    grain(g, rounded(area, radius), .5f);

    const auto top = area.withHeight(area.getHeight() * topFraction);
    const auto window = AreaF(area.getWidth() * .4f, top.getHeight() * .38f)
                            .withCentre({ area.getCentreX(), top.getY() + top.getHeight() * .45f });
    recess(g, window, window.getHeight() * .5f, Colour(0xff121314), .18f);
    const auto vents = top.getHeight() * .5f;
    grille(g, AreaF(area.getX() + area.getWidth() * .06f, window.getY(), area.getWidth() * .2f, vents), 4);
    grille(g, AreaF(area.getRight() - area.getWidth() * .26f, window.getY(), area.getWidth() * .2f, vents), 4);
}

void label(juce::Graphics& g, AreaF window, size_t effect)
{
    const auto radius = window.getHeight() * .06f;
    g.setColour(Colour(0xff121315));
    g.fillRoundedRectangle(window.expanded(2.f), radius + 2.f);
    g.setColour(Colours::white.withAlpha(.18f));
    g.drawLine(window.getX() + radius, window.getBottom() + 2.2f, window.getRight() - radius, window.getBottom() + 2.2f, 1.f);
    const juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(rounded(window, radius));
    labelArt(g, window, safeEffect(effect));
    grain(g, rounded(window, radius), .35f);

    // Printed paper behind a clear plastic window: inner shadow, top reflection and a diagonal glint.
    g.setGradientFill(ColourGradient(Colours::black.withAlpha(.45f), 0, window.getY(),
                                     Colours::transparentBlack, 0, window.getY() + 6.f, false));
    g.fillRect(window);
    g.setGradientFill(ColourGradient(Colours::white.withAlpha(.2f), 0, window.getY(),
                                     Colours::transparentWhite, 0, window.getY() + window.getHeight() * .4f, false));
    g.fillRect(window);
    Path glint;
    glint.startNewSubPath(window.getX() + window.getWidth() * .58f, window.getY());
    glint.lineTo(window.getX() + window.getWidth() * .74f, window.getY());
    glint.lineTo(window.getX() + window.getWidth() * .52f, window.getBottom());
    glint.lineTo(window.getX() + window.getWidth() * .36f, window.getBottom());
    glint.closeSubPath();
    g.setGradientFill(ColourGradient(Colours::white.withAlpha(.16f), 0, window.getY(),
                                     Colours::white.withAlpha(.02f), 0, window.getBottom(), false));
    g.fillPath(glint);
    g.setGradientFill(ColourGradient(Colours::transparentBlack, 0, window.getBottom() - window.getHeight() * .25f,
                                     Colours::black.withAlpha(.25f), 0, window.getBottom(), false));
    g.fillRect(window);
}
}

Grain::Grain() : image(juce::Image::ARGB, 128, 128, true)
{
    juce::Random random(0x5eed);
    for (int y = 0; y < image.getHeight(); ++y)
        for (int x = 0; x < image.getWidth(); ++x)
        {
            const auto shade = static_cast<juce::uint8>(random.nextBool() ? 255 : 0);
            image.setPixelAt(x, y, Colour::fromRGBA(shade, shade, shade, static_cast<juce::uint8>(random.nextInt(26))));
        }
}

juce::Font font(float size, bool bold)
{
    static const auto medium = juce::Typeface::createSystemTypefaceFor(
        CartridgeArt::PilcrowRoundedMedium_otf, CartridgeArt::PilcrowRoundedMedium_otfSize);
    static const auto semibold = juce::Typeface::createSystemTypefaceFor(
        CartridgeArt::PilcrowRoundedSemibold_otf, CartridgeArt::PilcrowRoundedSemibold_otfSize);
    return withTypeface(bold ? semibold : medium, size);
}

juce::Font headingFont(float size)
{
    static const auto face = juce::Typeface::createSystemTypefaceFor(
        CartridgeArt::TechnorSemibold_otf, CartridgeArt::TechnorSemibold_otfSize);
    return withTypeface(face, size);
}

juce::Font readoutFont(float size)
{
    static const auto face = juce::Typeface::createSystemTypefaceFor(
        CartridgeArt::AzeretMonoRegular_otf, CartridgeArt::AzeretMonoRegular_otfSize);
    return withTypeface(face, size);
}

float keyAspect(Key key)
{
    switch (key)
    {
        case Key::generate: return 169.f / 49.f;
        case Key::previous:
        case Key::next: return 58.f / 46.f;
        case Key::options: return 58.f / 49.f;
        default: return 1.f;
    }
}

// ---------------------------------------------------------------- chassis

void deck(juce::Graphics& g, Area area)
{
    const auto bounds = area.toFloat();
    verticalFill(g, bounds, Colour(0xff0d1114), Colour(0xff07090b));
    g.fillRect(bounds);
    grain(g, rounded(bounds, 0), .6f);

    const auto skirt = bounds.withTop(bounds.getBottom() - 24);
    verticalFill(g, skirt, Colour(0xff1d2124), Colour(0xff0a0c0e));
    g.fillRect(skirt);
    topHighlight(g, skirt, 0, .08f);
    const auto vents = skirt.withSizeKeepingCentre(220, 8);
    for (int i = 0; i < 16; ++i)
    {
        const AreaF slot(vents.getX() + i * 14.f, vents.getY(), 9, vents.getHeight());
        recess(g, slot, 2, Colour(0xff050607), .06f);
    }
}

namespace
{
// The Producersources mark: seven rounded bars standing in a red square, as left, top and bottom of each bar in
// fractions of the square (from the brand artwork).
constexpr std::array<std::array<float, 3>, 7> makerBars { {
    { .163f, .457f, .745f }, { .262f, .529f, .767f }, { .360f, .359f, .810f }, { .459f, .181f, .781f },
    { .562f, .359f, .810f }, { .660f, .529f, .767f }, { .758f, .457f, .745f } } };

// The maker's enamel badge in the header's left corner, left of the FLIPMATIK display.
AreaF makerBadgeArea(Area area)
{
    const auto bounds = area.toFloat();
    const auto size = juce::jmin(26.f, bounds.getHeight() - 14.f);
    return { bounds.getX() + 12.f, bounds.getCentreY() - size * .5f, size * 1.14f, size };
}

void makerBadge(juce::Graphics& g, Area area)
{
    const auto badge = makerBadgeArea(area);
    const auto corner = badge.getHeight() * .2f;
    // Pressed into the panel: a soft shadow under it, then the enamel with a darker rim and lamp light from above.
    g.setColour(Colours::black.withAlpha(.55f));
    g.fillRoundedRectangle(badge.translated(0, 1.5f).expanded(.5f), corner);
    verticalFill(g, badge, Colour(0xffe8433b), Colour(0xffb8241f));
    g.fillRoundedRectangle(badge, corner);
    g.setGradientFill(ColourGradient(Colours::white.withAlpha(.28f), 0, badge.getY(),
                                     Colours::white.withAlpha(0.f), 0, badge.getCentreY(), false));
    g.fillRoundedRectangle(badge.reduced(1.f).withHeight(badge.getHeight() * .5f), corner * .8f);
    g.setColour(Colour(0xff6e1210).withAlpha(.8f));
    g.drawRoundedRectangle(badge.reduced(.5f), corner, 1.f);

    const auto barWidth = badge.getWidth() * .083f;
    for (const auto& bar : makerBars)
    {
        const AreaF face(badge.getX() + badge.getWidth() * bar[0], badge.getY() + badge.getHeight() * bar[1], barWidth,
                         badge.getHeight() * (bar[2] - bar[1]));
        g.setColour(Colour(0xff7a1412).withAlpha(.55f));
        g.fillRoundedRectangle(face.translated(0, .6f), barWidth * .5f);
        g.setColour(Colour(0xfffbf6ee));
        g.fillRoundedRectangle(face, barWidth * .5f);
    }
}

// The FLIPMATIK split-flap display right of the maker's badge, sized from the header's height: a bezel with a
// screw at each end around a dark window holding one flap unit per letter.
struct FlapLayout
{
    AreaF device, window;
    std::array<AreaF, logoWord.size()> flaps;
    float u = 1;
};

FlapLayout flapLayout(Area area)
{
    const auto bounds = area.toFloat();
    const auto height = bounds.getHeight() - 6.f;
    FlapLayout layout;
    const auto u = layout.u = height / 11.4f;
    const auto flapWidth = 5.2f * u, flapHeight = 7.8f * u, gap = .45f * u;
    const auto count = static_cast<float>(logoWord.size());
    const auto windowWidth = count * flapWidth + (count - 1.f) * gap + 1.2f * u;
    layout.device = { makerBadgeArea(area).getRight() + 12.f, bounds.getCentreY() - height * .5f, windowWidth + 3.2f * u, height };
    layout.window = layout.device.reduced(1.6f * u, 1.2f * u);
    for (size_t i = 0; i < layout.flaps.size(); ++i)
        layout.flaps[i] = { layout.window.getX() + .6f * u + static_cast<float>(i) * (flapWidth + gap),
                            layout.window.getY() + .6f * u, flapWidth, flapHeight };
    return layout;
}

// A character's outline at cap height 1, centred on (0, 0) across and on the cap height up and down, so every
// letter sits on the same line. Built once per character in the heading font and scaled for each flap.
const Path& flapGlyph(char c)
{
    static std::array<std::optional<Path>, 128> cache;
    const auto index = static_cast<size_t>(static_cast<unsigned char>(c) & 127u);
    auto& slot = cache[index];
    if (!slot)
    {
        const auto outline = [](const juce::String& text)
        {
            juce::GlyphArrangement glyphs;
            glyphs.addLineOfText(headingFont(100.f), text, 0, 0);
            Path path;
            glyphs.createPath(path);
            return path;
        };
        static const auto cap = outline("H").getBounds();
        Path path = outline(juce::String::charToString(static_cast<juce::juce_wchar>(index)));
        const auto box = path.getBounds();
        path.applyTransform(juce::AffineTransform::translation(-box.getCentreX(), -cap.getCentreY()).scaled(1.f / cap.getHeight()));
        slot = std::move(path);
    }
    return *slot;
}

// One half of a flap (the top or the bottom leaf), squashed towards the split while it turns and shaded as it
// faces away from the light.
void flapLeaf(juce::Graphics& g, AreaF flap, bool top, char c, Colour ink, float squash, float shade)
{
    if (squash < .02f)
        return;
    const auto split = flap.getCentreY();
    const auto half = top ? flap.withBottom(split) : flap.withTop(split);
    const auto radius = flap.getWidth() * .09f;
    juce::Graphics::ScopedSaveState state(g);
    g.addTransform(juce::AffineTransform::scale(1.f, squash, flap.getCentreX(), split));
    Path leaf;
    leaf.addRoundedRectangle(half.getX(), half.getY(), half.getWidth(), half.getHeight(), radius, radius, top, top, !top, !top);
    g.setGradientFill(ColourGradient(top ? Colour(0xff3d4045) : Colour(0xff232528), 0, half.getY(),
                                     top ? Colour(0xff2a2c30) : Colour(0xff151618), 0, half.getBottom(), false));
    g.fillPath(leaf);
    g.reduceClipRegion(leaf);
    const auto capHeight = flap.getHeight() * .54f;
    g.setColour(ink);
    g.fillPath(flapGlyph(c), juce::AffineTransform::scale(capHeight).translated(flap.getCentreX(), split));
    if (top)
    {
        // The light from above catches the upper leaf's top edge.
        g.setGradientFill(ColourGradient(Colours::white.withAlpha(.09f), 0, half.getY(), Colours::white.withAlpha(0.f), 0,
                                         half.getY() + half.getHeight() * .5f, false));
        g.fillPath(leaf);
    }
    if (shade > 0.f)
    {
        g.setColour(Colours::black.withAlpha(juce::jlimit(0.f, 1.f, shade)));
        g.fillPath(leaf);
    }
}

void flapUnit(juce::Graphics& g, AreaF flap, const FlapState& state, size_t index)
{
    const auto ink = [index](char c) { return index == logoAccent && c == logoWord[logoAccent] ? Colour(0xffff6a2b) : Colour(0xfff3ecd9); };
    // The edges of the flaps stacked underneath, peeking out below.
    const auto stack = AreaF(flap.getX() + flap.getWidth() * .05f, flap.getBottom(), flap.getWidth() * .9f, flap.getHeight() * .035f);
    for (int k = 0; k < 3; ++k)
    {
        g.setColour((k % 2 == 0 ? Colour(0xff2a2c30) : Colour(0xff0e0f10)));
        g.fillRect(stack.withHeight(stack.getHeight() / 3.f).translated(0, stack.getHeight() * static_cast<float>(k) / 3.f));
    }

    const auto turning = state.progress > 0.f;
    flapLeaf(g, flap, true, turning ? state.next : state.shown, ink(turning ? state.next : state.shown), 1.f, 0.f);
    flapLeaf(g, flap, false, state.shown, ink(state.shown), 1.f, 0.f);
    if (turning)
    {
        // The old top leaf falls, quicker and darker as it goes; then the new bottom leaf swings down and lands.
        if (state.progress < .5f)
        {
            const auto fall = juce::square(state.progress / .5f);
            flapLeaf(g, flap, true, state.shown, ink(state.shown), 1.f - fall, fall * .7f);
        }
        else
        {
            const auto k = (state.progress - .5f) / .5f;
            const auto land = 1.f - juce::square(1.f - k);
            flapLeaf(g, flap, false, state.next, ink(state.next), land, (1.f - land) * .6f);
        }
    }

    // The shadow the upper leaf casts under the split, the split itself and the hinge pins at both ends.
    const auto split = flap.getCentreY();
    g.setGradientFill(ColourGradient(Colours::black.withAlpha(.45f), 0, split, Colours::black.withAlpha(0.f), 0,
                                     split + flap.getHeight() * .22f, false));
    g.fillRect(flap.withTop(split).withHeight(flap.getHeight() * .22f));
    g.setColour(Colour(0xff050505));
    g.fillRect(flap.withY(split - flap.getHeight() * .012f).withHeight(juce::jmax(1.f, flap.getHeight() * .026f)));
    g.setColour(Colour(0xff7f838a));
    const auto pin = AreaF(flap.getWidth() * .065f, flap.getHeight() * .075f);
    g.fillRect(pin.withCentre({ flap.getX(), split }));
    g.fillRect(pin.withCentre({ flap.getRight(), split }));
}
}

float headerLogoRight(Area area)
{
    return flapLayout(area).device.getRight() + 6.f;
}

void header(juce::Graphics& g, Area area)
{
    const auto bounds = area.toFloat();
    verticalFill(g, bounds, Colour(0xff272b2f), Colour(0xff121518));
    g.fillRect(bounds);
    grain(g, rounded(bounds, 0), .7f);
    for (float y = bounds.getY() + 2; y < bounds.getBottom(); y += 2)
    {
        g.setColour(Colours::white.withAlpha(.012f));
        g.drawHorizontalLine(juce::roundToInt(y), bounds.getX(), bounds.getRight());
    }
    topHighlight(g, bounds, 0, .1f);
    g.setColour(Colours::black);
    g.drawHorizontalLine(area.getBottom() - 1, bounds.getX(), bounds.getRight());

    makerBadge(g, area);
}

Area makerBadgeBounds(Area area)
{
    return makerBadgeArea(area).getSmallestIntegerContainer();
}

Area headerBadgeArea(Area area)
{
    // The device with room for its cast shadow below and to the right.
    const auto device = flapLayout(area).device;
    return AreaF(device.getX() - 4.f, device.getY() - 3.f, device.getWidth() + 22.f, device.getHeight() + 15.f)
        .getSmallestIntegerContainer().getIntersection(area);
}

void headerBadge(juce::Graphics& g, Area area, const BadgeState& state)
{
    juce::Graphics::ScopedSaveState outer(g);
    g.reduceClipRegion(area);
    const auto layout = flapLayout(area);
    const auto u = layout.u;
    const auto device = layout.device;
    const auto radius = 1.4f * u;

    // Studio light from the top left: the bezel casts a long soft shadow down and to the right.
    Path body;
    body.addRoundedRectangle(device, radius);
    juce::DropShadow(Colours::black.withAlpha(.6f), juce::roundToInt(2.2f * u), { juce::roundToInt(.8f * u), juce::roundToInt(1.2f * u) })
        .drawForPath(g, body);
    g.setGradientFill(ColourGradient(Colour(0xff5a5e64), 0, device.getY(), Colour(0xff121315), 0, device.getBottom(), false));
    g.fillPath(body);
    g.setColour(Colours::white.withAlpha(.22f));
    g.drawHorizontalLine(juce::roundToInt(device.getY() + 1.f), device.getX() + radius, device.getRight() - radius);
    g.setColour(Colours::black.withAlpha(.8f));
    g.strokePath(body, juce::PathStrokeType(1.f));

    const auto window = layout.window;
    recess(g, window, .7f * u, Colour(0xff070808), .05f);
    screw(g, { device.getX() + .8f * u, device.getCentreY() }, .45f * u, .7f);
    screw(g, { device.getRight() - .8f * u, device.getCentreY() }, .45f * u, 1.9f);

    for (size_t i = 0; i < layout.flaps.size(); ++i)
        flapUnit(g, layout.flaps[i], state.flaps[i], i);

    // Glass over the window: a faint sheen across its upper part.
    g.setGradientFill(ColourGradient(Colours::white.withAlpha(.05f), 0, window.getY(), Colours::white.withAlpha(0.f), 0,
                                     window.getY() + window.getHeight() * .4f, false));
    g.fillRoundedRectangle(window, .7f * u);
}

void rackFrame(juce::Graphics& g, Area area)
{
    const auto bounds = area.toFloat();
    raised(g, bounds, 10, Colour(0xff2a2f33), Colour(0xff15181b), .14f);
    grain(g, rounded(bounds, 10), .55f);
    recess(g, bounds.reduced(6), 7, Colour(0xff111417), .1f);
    for (auto x : { bounds.getX() + 15.f, bounds.getRight() - 15.f })
        for (auto y : { bounds.getY() + 3.5f, bounds.getBottom() - 3.5f })
            screw(g, { x, y }, 2.2f, x * .1f);
}

void shelf(juce::Graphics& g, Area area)
{
    const auto bounds = area.toFloat();
    raised(g, bounds, 10, Colour(0xff2b3034), Colour(0xff15181b), .14f);
    grain(g, rounded(bounds, 10), .55f);
    recess(g, bounds.reduced(9, 8), 7, Colour(0xff060708), .1f);
}

AreaF signalLine(Area area)
{
    const auto bounds = area.toFloat();
    const auto sx = bounds.getWidth() / 1671.f;
    return { bounds.getX() + 128 * sx, bounds.getY(), (1345.f - 128.f) * sx, bounds.getHeight() };
}

void chainChip(juce::Graphics& g, AreaF area, size_t effect, const juce::String& text, bool on, bool hot)
{
    const auto radius = area.getHeight() * .32f;
    if (effect >= faceColours.size())
    {
        // An empty slot: a dashed outline sitting on the line.
        Path outline;
        outline.addRoundedRectangle(area.reduced(1.f), radius);
        Path dashed;
        const float dashes[] { 3.f, 3.f };
        juce::PathStrokeType(1.f).createDashedStroke(dashed, outline, dashes, 2);
        g.setColour(Colour(0xff14181b));
        g.fillRoundedRectangle(area.reduced(1.f), radius);
        g.setColour(palette::cream.withAlpha(hot ? .8f : .45f));
        g.fillPath(dashed);
        g.setFont(font(area.getHeight() * .5f, true));
        g.drawText(text, area, juce::Justification::centred);
        return;
    }

    const Colour colour(faceColours[effect]);
    g.setColour(Colours::black.withAlpha(.55f));
    g.fillRoundedRectangle(area.translated(0, 1.5f), radius);
    raised(g, area, radius, (hot ? colour.brighter(.35f) : colour.brighter(.12f)), colour.darker(.3f), .3f);
    if (hot)
    {
        g.setColour(palette::cream.withAlpha(.8f));
        g.drawRoundedRectangle(area.reduced(.5f), radius, 1.2f);
    }

    const auto lampSize = area.getHeight() * .36f;
    const auto lamp = AreaF(lampSize, lampSize).withCentre({ area.getX() + area.getHeight() * .48f, area.getCentreY() });
    if (on)
    {
        g.setColour(palette::ledOn.withAlpha(.35f));
        g.fillEllipse(lamp.expanded(2.5f));
    }
    g.setColour(on ? palette::ledOn : Colour(0xff1b2422));
    g.fillEllipse(lamp);
    g.setColour(Colours::white.withAlpha(on ? .55f : .12f));
    g.fillEllipse(lamp.reduced(lampSize * .3f).translated(-lampSize * .12f, -lampSize * .12f));

    // Light faces take dark ink, dark faces take cream.
    const auto ink = colour.getPerceivedBrightness() > .55f ? palette::metalInk : palette::cream;
    const auto room = area.withTrimmedLeft(area.getHeight() * .9f).withTrimmedRight(area.getHeight() * .3f);
    auto size = area.getHeight() * .62f;
    while (size > 7.f && juce::GlyphArrangement::getStringWidth(font(size, true), text) > room.getWidth())
        size -= .5f;
    g.setFont(font(size, true));
    g.setColour(ink.withAlpha(on ? 1.f : .6f));
    g.drawText(text, room, juce::Justification::centred, true);
}

void signal(juce::Graphics& g, Area area, const std::array<float, 2>& peaks)
{
    const auto bounds = area.toFloat();
    verticalFill(g, bounds, Colour(0xff14181b), Colour(0xff0e1113));
    g.fillRect(bounds);
    g.setColour(Colours::black);
    g.drawHorizontalLine(area.getBottom() - 1, bounds.getX(), bounds.getRight());

    const auto sx = bounds.getWidth() / 1671.f;
    const auto mid = bounds.getCentreY();
    g.setColour(palette::cream);
    g.setFont(font(bounds.getHeight() * .5f, true));
    g.drawText("Input", AreaF(bounds.getX() + 28 * sx, bounds.getY(), 120 * sx, bounds.getHeight()).toNearestInt(),
               juce::Justification::centredLeft);
    g.drawText("Output", AreaF(bounds.getRight() - 160 * sx, bounds.getY(), 129 * sx, bounds.getHeight()).toNearestInt(),
               juce::Justification::centredRight);

    const auto start = bounds.getX() + 128 * sx, end = bounds.getX() + 1345 * sx;
    for (const auto& [spread, alpha] : { std::pair { 7.f, .04f }, std::pair { 4.f, .07f } })
    {
        g.setColour(palette::cream.withAlpha(alpha));
        g.fillRoundedRectangle(start - spread, mid - spread, end - start + spread * 2, spread * 2, spread);
    }
    g.setColour(Colours::black.withAlpha(.6f));
    g.fillRoundedRectangle(start, mid, end - start, 3.5f, 1.5f);
    g.setColour(palette::cream);
    g.fillRoundedRectangle(start, mid - 1.5f, end - start - 2, 3.f, 1.5f);
    Path head;
    head.startNewSubPath(end - 9, mid - 6);
    head.lineTo(end, mid);
    head.lineTo(end - 9, mid + 6);
    g.strokePath(head, juce::PathStrokeType(2.6f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));

    g.setFont(font(bounds.getHeight() * .3f, true));
    for (size_t channel = 0; channel < peaks.size(); ++channel)
    {
        const auto y = bounds.getY() + (10.f + channel * 18.f) * bounds.getHeight() / 50.f;
        const auto rowHeight = 11.f * bounds.getHeight() / 50.f;
        g.setColour(palette::cream.withAlpha(.85f));
        g.drawText(channel == 0 ? "L" : "R", AreaF(bounds.getX() + 1368 * sx, y, 18 * sx, rowHeight).toNearestInt(),
                   juce::Justification::centred);
        const auto db = juce::Decibels::gainToDecibels(peaks[channel], -54.f);
        const auto lit = juce::jlimit(0, 12, juce::roundToInt((db + 54.f) / 4.5f));
        for (int step = 0; step < 12; ++step)
        {
            const AreaF led(bounds.getX() + (1393.f + step * 10.4f) * sx, y, 7.f * sx, rowHeight);
            const auto on = step < lit;
            const auto hue = step >= 11 ? palette::stripeRed : step >= 9 ? palette::amber : palette::ledOn;
            if (on)
            {
                g.setColour(hue.withAlpha(.14f));
                g.fillRoundedRectangle(led.expanded(3.5f), 3.f);
                g.setColour(hue.withAlpha(.3f));
                g.fillRoundedRectangle(led.expanded(1.5f), 2.f);
            }
            g.setColour(on ? hue : Colour(0xff343a39));
            g.fillRoundedRectangle(led, 1.f);
            g.setColour(Colours::white.withAlpha(on ? .45f : .06f));
            g.fillRect(led.withHeight(led.getHeight() * .3f).reduced(1.f, 0));
        }
    }
}

void presetHousing(juce::Graphics& g, Area area)
{
    const auto bounds = area.toFloat();
    raised(g, bounds, 6, Colour(0xff2a2e32), Colour(0xff131619), .12f);
    recess(g, bounds.reduced(40, 4), 4, Colour(0xff0a0d0f), .1f);
}

// ---------------------------------------------------------------- slots

void dock(juce::Graphics& g, Area area)
{
    const auto bounds = area.toFloat();
    raised(g, bounds, 9, Colour(0xff32373b), Colour(0xff15181b), .16f);
    grain(g, rounded(bounds, 9), .55f);
    screw(g, { bounds.getX() + 15, bounds.getY() + 16 }, 4.2f, .6f);
    grille(g, AreaF(bounds.getCentreX() - bounds.getWidth() * .2f, bounds.getY() + 9,
                    bounds.getWidth() * .4f, 17), 4);

    const auto cavity = bounds.reduced(10, 0).withTrimmedTop(31).withTrimmedBottom(5);
    recess(g, cavity, 6, Colour(0xff08090b), .12f);
    for (auto x : { cavity.getX() + 1.5f, cavity.getRight() - 3.5f })
    {
        g.setGradientFill(ColourGradient(Colour(0xff4a5056), 0, cavity.getY(), Colour(0xff111315), 0,
                                         cavity.getBottom(), false));
        g.fillRect(x, cavity.getY() + 6, 2.f, cavity.getHeight() - 12);
    }
}

void connector(juce::Graphics& g, Area area, float opacity)
{
    const auto bounds = area.toFloat();
    const juce::Graphics::ScopedSaveState state(g);
    g.setOpacity(opacity);
    const auto rod = bounds.withSizeKeepingCentre(bounds.getWidth() - 10, bounds.getHeight() * .32f);
    verticalFill(g, rod, Colour(0xffeef0f1), Colour(0xff5d6267));
    g.fillRoundedRectangle(rod, rod.getHeight() * .5f);
    g.setColour(Colours::black.withAlpha(.6f));
    g.drawRoundedRectangle(rod, rod.getHeight() * .5f, .8f);
    for (auto x : { bounds.getX(), bounds.getRight() - 12.f })
    {
        const AreaF cap(x, bounds.getY() + bounds.getHeight() * .18f, 12, bounds.getHeight() * .64f);
        raised(g, cap, 2, Colour(0xffb2b6ba), Colour(0xff474b50), .4f);
    }
}

void port(juce::Graphics& g, Area area, bool pads, float opacity)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.setOpacity(opacity);
    const auto bar = fit(area.toFloat(), 6.f);
    raised(g, bar, bar.getHeight() * .5f, Colour(0xff2b2f33), Colour(0xff121416), .12f);
    if (!pads)
    {
        screw(g, { bar.getX() + bar.getHeight() * .55f, bar.getCentreY() }, bar.getHeight() * .22f);
        screw(g, { bar.getRight() - bar.getHeight() * .55f, bar.getCentreY() }, bar.getHeight() * .22f);
    }
    const auto contacts = bar.reduced(bar.getWidth() * .2f, 0);
    for (int i = 0; i < 4; ++i)
    {
        const auto x = contacts.getX() + contacts.getWidth() * (i + .5f) / 4.f;
        const auto size = bar.getHeight() * (pads ? .34f : .38f);
        const auto contact = pads ? AreaF(size * 2.2f, size).withCentre({ x, bar.getCentreY() })
                                  : AreaF(size, size).withCentre({ x, bar.getCentreY() });
        g.setGradientFill(ColourGradient(Colour(0xfff6d37a), contact.getX(), contact.getY(),
                                         Colour(0xff7d5617), contact.getRight(), contact.getBottom(), false));
        pads ? g.fillRect(contact) : g.fillEllipse(contact);
    }
}

void addFrame(juce::Graphics& g, Area area, float opacity)
{
    const auto bounds = area.toFloat().reduced(1.5f);
    recess(g, bounds, 8, Colour(0xff121517), .1f);
    g.setColour(palette::amber.withAlpha(.35f + .6f * (opacity - .9f) * 10.f));
    g.drawRoundedRectangle(bounds.reduced(2), 6, 2.f);
    const auto centre = bounds.getCentre();
    g.setColour(palette::cream.withAlpha(opacity));
    g.fillRoundedRectangle(AreaF(26, 3.5f).withCentre(centre), 1.5f);
    g.fillRoundedRectangle(AreaF(3.5f, 26).withCentre(centre), 1.5f);
}

// ---------------------------------------------------------------- panels and cartridges

// ---------------------------------------------------------------- effect cards
// Every card is its own little stompbox: a finish, a header treatment and ornaments placed
// around that card's control layout (see cardLayout).
namespace
{
void bevelEdge(juce::Graphics& g, AreaF face, AreaF whole, float radius, float highlight)
{
    g.setGradientFill(ColourGradient(Colours::white.withAlpha(juce::jmin(.7f, highlight * 2.4f)), face.getX(), face.getY(),
                                     Colours::black.withAlpha(.3f), face.getX() + face.getWidth() * .3f, face.getBottom(), false));
    g.drawRoundedRectangle(face.reduced(1.f), juce::jmax(0.f, radius - 1.f), 1.3f);
    g.setColour(Colours::black.withAlpha(.9f));
    g.drawRoundedRectangle(whole.reduced(.5f), radius, 1.f);
}

void brushedBand(juce::Graphics& g, AreaF band, Colour top, Colour bottom, juce::Random& random)
{
    verticalFill(g, band, top, bottom);
    g.fillRect(band);
    for (auto y = band.getY(); y < band.getBottom(); y += 1.f)
    {
        g.setColour((random.nextBool() ? Colours::white : Colours::black).withAlpha(.02f + random.nextFloat() * .06f));
        g.fillRect(band.getX(), y, band.getWidth(), 1.f);
    }
}

// Hammered enamel: overlapping shallow dimples, each lit from the upper left.
void hammertone(juce::Graphics& g, AreaF area, juce::Random& random, int count)
{
    for (int i = 0; i < count; ++i)
    {
        const auto x = area.getX() + random.nextFloat() * area.getWidth();
        const auto y = area.getY() + random.nextFloat() * area.getHeight();
        const auto r = 3.f + random.nextFloat() * 6.f;
        g.setGradientFill(ColourGradient(Colours::black.withAlpha(.11f), x - r, y - r,
                                         Colours::white.withAlpha(.09f), x + r, y + r, false));
        g.fillEllipse(x - r, y - r, r * 2, r * 2);
    }
}

void crossHatch(juce::Graphics& g, AreaF area, float spacing, float alpha)
{
    g.setColour(Colours::black.withAlpha(alpha));
    for (auto d = -area.getHeight(); d < area.getWidth(); d += spacing)
    {
        g.drawLine(area.getX() + d, area.getBottom(), area.getX() + d + area.getHeight(), area.getY(), .6f);
        g.drawLine(area.getX() + d, area.getY(), area.getX() + d + area.getHeight(), area.getBottom(), .6f);
    }
}

void dotGrid(juce::Graphics& g, AreaF area, float spacing)
{
    for (auto y = area.getY(); y < area.getBottom(); y += spacing)
        for (auto x = area.getX(); x < area.getRight(); x += spacing)
        {
            g.setColour(Colours::black.withAlpha(.32f));
            g.fillEllipse(x, y, 1.8f, 1.8f);
            g.setColour(Colours::white.withAlpha(.07f));
            g.fillRect(x + .6f, y + 1.8f, 1.2f, .6f);
        }
}

void chromeRule(juce::Graphics& g, float x0, float x1, float y, float thickness = 3.f)
{
    const AreaF strip(x0, y - thickness * .5f, x1 - x0, thickness);
    ColourGradient metal(Colour(0xfff7f8f9), 0, strip.getY(), Colour(0xff5d6166), 0, strip.getBottom(), false);
    metal.addColour(.45, Colour(0xffb9bdc2));
    g.setGradientFill(metal);
    g.fillRect(strip);
    g.setColour(Colours::black.withAlpha(.5f));
    g.drawLine(x0, strip.getBottom() + .5f, x1, strip.getBottom() + .5f, .9f);
}

void engravedRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.55f));
    g.drawLine(x0, y, x1, y, 1.f);
    g.setColour(Colours::white.withAlpha(.22f));
    g.drawLine(x0, y + 1, x1, y + 1, 1.f);
}

// Metal-flake paint: the base colour with a sparkle of gold and white flakes catching the lamp.
void metalFlake(juce::Graphics& g, AreaF area, Colour base, juce::Random& random, int count)
{
    verticalFill(g, area, base.brighter(.1f), base.darker(.35f));
    g.fillRect(area);
    for (int i = 0; i < count; ++i)
    {
        const Point p { area.getX() + random.nextFloat() * area.getWidth(), area.getY() + random.nextFloat() * area.getHeight() };
        const auto bright = random.nextFloat();
        g.setColour((bright > .82f ? Colours::white : grainGold).withAlpha(.08f + .3f * bright * bright));
        g.fillRect(AreaF(p.x, p.y, .9f + random.nextFloat() * .8f, .9f + random.nextFloat() * .8f));
    }
}

// A gold inlay line with its shadow below.
void goldRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.55f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(grainGold.darker(.4f), x0, y, grainGold.brighter(.25f), (x0 + x1) * .5f, y, false));
    g.drawLine(x0, y, x1, y, 1.6f);
}

// Particles thinning out from left to right along a band, like a cloud of grains drifting off.
void particleTrail(juce::Graphics& g, AreaF band, juce::Random& random)
{
    for (int i = 0; i < 46; ++i)
    {
        const auto u = std::pow(random.nextFloat(), 1.7f);
        const Point p { band.getX() + u * band.getWidth(), band.getY() + random.nextFloat() * band.getHeight() };
        const auto size = (1.f - u) * 1.6f + .6f;
        g.setColour(grainGold.withAlpha(.85f - .6f * u));
        g.fillEllipse(circle(p, size));
    }
}

// Spectrum bars of every height standing on a band, ice blue at the top fading to violet at the foot.
void spectrumBars(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto count = juce::jmax(6, static_cast<int>(band.getWidth() / 5.f));
    const auto slot = band.getWidth() / static_cast<float>(count);
    for (int i = 0; i < count; ++i)
    {
        const auto u = static_cast<float>(i) / static_cast<float>(count - 1);
        const auto height = band.getHeight() * (.25f + .75f * random.nextFloat() * (1.f - .45f * u));
        const AreaF bar(band.getX() + slot * static_cast<float>(i) + 1.f, band.getBottom() - height, slot - 2.f, height);
        g.setGradientFill(ColourGradient(spectralIce.withAlpha(.9f), 0, bar.getY(), spectralViolet.withAlpha(.8f), 0, band.getBottom(), false));
        g.fillRect(bar);
    }
}

// A copper rule, the Convolution card's divider under its header.
void copperRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.55f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(convolutionCopper.darker(.45f), x0, y, convolutionGlow, (x0 + x1) * .5f, y, false));
    g.drawLine(x0, y, x1, y, 1.6f);
}

// An impulse response along a band: one tall spike, then a ragged tail dying away to the right.
void impulseTrace(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto count = juce::jmax(8, static_cast<int>(band.getWidth() / 3.f));
    const auto slot = band.getWidth() / static_cast<float>(count);
    for (int i = 0; i < count; ++i)
    {
        const auto u = static_cast<float>(i) / static_cast<float>(count - 1);
        const auto envelope = i == 0 ? 1.f : std::exp(-3.5f * u) * (.35f + .65f * random.nextFloat());
        const auto height = band.getHeight() * envelope;
        const AreaF line(band.getX() + slot * static_cast<float>(i), band.getBottom() - height, juce::jmax(1.f, slot * .45f), height);
        g.setGradientFill(ColourGradient(convolutionGlow.withAlpha(.9f), 0, line.getY(), convolutionCopper.withAlpha(.7f), 0, band.getBottom(), false));
        g.fillRect(line);
    }
}

// A row of brass strings along a band, longest on the left, like the Resonator card's harp.
void stringRow(juce::Graphics& g, AreaF band, juce::Random&)
{
    const auto count = juce::jmax(6, static_cast<int>(band.getWidth() / 7.f));
    for (int i = 0; i < count; ++i)
    {
        const auto u = static_cast<float>(i) / static_cast<float>(count - 1);
        const auto x = band.getX() + band.getWidth() * u;
        const auto top = band.getY() + band.getHeight() * .6f * u;
        g.setColour(Colours::black.withAlpha(.3f));
        g.drawLine(x + .6f, top + .8f, x + .6f, band.getBottom() + .8f, 1.f);
        g.setColour(resonatorBrass);
        g.drawLine(x, top, x, band.getBottom(), 1.f);
    }
}

// Vocoder bands along a band: bars rising and falling around the centre line.
void vocoderBars(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto count = juce::jmax(6, static_cast<int>(band.getWidth() / 5.f));
    const auto slot = band.getWidth() / static_cast<float>(count);
    for (int i = 0; i < count; ++i)
    {
        const auto height = band.getHeight() * (.3f + .7f * random.nextFloat());
        const AreaF bar(band.getX() + slot * static_cast<float>(i) + 1.f, band.getCentreY() - height * .5f, slot - 2.f, height);
        g.setGradientFill(ColourGradient(vocoderAmber.withAlpha(.95f), 0, bar.getCentreY(), vocoderOrange.withAlpha(.7f), 0, bar.getY(), true));
        g.fillRect(bar);
    }
}

// A staircase of bars climbing along a band, the Pitch card's ornament.
void pitchSteps(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto count = juce::jmax(6, static_cast<int>(band.getWidth() / 7.f));
    const auto slot = band.getWidth() / static_cast<float>(count);
    for (int i = 0; i < count; ++i)
    {
        const auto climb = static_cast<float>(i) / static_cast<float>(count - 1);
        const auto height = band.getHeight() * juce::jlimit(.2f, 1.f, .2f + .8f * climb + .15f * (random.nextFloat() - .5f));
        const AreaF bar(band.getX() + slot * static_cast<float>(i) + 1.f, band.getBottom() - height, slot - 2.f, height);
        g.setGradientFill(ColourGradient(pitchBlush.withAlpha(.95f), 0, bar.getY(), pitchPink.withAlpha(.75f), 0, bar.getBottom(), false));
        g.fillRect(bar);
    }
}

// A pink rule, the Pitch card's divider under its header.
void pinkRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.55f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(pitchPink.darker(.4f), x0, y, pitchBlush, (x0 + x1) * .5f, y, false));
    g.drawLine(x0, y, x1, y, 1.6f);
}

// A row of saw teeth along a band, the Distortion card's ornament.
void sawTeeth(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto count = juce::jmax(6, static_cast<int>(band.getWidth() / 9.f));
    const auto slot = band.getWidth() / static_cast<float>(count);
    for (int i = 0; i < count; ++i)
    {
        const auto height = band.getHeight() * (.65f + .35f * random.nextFloat());
        juce::Path tooth;
        const auto x = band.getX() + slot * static_cast<float>(i);
        tooth.startNewSubPath(x, band.getBottom());
        tooth.lineTo(x + slot * .9f, band.getBottom() - height);
        tooth.lineTo(x + slot, band.getBottom());
        tooth.closeSubPath();
        g.setGradientFill(ColourGradient(destructorFire, 0, band.getBottom() - height, destructorRed.darker(.3f), 0, band.getBottom(), false));
        g.fillPath(tooth);
    }
}

// A red rule, the Distortion card's divider under its header.
void redRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.6f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(destructorRed.darker(.5f), x0, y, destructorFire, (x0 + x1) * .5f, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}

// An amber rule, the Tonewheel card's divider under its header.
void amberRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.6f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(tonewheelAmber.darker(.5f), x0, y, tonewheelIvory, (x0 + x1) * .5f, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}

// A lime rule, the Slurry card's divider under its header.
void limeRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.6f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(slurryMoss, x0, y, slurryLime, (x0 + x1) * .5f, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}

// A row of small faders at different heights, the Tonewheel card's ornament.
void faderRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto count = juce::jmax(6, static_cast<int>(band.getWidth() / 14.f));
    const auto slot = band.getWidth() / static_cast<float>(count);
    for (int i = 0; i < count; ++i)
    {
        const auto x = band.getX() + slot * (static_cast<float>(i) + .5f);
        g.setColour(Colours::black.withAlpha(.55f));
        g.fillRect(AreaF(x - .8f, band.getY(), 1.6f, band.getHeight()));
        const auto y = band.getY() + band.getHeight() * (.15f + .7f * random.nextFloat());
        g.setGradientFill(ColourGradient(tonewheelIvory, x - 3.f, y, tonewheelAmber.darker(.4f), x + 3.f, y + 3.f, false));
        g.fillRoundedRectangle(AreaF(x - 3.f, y - 1.6f, 6.f, 3.2f), 1.f);
    }
}

// A row of drips hanging from a rule, the Slurry card's ornament.
void dripRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto count = juce::jmax(6, static_cast<int>(band.getWidth() / 11.f));
    const auto slot = band.getWidth() / static_cast<float>(count);
    for (int i = 0; i < count; ++i)
    {
        const auto length = band.getHeight() * (.35f + .65f * random.nextFloat());
        const auto x = band.getX() + slot * (static_cast<float>(i) + .5f);
        juce::Path drip;
        drip.startNewSubPath(x - 2.f, band.getY());
        drip.lineTo(x + 2.f, band.getY());
        drip.lineTo(x + 1.f, band.getY() + length - 2.f);
        drip.addEllipse(x - 2.f, band.getY() + length - 4.f, 4.f, 4.f);
        g.setGradientFill(ColourGradient(slurryLime, 0, band.getY(), slurryMoss.darker(.3f), 0, band.getBottom(), false));
        g.fillPath(drip);
    }
}

// A cyan rule, the Clutch card's divider under its header.
void cyanRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.6f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(clutchOxblood.brighter(.2f), x0, y, clutchCyan, (x0 + x1) * .5f, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}

// A row of jaws closing on a centre line, the Clutch card's ornament: the harder a pair bites, the further it has
// travelled. Each pair closes by a different amount, so the row reads as a compressor working, not as a pattern.
void gripRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto count = juce::jmax(6, static_cast<int>(band.getWidth() / 13.f));
    const auto slot = band.getWidth() / static_cast<float>(count);
    const auto middle = band.getCentreY();
    g.setColour(clutchOxblood.darker(.6f));
    g.fillRect(AreaF(band.getX(), middle - .5f, band.getWidth(), 1.f));
    for (int i = 0; i < count; ++i)
    {
        const auto x = band.getX() + slot * (static_cast<float>(i) + .5f);
        const auto bite = .25f + .7f * random.nextFloat();
        const auto reach = band.getHeight() * .5f * bite;
        for (const auto side : { -1.f, 1.f })
        {
            juce::Path jaw;
            jaw.startNewSubPath(x - 3.6f, middle + side * band.getHeight() * .5f);
            jaw.lineTo(x + 3.6f, middle + side * band.getHeight() * .5f);
            jaw.lineTo(x + 1.2f, middle + side * (band.getHeight() * .5f - reach));
            jaw.lineTo(x - 1.2f, middle + side * (band.getHeight() * .5f - reach));
            jaw.closeSubPath();
            g.setGradientFill(ColourGradient(bite > .7f ? clutchCyan : clutchSodium, 0, middle,
                                             clutchOxblood.darker(.4f), 0, middle + side * band.getHeight() * .5f, false));
            g.fillPath(jaw);
        }
    }
}

// An acid rule, the Paradox card's divider under its header.
void paradoxRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.5f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(paradoxInk, x0, y, paradoxAcid, x1, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}

// The Paradox card's ornament: the exchange itself, read left to right. Impulses at the left -- a bar's worth of
// hits -- close up and fill out until by the right they are the cycles of a waveform. `random` moves the hits,
// so no two cards in a rack show the same bar.
void paradoxRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto count = juce::jmax(14, static_cast<int>(band.getWidth() / 7.f));
    const auto slot = band.getWidth() / static_cast<float>(count);
    juce::Path wave;
    for (int i = 0; i < count; ++i)
    {
        const auto along = static_cast<float>(i) / static_cast<float>(count - 1);
        const auto x = band.getX() + slot * (static_cast<float>(i) + .5f);
        // The left half is a rhythm: tall thin strikes with gaps between them.
        if (along < .55f)
        {
            const auto hit = random.nextFloat() < .42f;
            const auto height = band.getHeight() * (hit ? .9f : .18f);
            g.setColour(paradoxInk.withAlpha(hit ? .8f : .35f));
            g.fillRect(AreaF(x - .9f, band.getBottom() - height, 1.8f, height));
        }
        // The right half is that same rhythm read as one cycle, over and over.
        const auto turns = 1.5f + along * 6.f;
        const auto y = band.getCentreY() - std::sin(along * turns * 6.2831853f) * band.getHeight() * .38f
                                              * juce::jmax(0.f, (along - .35f) / .65f);
        if (along < .35f)
            wave.startNewSubPath(x, band.getCentreY());
        else
            wave.lineTo(x, y);
    }
    g.setColour(paradoxInk.withAlpha(.75f));
    g.strokePath(wave, juce::PathStrokeType(1.4f));
}

// A plum rule that warms to a glow, the Moodring card's divider under its header.
void moodRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.5f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(moodPlum, x0, y, moodGlow, x1, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}

// The Moodring card's ornament: the twelve pitch classes as a row of pegs, with the three the card moves stepped
// down out of line and lit. Every other peg stays exactly where it is, which is the card's whole argument.
void moodRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    constexpr std::array moved { false, false, false, false, true, false, false, false, false, true, false, true };
    const auto repeats = juce::jmax(1, static_cast<int>(band.getWidth() / 72.f));
    const auto slot = band.getWidth() / static_cast<float>(repeats * 12);
    for (int i = 0; i < repeats * 12; ++i)
    {
        const auto cls = static_cast<size_t>(i % 12);
        const auto step = moved[cls] ? band.getHeight() * .34f : 0.f;
        const auto jitter = (random.nextFloat() * 2.f - 1.f) * .4f;
        const auto peg = AreaF(band.getX() + slot * static_cast<float>(i) + jitter,
                               band.getY() + 1.f + step, juce::jmax(1.4f, slot * .42f),
                               band.getHeight() - 2.f - step);
        g.setColour(moved[cls] ? moodGlow.withAlpha(.9f) : moodPlum.withAlpha(.6f));
        g.fillRect(peg);
    }
}

// A brass rule that darkens as the debt deepens, TIME DEBT's divider under its header.
void debtRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.55f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(debtBrass, x0, y, debtInk, x1, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}

// TIME DEBT's ornament: a row of columns that lean back while the time is being borrowed and crowd together
// while it is repaid, with the last few upright -- the settling tail the card always reserves before it lands.
void debtRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto count = juce::jmax(14, static_cast<int>(band.getWidth() / 8.f));
    const auto slot = band.getWidth() / static_cast<float>(count);
    for (int i = 0; i < count; ++i)
    {
        const auto t = static_cast<float>(i) / static_cast<float>(count - 1);
        // Borrowed up to .55, repaid to .85, then level: the shape of every plan the card solves.
        const auto owed = t < .55f ? t / .55f : t < .85f ? 1.f - (t - .55f) / .3f : 0.f;
        const auto jitter = (random.nextFloat() * 2.f - 1.f) * .5f;
        const auto height = band.getHeight() * (.3f + .7f * owed);
        const auto column = AreaF(band.getX() + slot * static_cast<float>(i) + jitter,
                                  band.getBottom() - height, juce::jmax(1.2f, slot * .5f), height);
        g.setColour(debtBrass.withAlpha(.25f + .6f * owed));
        g.fillRect(column);
    }
    // The boundary it lands on, always exactly where it started.
    g.setColour(debtBrass.withAlpha(.8f));
    g.fillRect(AreaF(band.getRight() - 1.4f, band.getY(), 1.4f, band.getHeight()));
}

// A spark rule over deep teal, RICOCHET's divider under its header.
void memoryRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.45f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(memoryInk, x0, y, memoryLilac, x1, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}
// The card's whole idea in one band: a row of events where a few have been displaced, one is missing, and the
// place each displaced one came from is left as a faint ghost. Nothing here is random noise -- the ghost is
// what makes the picture about a remembered phrase rather than a shuffled one.
void memoryRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto line = band.getCentreY();
    g.setColour(memoryInk.withAlpha(.8f));
    g.drawLine(band.getX(), line, band.getRight(), line, 1.f);
    const auto count = juce::jmax(6, static_cast<int>(band.getWidth() / 24.f));
    for (int i = 0; i < count; ++i)
    {
        const auto was = band.getX() + band.getWidth() * (static_cast<float>(i) + .5f) / static_cast<float>(count);
        const auto roll = random.nextFloat();
        if (roll < .14f)
        {
            // Forgotten: only the place it used to be.
            g.setColour(memoryInk.withAlpha(.35f));
            g.drawLine(was, line - band.getHeight() * .22f, was, line + band.getHeight() * .22f, 1.f);
            continue;
        }
        const auto moved = roll < .45f;
        const auto now = was + (moved ? (random.nextFloat() * 2.f - 1.f) * band.getWidth() / static_cast<float>(count) * .45f : 0.f);
        if (moved)
        {
            g.setColour(memoryLilac.withAlpha(.22f));
            g.fillRect(AreaF(was - 1.f, line - band.getHeight() * .3f, 2.f, band.getHeight() * .6f));
        }
        const auto height = band.getHeight() * (moved ? .62f : .44f);
        g.setColour(moved ? memoryLilac.withAlpha(.95f) : memoryLilac.withAlpha(.6f));
        g.fillRect(AreaF(now - 1.3f, line - height * .5f, 2.6f, height));
    }
}
// FERAL's rule and row. The rule runs from its rust to its ember, like the others; the row is the network it
// is really made of -- three nodes repeated along the band, the coupling between them drawn as the lines that
// carry it, and one line let go where the pressure broke it.
void feralRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.45f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(feralRust, x0, y, feralEmber, x1, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}

void feralRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto line = band.getCentreY();
    const auto count = juce::jmax(3, static_cast<int>(band.getWidth() / 30.f));
    for (int i = 0; i < count; ++i)
    {
        const auto u = static_cast<float>(i) / static_cast<float>(juce::jmax(1, count - 1));
        const auto x = band.getX() + band.getWidth() * (static_cast<float>(i) + .5f) / static_cast<float>(count);
        const auto rise = band.getHeight() * (.22f + .3f * u);
        const auto spread = 5.5f;
        // Three nodes: two on the line and one lifted above them, further the louder the card is pushed.
        const std::array<juce::Point<float>, 3> at { juce::Point<float> { x - spread, line + rise * .4f },
                                                     juce::Point<float> { x, line - rise },
                                                     juce::Point<float> { x + spread, line + rise * .4f } };
        // The last group has let an edge go, which is the fracture.
        const auto broken = i == count - 1;
        g.setColour(feralEmber.withAlpha(.3f + .3f * u));
        g.drawLine({ at[0], at[1] }, 1.f);
        if (! broken)
            g.drawLine({ at[1], at[2] }, 1.f);
        g.setColour(feralEmber.withAlpha(broken ? .2f : .45f));
        g.drawLine({ at[0], at[2] }, broken ? .7f : 1.f);
        for (const auto& node : at)
        {
            const auto size = 1.6f + 1.3f * u + random.nextFloat() * .4f;
            g.setColour(feralEmber.withAlpha(.55f + .4f * u));
            g.fillEllipse(node.x - size, node.y - size, size * 2.f, size * 2.f);
        }
    }
}

// ALLOY's rule and row. The row is the graph: four regions as bars along the band, with an arc over every pair
// that is connected and a bright point where a pair is producing something. A bar on its own stays dim: one
// region alone makes no interaction, which is the card's whole premise.
void alloyRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.45f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(alloyNavy, x0, y, alloySteel, x1, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}

void alloyRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto base = band.getBottom() - 1.f;
    g.setColour(alloySteel.withAlpha(.5f));
    g.drawLine(band.getX(), base, band.getRight(), base, 1.f);
    const auto groups = juce::jmax(2, static_cast<int>(band.getWidth() / 46.f));
    const auto width = band.getWidth() / static_cast<float>(groups);
    for (int group = 0; group < groups; ++group)
    {
        const auto left = band.getX() + width * static_cast<float>(group);
        std::array<float, 4> centre {};
        std::array<float, 4> top {};
        for (int b = 0; b < 4; ++b)
        {
            const auto x = left + width * (.16f + .22f * static_cast<float>(b));
            const auto held = .3f + .6f * random.nextFloat();
            centre[static_cast<size_t>(b)] = x;
            top[static_cast<size_t>(b)] = base - band.getHeight() * .55f * held;
            g.setColour(alloySteel.withAlpha(.3f + .4f * held));
            g.fillRect(AreaF(x - 1.2f, top[static_cast<size_t>(b)], 2.4f, base - top[static_cast<size_t>(b)]));
        }
        // Two pairs, drawn as arcs over the bars they join, with the product sitting on top of each.
        for (const auto pair : { std::pair { 0, 1 }, std::pair { 1, 3 } })
        {
            const auto from = centre[static_cast<size_t>(pair.first)];
            const auto to = centre[static_cast<size_t>(pair.second)];
            const auto peak = juce::jmin(top[static_cast<size_t>(pair.first)],
                                         top[static_cast<size_t>(pair.second)]) - band.getHeight() * .22f;
            Path arc;
            arc.startNewSubPath(from, top[static_cast<size_t>(pair.first)]);
            arc.quadraticTo((from + to) * .5f, peak, to, top[static_cast<size_t>(pair.second)]);
            g.setColour(alloySteel.withAlpha(.45f));
            g.strokePath(arc, juce::PathStrokeType(1.f));
            g.setColour(Colour(0xffe8f6ff).withAlpha(.85f));
            g.fillEllipse((from + to) * .5f - 1.3f, peak + band.getHeight() * .05f - 1.3f, 2.6f, 2.6f);
        }
    }
}

// Sway's rule: brightest in the middle and falling away to both edges, rather than running one way like the
// rest of them. The card is about a centre and a distance either side of it, and the rule says so.
void swayRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.45f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    ColourGradient spread(swayEdge, x0, y, swayEdge, x1, y, false);
    spread.addColour(.5, swayCentre);
    g.setGradientFill(spread);
    g.drawLine(x0, y, x1, y, 1.8f);
}

// The field seen from above: a centre post, and pairs of marks stepping out from it to either side, taller the
// further out they go. The pairs are mirrored exactly, because what the card does to one side it does to the
// other; only the post moves when Pan does.
void swayField(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto base = band.getBottom() - 1.f;
    const auto centre = band.getCentreX();
    g.setColour(swayEdge.withAlpha(.45f));
    g.drawLine(band.getX(), base, band.getRight(), base, 1.f);
    g.setColour(swayCentre.withAlpha(.8f));
    g.fillRect(AreaF(centre - .9f, base - band.getHeight() * .9f, 1.8f, band.getHeight() * .9f));
    const auto steps = juce::jmax(2, static_cast<int>(band.getWidth() / 24.f));
    for (int step = 1; step <= steps; ++step)
    {
        const auto out = static_cast<float>(step) / static_cast<float>(steps);
        const auto reach = out * band.getWidth() * .48f;
        const auto height = band.getHeight() * (.25f + .45f * out) * (.8f + .4f * random.nextFloat());
        g.setColour(swayCentre.interpolatedWith(swayEdge, out).withAlpha(.3f + .45f * (1.f - out)));
        for (const auto side : { -1.f, 1.f })
            g.fillRect(AreaF(centre + side * reach - .8f, base - height, 1.6f, height));
    }
}

// Azimuth's rule: brass running out from a lit centre to both edges, which is the axis its whole face is
// built on.
void azimuthRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.45f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    ColourGradient axis(azimuthBrass, x0, y, azimuthBrass, x1, y, false);
    axis.addColour(.5, azimuthFace);
    g.setGradientFill(axis);
    g.drawLine(x0, y, x1, y, 1.8f);
}

// The correlation scale an imager is read on: -1 at the left, +1 at the right, zero in the middle, and a needle
// sitting off centre because a needle at rest says nothing about what the card is for.
void azimuthRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto base = band.getBottom() - 1.f;
    g.setColour(azimuthBrass.withAlpha(.5f));
    g.drawLine(band.getX(), base, band.getRight(), base, 1.f);
    const auto ticks = juce::jmax(4, static_cast<int>(band.getWidth() / 15.f));
    for (int tick = 0; tick <= ticks; ++tick)
    {
        const auto out = static_cast<float>(tick) / static_cast<float>(ticks);
        const auto x = band.getX() + out * band.getWidth();
        const auto major = tick == 0 || tick == ticks || tick * 2 == ticks;
        g.setColour(azimuthBrass.withAlpha(major ? .85f : .4f));
        g.fillRect(AreaF(x - .7f, base - band.getHeight() * (major ? .75f : .4f), 1.4f,
                         band.getHeight() * (major ? .75f : .4f)));
    }
    const auto needle = band.getX() + band.getWidth() * (.5f + .22f * (.4f + .6f * random.nextFloat()));
    g.setColour(azimuthFace.withAlpha(.9f));
    g.fillRect(AreaF(needle - 1.1f, base - band.getHeight(), 2.2f, band.getHeight()));
    g.fillEllipse(needle - 2.1f, base - band.getHeight() - 2.1f, 4.2f, 4.2f);
}

// Whiplash's rule runs dark on the left and hot on the right, because that is the direction the card moves in.
void whipRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.45f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(whipEmber, x0, y, whipFlare, x1, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}

// The bar the card works over, with the head sitting back in it and the ground it has to make up ahead. Read
// left to right: where it was dropped, what it has to cross, and the downbeat it is aiming at.
void whipRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto base = band.getBottom() - 1.f;
    g.setColour(whipEmber.withAlpha(.5f));
    g.drawLine(band.getX(), base, band.getRight(), base, 1.f);
    const auto beats = 8;
    for (int beat = 0; beat <= beats; ++beat)
    {
        const auto x = band.getX() + band.getWidth() * static_cast<float>(beat) / static_cast<float>(beats);
        const auto major = beat % 4 == 0;
        g.setColour(whipEmber.withAlpha(major ? .85f : .35f));
        g.fillRect(AreaF(x - .7f, base - band.getHeight() * (major ? .8f : .35f), 1.4f,
                         band.getHeight() * (major ? .8f : .35f)));
    }
    // The head, somewhere back in the bar, and the stretch it still has to cover lit up in front of it.
    const auto head = band.getX() + band.getWidth() * (.18f + .3f * random.nextFloat());
    g.setGradientFill(ColourGradient(whipFlare.withAlpha(.55f), head, base, whipFlare.withAlpha(0.f),
                                     band.getRight(), base, false));
    g.fillRect(AreaF(head, base - band.getHeight() * .45f, band.getRight() - head, band.getHeight() * .45f));
    g.setColour(whipFlare);
    g.fillRect(AreaF(head - 1.1f, base - band.getHeight(), 2.2f, band.getHeight()));
    g.fillEllipse(head - 2.1f, base - band.getHeight() - 2.1f, 4.2f, 4.2f);
}

void moltRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.45f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(moltShell, x0, y, moltAmber, x1, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}
// Successive moults: the same form repeated across the band, each one further from the first, the discarded
// husk of each left behind it as an outline. The last one is broken open, which is where the card ends up.
void moltRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto line = band.getCentreY();
    g.setColour(moltShell.withAlpha(.8f));
    g.drawLine(band.getX(), line, band.getRight(), line, 1.f);
    const auto count = juce::jmax(4, static_cast<int>(band.getWidth() / 34.f));
    for (int i = 0; i < count; ++i)
    {
        const auto u = static_cast<float>(i) / static_cast<float>(juce::jmax(1, count - 1));
        const auto x = band.getX() + band.getWidth() * (static_cast<float>(i) + .5f) / static_cast<float>(count);
        const auto height = band.getHeight() * (.3f + .5f * u);
        const auto width = 3.4f - 1.6f * u;
        const auto last = i == count - 1;
        // The husk, a little behind and a little smaller.
        g.setColour(moltShell.withAlpha(.5f));
        g.drawRoundedRectangle(AreaF(x - 5.f - width * .5f, line - height * .4f, width, height * .8f), width * .4f, 1.f);
        g.setColour(moltAmber.withAlpha(last ? .95f : .45f + .35f * u));
        if (last)
        {
            // Broken open: two halves with the gap between them.
            g.fillRect(AreaF(x - width * .5f, line - height * .5f, width, height * .36f));
            g.fillRect(AreaF(x - width * .5f, line + height * .14f, width, height * .36f));
            g.setColour(moltAmber.withAlpha(.3f));
            g.fillEllipse(x - width, line - width, width * 2.f, width * 2.f);
            continue;
        }
        g.fillRoundedRectangle(AreaF(x - width * .5f, line - height * .5f, width, height), width * .4f);
        juce::ignoreUnused(random);
    }
}
void ricochetRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.45f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(ricochetDeep, x0, y, ricochetSpark, x1, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}

// RICOCHET's ornament: particles on a line with the few that have just met lit and thrown off it. `random`
// places them, so no two cards in a rack show the same collision.
void ricochetRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto line = band.getCentreY();
    g.setColour(ricochetDeep.withAlpha(.8f));
    g.drawLine(band.getX(), line, band.getRight(), line, 1.f);
    const auto count = juce::jmax(6, static_cast<int>(band.getWidth() / 26.f));
    for (int i = 0; i < count; ++i)
    {
        const auto hit = random.nextFloat() < .3f;
        const auto x = band.getX() + band.getWidth() * (static_cast<float>(i) + .5f) / static_cast<float>(count)
                     + (random.nextFloat() * 2.f - 1.f) * 3.f;
        const auto lift = hit ? (random.nextBool() ? -1.f : 1.f) * band.getHeight() * .32f : 0.f;
        const auto radius = hit ? 2.6f : 1.7f;
        g.setColour(hit ? ricochetSpark.withAlpha(.95f) : ricochetDeep.withAlpha(.55f));
        g.fillEllipse(x - radius, line + lift - radius, radius * 2, radius * 2);
        if (hit)
        {
            g.setColour(ricochetSpark.withAlpha(.35f));
            g.drawLine(x, line, x, line + lift, 1.f);
        }
    }
}

// A deep sea rule, the Riptide card's divider under its header.
void tideRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::white.withAlpha(.3f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(riptideDeep, x0, y, riptideSurf, x1, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}

// A row of slid stripes, the Riptide card's ornament: the bands drifted apart, a few of them running the other
// way. `random` sets how far each one has gone, so no two cards in a rack read the same.
void tideRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto count = juce::jmax(10, static_cast<int>(band.getWidth() / 9.f));
    const auto slot = band.getWidth() / static_cast<float>(count);
    for (int i = 0; i < count; ++i)
    {
        const auto drift = (random.nextFloat() * 2.f - 1.f) * slot * .9f;
        const auto backwards = drift < -slot * .4f;
        const auto bar = AreaF(band.getX() + slot * static_cast<float>(i) + drift, band.getY() + 1.f,
                               juce::jmax(1.6f, slot * .5f), band.getHeight() - 2.f);
        g.setColour((backwards ? riptideSurf : riptideDeep).withAlpha(backwards ? .85f : .6f));
        g.fillRect(bar);
    }
}

// A coral rule, the Sonic Cell card's divider under its header.
void cellRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.6f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(cellBone, x0, y, cellCoral, x1, y, false));
    g.drawLine(x0, y, x1, y, 1.8f);
}

// A row of cells of different heights with one of them lit, the Sonic Cell card's ornament: the memory it keeps,
// and which of it the card is drawing on. `random` moves the lit one, so no two cards in a rack read the same.
void cellRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    const auto count = juce::jmax(7, static_cast<int>(band.getWidth() / 12.f));
    const auto slot = band.getWidth() / static_cast<float>(count);
    const auto lit = random.nextInt(count);
    for (int i = 0; i < count; ++i)
    {
        const auto height = band.getHeight() * (.35f + .65f * random.nextFloat());
        const auto cell = AreaF(band.getX() + slot * static_cast<float>(i) + 1.f, band.getBottom() - height,
                                juce::jmax(2.f, slot - 3.f), height);
        g.setColour(Colours::black.withAlpha(.4f));
        g.fillRect(cell.translated(.6f, .6f));
        g.setGradientFill(ColourGradient(i == lit ? cellCoral : cellBone.withAlpha(.5f), 0, cell.getY(),
                                         cellScarlet.darker(.5f), 0, cell.getBottom(), false));
        g.fillRect(cell);
    }
}

// A rule that runs the whole hue wheel, the Pigment card's divider under its header: the only divider in the rack
// that is not one colour, and read left to right it is the order the card maps hue onto the audio band.
void spectrumRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.6f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    ColourGradient wheel(spectrumColour(0), x0, y, spectrumColour(1), x1, y, false);
    for (int k = 1; k < 11; ++k)
        wheel.addColour(static_cast<double>(k) / 11.0, spectrumColour(static_cast<float>(k) / 11.f));
    g.setGradientFill(wheel);
    g.drawLine(x0, y, x1, y, 1.8f);
}

// A row of paint chips, the Pigment card's ornament: twelve swatches in hue order, each a different height, as if
// torn from a colour card. `random` varies the heights, so no two cards in a rack show the same strip.
void chipRow(juce::Graphics& g, AreaF band, juce::Random& random)
{
    constexpr int count = 12;
    const auto slot = band.getWidth() / static_cast<float>(count);
    for (int i = 0; i < count; ++i)
    {
        const auto u = static_cast<float>(i) / static_cast<float>(count - 1);
        const auto height = band.getHeight() * (.4f + .6f * random.nextFloat());
        const auto chip = AreaF(band.getX() + slot * static_cast<float>(i) + 1.f, band.getBottom() - height,
                                juce::jmax(2.f, slot - 2.f), height);
        g.setColour(Colours::black.withAlpha(.45f));
        g.fillRect(chip.translated(.6f, .6f));
        g.setGradientFill(ColourGradient(spectrumColour(u), 0, chip.getY(), spectrumColour(u, .45f), 0, chip.getBottom(), false));
        g.fillRect(chip);
    }
}

// An orange rule, the Vocoder card's divider under its header.
void orangeRule(juce::Graphics& g, float x0, float x1, float y)
{
    g.setColour(Colours::black.withAlpha(.55f));
    g.drawLine(x0, y + 1.2f, x1, y + 1.2f, 1.f);
    g.setGradientFill(ColourGradient(vocoderOrange.darker(.4f), x0, y, vocoderAmber, (x0 + x1) * .5f, y, false));
    g.drawLine(x0, y, x1, y, 1.6f);
}

void rivet(juce::Graphics& g, Point centre, float radius)
{
    g.setColour(Colours::black.withAlpha(.45f));
    g.fillEllipse(circle(centre.translated(.5f, .9f), radius + .4f));
    g.setGradientFill(ColourGradient(Colour(0xffd9dcdf), centre.x - radius * .5f, centre.y - radius * .6f,
                                     Colour(0xff4a4e52), centre.x + radius * .6f, centre.y + radius, true));
    g.fillEllipse(circle(centre, radius));
    g.setColour(Colours::black.withAlpha(.6f));
    g.drawEllipse(circle(centre, radius), .6f);
}

// A cassette spool seen through a smoked window, its hub turned by `turn` radians.
void spool(juce::Graphics& g, Point centre, float radius, float turn = 0)
{
    g.setGradientFill(ColourGradient(Colour(0xff6b4b36), centre.x, centre.y, Colour(0xff24180f), centre.x + radius, centre.y, true));
    g.fillEllipse(circle(centre, radius));
    g.setColour(Colours::white.withAlpha(.14f));
    g.drawEllipse(circle(centre, radius), .8f);
    g.setColour(Colour(0xffe9e4da));
    g.fillEllipse(circle(centre, radius * .46f));
    g.setColour(Colour(0xff2a2522));
    for (int k = 0; k < 6; ++k)
        g.fillEllipse(circle(polar(centre, radius * .33f, turn + k * MathConstants<float>::pi / 3.f), radius * .07f));
    g.fillEllipse(circle(centre, radius * .16f));
    // The drive teeth inside the hub show which way it turns.
    g.setColour(Colour(0xffe9e4da));
    for (int k = 0; k < 3; ++k)
    {
        const auto a = turn + k * MathConstants<float>::twoPi / 3.f;
        g.drawLine(juce::Line<float>(polar(centre, radius * .05f, a), polar(centre, radius * .15f, a)), radius * .06f);
    }
}
}

AreaF tapeWindowBounds(Area card)
{
    const auto whole = card.toFloat().reduced(.5f);
    const auto sx = whole.getWidth() / 240.f, sy = whole.getHeight() / 242.f;
    return { whole.getX() + 89 * sx, whole.getY() + 152 * sy, 62 * sx, 66 * sy };
}

void tapeWindow(juce::Graphics& g, Area card, float leftTurn, float rightTurn)
{
    const auto window = tapeWindowBounds(card);
    const auto s = window.getWidth() / 62.f;
    recess(g, window, 6, Colour(0xff17130f), .3f);
    const Point left { window.getX() + 16 * s, window.getY() + 24 * window.getHeight() / 66.f };
    const Point right { window.getX() + 46 * s, left.y };
    const auto reelRadius = 12.f * s;
    spool(g, left, reelRadius, leftTurn);
    spool(g, right, reelRadius, rightTurn);
    g.setColour(Colour(0xff3b2a1f));
    g.drawLine(left.x, left.y + reelRadius, right.x, right.y + reelRadius, 1.6f);
    g.setColour(palette::cream.withAlpha(.75f));
    g.setFont(readoutFont(8.5f));
    g.drawText("C-60", AreaF(window.getX(), window.getBottom() - 15, window.getWidth(), 12).toNearestInt(),
               juce::Justification::centred);
    Path glint;
    glint.startNewSubPath(window.getX() + window.getWidth() * .55f, window.getY());
    glint.lineTo(window.getX() + window.getWidth() * .8f, window.getY());
    glint.lineTo(window.getX() + window.getWidth() * .35f, window.getBottom());
    glint.lineTo(window.getX() + window.getWidth() * .1f, window.getBottom());
    glint.closeSubPath();
    g.setColour(Colours::white.withAlpha(.07f));
    g.fillPath(glint);
}

void face(juce::Graphics& g, Area area, size_t effect, float dividerPosition)
{
    // One per effect, so it has to grow with faceColours: a short array here is read past its end, and the
    // radius that comes back rounds the plate into an ellipse.
    static constexpr std::array<float, faceColours.size()> corners { 8.f, 14.f, 12.f, 5.f, 24.f, 10.f, 6.f, 16.f,
                                                                     11.f, 7.f, 13.f, 9.f, 15.f, 10.f, 12.f, 9.f,
                                                                     6.f, 11.f, 9.f, 10.f, 7.f, 13.f, 15.f,
                                                                     11.f, 14.f, 10.f, 12.f, 9.f, 13.f,
                                                                     7.f, 16.f, 12.f, 9.f, 10.f };
    // This list was four entries short of its own size, so Paradox, Moodring, TIME DEBT and RICOCHET read a
    // zero out of the tail and drew square plates while every other card's were rounded. It is the same defect
    // the list in cartridge() carries a static_assert against; this one now has its own.
    static_assert(corners.back() > 0.f, "every effect needs a plate radius; the last entry is still unset");
    const auto e = safeEffect(effect);
    const auto whole = area.toFloat().reduced(.5f);
    const auto sx = whole.getWidth() / 240.f, sy = whole.getHeight() / 242.f;
    const auto X = [&](float x) { return whole.getX() + x * sx; };
    const auto Y = [&](float y) { return whole.getY() + stretchedY(e, y) * sy; };
    const auto radius = corners[e];
    const Colour colour(faceColours[e]);
    raised(g, whole, radius, colour.brighter(.12f), colour.darker(.22f), .25f);

    const auto face = whole.withTrimmedBottom(wall(whole));
    const auto shape = rounded(face, radius);
    // Without a selector the header shrinks to a thin trim in the card's header finish.
    const auto split = hasHeader(e) ? whole.getY() + whole.getHeight() * dividerPosition : whole.getY() + 11.f * sy;
    const auto header = face.withBottom(split);
    const auto body = face.withTop(split);
    juce::Random random(static_cast<juce::int64>(0x5eed00 + e));

    {
        const juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(shape);
        switch (e)
        {
            case 0: // Tape: studio deck in cream enamel with a brushed header and a cassette window.
            {
                brushedBand(g, header, Colour(0xffeef0f2), Colour(0xffa3a7ac), random);
                engravedRule(g, face.getX(), face.getRight(), split);
                g.setColour(Colour(0xff3a2f25).withAlpha(.4f));
                g.drawRoundedRectangle(AreaF(X(4), split + 4, face.getWidth() - 8 * sx, face.getBottom() - split - 8), 5, 1);
                tapeWindow(g, area, 0, 0);
                break;
            }
            case 1: // Tremolo: red hammertone with a black header and engraved waves.
            {
                hammertone(g, body, random, 170);
                verticalFill(g, header, Colour(0xff2c2c2e), Colour(0xff111112));
                g.fillRect(header);
                chromeRule(g, face.getX(), face.getRight(), split);
                for (const auto& [from, to] : { std::pair { 12.f, 76.f }, std::pair { 164.f, 228.f } })
                {
                    Path wave;
                    for (auto x = from; x <= to; x += 1.f)
                    {
                        const Point p { X(x), Y(204) + 7.f * sy * std::sin((x - from) / (to - from) * twoPi * 2.f) };
                        x == from ? wave.startNewSubPath(p) : wave.lineTo(p);
                    }
                    g.setColour(Colours::black.withAlpha(.35f));
                    g.strokePath(wave, juce::PathStrokeType(1.6f), juce::AffineTransform::translation(0, 1));
                    g.setColour(palette::cream.withAlpha(.55f));
                    g.strokePath(wave, juce::PathStrokeType(1.4f));
                }
                for (auto p : { Point(X(12), Y(52)), Point(X(228), Y(52)), Point(X(12), Y(229)), Point(X(228), Y(229)) })
                    screw(g, p, 3.f, p.x * .07f);
                break;
            }
            case 2: // Saturation: valve amp with grille-cloth weave, black glass and gold piping.
            {
                crossHatch(g, body, 4.f, .06f);
                verticalFill(g, header, Colour(0xff241a11), Colour(0xff0a0705));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.09f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                const Colour gold(0xffd6a35c);
                g.setColour(gold);
                g.drawLine(face.getX(), split, face.getRight(), split, 1.8f);
                g.setColour(gold.withAlpha(.6f));
                g.drawLine(X(132), split + 10, X(132), face.getBottom() - 10, 1.1f);
                g.drawLine(face.getX() + 10, face.getBottom() - 5, face.getRight() - 10, face.getBottom() - 5, 1.2f);
                break;
            }
            case 3: // Resampler: perforated lab box with bit lamps beside the rate knob.
            {
                dotGrid(g, body.reduced(6 * sx, 5 * sy), 6.f * sx);
                verticalFill(g, header, Colour(0xff222a30), Colour(0xff12161a));
                g.fillRect(header);
                engravedRule(g, face.getX(), face.getRight(), split);
                static constexpr std::array<juce::uint8, 4> bits { 0b10110100, 0b01101001, 0b11010010, 0b00111010 };
                for (int column = 0; column < 4; ++column)
                {
                    const auto x = X(column < 2 ? 22.f + column * 14.f : 192.f + (column - 2) * 14.f);
                    for (int row = 0; row < 8; ++row)
                    {
                        const auto lit = (bits[static_cast<size_t>(column)] >> row & 1) != 0;
                        const auto cell = AreaF(5 * sx, 5 * sx).withCentre({ x, Y(146.f + row * 11.f) });
                        if (lit)
                        {
                            g.setColour(Colour(0xff7dff9c).withAlpha(.22f));
                            g.fillRoundedRectangle(cell.expanded(2.5f), 2);
                        }
                        g.setColour(lit ? Colour(0xff8dffaa) : Colour(0xff1d2a24));
                        g.fillRoundedRectangle(cell, 1);
                        g.setColour(Colours::black.withAlpha(.6f));
                        g.drawRoundedRectangle(cell, 1, .6f);
                    }
                }
                break;
            }
            case 4: // Chorus: glossy 70s orange, black capsule header, rings and racing stripes.
            {
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.24f), 0, face.getY(),
                                                 Colours::transparentWhite, 0, face.getY() + face.getHeight() * .5f, false));
                g.fillRect(face);
                const auto capsule = header.reduced(5 * sx, 0).withTrimmedTop(6).withTrimmedBottom(3);
                g.setColour(Colour(0xff17130f));
                g.fillRoundedRectangle(capsule, capsule.getHeight() * .5f);
                g.setColour(Colours::white.withAlpha(.12f));
                g.drawRoundedRectangle(capsule.reduced(.5f), capsule.getHeight() * .5f, .8f);
                const Point centre { X(120), Y(135) };
                for (const auto& [r, c, w] : { std::tuple { 50.f, Colour(0xff0a6fa8), 1.5f }, std::tuple { 57.f, Colour(0xff19c3e6), 2.2f },
                                               std::tuple { 63.f, palette::cream, 1.4f } })
                {
                    g.setColour(c.withAlpha(.4f));
                    g.drawEllipse(circle(centre, r * sx), w);
                }
                const std::array<Colour, 3> colours { Colour(0xff0a6fa8), Colour(0xff19c3e6), palette::cream };
                for (size_t k = 0; k < colours.size(); ++k)
                {
                    const auto o = 3.5f + static_cast<float>(k) * 3.5f;
                    const auto bend = juce::jmax(4.f, radius - o + 2.f);
                    Path stripe;
                    stripe.startNewSubPath(X(166), face.getBottom() - o);
                    stripe.lineTo(face.getRight() - o - bend, face.getBottom() - o);
                    stripe.quadraticTo(face.getRight() - o, face.getBottom() - o, face.getRight() - o, face.getBottom() - o - bend);
                    stripe.lineTo(face.getRight() - o, split + 26);
                    g.setColour(colours[k]);
                    g.strokePath(stripe, juce::PathStrokeType(2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
                }
                break;
            }
            case 5: // Delay: plum echo unit with a chrome trim and fading repeats.
            {
                verticalFill(g, header, colour.darker(.55f), colour.darker(.8f));
                g.fillRect(header);
                engravedRule(g, face.getX(), face.getRight(), split);
                g.setColour(Colours::black.withAlpha(.4f));
                g.drawRoundedRectangle(face.reduced(3.5f).translated(0, 1), radius - 3, 1.2f);
                g.setColour(Colours::white.withAlpha(.3f));
                g.drawRoundedRectangle(face.reduced(3.5f), radius - 3, 1.2f);
                for (int i = 0; i < 5; ++i)
                {
                    g.setColour(palette::cream.withAlpha(.7f - i * .12f));
                    g.fillEllipse(circle({ X(120), Y(66.f + i * 37.f) }, 3.4f - i * .5f));
                }
                for (int i = 0; i < 7; ++i)
                {
                    const auto x = X(16.f + i * 10.f);
                    const auto h = 5.f * sy;
                    const auto top = face.getBottom() - 7.5f;
                    Path dash;
                    dash.startNewSubPath(x + 3, top);
                    dash.lineTo(x + 3 + (5.f - i * .5f), top);
                    dash.lineTo(x + (5.f - i * .5f), top + h);
                    dash.lineTo(x, top + h);
                    dash.closeSubPath();
                    g.setColour(palette::stripeOrange.withAlpha(.85f - i * .11f));
                    g.fillPath(dash);
                }
                break;
            }
            case 6: // Reverse: olive field kit with rivets, backwards chevrons and a hazard band.
            {
                verticalFill(g, header, colour.darker(.45f), colour.darker(.75f));
                g.fillRect(header);
                engravedRule(g, face.getX(), face.getRight(), split);
                for (int i = 0; i < 7; ++i)
                {
                    const auto y = Y(58.f + i * 27.f);
                    rivet(g, { X(6.5f), y }, 2.2f);
                    rivet(g, { X(233.5f), y }, 2.2f);
                }
                for (const auto x0 : { 16.f, 186.f })
                    for (int k = 0; k < 2; ++k)
                    {
                        const auto x = X(x0 + k * 16.f);
                        Path chevron;
                        chevron.startNewSubPath(x + 13 * sx, Y(78));
                        chevron.lineTo(x, Y(98));
                        chevron.lineTo(x + 13 * sx, Y(118));
                        const juce::PathStrokeType pen(4.5f, juce::PathStrokeType::mitered, juce::PathStrokeType::square);
                        g.setColour(Colours::white.withAlpha(.13f));
                        g.strokePath(chevron, pen, juce::AffineTransform::translation(0, 1.2f));
                        g.setColour(Colours::black.withAlpha(.38f));
                        g.strokePath(chevron, pen);
                    }
                const AreaF hazard(face.getX(), face.getBottom() - 7, face.getWidth(), 7);
                const juce::Graphics::ScopedSaveState band(g);
                g.reduceClipRegion(hazard.toNearestInt());
                g.setColour(Colour(0xffe8b923));
                g.fillRect(hazard);
                g.setColour(Colour(0xff161616));
                for (auto x = hazard.getX() - 10; x < hazard.getRight(); x += 12)
                {
                    Path stripe;
                    stripe.startNewSubPath(x, hazard.getBottom());
                    stripe.lineTo(x + 6, hazard.getBottom());
                    stripe.lineTo(x + 13, hazard.getY());
                    stripe.lineTo(x + 7, hazard.getY());
                    stripe.closeSubPath();
                    g.fillPath(stripe);
                }
                break;
            }
            case 8: // Stretch: indigo time unit with an amber LIVE rail; the editor's map strip fills the trim band.
                verticalFill(g, header, colour.darker(.5f), colour.darker(.8f));
                g.fillRect(header);
                engravedRule(g, face.getX(), face.getRight(), split);
                g.setColour(stretchAmber.withAlpha(.55f));
                g.fillRect(AreaF(face.getX() + 8, split + 2.5f, face.getWidth() - 16, 1.2f));
                break;
            case 9: // VHS: a video recorder front in black plastic, a silver fascia and a cassette door.
            {
                brushedBand(g, body, colour.brighter(.08f), colour.darker(.35f), random);
                brushedBand(g, header, Colour(0xffd9dce0), Colour(0xff8b9096), random);
                chromeRule(g, face.getX(), face.getRight(), split, 2.f);
                // Cassette door along the bottom, with its flap line and a REC lamp.
                const AreaF door(X(16), Y(222) - 6.f, face.getWidth() - 40 * sx, 6.f);
                recess(g, door, 2.f, Colour(0xff07080a), .18f);
                g.setColour(Colours::white.withAlpha(.08f));
                g.drawHorizontalLine(juce::roundToInt(door.getCentreY()), door.getX() + 4, door.getRight() - 4);
                const auto lamp = circle({ face.getRight() - 12.f * sx, door.getCentreY() }, 2.2f);
                g.setColour(Colour(0xffff3b30).withAlpha(.25f));
                g.fillEllipse(lamp.expanded(2.f));
                g.setColour(Colour(0xffff4a3d));
                g.fillEllipse(lamp);
                // The rainbow across the fascia's lower edge.
                for (size_t k = 0; k < vhsRainbow.size(); ++k)
                {
                    g.setColour(Colour(vhsRainbow[k]).withAlpha(.9f));
                    g.fillRect(AreaF(face.getRight() - (60.f - static_cast<float>(k) * 9.f) * sx, split - 5.f, 8.f * sx, 2.5f));
                }
                break;
            }
            case 10: // Grain: emerald metal-flake paint under a smoked header, a gold rule and particles drifting off.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff10261e), Colour(0xff050d0a));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.08f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                goldRule(g, face.getX(), face.getRight(), split);
                particleTrail(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 9.f, face.getWidth() - 28 * sx, 6.f), random);
                break;
            }
            case 11: // Spectral: indigo metal-flake paint under a smoked header, a chrome rule and spectrum bars.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff15133a), Colour(0xff06051a));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.08f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                chromeRule(g, face.getX(), face.getRight(), split, 2.f);
                spectrumBars(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f), random);
                break;
            }
            case 13: // Resonator: ivory lacquer under a walnut header, a brass rule and a row of strings.
            {
                verticalFill(g, body, colour.brighter(.08f), colour.darker(.08f));
                g.fillRect(body);
                verticalFill(g, header, Colour(0xff3a281c), Colour(0xff1e140d));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.08f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                goldRule(g, face.getX(), face.getRight(), split);
                stringRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f), random);
                break;
            }
            case 14: // Vocoder: teal metal-flake paint under a smoked header, an orange rule and a row of bands.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff0f1f26), Colour(0xff060d10));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.08f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                orangeRule(g, face.getX(), face.getRight(), split);
                vocoderBars(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f), random);
                break;
            }
            case 17: // Tonewheel: walnut-brown metal-flake paint, a thin amber-ruled trim and a row of small faders.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff24150c), Colour(0xff0e0804));
                g.fillRect(header);
                amberRule(g, face.getX(), face.getRight(), split);
                faderRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f), random);
                break;
            }
            case 18: // Slurry: swamp-green metal-flake paint under a smoked header, a lime rule and a row of drips.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff0f1a09), Colour(0xff050802));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.07f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                limeRule(g, face.getX(), face.getRight(), split);
                dripRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f), random);
                break;
            }
            case 19: // Clutch: oxblood metal-flake paint under a smoked header, a cyan rule and a row of jaws.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff2a0a12), Colour(0xff0d0306));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.07f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                cyanRule(g, face.getX(), face.getRight(), split);
                gripRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f), random);
                break;
            }
            case 23: // Paradox: acid flake under an ink header, an acid rule and a bar turning into a waveform.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff252b0e), Colour(0xff0e1105));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.1f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                paradoxRule(g, face.getX(), face.getRight(), split);
                paradoxRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f),
                           random);
                break;
            }
            case 25: // TIME DEBT: midnight flake under an ink header, a brass rule and the borrowed columns.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff152138), Colour(0xff05080f));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.1f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                debtRule(g, face.getX(), face.getRight(), split);
                debtRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f),
                        random);
                break;
            }
            case 26: // RICOCHET: steel-cyan flake under a deep header, a spark rule and the particle line.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff0d343e), Colour(0xff04161b));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.12f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                ricochetRule(g, face.getX(), face.getRight(), split);
                ricochetRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f),
                            random);
                break;
            }
            case 27: // FALSE MEMORY: violet flake under an ink header, a lilac rule and the displaced events.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff241c30), Colour(0xff0d0912));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.11f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                memoryRule(g, face.getX(), face.getRight(), split);
                memoryRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f),
                          random);
                break;
            }
            case 28: // MOLTING: chitin flake under a shell header, an amber rule and the successive moults.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff0c342b), Colour(0xff041512));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.12f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                moltRule(g, face.getX(), face.getRight(), split);
                moltRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f),
                        random);
                break;
            }
            case 29: // FERAL: rust flake under an ember header, its own rule and the coupled network.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff33150a), Colour(0xff150703));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.12f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                feralRule(g, face.getX(), face.getRight(), split);
                feralRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f),
                         random);
                break;
            }
            case 30: // ALLOY: steel flake under a navy header, its own rule and the interaction graph.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff14263a), Colour(0xff060c14));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.13f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                alloyRule(g, face.getX(), face.getRight(), split);
                alloyRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f),
                         random);
                break;
            }
            case 31: // Sway: slate flake under an indigo header, a rule brightest in the middle and the field.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff232842), Colour(0xff0a0c16));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.12f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                swayRule(g, face.getX(), face.getRight(), split);
                swayField(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f),
                          random);
                break;
            }
            case 32: // Azimuth: brass flake under a dark header, its own rule and the correlation scale.
            {
                metalFlake(g, body, colour, random, 1400);
                verticalFill(g, header, Colour(0xff2a2113), Colour(0xff0e0a04));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.12f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                azimuthRule(g, face.getX(), face.getRight(), split);
                azimuthRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f),
                           random);
                break;
            }
            case 33: // Whiplash: rust flake under a scorched header, a rule that heats up and the bar below it.
            {
                metalFlake(g, body, colour, random, 1500);
                verticalFill(g, header, Colour(0xff321608), Colour(0xff0e0603));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.12f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                whipRule(g, face.getX(), face.getRight(), split);
                whipRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f),
                        random);
                break;
            }
            case 24: // Moodring: plum flake under a near-black header, a glowing rule and the twelve classes.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff250d33), Colour(0xff0c0310));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.1f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                moodRule(g, face.getX(), face.getRight(), split);
                moodRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f),
                        random);
                break;
            }
            case 22: // Riptide: sea-foam flake under a deep header, a sea rule and a row of slid bands.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff11433d), Colour(0xff06211e));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.1f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                tideRule(g, face.getX(), face.getRight(), split);
                tideRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f), random);
                break;
            }
            case 21: // Sonic Cell: scarlet flake under a smoked header, a coral rule and a row of learned cells.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff5e0f0b), Colour(0xff1c0403));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.08f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                cellRule(g, face.getX(), face.getRight(), split);
                cellRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f), random);
                break;
            }
            case 20: // Pigment: ink-black flake under a smoked header, a hue-wheel rule and a row of paint chips.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff252a38), Colour(0xff080a0f));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.07f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                spectrumRule(g, face.getX(), face.getRight(), split);
                chipRow(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f), random);
                break;
            }
            case 16: // Distortion: black metal-flake paint under a smoked header, a red rule and a row of saw teeth.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff0b0b0d), Colour(0xff020203));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.07f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                redRule(g, face.getX(), face.getRight(), split);
                sawTeeth(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f), random);
                break;
            }
            case 15: // Pitch: plum metal-flake paint under a smoked header, a pink rule and a staircase of bars.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff2a0f23), Colour(0xff12060f));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.08f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                pinkRule(g, face.getX(), face.getRight(), split);
                pitchSteps(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f), random);
                break;
            }
            case 12: // Convolution: copper metal-flake paint under a smoked header, a copper rule and an impulse trace.
            {
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff2a140c), Colour(0xff0d0604));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.08f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                copperRule(g, face.getX(), face.getRight(), split);
                impulseTrace(g, AreaF(face.getX() + 14 * sx, face.getBottom() - 15.f, face.getWidth() - 28 * sx, 10.f), random);
                break;
            }
            default: // Reverb: two-tone surf amp with a cream header, tolex body and a spring.
            {
                crossHatch(g, body, 3.f, .045f);
                verticalFill(g, header, Colour(0xfff2e7cd), Colour(0xffd3c29e));
                g.fillRect(header);
                chromeRule(g, face.getX(), face.getRight(), split);
                const auto x = X(104);
                for (auto y = Y(160); y < Y(218); y += 3.2f)
                {
                    const AreaF loop(x - 7 * sx, y - 2.2f, 14 * sx, 4.4f);
                    g.setColour(Colours::black.withAlpha(.45f));
                    g.drawEllipse(loop.translated(0, .8f), 1.1f);
                    g.setColour(Colour(0xffd9dde0));
                    g.drawEllipse(loop, .9f);
                }
                for (const auto y : { Y(156), Y(221) })
                {
                    const AreaF clamp(x - 5 * sx, y - 2.5f, 10 * sx, 5);
                    raised(g, clamp, 1.5f, Colour(0xffc9cdd1), Colour(0xff5d6166), .4f);
                }
                chromeRule(g, face.getX(), face.getRight(), face.getBottom() - 5, 2.5f);
                break;
            }
        }
    }
    grain(g, shape, .55f);
    bevelEdge(g, face, whole, radius, .25f);
}

namespace
{
// A screen or a tape keeps a margin around its text.
float titlePadding(size_t e)
{
    return e == 3 ? 4.f : e == 6 ? 5.f : 0.f;
}

// Every title starts at the left of the title column, right after the power lamp, whether or not the
// card has a selector. A screen or a tape is sized to its text but never grows past the column.
AreaF titleColumn(AreaF bounds, size_t e)
{
    return e == 3 ? bounds.withSizeKeepingCentre(bounds.getWidth(), juce::jmin(22.f, bounds.getHeight()))
         : e == 6 ? bounds.withSizeKeepingCentre(bounds.getWidth() - 2, juce::jmin(21.f, bounds.getHeight()))
                  : bounds;
}

AreaF titleRoom(AreaF bounds, size_t e)
{
    const auto padding = titlePadding(e);
    // The italic title leans right, so it keeps a little extra room.
    return titleColumn(bounds, e).reduced(padding, padding > 0 ? 3.f : 0.f).withTrimmedRight(e == 1 ? 4.f : 0.f);
}

// One typeface and size for every card title: the largest size at which each card's name fits its own room.
float titleHeight(AreaF bounds, float preferred)
{
    auto height = preferred;
    for (size_t e = 0; e < faceColours.size(); ++e)
    {
        const auto natural = juce::GlyphArrangement::getStringWidth(headingFont(preferred), effectName(e));
        height = juce::jmin(height, preferred * titleRoom(bounds, e).getWidth() / natural);
    }
    return height;
}
}

void title(juce::Graphics& g, Area area, const juce::String& text, size_t effect, float preferred)
{
    const auto e = safeEffect(effect);
    const auto bounds = area.toFloat();
    const auto padding = titlePadding(e);
    const auto column = titleColumn(bounds, e);
    const auto room = titleRoom(bounds, e);
    // Names that are not effects, such as "Global controls", still have to fit their own room.
    const auto own = preferred * room.getWidth() / juce::jmax(1.f, juce::GlyphArrangement::getStringWidth(headingFont(preferred), text));
    const auto typeface = headingFont(juce::jmin(titleHeight(bounds, preferred), own));

    juce::GlyphArrangement glyphs;
    glyphs.addLineOfText(typeface, text, 0, 0);
    Path letters;
    glyphs.createPath(letters);
    if (e == 1)
        letters.applyTransform(juce::AffineTransform::shear(-.2f, 0));

    // Centre the capitals on the header's middle line, as the lamp and buttons are, so descenders don't lift the word.
    juce::GlyphArrangement capital;
    capital.addLineOfText(typeface, "H", 0, 0);
    Path capitalOutline;
    capital.createPath(capitalOutline);
    const auto capHeight = -capitalOutline.getBounds().getY();
    letters.applyTransform(juce::AffineTransform::translation(room.getX() - letters.getBounds().getX(),
                                                              room.getCentreY() + capHeight * .5f));
    const auto ink = letters.getBounds();
    const AreaF plate(column.getX(), column.getY(), juce::jmin(column.getWidth(), ink.getWidth() + padding * 2),
                      column.getHeight());
    const auto print = [&g, &letters](Colour colour, float dx = 0, float dy = 0)
    {
        g.setColour(colour);
        g.fillPath(letters, juce::AffineTransform::translation(dx, dy));
    };

    const juce::Graphics::ScopedSaveState state(g);
    switch (e)
    {
        case 0: // Engraved into brushed aluminium.
            print(Colours::white.withAlpha(.6f), 0, 1);
            print(Colour(0xff1f2428));
            break;
        case 1: // Italic script with a wavy underline.
        {
            print(Colours::black.withAlpha(.75f), 0, 1.5f);
            print(palette::cream);
            Path wave;
            for (auto x = ink.getX(); x <= ink.getRight(); x += 1.f)
            {
                const Point p { x, ink.getBottom() + 4.f + 1.6f * std::sin((x - ink.getX()) * .7f) };
                x == ink.getX() ? wave.startNewSubPath(p) : wave.lineTo(p);
            }
            g.setColour(palette::cream.withAlpha(.8f));
            g.strokePath(wave, juce::PathStrokeType(1.1f));
            break;
        }
        case 2: // Valve glow behind black glass.
        {
            const Colour amber(0xffffb04a);
            for (const auto& offset : { Point(-1.5f, 0), Point(1.5f, 0), Point(0, -1.5f), Point(0, 1.5f) })
                print(amber.withAlpha(.14f), offset.x, offset.y);
            print(Colour(0xffff8a1f).withAlpha(.5f), .5f, .5f);
            print(amber);
            break;
        }
        case 3: // Green LCD.
        {
            const auto screen = plate;
            recess(g, screen, 3, Colour(0xff0a1a10), .12f);
            const Colour phosphor(0xff7dff9c);
            for (const auto& offset : { Point(-1, 0), Point(1, 0), Point(0, -1), Point(0, 1) })
                print(phosphor.withAlpha(.18f), offset.x, offset.y);
            print(phosphor);
            g.reduceClipRegion(screen.toNearestInt());
            g.setColour(Colours::black.withAlpha(.22f));
            for (auto y = screen.getY(); y < screen.getBottom(); y += 2.f)
                g.fillRect(screen.getX(), y, screen.getWidth(), 1.f);
            break;
        }
        case 4: // Offset double print.
            print(Colour(0xff19c3e6), 1.6f, 1.6f);
            print(palette::cream);
            break;
        case 5: // Repeats fading to the right.
            print(palette::stripeOrange.withAlpha(.16f), 7, 0);
            print(palette::stripeOrange.withAlpha(.32f), 3.5f, 0);
            print(Colours::black.withAlpha(.6f), 0, 1.2f);
            print(palette::cream);
            break;
        case 6: // Embossed label-maker tape.
        {
            const auto tape = plate;
            g.addTransform(juce::AffineTransform::rotation(-.03f, tape.getCentreX(), tape.getCentreY()));
            g.setColour(Colours::black.withAlpha(.5f));
            g.fillRoundedRectangle(tape.translated(.8f, 1.5f), 2);
            verticalFill(g, tape, Colour(0xff2f3032), Colour(0xff0d0d0e));
            g.fillRoundedRectangle(tape, 2);
            g.setColour(Colours::white.withAlpha(.1f));
            g.fillRect(tape.withHeight(tape.getHeight() * .4f).reduced(1, 1));
            print(Colours::black.withAlpha(.85f), 0, 1);
            print(Colour(0xffeeeeea));
            break;
        }
        case 8: // Smeared backwards, as if the letters were slowing down.
            for (int i = 4; i >= 1; --i)
                print(stretchAmber.withAlpha(.06f + .04f * static_cast<float>(4 - i)), -2.2f * static_cast<float>(i), 0);
            print(Colours::black.withAlpha(.6f), 0, 1.2f);
            print(palette::cream);
            break;
        case 9: // A slightly mistracked picture: red and cyan fringes either side of the letters.
            print(Colours::black.withAlpha(.6f), 0, 1.2f);
            print(Colour(0xffff3b6a).withAlpha(.7f), -1.4f, 0);
            print(Colour(0xff3bd8ff).withAlpha(.7f), 1.4f, 0);
            print(Colour(0xfff4f6f8));
            break;
        case 10: // Cream letters breaking up into gold grains on their right.
        {
            print(Colours::black.withAlpha(.65f), 0, 1.2f);
            print(palette::cream);
            juce::Random scatter(0x617a);
            for (int i = 0; i < 26; ++i)
            {
                const auto u = scatter.nextFloat();
                const Point p { ink.getRight() + 2.f + u * 26.f, ink.getY() + scatter.nextFloat() * ink.getHeight() };
                g.setColour(grainGold.withAlpha(.9f - .75f * u));
                g.fillEllipse(circle(p, (1.f - u) * 1.3f + .45f));
            }
            break;
        }
        case 11: // Cream letters standing on a row of spectrum bars to their right.
        {
            print(Colours::black.withAlpha(.65f), 0, 1.2f);
            print(palette::cream);
            juce::Random scatter(0x5be7);
            for (int i = 0; i < 6; ++i)
            {
                const auto height = (.25f + .75f * scatter.nextFloat()) * ink.getHeight() * .8f;
                const auto x = ink.getRight() + 4.f + static_cast<float>(i) * 3.6f;
                g.setColour((i % 2 == 0 ? spectralIce : spectralViolet).withAlpha(.9f));
                g.fillRect(AreaF(x, ink.getBottom() - height, 2.4f, height));
            }
            break;
        }
        case 13: // Cream letters on the dark walnut header, followed by brass strings of falling length.
        {
            print(Colours::black.withAlpha(.65f), 0, 1.2f);
            print(palette::cream);
            for (int i = 0; i < 4; ++i)
            {
                // Centred on the header's middle line with the lamp and the capitals, not hung from the descender.
                const auto height = capHeight * (1.25f - .22f * static_cast<float>(i));
                const auto x = ink.getRight() + 4.f + static_cast<float>(i) * 3.f;
                g.setColour(resonatorBrass);
                g.fillRect(AreaF(x, room.getCentreY() - height * .5f, 1.2f, height));
            }
            break;
        }
        case 14: // Cream letters followed by a few orange bands.
        {
            print(Colours::black.withAlpha(.65f), 0, 1.2f);
            print(palette::cream);
            for (int i = 0; i < 6; ++i)
            {
                const auto height = ink.getHeight() * (.35f + .55f * std::abs(std::sin(1.3f * static_cast<float>(i) + .4f)));
                const auto x = ink.getRight() + 4.f + static_cast<float>(i) * 3.2f;
                g.setColour((i % 2 == 0 ? vocoderAmber : vocoderOrange).withAlpha(.9f));
                g.fillRect(AreaF(x, ink.getCentreY() - height * .5f, 2.f, height));
            }
            break;
        }
        case 17: // Cream letters followed by three little faders.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(palette::cream);
            for (int i = 0; i < 3; ++i)
            {
                const auto x = ink.getRight() + 5.f + static_cast<float>(i) * 5.f;
                g.setColour(Colours::black.withAlpha(.6f));
                g.drawLine(x, ink.getY(), x, ink.getBottom(), 1.f);
                g.setColour(tonewheelAmber.withAlpha(.95f));
                g.fillRect(AreaF(x - 1.8f, ink.getY() + ink.getHeight() * (.2f + .3f * static_cast<float>((i * 2) % 3)), 3.6f, 2.2f));
            }
            break;
        }
        case 18: // Cream letters followed by a few lime drips.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(palette::cream);
            for (int i = 0; i < 4; ++i)
            {
                const auto x = ink.getRight() + 5.f + static_cast<float>(i) * 4.5f;
                const auto length = ink.getHeight() * (.4f + .2f * static_cast<float>((i * 3) % 4) * .5f);
                g.setColour((i % 2 == 0 ? slurryLime : slurryMoss).withAlpha(.95f));
                g.fillRect(AreaF(x - .9f, ink.getY(), 1.8f, length));
                g.fillEllipse(circle(Point(x, ink.getY() + length), 1.7f));
            }
            break;
        }
        case 19: // Cream letters followed by a pair of cyan jaws biting shut.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(palette::cream);
            for (int i = 0; i < 3; ++i)
            {
                const auto x = ink.getRight() + 5.5f + static_cast<float>(i) * 5.f;
                const auto bite = ink.getHeight() * (.5f - .12f * static_cast<float>(i));
                g.setColour((i == 0 ? clutchCyan : clutchSodium).withAlpha(.95f));
                g.fillRect(AreaF(x - 1.6f, ink.getY(), 3.2f, bite));
                g.fillRect(AreaF(x - 1.6f, ink.getBottom() - bite, 3.2f, bite));
            }
            break;
        }
        // A title is always printed on its card's header band, never on the face below it (see hasHeader --
        // every one of the last three cards has one), and all three of these headers are near-black. They were
        // inked in the card's own dark colour, or left to the default's dark teal, which put dark letters on a
        // dark ground: the name of the card was the one thing on the panel you could not read. Each one now
        // prints in the pale half of its own pair, over a black shadow, like every card before them.
        case 22: // Sea foam on the deep header, followed by three stripes that have slid apart.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(riptideSurf);
            for (int i = 0; i < 3; ++i)
            {
                const auto x = ink.getRight() + 5.f + static_cast<float>(i) * 4.5f;
                const auto drift = ink.getHeight() * .18f * static_cast<float>(i - 1);
                g.setColour((i == 2 ? riptideSurf : riptideSurf.darker(.45f)).withAlpha(.9f));
                g.fillRect(AreaF(x - 1.5f, ink.getY() + drift, 3.f, ink.getHeight() * .8f));
            }
            break;
        }
        case 23: // Acid on the ink header, followed by a bar that turns into a wave.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(paradoxAcid);
            g.setColour(paradoxAcid.withAlpha(.85f));
            const auto from = ink.getRight() + 5.f;
            g.fillRect(AreaF(from, ink.getY() + ink.getHeight() * .2f, 2.6f, ink.getHeight() * .6f));
            Path wave;
            for (auto x = from + 4.f; x <= from + 20.f; x += 1.f)
            {
                const Point p { x, ink.getCentreY() + ink.getHeight() * .22f * std::sin((x - from) * .55f) };
                x == from + 4.f ? wave.startNewSubPath(p) : wave.lineTo(p);
            }
            g.strokePath(wave, juce::PathStrokeType(1.4f));
            break;
        }
        // Both of these were falling through to the default, which prints a dark teal on cream. On these two
        // cards' near-black headers that is the same mistake Riptide, Paradox and Moodring were fixed for: the
        // name was there and could not be read. Each now prints in the pale half of its own pair.
        case 25: // Brass on the midnight header, followed by columns crowding up to a boundary.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(debtBrass);
            for (int i = 0; i < 4; ++i)
            {
                // Leaning back, then crowded, then the boundary they all land on.
                const auto x = ink.getRight() + 5.f + static_cast<float>(i) * 4.4f;
                const auto owed = i < 2 ? .35f + .3f * static_cast<float>(i) : .95f;
                g.setColour(debtBrass.withAlpha(i == 3 ? .95f : .45f + .2f * static_cast<float>(i)));
                g.fillRect(AreaF(x - 1.4f, ink.getBottom() - ink.getHeight() * owed * .7f,
                                 i == 3 ? 2.2f : 2.8f, ink.getHeight() * owed * .7f));
            }
            break;
        }
        case 26: // Spark on the deep header, followed by two particles and the flash between them.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(ricochetSpark);
            const auto y = ink.getCentreY();
            const auto from = ink.getRight() + 5.f;
            g.setColour(ricochetSpark.withAlpha(.4f));
            g.drawLine(from, y, from + 14.f, y, 1.4f);
            // Two particles with the collision between them, bright enough to read at a glance.
            for (const auto at : { from + 1.f, from + 13.f })
            {
                g.setColour(ricochetSpark.withAlpha(.95f));
                g.fillEllipse(at - 2.f, y - 2.f, 4.f, 4.f);
            }
            g.setColour(ricochetSpark.withAlpha(.3f));
            g.fillEllipse(from + 3.f, y - 4.f, 8.f, 8.f);
            g.setColour(Colour(0xfffff0d8));
            g.fillEllipse(from + 5.2f, y - 1.8f, 3.6f, 3.6f);
            break;
        }
        case 27: // Lilac on the ink header, followed by three marks, the middle one moved off its own ghost.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(memoryLilac);
            for (int i = 0; i < 3; ++i)
            {
                const auto x = ink.getRight() + 5.f + static_cast<float>(i) * 5.f;
                // The middle one has been displaced, and where it used to be is still faintly there. That is
                // the difference between this card and a shuffler, so it is what the mark shows.
                const auto moved = i == 1;
                if (moved)
                {
                    g.setColour(memoryLilac.withAlpha(.25f));
                    g.fillRect(AreaF(x - 1.7f, ink.getY(), 3.4f, ink.getHeight() * .62f));
                }
                g.setColour(memoryLilac.withAlpha(moved ? .95f : .55f));
                g.fillRect(AreaF(x - 1.7f + (moved ? 2.6f : 0.f), ink.getY() + (moved ? ink.getHeight() * .18f : 0.f),
                                 3.4f, ink.getHeight() * .62f));
            }
            break;
        }
        case 29: // Ember on the rust header, followed by three nodes, the last coupling let go.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(feralEmber);
            const auto y = ink.getCentreY();
            for (int i = 0; i < 3; ++i)
            {
                const auto x = ink.getRight() + 5.f + static_cast<float>(i) * 5.2f;
                const auto lift = i == 1 ? ink.getHeight() * .3f : 0.f;
                if (i < 2)
                {
                    g.setColour(feralEmber.withAlpha(i == 1 ? .3f : .55f));
                    g.drawLine(x, y - lift, x + 5.2f, y - (i == 0 ? ink.getHeight() * .3f : 0.f), 1.f);
                }
                g.setColour(feralEmber.withAlpha(.5f + .2f * static_cast<float>(i)));
                g.fillEllipse(x - 1.6f, y - lift - 1.6f, 3.2f, 3.2f);
            }
            break;
        }
        case 30: // Steel on the navy header, followed by three bars and the product of one pair above them.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(alloySteel);
            const auto base = ink.getBottom();
            for (int i = 0; i < 3; ++i)
            {
                const auto x = ink.getRight() + 5.f + static_cast<float>(i) * 4.6f;
                const auto height = ink.getHeight() * (.34f + .2f * static_cast<float>(i % 2 == 0 ? i : 2 - i));
                g.setColour(alloySteel.withAlpha(.45f + .15f * static_cast<float>(i)));
                g.fillRect(AreaF(x - 1.2f, base - height, 2.4f, height));
            }
            g.setColour(Colour(0xffe8f6ff).withAlpha(.9f));
            g.fillEllipse(ink.getRight() + 8.2f, base - ink.getHeight() * .95f, 2.8f, 2.8f);
            break;
        }
        case 28: // Amber on the shell header, followed by three husks, the last one broken open.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(moltAmber);
            for (int i = 0; i < 3; ++i)
            {
                const auto x = ink.getRight() + 5.f + static_cast<float>(i) * 5.2f;
                const auto height = ink.getHeight() * (.38f + .16f * static_cast<float>(i));
                const auto y = ink.getCentreY() - height * .5f;
                g.setColour(moltAmber.withAlpha(.4f + .25f * static_cast<float>(i)));
                if (i == 2)
                {
                    // Shed: two halves with the gap the new form left through.
                    g.fillRect(AreaF(x - 1.5f, y, 3.f, height * .38f));
                    g.fillRect(AreaF(x - 1.5f, y + height * .62f, 3.f, height * .38f));
                    break;
                }
                g.fillRect(AreaF(x - 1.5f, y, 3.f, height));
            }
            break;
        }
        case 24: // Glow on the near-black header, followed by a third stepping down a semitone.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(moodGlow);
            for (int i = 0; i < 3; ++i)
            {
                const auto x = ink.getRight() + 5.f + static_cast<float>(i) * 5.f;
                // The middle one has dropped: the card's whole job, in three marks.
                const auto drop = i == 1 ? ink.getHeight() * .3f : 0.f;
                g.setColour((i == 1 ? moodGlow : moodGlow.withMultipliedSaturation(.4f)).withAlpha(.9f));
                g.fillRect(AreaF(x - 1.7f, ink.getY() + drop, 3.4f, ink.getHeight() * .62f));
            }
            break;
        }
        case 21: // Cream letters followed by three cells, the middle one lit.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(palette::cream);
            for (int i = 0; i < 3; ++i)
            {
                const auto x = ink.getRight() + 5.f + static_cast<float>(i) * 5.f;
                const auto height = ink.getHeight() * (i == 1 ? 1.f : .6f);
                g.setColour((i == 1 ? cellCoral : cellBone).withAlpha(.95f));
                g.fillRect(AreaF(x - 1.8f, ink.getBottom() - height, 3.6f, height));
            }
            break;
        }
        case 20: // Cream letters followed by three paint chips in hue order.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(palette::cream);
            for (int i = 0; i < 3; ++i)
            {
                const auto x = ink.getRight() + 5.f + static_cast<float>(i) * 5.f;
                g.setColour(spectrumColour(static_cast<float>(i) / 2.f).withAlpha(.95f));
                g.fillRect(AreaF(x - 1.9f, ink.getY() + ink.getHeight() * .1f * static_cast<float>(i), 3.8f,
                                 ink.getHeight() * (.9f - .1f * static_cast<float>(i))));
            }
            break;
        }
        case 16: // Cream letters followed by a few red saw teeth.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(palette::cream);
            for (int i = 0; i < 4; ++i)
            {
                const auto height = ink.getHeight() * (.55f + .1f * static_cast<float>(i % 2));
                const auto x = ink.getRight() + 4.f + static_cast<float>(i) * 5.f;
                juce::Path tooth;
                tooth.startNewSubPath(x, ink.getBottom());
                tooth.lineTo(x + 4.6f, ink.getBottom() - height);
                tooth.lineTo(x + 5.f, ink.getBottom());
                tooth.closeSubPath();
                g.setColour((i % 2 == 0 ? destructorRed : destructorFire).withAlpha(.95f));
                g.fillPath(tooth);
            }
            break;
        }
        case 15: // Cream letters followed by a short staircase of pink bars.
        {
            print(Colours::black.withAlpha(.65f), 0, 1.2f);
            print(palette::cream);
            for (int i = 0; i < 5; ++i)
            {
                const auto height = ink.getHeight() * (.3f + .17f * static_cast<float>(i));
                const auto x = ink.getRight() + 4.f + static_cast<float>(i) * 3.4f;
                g.setColour((i % 2 == 0 ? pitchPink : pitchBlush).withAlpha(.9f));
                g.fillRect(AreaF(x, ink.getBottom() - height, 2.2f, height));
            }
            break;
        }
        case 12: // Cream letters followed by a small impulse: a spike and its tail.
        {
            print(Colours::black.withAlpha(.65f), 0, 1.2f);
            print(palette::cream);
            for (int i = 0; i < 8; ++i)
            {
                const auto height = (i == 0 ? 1.f : std::exp(-.45f * static_cast<float>(i)) * .8f) * ink.getHeight() * .85f;
                const auto x = ink.getRight() + 4.f + static_cast<float>(i) * 2.6f;
                g.setColour((i == 0 ? convolutionGlow : convolutionCopper).withAlpha(.9f));
                g.fillRect(AreaF(x, ink.getBottom() - height, 1.6f, height));
            }
            break;
        }
        case 31: // Pale blue on the indigo header, followed by a sound spreading either side of its post.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(swayCentre);
            // Clear of the word by the arcs' own reach, or the widest of them sits under its last descender.
            const auto post = ink.getRight() + 14.f;
            for (int i = 2; i >= 0; --i)
            {
                const auto reach = 3.2f + static_cast<float>(i) * 3.4f;
                g.setColour(swayEdge.withAlpha(.6f - .14f * static_cast<float>(i)));
                g.drawEllipse(post - reach, ink.getCentreY() - reach * .5f, reach * 2, reach, 1.2f);
            }
            g.setColour(swayCentre.withAlpha(.9f));
            g.fillRect(AreaF(post - .8f, ink.getCentreY() - ink.getHeight() * .45f, 1.6f, ink.getHeight() * .9f));
            break;
        }
        case 32: // Brass on the dark header, followed by the goniometer diamond the card is read on.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(azimuthBrass);
            const auto eye = Point(ink.getRight() + 10.f, ink.getCentreY());
            const auto reach = ink.getHeight() * .46f;
            Path diamond;
            diamond.startNewSubPath(eye.x, eye.y - reach);
            diamond.lineTo(eye.x + reach, eye.y);
            diamond.lineTo(eye.x, eye.y + reach);
            diamond.lineTo(eye.x - reach, eye.y);
            diamond.closeSubPath();
            g.setColour(azimuthBrass.withAlpha(.55f));
            g.strokePath(diamond, juce::PathStrokeType(1.2f));
            g.setColour(azimuthFace.withAlpha(.9f));
            g.fillEllipse(eye.x - 1.5f, eye.y - reach * .55f - 1.5f, 3.f, 3.f);
            break;
        }
        case 33: // Flare on the scorched header, followed by the streaks of something leaving at speed.
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(whipFlare);
            for (int i = 0; i < 3; ++i)
            {
                const auto y = ink.getCentreY() + (i - 1) * 4.f;
                const auto length = 7.f + static_cast<float>(i) * 5.f;
                g.setColour(whipFlare.withAlpha(.35f + .2f * static_cast<float>(i)));
                g.drawLine(ink.getRight() + 5, y, ink.getRight() + 5 + length, y, 1.4f);
            }
            break;
        }
        case 7: // Halo: letterpress on cream with speed wings. The one card whose header IS cream.
        {
            print(Colours::white.withAlpha(.65f), 0, 1);
            print(Colour(0xff17393d));
            g.reduceClipRegion(area);
            g.setColour(Colour(0xff17393d).withAlpha(.55f));
            for (int i = 0; i < 3; ++i)
            {
                const auto y = ink.getCentreY() + (i - 1) * 4.f;
                const auto length = 16.f - i * 5.f;
                g.drawLine(ink.getRight() + 5, y, ink.getRight() + 5 + length, y, 1.4f);
            }
            break;
        }
        // The fallback prints LIGHT, and that direction is the whole point of it.
        //
        // It used to be Halo's cream letterpress -- near-black letters, which read beautifully on Halo's cream
        // header and vanish on a dark one. Sway and Azimuth both draw dark headers, neither had a case here,
        // and so both cards wore their own names in a colour a shade off their own background: reported twice
        // as "the logos are barely visible when the fx are open", and the colour tables fixed the first time
        // were not the cause.
        //
        // Every card added for a long time now has drawn a dark header, so a card that reaches this line is
        // overwhelmingly likely to have one, and a light title on a light header is a thing you NOTICE while a
        // dark one on a dark header is a thing you squint at and assume is deliberate. Halo keeps its
        // letterpress above, by name. A new card still wants its own case for its own character -- but if it
        // never gets one, it is now legible rather than invisible.
        default:
        {
            print(Colours::black.withAlpha(.7f), 0, 1.2f);
            print(Colour(0xfff6ddb4));
            break;
        }
    }
}

void knobScale(juce::Graphics& g, Point centre, float radius, float start, float end, Colour ink)
{
    for (int i = 0; i <= 10; ++i)
    {
        const auto a = start + (end - start) * static_cast<float>(i) / 10.f;
        const auto major = i % 5 == 0;
        g.setColour(ink.withAlpha(major ? .85f : .55f));
        g.drawLine(juce::Line<float>(polar(centre, radius, a), polar(centre, radius + (major ? 4.5f : 3.f), a)),
                   major ? 1.5f : 1.f);
    }
}

juce::Colour panelInk(size_t effect)
{
    return juce::Colour(creamInk[safeEffect(effect)] ? creamArgb : inkArgb);
}

bool cardHasHeader(size_t effect)
{
    return hasHeader(safeEffect(effect));
}

std::array<CardTile, 4> cardLayout(size_t effect)
{
    const auto e = safeEffect(effect);
    // Written for controls between y = 44 and 226; cards without a header stretch them up to y = 16.
    const auto place = [e](int x, int y, int w, int h, bool hero)
    {
        const auto top = juce::roundToInt(stretchedY(e, static_cast<float>(y)));
        const auto bottom = juce::roundToInt(stretchedY(e, static_cast<float>(y + h)));
        return CardTile { Area(x, top, w, bottom - top), hero };
    };
    const auto hero = [&place](int x, int y, int w, int h) { return place(x, y, w, h, true); };
    const auto small = [&place](int x, int y, int w, int h) { return place(x, y, w, h, false); };
    // Controls end at y = 226; the band below is reserved for each card's trim and ornaments.
    switch (e)
    {
        case 0: return { hero(6, 46, 114, 98), hero(120, 46, 114, 98), small(6, 144, 80, 82), small(154, 144, 80, 82) };
        case 1: return { small(6, 58, 64, 84), hero(70, 46, 100, 104), small(170, 58, 64, 84), small(80, 154, 80, 70) };
        case 2: return { hero(6, 46, 122, 98), small(136, 48, 98, 86), small(136, 138, 98, 86), small(18, 144, 98, 82) };
        case 3: return { hero(60, 128, 120, 98), small(6, 46, 76, 82), small(158, 46, 76, 82), small(82, 46, 76, 82) };
        case 4: return { small(82, 44, 76, 82), small(8, 94, 74, 84), small(158, 94, 74, 84), small(82, 144, 76, 82) };
        case 5:
        case 16:
        case 17:
        case 18: return { small(7, 44, 113, 90), small(120, 44, 113, 90), small(7, 136, 113, 90), small(120, 136, 113, 90) };
        case 6: return { hero(60, 46, 120, 98), small(6, 144, 76, 82), small(82, 144, 76, 82), small(158, 144, 76, 82) };
        // Stretch: the map screen fills the top (see cardScreen); three knobs share the row below and the
        // fourth tile is left empty.
        case 8: return { small(6, 134, 76, 84), small(82, 134, 76, 84), small(158, 134, 76, 84), CardTile {} };
        // VHS: the on-screen display fills the top, like the Stretch map, with three knobs below.
        case 9: return { small(6, 134, 76, 84), small(82, 134, 76, 84), small(158, 134, 76, 84), CardTile {} };
        // Grain: the cloud screen fills the top, with all four knobs in a row below it.
        case 10:
        case 11:
        case 12:
        case 13:
        case 14:
        case 15:
        // Clutch: the reduction trace fills the top, with all four knobs in a row below it.
        case 19:
        // Pigment: the hue bars fill the top, with all four knobs in a row below them.
        case 20:
        // Sonic Cell: the cell strip and the gain field fill the top, with all four knobs in a row below.
        case 21:
        // Riptide: the band drift fills the top, with all four knobs in a row below it.
        case 22:
        // Paradox: the three captured envelopes and the spectral scan fill the top, knobs in a row below.
        case 23:
        // Moodring: the chroma wheel fills the top, knobs in a row below it.
        case 24:
        // TIME DEBT: the real schedule and the debt under it fill the top, knobs in a row below.
        case 25:
        // RICOCHET: the particle line and the stored bank fill the top, knobs in a row below.
        case 26:
        // FALSE MEMORY: the recipe timeline fills the top, knobs in a row below.
        case 27:
        // MOLTING: the voice timeline and the stage trace fill the top, knobs in a row below.
        case 28:
        // FERAL: the node network and its pressure fill the top, knobs in a row below.
        case 29:
        // ALLOY: the band graph fills the top, knobs in a row below.
        case 30:
        // Sway: the stereo image fills the top, knobs in a row below it.
        case 31:
        // Azimuth: the stereo field fills the top, knobs in a row below it.
        case 32:
        // Whiplash: the bar and the head running through it fill the top, knobs in a row below.
        case 33: return { small(6, 134, 57, 84), small(63, 134, 57, 84), small(120, 134, 57, 84), small(177, 134, 57, 84) };
        default: return { small(6, 46, 84, 84), hero(96, 46, 138, 98), small(6, 138, 84, 86), small(118, 144, 100, 82) };
    }
}

Area cardScreen(size_t effect)
{
    const auto e = safeEffect(effect);
    return (e >= 8 && e <= 15) || (e >= 19 && e <= 33) ? Area(8, 50, 224, 80) : Area();
}

void electricFrame(juce::Graphics& g, AreaF frame, float reach, float intensity, juce::uint32 seed)
{
    if (intensity <= .001f || reach <= 0 || frame.isEmpty())
        return;
    const auto w = frame.getWidth(), h = frame.getHeight();
    const auto perimeter = 2 * (w + h);
    // A point at arc length `d` clockwise from the top centre, with the frame's outward normal there.
    const auto along = [&frame, w, h, perimeter](float d) -> std::pair<Point, Point>
    {
        d = std::fmod(std::fmod(d, perimeter) + perimeter, perimeter);
        if (d < w * .5f)
            return { { frame.getCentreX() + d, frame.getY() }, { 0, -1 } };
        d -= w * .5f;
        if (d < h)
            return { { frame.getRight(), frame.getY() + d }, { 1, 0 } };
        d -= h;
        if (d < w)
            return { { frame.getRight() - d, frame.getBottom() }, { 0, 1 } };
        d -= w;
        if (d < h)
            return { { frame.getX(), frame.getBottom() - d }, { -1, 0 } };
        d -= h;
        return { { frame.getX() + d, frame.getY() }, { 0, -1 } };
    };

    juce::Random random(static_cast<juce::int64>(seed) * 7919 + 17);
    const auto length = perimeter * .5f * juce::jlimit(0.f, 1.f, reach);
    constexpr float step = 5.f;
    std::vector<Path> bolts;
    Path forks;
    std::vector<Point> heads;
    for (const auto direction : { 1.f, -1.f })
    {
        for (int strand = 0; strand < 3; ++strand)
        {
            Path bolt;
            for (float d = 0; d <= length; d += step)
            {
                const auto [p, normal] = along(direction * d);
                auto jitter = (random.nextFloat() - .5f) * (strand == 0 ? 6.f : strand == 1 ? 3.5f : 8.f);
                if (random.nextFloat() < .1f)
                    jitter += (random.nextFloat() - .35f) * 14.f;
                const auto q = p + normal * jitter;
                d == 0 ? bolt.startNewSubPath(q) : bolt.lineTo(q);
                if (strand == 0 && random.nextFloat() < .11f)
                {
                    // A fork crackling off the main arc, mostly out into the rack.
                    const auto tangent = (along(direction * (d + 1)).first - p) * direction;
                    const auto side = random.nextFloat() < .7f ? 1.f : -1.f;
                    auto f = q;
                    forks.startNewSubPath(f);
                    const auto segments = 3 + random.nextInt(3);
                    for (int k = 0; k < segments; ++k)
                    {
                        f = f + normal * side * (2.5f + random.nextFloat() * 5.f)
                              + tangent * direction * (random.nextFloat() * 9.f - 3.f);
                        forks.lineTo(f);
                    }
                }
            }
            bolts.push_back(std::move(bolt));
        }
        if (reach < 1.f)
            heads.push_back(along(direction * length).first);
    }

    const Colour glow(0xff2a7dff), mid(0xff5cbcff), core(0xffe8f8ff);
    const auto pen = [](float width) { return juce::PathStrokeType(width, juce::PathStrokeType::curved,
                                                                   juce::PathStrokeType::rounded); };
    // Light spills in from every lit edge, strongest once the frame has closed, when the whole face flashes.
    {
        const auto glowIn = intensity * (.35f + .65f * reach * reach);
        if (reach >= 1.f)
        {
            g.setColour(Colour(0xff3d8cff).withAlpha(.16f * intensity));
            g.fillRoundedRectangle(frame, 5);
        }
        const auto depth = juce::jmin(40.f, juce::jmin(w, h) * .3f);
        const auto edge = [&g, &glow, glowIn](AreaF band, Point from, Point to)
        {
            ColourGradient wash(glow.withAlpha(juce::jmin(1.f, .75f * glowIn)), from.x, from.y, glow.withAlpha(0.f),
                                to.x, to.y, false);
            wash.addColour(.3, glow.withAlpha(.3f * glowIn));
            g.setGradientFill(wash);
            g.fillRect(band);
        };
        edge(frame.withHeight(depth), frame.getTopLeft(), frame.getTopLeft().translated(0, depth));
        edge(frame.withTrimmedTop(h - depth), frame.getBottomLeft(), frame.getBottomLeft().translated(0, -depth));
        edge(frame.withWidth(depth), frame.getTopLeft(), frame.getTopLeft().translated(depth, 0));
        edge(frame.withTrimmedLeft(w - depth), frame.getTopRight(), frame.getTopRight().translated(-depth, 0));
        g.setColour(Colour(0xff9ad9ff).withAlpha(juce::jmin(1.f, .6f * glowIn)));
        g.drawRoundedRectangle(frame.reduced(1), 5, 3);
    }
    for (size_t i = 0; i < bolts.size(); ++i)
    {
        const auto& bolt = bolts[i];
        const auto main = i % 3 == 0;
        g.setColour(glow.withAlpha(.12f * intensity));
        g.strokePath(bolt, pen(main ? 30.f : 16.f));
        g.setColour(glow.withAlpha(.22f * intensity));
        g.strokePath(bolt, pen(main ? 16.f : 8.f));
        g.setColour(mid.withAlpha(.5f * intensity));
        g.strokePath(bolt, pen(main ? 7.f : 3.5f));
        g.setColour(mid.brighter(.4f).withAlpha((main ? .95f : .65f) * intensity));
        g.strokePath(bolt, pen(main ? 3.2f : 1.8f));
        g.setColour(core.withAlpha(intensity));
        g.strokePath(bolt, pen(main ? 1.6f : .9f));
    }
    g.setColour(glow.withAlpha(.18f * intensity));
    g.strokePath(forks, pen(9.f));
    g.setColour(mid.withAlpha(.55f * intensity));
    g.strokePath(forks, pen(3.f));
    g.setColour(core.withAlpha(.95f * intensity));
    g.strokePath(forks, pen(1.f));

    // The arriving current flares where each arc is heading.
    for (const auto head : heads)
    {
        g.setGradientFill(ColourGradient(core.withAlpha(intensity), head.x, head.y,
                                         glow.withAlpha(0.f), head.x + 22.f, head.y, true));
        g.fillEllipse(circle(head, 22.f));
    }
}

void electricBloom(juce::Graphics& g, AreaF frame, float intensity)
{
    if (intensity <= .001f || frame.isEmpty())
        return;
    const auto area = frame.toNearestInt();
    const auto level = juce::jmin(1.f, intensity);
    // Wide haze, a strong halo and a hot rim, stacked (some twice) so the light floods the rack around the card.
    const juce::DropShadow haze(Colour(0xff1b5cff).withAlpha(level), 170, {});
    haze.drawForRectangle(g, area.expanded(30));
    haze.drawForRectangle(g, area.expanded(30));
    const juce::DropShadow halo(Colour(0xff2a7dff).withAlpha(level), 80, {});
    halo.drawForRectangle(g, area.expanded(12));
    halo.drawForRectangle(g, area.expanded(12));
    halo.drawForRectangle(g, area.expanded(12));
    juce::DropShadow(Colour(0xff5fb8ff).withAlpha(level), 32, {}).drawForRectangle(g, area.expanded(5));
    juce::DropShadow(Colour(0xff5fb8ff).withAlpha(level), 32, {}).drawForRectangle(g, area.expanded(5));
    juce::DropShadow(Colour(0xffd6f0ff).withAlpha(level), 10, {}).drawForRectangle(g, area.expanded(2));
}

void inspectorPlate(juce::Graphics& g, Area area, size_t effect)
{
    // The expanded panel of a card: the same finish, header and trim as the card, spread over a larger plate.
    // One per effect, as on the card itself (see face): this table was four short of the effect count, so Clutch,
    // Pigment, Sonic Cell and Riptide read a radius from past its end and their panels came up as ellipses.
    // One radius per effect. It was two short again when Paradox and Moodring were added, and a missing entry
    // here is not a crash but a zero: both panels came up with square corners while every other card's were
    // rounded. The static_assert is what stops the next card repeating it.
    static constexpr std::array<float, faceColours.size()> corners { 10.f, 16.f, 14.f, 7.f, 26.f, 12.f, 8.f, 18.f,
                                                                     13.f, 9.f, 15.f, 11.f, 17.f, 12.f, 14.f, 11.f,
                                                                     8.f, 13.f, 11.f, 12.f, 9.f, 15.f, 17.f,
                                                                     13.f, 16.f, 12.f, 14.f,
                                                                     13.f, 15.f,
                                                                     9.f, 18.f, 14.f, 11.f, 12.f };
    static_assert(corners.back() > 0.f, "every effect needs a corner radius; the last entry is still unset");
    const auto e = safeEffect(effect);
    const auto whole = area.toFloat().reduced(1);
    const auto radius = corners[e];
    const Colour colour(faceColours[e]);
    raised(g, whole, radius, colour.brighter(.12f), colour.darker(.22f), .25f);

    const auto face = whole.withTrimmedBottom(wall(whole));
    const auto shape = rounded(face, radius);
    // The header band is 64 px tall from the top of the plate; the inspector centres its heading row on it.
    const auto top = area.toFloat().getY();
    const auto split = top + 64.f;
    const auto headingLine = top + 32.f;
    const auto header = face.withBottom(split);
    const auto body = face.withTop(split);
    const auto bottomBand = face.withTop(face.getBottom() - 9);
    juce::Random random(static_cast<juce::int64>(0x1a5e00 + e));

    {
        const juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(shape);
        switch (e)
        {
            case 0: // Tape: cream enamel under a brushed aluminium header.
                brushedBand(g, header, Colour(0xffeef0f2), Colour(0xffa3a7ac), random);
                engravedRule(g, face.getX(), face.getRight(), split);
                g.setColour(Colour(0xff3a2f25).withAlpha(.4f));
                g.drawRoundedRectangle(body.reduced(9, 7), 7, 1);
                break;
            case 1: // Tremolo: red hammertone under black satin, with an engraved wave.
            {
                hammertone(g, body, random, 520);
                verticalFill(g, header, Colour(0xff2c2c2e), Colour(0xff111112));
                g.fillRect(header);
                chromeRule(g, face.getX(), face.getRight(), split);
                Path wave;
                const auto from = face.getCentreX() + 40, to = face.getRight() - 22;
                for (auto x = from; x <= to; x += 1.f)
                {
                    const Point p { x, bottomBand.getCentreY() - 2.f + 3.f * std::sin((x - from) * .12f) };
                    x == from ? wave.startNewSubPath(p) : wave.lineTo(p);
                }
                g.setColour(palette::cream.withAlpha(.5f));
                g.strokePath(wave, juce::PathStrokeType(1.3f));
                break;
            }
            case 2: // Saturation: grille-cloth weave, black glass header, gold piping.
            {
                crossHatch(g, body, 4.f, .06f);
                verticalFill(g, header, Colour(0xff241a11), Colour(0xff0a0705));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.09f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                const Colour gold(0xffd6a35c);
                g.setColour(gold);
                g.drawLine(face.getX(), split, face.getRight(), split, 1.8f);
                g.setColour(gold.withAlpha(.6f));
                g.drawLine(face.getX() + 12, face.getBottom() - 5, face.getRight() - 12, face.getBottom() - 5, 1.2f);
                break;
            }
            case 3: // Resampler and the shared panels: perforated lab box with a row of bit lamps.
            {
                dotGrid(g, body.reduced(10, 6), 6.f);
                verticalFill(g, header, Colour(0xff222a30), Colour(0xff12161a));
                g.fillRect(header);
                engravedRule(g, face.getX(), face.getRight(), split);
                static constexpr juce::uint16 bits = 0b1011010011010110;
                for (int i = 0; i < 16; ++i)
                {
                    const auto lit = (bits >> i & 1) != 0;
                    const auto cell = AreaF(5, 5).withCentre({ face.getRight() - 24.f - i * 9.f, bottomBand.getCentreY() - 1.f });
                    if (lit)
                    {
                        g.setColour(Colour(0xff7dff9c).withAlpha(.22f));
                        g.fillRoundedRectangle(cell.expanded(2.5f), 2);
                    }
                    g.setColour(lit ? Colour(0xff8dffaa) : Colour(0xff1d2a24));
                    g.fillRoundedRectangle(cell, 1);
                }
                break;
            }
            case 4: // Chorus: glossy orange, black capsule header and racing stripes round the corner.
            {
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.22f), 0, face.getY(),
                                                 Colours::transparentWhite, 0, face.getY() + face.getHeight() * .45f, false));
                g.fillRect(face);
                const auto capsule = header.reduced(10, 0).withTrimmedTop(headingLine - header.getY() - 25.f)
                                         .withBottom(headingLine + 25.f);
                g.setColour(Colour(0xff17130f));
                g.fillRoundedRectangle(capsule, capsule.getHeight() * .5f);
                g.setColour(Colours::white.withAlpha(.12f));
                g.drawRoundedRectangle(capsule.reduced(.5f), capsule.getHeight() * .5f, .8f);
                const std::array<Colour, 3> colours { Colour(0xff0a6fa8), Colour(0xff19c3e6), palette::cream };
                for (size_t k = 0; k < colours.size(); ++k)
                {
                    const auto o = 4.f + static_cast<float>(k) * 4.f;
                    const auto bend = juce::jmax(5.f, radius - o + 2.f);
                    Path stripe;
                    stripe.startNewSubPath(face.getCentreX(), face.getBottom() - o);
                    stripe.lineTo(face.getRight() - o - bend, face.getBottom() - o);
                    stripe.quadraticTo(face.getRight() - o, face.getBottom() - o, face.getRight() - o, face.getBottom() - o - bend);
                    stripe.lineTo(face.getRight() - o, split + 30);
                    g.setColour(colours[k]);
                    g.strokePath(stripe, juce::PathStrokeType(2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
                }
                break;
            }
            case 5: // Delay: plum echo unit with a chrome trim and fading repeats.
            {
                verticalFill(g, header, colour.darker(.55f), colour.darker(.8f));
                g.fillRect(header);
                engravedRule(g, face.getX(), face.getRight(), split);
                g.setColour(Colours::black.withAlpha(.4f));
                g.drawRoundedRectangle(face.reduced(4.5f).translated(0, 1), radius - 4, 1.3f);
                g.setColour(Colours::white.withAlpha(.3f));
                g.drawRoundedRectangle(face.reduced(4.5f), radius - 4, 1.3f);
                for (int i = 0; i < 9; ++i)
                {
                    const auto x = face.getRight() - 30.f - i * 11.f;
                    const auto width = 6.f - i * .5f;
                    Path dash;
                    dash.startNewSubPath(x + 3, bottomBand.getY());
                    dash.lineTo(x + 3 + width, bottomBand.getY());
                    dash.lineTo(x + width, bottomBand.getBottom() - 2);
                    dash.lineTo(x, bottomBand.getBottom() - 2);
                    dash.closeSubPath();
                    g.setColour(palette::stripeOrange.withAlpha(.85f - i * .09f));
                    g.fillPath(dash);
                }
                break;
            }
            case 6: // Reverse: olive field kit with rivets and a hazard band.
            {
                verticalFill(g, header, colour.darker(.45f), colour.darker(.75f));
                g.fillRect(header);
                engravedRule(g, face.getX(), face.getRight(), split);
                for (auto y = split + 16; y < face.getBottom() - 16; y += 28)
                {
                    rivet(g, { face.getX() + 7.5f, y }, 2.4f);
                    rivet(g, { face.getRight() - 7.5f, y }, 2.4f);
                }
                const auto hazard = bottomBand.withLeft(face.getCentreX());
                const juce::Graphics::ScopedSaveState band(g);
                g.reduceClipRegion(hazard.toNearestInt());
                g.setColour(Colour(0xffe8b923));
                g.fillRect(hazard);
                g.setColour(Colour(0xff161616));
                for (auto x = hazard.getX() - 10; x < hazard.getRight(); x += 12)
                {
                    Path stripe;
                    stripe.startNewSubPath(x, hazard.getBottom());
                    stripe.lineTo(x + 6, hazard.getBottom());
                    stripe.lineTo(x + 14, hazard.getY());
                    stripe.lineTo(x + 8, hazard.getY());
                    stripe.closeSubPath();
                    g.fillPath(stripe);
                }
                break;
            }
            case 8: // Stretch: indigo plate, amber LIVE rail and a spreading ruler along the bottom.
            {
                verticalFill(g, header, colour.darker(.5f), colour.darker(.8f));
                g.fillRect(header);
                engravedRule(g, face.getX(), face.getRight(), split);
                g.setColour(stretchAmber.withAlpha(.5f));
                g.fillRect(AreaF(face.getX() + 14, split + 3, face.getWidth() - 28, 1.4f));
                auto x = face.getCentreX();
                auto gap = 3.f;
                for (int n = 0; x < face.getRight() - 24.f; ++n)
                {
                    const auto major = n % 4 == 0;
                    g.setColour(palette::cream.withAlpha(major ? .7f : .4f));
                    g.fillRect(AreaF(x, bottomBand.getY() + 1, 1.2f, major ? 6.f : 3.5f));
                    x += gap;
                    gap *= 1.08f;
                }
                break;
            }
            case 9: // VHS: silver fascia over black plastic, the rainbow along the bottom.
            {
                brushedBand(g, body, colour.brighter(.08f), colour.darker(.35f), random);
                brushedBand(g, header, Colour(0xffd9dce0), Colour(0xff8b9096), random);
                chromeRule(g, face.getX(), face.getRight(), split, 2.f);
                const auto stripe = bottomBand.reduced(14, 2);
                for (size_t k = 0; k < vhsRainbow.size(); ++k)
                {
                    g.setColour(Colour(vhsRainbow[k]).withAlpha(.85f));
                    g.fillRect(stripe.withX(stripe.getX() + stripe.getWidth() * static_cast<float>(k) / 5.f)
                                   .withWidth(stripe.getWidth() / 5.f - 2.f));
                }
                break;
            }
            case 10: // Grain: emerald flake under a smoked header, a gold rule and a drift of particles.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff10261e), Colour(0xff050d0a));
                g.fillRect(header);
                goldRule(g, face.getX(), face.getRight(), split);
                particleTrail(g, bottomBand.reduced(14, 1), random);
                break;
            case 11: // Spectral: indigo flake under a smoked header, a chrome rule and a row of spectrum bars.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff15133a), Colour(0xff06051a));
                g.fillRect(header);
                chromeRule(g, face.getX(), face.getRight(), split, 2.f);
                spectrumBars(g, bottomBand.reduced(14, 1), random);
                break;
            case 13: // Resonator: ivory lacquer under a walnut header, a brass rule and a row of strings.
                verticalFill(g, body, colour.brighter(.08f), colour.darker(.08f));
                g.fillRect(body);
                verticalFill(g, header, Colour(0xff3a281c), Colour(0xff1e140d));
                g.fillRect(header);
                goldRule(g, face.getX(), face.getRight(), split);
                stringRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 14: // Vocoder: teal flake under a smoked header, an orange rule and a row of bands.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff0f1f26), Colour(0xff060d10));
                g.fillRect(header);
                orangeRule(g, face.getX(), face.getRight(), split);
                vocoderBars(g, bottomBand.reduced(14, 1), random);
                break;
            case 17: // Tonewheel: walnut flake, an amber rule and a row of small faders.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff24150c), Colour(0xff0e0804));
                g.fillRect(header);
                amberRule(g, face.getX(), face.getRight(), split);
                faderRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 18: // Slurry: swamp-green flake under a smoked header, a lime rule and a row of drips.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff0f1a09), Colour(0xff050802));
                g.fillRect(header);
                limeRule(g, face.getX(), face.getRight(), split);
                dripRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 19: // Clutch: oxblood flake under a smoked header, a cyan rule and a row of jaws.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff2a0a12), Colour(0xff0d0306));
                g.fillRect(header);
                cyanRule(g, face.getX(), face.getRight(), split);
                gripRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 23: // Paradox: acid flake under an ink header, an acid rule and a bar turning into a waveform.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff252b0e), Colour(0xff0e1105));
                g.fillRect(header);
                paradoxRule(g, face.getX(), face.getRight(), split);
                paradoxRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 25: // TIME DEBT: midnight flake under an ink header, a brass rule and the borrowed columns.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff152138), Colour(0xff05080f));
                g.fillRect(header);
                debtRule(g, face.getX(), face.getRight(), split);
                debtRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 26: // RICOCHET: steel-cyan flake under a deep header, a spark rule and the particle line.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff0d343e), Colour(0xff04161b));
                g.fillRect(header);
                ricochetRule(g, face.getX(), face.getRight(), split);
                ricochetRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 27: // FALSE MEMORY: violet flake under an ink header, a lilac rule and the displaced events.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff241c30), Colour(0xff0d0912));
                g.fillRect(header);
                memoryRule(g, face.getX(), face.getRight(), split);
                memoryRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 28: // MOLTING: chitin flake under a shell header, an amber rule and the successive moults.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff0c342b), Colour(0xff041512));
                g.fillRect(header);
                moltRule(g, face.getX(), face.getRight(), split);
                moltRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 29: // FERAL: rust flake under an ember header, its own rule and the coupled network.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff33150a), Colour(0xff150703));
                g.fillRect(header);
                feralRule(g, face.getX(), face.getRight(), split);
                feralRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 30: // ALLOY: steel flake under a navy header, its own rule and the interaction graph.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff14263a), Colour(0xff060c14));
                g.fillRect(header);
                alloyRule(g, face.getX(), face.getRight(), split);
                alloyRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 31: // Sway: slate flake under an indigo header, a rule brightest in the middle and the field.
                metalFlake(g, body, colour, random, 900);
                verticalFill(g, header, Colour(0xff232842), Colour(0xff0a0c16));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.12f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                swayRule(g, face.getX(), face.getRight(), split);
                swayField(g, bottomBand.reduced(14, 1), random);
                break;
            case 32: // Azimuth: brass flake under a dark header, its own rule and the correlation scale.
                metalFlake(g, body, colour, random, 1400);
                verticalFill(g, header, Colour(0xff2a2113), Colour(0xff0e0a04));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.12f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                azimuthRule(g, face.getX(), face.getRight(), split);
                azimuthRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 33: // Whiplash: rust flake under a scorched header, a rule that heats up and the bar below it.
                metalFlake(g, body, colour, random, 1500);
                verticalFill(g, header, Colour(0xff321608), Colour(0xff0e0603));
                g.fillRect(header);
                g.setGradientFill(ColourGradient(Colours::white.withAlpha(.12f), 0, header.getY(),
                                                 Colours::transparentWhite, 0, header.getCentreY(), false));
                g.fillRect(header);
                whipRule(g, face.getX(), face.getRight(), split);
                whipRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 24: // Moodring: plum flake under a near-black header, a glowing rule and the twelve classes.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff250d33), Colour(0xff0c0310));
                g.fillRect(header);
                moodRule(g, face.getX(), face.getRight(), split);
                moodRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 22: // Riptide: sea-foam flake under a deep header, a sea rule and a row of slid bands.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff11433d), Colour(0xff06211e));
                g.fillRect(header);
                tideRule(g, face.getX(), face.getRight(), split);
                tideRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 21: // Sonic Cell: scarlet flake under a smoked header, a coral rule and a row of learned cells.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff5e0f0b), Colour(0xff1c0403));
                g.fillRect(header);
                cellRule(g, face.getX(), face.getRight(), split);
                cellRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 20: // Pigment: ink-black flake under a smoked header, a hue-wheel rule and a row of paint chips.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff252a38), Colour(0xff080a0f));
                g.fillRect(header);
                spectrumRule(g, face.getX(), face.getRight(), split);
                chipRow(g, bottomBand.reduced(14, 1), random);
                break;
            case 16: // Distortion: black flake under a smoked header, a red rule and a row of saw teeth.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff0b0b0d), Colour(0xff020203));
                g.fillRect(header);
                redRule(g, face.getX(), face.getRight(), split);
                sawTeeth(g, bottomBand.reduced(14, 1), random);
                break;
            case 15: // Pitch: plum flake under a smoked header, a pink rule and a staircase of bars.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff2a0f23), Colour(0xff12060f));
                g.fillRect(header);
                pinkRule(g, face.getX(), face.getRight(), split);
                pitchSteps(g, bottomBand.reduced(14, 1), random);
                break;
            case 12: // Convolution: copper flake under a smoked header, a copper rule and an impulse trace.
                metalFlake(g, body, colour, random, 2600);
                verticalFill(g, header, Colour(0xff2a140c), Colour(0xff0d0604));
                g.fillRect(header);
                copperRule(g, face.getX(), face.getRight(), split);
                impulseTrace(g, bottomBand.reduced(14, 1), random);
                break;
            default: // Reverb: tolex body under a cream header, chrome rules.
                crossHatch(g, body, 3.f, .045f);
                verticalFill(g, header, Colour(0xfff2e7cd), Colour(0xffd3c29e));
                g.fillRect(header);
                chromeRule(g, face.getX(), face.getRight(), split);
                chromeRule(g, face.getCentreX(), face.getRight() - 14, face.getBottom() - 5, 2.5f);
                break;
        }
    }
    grain(g, shape, .55f);
    bevelEdge(g, face, whole, radius, .25f);

    const auto inset = 13.f;
    screw(g, face.getTopLeft().translated(inset, inset), 4.f, .4f);
    screw(g, face.getTopRight().translated(-inset, inset), 4.f, 1.1f);
    screw(g, face.getBottomLeft().translated(inset, -inset), 4.f, 2.1f);
    screw(g, face.getBottomRight().translated(-inset, -inset), 4.f, .9f);

    // Spec plate riveted into the header beside the close key, like the maker's badge on old gear, so it
    // never covers the controls below.
    // Right edge stops short of the close key; the plate is wide enough for the longest effect name.
    const auto badge = AreaF(236, 22).withCentre({ face.getRight() - 204.f, headingLine });
    g.setColour(Colours::black.withAlpha(.45f));
    g.fillRoundedRectangle(badge.translated(.8f, 1.6f), 3);
    verticalFill(g, badge, Colour(0xffeef0f2), Colour(0xff979ca2));
    g.fillRoundedRectangle(badge, 3);
    g.setColour(Colours::white.withAlpha(.6f));
    g.drawLine(badge.getX() + 3, badge.getY() + 1.f, badge.getRight() - 3, badge.getY() + 1.f, .8f);
    g.setColour(Colours::black.withAlpha(.25f));
    g.drawRoundedRectangle(badge.reduced(3.5f), 1.5f, .7f);
    g.setColour(Colours::black.withAlpha(.6f));
    g.drawRoundedRectangle(badge, 3, .9f);
    rivet(g, { badge.getX() + 8, badge.getCentreY() }, 2.3f);
    rivet(g, { badge.getRight() - 8, badge.getCentreY() }, 2.3f);
    const auto model = juce::String("FLIPMATIK  ") + juce::String(effectName(e)).toUpperCase() + "  CT-0" + juce::String(e + 1);
    // Centred on the letters' own outline between the rivets, not on font metrics, so it sits level in the plate.
    juce::GlyphArrangement glyphs;
    glyphs.addLineOfText(readoutFont(11.f), model, 0, 0);
    Path letters;
    glyphs.createPath(letters);
    const auto ink = letters.getBounds();
    const auto room = badge.reduced(16, 0);
    letters.applyTransform(juce::AffineTransform::translation(room.getCentreX() - ink.getCentreX(),
                                                              room.getCentreY() - ink.getCentreY()));
    g.setColour(Colours::white.withAlpha(.55f));
    g.fillPath(letters, juce::AffineTransform::translation(0, .8f));
    g.setColour(Colour(0xff23282c));
    g.fillPath(letters);
}

void seatedCartridge(juce::Graphics& g, Area area, size_t effect, float opacity)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.beginTransparencyLayer(opacity);
    const auto bounds = area.toFloat();
    shell(g, bounds, .3f);
    const auto window = AreaF(bounds.getX() + bounds.getWidth() * .045f, bounds.getY() + bounds.getHeight() * .31f,
                              bounds.getWidth() * .91f, bounds.getHeight() * .62f);
    label(g, window, effect);

    // Small cartridges (the shelf) keep their name readable; seated ones are large enough not to need it.
    const auto size = juce::jmax(10.5f, window.getHeight() * .27f);
    const auto typeface = font(size, true);
    const auto textWidth = juce::GlyphArrangement::getStringWidth(typeface, effectName(effect));
    const auto tagHeight = juce::jmax(window.getHeight() * .3f, size + 2.5f);
    const AreaF tag(window.getX() + window.getWidth() * .05f, window.getBottom() - window.getHeight() * .08f - tagHeight,
                    juce::jmin(textWidth + size * 1.5f, window.getWidth() * .9f), tagHeight);
    g.setColour(Colour(0xff1a1715).withAlpha(.92f));
    g.fillRoundedRectangle(tag, tag.getHeight() * .22f);
    italicText(g, effectName(effect), typeface, tag, juce::Justification::centred, palette::cream);
    g.endTransparencyLayer();
}

void shelfCartridge(juce::Graphics& g, Area area, size_t effect, float opacity)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.beginTransparencyLayer(opacity);
    const auto bounds = area.toFloat();
    shell(g, bounds, .24f);
    const auto window = AreaF(bounds.getX() + bounds.getWidth() * .07f, bounds.getY() + bounds.getHeight() * .25f,
                              bounds.getWidth() * .86f, bounds.getHeight() * .66f);
    label(g, window, effect);

    const juce::Graphics::ScopedSaveState clip(g);
    g.reduceClipRegion(rounded(window, window.getHeight() * .06f));
    const auto band = window.withTop(window.getBottom() - window.getHeight() * .3f);
    g.setColour(Colour(0xfff7e0c0));
    g.fillRect(band);
    g.setColour(Colours::black.withAlpha(.25f));
    g.drawHorizontalLine(juce::roundToInt(band.getY()), band.getX(), band.getRight());
    const auto stripeBand = band.withLeft(band.getRight() - band.getWidth() * .3f).withTrimmedTop(band.getHeight() * .45f);
    stripes(g, stripeBand.withWidth(stripeBand.getWidth() + 4), stripeBand.getHeight());
    italicText(g, effectName(effect), font(band.getHeight() * .72f, true),
               band.withTrimmedLeft(band.getWidth() * .06f).withTrimmedRight(band.getWidth() * .3f),
               juce::Justification::centredLeft, Colour(0xff17130f));
}

void knob(juce::Graphics& g, Point c, float diameter, float angle, size_t effect)
{
    const auto r = diameter * .47f;
    const auto line = juce::jmax(1.3f, diameter * .036f);
    const Colour paint(0xffeceae4);

    switch (safeEffect(effect))
    {
        case 0: // Tape: black skirt stepped up to a turned aluminium cap.
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff2b2c2f));
            matte(g, c, r - 1.6f, Colour(0xff1c1d1f));
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .7f, r * .92f, line, paint);
            capShadow(g, c, r * .6f);
            chamfer(g, c, r * .6f, Colour(0xff232426));
            turned(g, c, r * .5f, Colour(0xff6c7075), Colour(0xfff4f5f6));
            edgeLight(g, c, r * .5f, .8f);
            break;

        case 1: // Tremolo: knurled ring around a raised cap with a white dot.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff2a2b2e));
            matte(g, c, r - 1.4f, Colour(0xff1b1c1e));
            const auto teeth = 56;
            for (int i = 0; i < teeth; ++i)
            {
                const auto a = angle + twoPi * static_cast<float>(i) / teeth;
                const auto facing = .5f + .5f * std::cos(a + .8f); // Teeth facing the lamp catch more light.
                g.setColour(i % 2 == 0 ? Colours::white.withAlpha(.05f + .12f * facing) : Colours::black.withAlpha(.45f));
                g.drawLine(juce::Line<float>(polar(c, r * .8f, a), polar(c, r - 1.4f, a)), .9f);
            }
            edgeLight(g, c, r, .8f);
            capShadow(g, c, r * .74f);
            chamfer(g, c, r * .74f, Colour(0xff303134));
            matte(g, c, r * .74f - 1.2f, Colour(0xff1e1f21));
            edgeLight(g, c, r * .74f);
            indexDot(g, c, angle, r * .5f, juce::jmax(1.6f, diameter * .05f), paint);
            break;
        }

        case 2: // Saturation: solid turned copper.
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff7a4523));
            turned(g, c, r - 1.4f, Colour(0xff4a230e), Colour(0xffffcf9f));
            edgeLight(g, c, r, 1.2f);
            indexLine(g, c, angle, r * .58f, r * .88f, line, Colour(0xff2a1406));
            break;

        case 3: // Resampler: knurled chrome dome.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff8a8e92));
            const auto teeth = 64;
            for (int i = 0; i < teeth; ++i)
            {
                const auto a = angle + twoPi * static_cast<float>(i) / teeth;
                g.setColour(i % 2 == 0 ? Colours::white.withAlpha(.45f) : Colours::black.withAlpha(.5f));
                g.drawLine(juce::Line<float>(polar(c, r * .86f, a), polar(c, r - .6f, a)), .9f);
            }
            chromeDome(g, c, r * .86f);
            indexLine(g, c, angle, r * .45f, r * .8f, line, Colour(0xff1d1f22));
            break;
        }

        case 4: // Chorus: pointer ("chicken head") knob with a chrome hub.
        {
            const auto body = r * .86f;
            const auto tip = r * 1.04f;
            const auto spread = std::acos(body / tip);
            Path shape;
            shape.addCentredArc(c.x, c.y, body, body, 0, angle + spread, angle + twoPi - spread, true);
            shape.lineTo(polar(c, tip, angle));
            shape.closeSubPath();

            contactShadow(g, c, body * 1.08f);
            const auto bounds = shape.getBounds();
            g.setGradientFill(ColourGradient(Colour(0xff4a4b4f), bounds.getX(), bounds.getY(),
                                             Colour(0xff0e0e0f), bounds.getRight(), bounds.getBottom(), false));
            g.fillPath(shape);
            const auto inset = juce::AffineTransform::scale(.9f, .9f, c.x, c.y);
            g.setGradientFill(ColourGradient(Colour(0xff2a2b2e), c.x - r * .5f, c.y - r * .6f,
                                             Colour(0xff151618), c.x + r * .6f, c.y + r * .7f, false));
            g.fillPath(shape, inset);
            g.setColour(Colours::white.withAlpha(.18f));
            g.strokePath(shape, juce::PathStrokeType(.8f), inset);

            // Recessed well with a polished hub and a centre screw.
            const auto well = r * .4f;
            g.setGradientFill(ColourGradient(Colour(0xff050506), c.x, c.y - well, Colour(0xff2a2b2e), c.x, c.y + well, false));
            g.fillEllipse(circle(c, well));
            capShadow(g, c, well * .7f);
            turned(g, c, well * .66f, Colour(0xff55595e), Colour(0xffffffff), 1.2f);
            g.setColour(Colour(0xff26282b));
            g.fillEllipse(circle(c, well * .18f));
            indexLine(g, c, angle, r * .55f, r * .88f, line, paint);
            break;
        }

        case 5: // Delay: wide skirt under a small cap, index painted on the skirt.
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff2c2d30));
            matte(g, c, r - 1.5f, Colour(0xff1d1e20));
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .5f, r * .92f, line, paint);
            capShadow(g, c, r * .56f);
            chamfer(g, c, r * .56f, Colour(0xff45474b));
            matte(g, c, r * .56f - 1.2f, Colour(0xff2d2e31));
            edgeLight(g, c, r * .56f);
            break;

        case 6: // Reverse: polished chrome bezel around a dished black face with an amber dot.
            contactShadow(g, c, r);
            turned(g, c, r, Colour(0xff2c2e31), Colour(0xffffffff), 1.35f);
            g.setColour(Colours::black.withAlpha(.6f));
            g.drawEllipse(circle(c, r - .35f), .7f);
            g.setColour(Colour(0xff0b0b0c));
            g.fillEllipse(circle(c, r * .84f));
            matte(g, c, r * .82f, Colour(0xff1e1f21), true);
            indexDot(g, c, angle, r * .66f, juce::jmax(1.5f, diameter * .045f), Colour(0xfff0a43c));
            break;

        case 8: // Stretch: knurled black skirt, amber index and a small turned brass cap.
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff26252e));
            matte(g, c, r - 1.5f, Colour(0xff17161d));
            g.setColour(Colours::white.withAlpha(.07f));
            for (int k = 0; k < 36; ++k)
            {
                const auto a = static_cast<float>(k) * MathConstants<float>::twoPi / 36.f;
                g.drawLine(juce::Line<float>(polar(c, r * .8f, a), polar(c, r - 1.8f, a)), .6f);
            }
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .62f, r * .93f, line, stretchAmber);
            capShadow(g, c, r * .5f);
            turned(g, c, r * .5f, Colour(0xff6b5320), Colour(0xffe9cf86), 1.1f);
            break;

        case 9: // VHS: a ribbed black jog wheel with a brushed silver centre and a red index.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff222428));
            matte(g, c, r - 1.4f, Colour(0xff15171a));
            for (int k = 0; k < 28; ++k)
            {
                const auto a = static_cast<float>(k) * MathConstants<float>::twoPi / 28.f;
                g.setColour(Colours::white.withAlpha(.1f));
                g.drawLine(juce::Line<float>(polar(c, r * .74f, a), polar(c, r - 1.5f, a)), .8f);
            }
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .58f, r * .92f, line, Colour(0xffff4a3d));
            capShadow(g, c, r * .5f);
            turned(g, c, r * .48f, Colour(0xff5d6166), Colour(0xffe9ecef));
            break;
        }

        case 10: // Grain: a black skirt with a cream index under a gold metal-flake cap.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff1d2522));
            matte(g, c, r - 1.5f, Colour(0xff121816));
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .6f, r * .92f, line, paint);
            capShadow(g, c, r * .52f);
            turned(g, c, r * .52f, Colour(0xff6b5320), Colour(0xfff0d68a), 1.1f);
            juce::Random flakes(0x9a17);
            for (int k = 0; k < 18; ++k)
            {
                const auto p = polar(c, r * .45f * std::sqrt(flakes.nextFloat()), flakes.nextFloat() * MathConstants<float>::twoPi);
                g.setColour(Colours::white.withAlpha(.15f + .4f * flakes.nextFloat()));
                g.fillRect(AreaF(p.x, p.y, .8f, .8f));
            }
            break;
        }

        case 11: // Spectral: a black-violet skirt with an ice index under a violet brushed cap.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff211f3c));
            matte(g, c, r - 1.5f, Colour(0xff121127));
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .6f, r * .92f, line, spectralIce);
            capShadow(g, c, r * .52f);
            turned(g, c, r * .52f, Colour(0xff3b2f86), Colour(0xffb7a8ff), 1.1f);
            break;
        }

        case 13: // Resonator: a walnut skirt with a cream index under a turned brass cap.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff3a281c));
            matte(g, c, r - 1.5f, Colour(0xff21160f));
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .6f, r * .92f, line, palette::cream);
            capShadow(g, c, r * .52f);
            turned(g, c, r * .52f, Colour(0xff7a5a22), Colour(0xfff0d68a), 1.1f);
            break;
        }

        case 14: // Vocoder: a dark teal skirt with an orange index under a smoked steel cap.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff1d3138));
            matte(g, c, r - 1.5f, Colour(0xff0e1a1f));
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .6f, r * .92f, line, vocoderOrange);
            capShadow(g, c, r * .52f);
            turned(g, c, r * .52f, Colour(0xff2c3e44), Colour(0xff9fb8bf), 1.1f);
            break;
        }

        case 17: // Tonewheel: a walnut skirt with an ivory index under a brass cap.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff3d2616));
            matte(g, c, r - 1.5f, Colour(0xff1d1109));
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .6f, r * .92f, line, tonewheelIvory);
            capShadow(g, c, r * .52f);
            turned(g, c, r * .52f, Colour(0xff7a5a22), Colour(0xffe9cf86), 1.1f);
            break;
        }

        case 18: // Slurry: a swamp-green skirt with a lime index under a dark steel cap.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff2c3d1c));
            matte(g, c, r - 1.5f, Colour(0xff111a0b));
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .6f, r * .92f, line, slurryLime);
            capShadow(g, c, r * .52f);
            turned(g, c, r * .52f, Colour(0xff39402f), Colour(0xffb8c2a6), 1.1f);
            break;
        }

        case 19: // Clutch: an oxblood skirt with a cyan index under a brushed nickel cap.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff4a1420));
            matte(g, c, r - 1.5f, Colour(0xff1d070c));
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .6f, r * .92f, line, clutchCyan);
            capShadow(g, c, r * .52f);
            turned(g, c, r * .52f, Colour(0xff3a3e40), Colour(0xffc6d2d4), 1.1f);
            break;
        }
        case 23: // Paradox: a square cap on an acid disc -- a knob that looks like a grid rather than a dial.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xffd7e26a));
            matte(g, c, r - 1.5f, Colour(0xff9aa632));
            edgeLight(g, c, r);
            // Four flats, turned on the diagonal: at a glance it says rhythm and grid, which is the card's
            // whole trick -- the groove heard as a waveform.
            facetedSkirt(g, c, r * .72f, 4, angle + .785f, Colour(0xffb8c445));
            capShadow(g, c, r * .3f);
            turned(g, c, r * .3f, Colour(0xff3a3e40), Colour(0xffc6d2d4), 1.1f);
            indexLine(g, c, angle, r * .34f, r * .94f, line, paradoxInk);
            break;
        }
        case 25: // TIME DEBT: a watch crown -- a finely milled ring around a sunken dial with its own ticks.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff4a5f88));
            matte(g, c, r - 1.4f, Colour(0xff16233d));
            milledEdge(g, c, r - 1.f, angle, 72, .16f);
            edgeLight(g, c, r, .8f);
            capShadow(g, c, r * .68f);
            matte(g, c, r * .68f, Colour(0xff0f1a2e), true);
            // Twelve ticks around the sunken face, the one the knob points at lit: the hour it owes.
            for (int tick = 0; tick < 12; ++tick)
            {
                const auto a = angle + twoPi * static_cast<float>(tick) / 12.f;
                const auto lit = tick == 0;
                g.setColour(lit ? debtBrass : debtBrass.withAlpha(.25f));
                g.drawLine(juce::Line<float>(polar(c, r * (lit ? .36f : .5f), a), polar(c, r * .62f, a)),
                           lit ? juce::jmax(1.3f, diameter * .035f) : .8f);
            }
            g.setColour(debtBrass.withAlpha(.8f));
            g.fillEllipse(circle(c, juce::jmax(1.2f, diameter * .03f)));
            break;
        }
        case 26: // RICOCHET: a chrome ball bearing sunk in a steel-cyan collar, with a spark for an index.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff64c0d6));
            matte(g, c, r - 1.5f, Colour(0xff17414c), true);
            edgeLight(g, c, r);
            // The ball sits off centre, towards where the knob points, so the whole thing reads as a bearing
            // that has rolled rather than as a cap with a line on it.
            const auto ball = polar(c, r * .22f, angle);
            capShadow(g, ball, r * .56f);
            chromeDome(g, ball, r * .56f);
            indexDot(g, c, angle, r * .74f, juce::jmax(1.7f, diameter * .055f), ricochetSpark);
            edgeLight(g, ball, r * .56f, .7f);
            break;
        }
        case 27: // FALSE MEMORY: a soft rubber dome, no metal anywhere, with a dimple pressed into it.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff6d5f80));
            matte(g, c, r - 1.4f, Colour(0xff584a68));
            // A rubber cap has no hard edge: it just swells out of the skirt.
            ColourGradient soft(Colour(0xff8e7fa6), c.x - r * .4f, c.y - r * .45f,
                                Colour(0xff40354e), c.x + r * .5f, c.y + r * .7f, true);
            g.setGradientFill(soft);
            g.fillEllipse(circle(c, r * .78f));
            g.setColour(Colours::white.withAlpha(.10f));
            g.fillEllipse(circle(c.translated(-r * .22f, -r * .26f), r * .3f));
            // The index is a dimple rather than a painted line: a dark press with a lit lower lip.
            const auto dimple = polar(c, r * .5f, angle);
            g.setColour(Colours::black.withAlpha(.5f));
            g.fillEllipse(circle(dimple, juce::jmax(1.6f, diameter * .055f)));
            g.setColour(memoryLilac.withAlpha(.75f));
            g.fillEllipse(circle(dimple.translated(0, -.5f), juce::jmax(1.1f, diameter * .035f)));
            break;
        }
        case 28: // MOLTING: three stepped shells, each a little narrower than the last, as something shed.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff4fae98));
            matte(g, c, r - 1.5f, Colour(0xff0f463a));
            edgeLight(g, c, r);
            // Each shell is turned a little further round than the one under it, so the steps spiral.
            for (int shell = 0; shell < 3; ++shell)
            {
                const auto step = r * (.82f - .19f * static_cast<float>(shell));
                const auto turn = angle + .22f * static_cast<float>(shell);
                capShadow(g, c, step);
                chamfer(g, c, step, Colour(0xff2f7a68).brighter(.08f * static_cast<float>(shell)));
                matte(g, c, step - 1.1f, Colour(0xff17584a).brighter(.1f * static_cast<float>(shell)));
                // The lip of each shell, lit where it stands away from the one below.
                Path lip;
                lip.addCentredArc(c.x, c.y, step - .6f, step - .6f, 0, turn - 1.5f, turn + 1.2f, true);
                g.setColour(moltAmber.withAlpha(.18f + .1f * static_cast<float>(shell)));
                g.strokePath(lip, juce::PathStrokeType(1.f));
            }
            indexLine(g, c, angle, r * .18f, r * .62f, line, moltAmber);
            break;
        }
        case 29: // FERAL: a rusted bolt head, six flats and a screwdriver slot where the index would be.
        {
            contactShadow(g, c, r);
            facetedSkirt(g, c, r, 6, angle, Colour(0xff8d4320));
            // Rust: a scatter of dark pits that stays put, because it belongs to the knob and not to the frame.
            juce::Random pitting(0x3ea7);
            for (int k = 0; k < 26; ++k)
            {
                const auto p = polar(c, r * .82f * std::sqrt(pitting.nextFloat()),
                                     pitting.nextFloat() * twoPi + angle);
                g.setColour(Colour(0xff35170a).withAlpha(.2f + .4f * pitting.nextFloat()));
                g.fillEllipse(AreaF(p.x, p.y, .9f + pitting.nextFloat(), .9f + pitting.nextFloat()));
            }
            capShadow(g, c, r * .56f);
            chamfer(g, c, r * .56f, Colour(0xff703420));
            matte(g, c, r * .56f - 1.f, Colour(0xff4a1f0d));
            // The slot: cut right across the head, dark with a lit lower edge, and glowing at the pointing end.
            const auto across = juce::Line<float>(polar(c, r * .5f, angle), polar(c, r * .5f, angle + pi));
            g.setColour(Colours::black.withAlpha(.8f));
            g.drawLine(across, juce::jmax(2.f, diameter * .07f));
            g.setColour(Colour(0xff9c6b4a).withAlpha(.5f));
            g.drawLine(juce::Line<float>(across.getStart().translated(0, .8f), across.getEnd().translated(0, .8f)),
                       juce::jmax(1.f, diameter * .025f));
            indexDot(g, c, angle, r * .5f, juce::jmax(1.4f, diameter * .042f), feralEmber);
            break;
        }
        case 30: // ALLOY: two metals in one knob, meeting on the line the knob points along.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff6f9ec0));
            // Each half is its own metal; the seam between them is the index, which is the card's whole idea.
            for (int half = 0; half < 2; ++half)
            {
                Path side;
                side.addCentredArc(c.x, c.y, r - 1.4f, r - 1.4f, 0, angle + (half == 0 ? 0.f : pi),
                                   angle + (half == 0 ? pi : twoPi), true);
                side.closeSubPath();
                const auto cold = half == 0;
                g.setGradientFill(ColourGradient(cold ? Colour(0xff9fc4dd) : Colour(0xffd8b27a),
                                                 c.x - r * .6f, c.y - r * .6f,
                                                 cold ? Colour(0xff26425a) : Colour(0xff6b4a21),
                                                 c.x + r * .6f, c.y + r * .7f, false));
                g.fillPath(side);
            }
            g.setColour(Colours::black.withAlpha(.55f));
            g.drawLine(juce::Line<float>(polar(c, r - 1.4f, angle), polar(c, r - 1.4f, angle + pi)), 1.4f);
            g.setColour(alloySteel.withAlpha(.9f));
            g.drawLine(juce::Line<float>(polar(c, r * .25f, angle), polar(c, r * .9f, angle)),
                       juce::jmax(1.2f, diameter * .03f));
            edgeLight(g, c, r);
            capShadow(g, c, r * .3f);
            chromeDome(g, c, r * .3f);
            break;
        }
        case 24: // Moodring: a cut jewel in a plum setting, its facets catching the light as it turns.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff8f55ab));
            matte(g, c, r - 1.5f, Colour(0xff3d1854), true);
            edgeLight(g, c, r);
            // Eight claws hold the stone, as a ring's setting does.
            for (int claw = 0; claw < 8; ++claw)
            {
                const auto a = angle + twoPi * static_cast<float>(claw) / 8.f;
                g.setColour(Colour(0xffd9b7ea).withAlpha(.25f + .3f * (.5f + .5f * std::cos(a + .8f))));
                g.drawLine(juce::Line<float>(polar(c, r * .58f, a), polar(c, r * .88f, a)), 1.1f);
            }
            capShadow(g, c, r * .6f);
            // The stone: eight facets, each a different depth of the same colour, so turning it flashes.
            for (int facet = 0; facet < 8; ++facet)
            {
                const auto a0 = angle + twoPi * static_cast<float>(facet) / 8.f;
                const auto a1 = angle + twoPi * static_cast<float>(facet + 1) / 8.f;
                Path wedge;
                wedge.startNewSubPath(c);
                wedge.lineTo(polar(c, r * .6f, a0));
                wedge.lineTo(polar(c, r * .6f, a1));
                wedge.closeSubPath();
                const auto facing = .5f + .5f * std::cos((a0 + a1) * .5f + 2.2f);
                g.setColour(Colour(0xff6a2b8c).interpolatedWith(moodGlow, .25f + .6f * facing));
                g.fillPath(wedge);
            }
            g.setColour(Colours::white.withAlpha(.45f));
            g.fillEllipse(circle(c.translated(-r * .12f, -r * .14f), r * .09f));
            indexDot(g, c, angle, r * .74f, juce::jmax(1.5f, diameter * .045f), moodGlow);
            break;
        }
        case 22: // Riptide: a scalloped rim like water seen from above, over a dished face.
        {
            contactShadow(g, c, r);
            scallopedSkirt(g, c, r, 8, angle, Colour(0xff8fbfb2));
            matte(g, c, r * .76f, Colour(0xff355a52), true);
            // Three rings running out from the middle: the bands leaving at their own speeds.
            for (int ring = 1; ring <= 3; ++ring)
            {
                g.setColour(Colour(0xffdff2ec).withAlpha(.1f + .06f * static_cast<float>(ring)));
                g.drawEllipse(circle(c, r * (.2f + .17f * static_cast<float>(ring))), .9f);
            }
            edgeLight(g, c, r * .76f, .7f);
            indexLine(g, c, angle, r * .24f, r * .72f, line, riptideDeep);
            break;
        }
        case 21: // Sonic Cell: a hexagonal scarlet cell with a bone dome growing out of the middle of it.
        {
            contactShadow(g, c, r);
            facetedSkirt(g, c, r, 6, angle + .26f, Colour(0xff9c201a));
            capShadow(g, c, r * .6f);
            // The dome is bone rather than chrome: this card is alive, not machined.
            ColourGradient bone(Colour(0xfffcf4ea), c.x - r * .25f, c.y - r * .3f,
                                Colour(0xff8d7366), c.x + r * .45f, c.y + r * .55f, true);
            g.setGradientFill(bone);
            g.fillEllipse(circle(c, r * .6f));
            // A nucleus, off centre, pointing where the knob points.
            const auto nucleus = polar(c, r * .22f, angle);
            g.setColour(Colour(0xff6c0d09).withAlpha(.55f));
            g.fillEllipse(circle(nucleus, r * .17f));
            g.setColour(cellCoral.withAlpha(.9f));
            g.fillEllipse(circle(nucleus, r * .09f));
            edgeLight(g, c, r * .6f, .8f);
            break;
        }
        case 20: // Pigment: the hue wheel itself, as the knob's rim, under a smoked glass cap.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff252a38));
            // The rim is the spectrum, turning with the knob: where it points is the colour it is reading.
            constexpr int wedges = 48;
            for (int i = 0; i < wedges; ++i)
            {
                const auto a0 = angle + twoPi * static_cast<float>(i) / wedges;
                const auto a1 = angle + twoPi * static_cast<float>(i + 1) / wedges;
                Path wedge;
                wedge.startNewSubPath(polar(c, r * .62f, a0));
                wedge.lineTo(polar(c, r - 1.2f, a0));
                wedge.lineTo(polar(c, r - 1.2f, a1));
                wedge.lineTo(polar(c, r * .62f, a1));
                wedge.closeSubPath();
                const auto shade = .5f + .5f * std::cos((a0 + a1) * .5f + 2.4f);
                g.setColour(spectrumColour(static_cast<float>(i) / wedges).withMultipliedBrightness(.55f + .5f * shade));
                g.fillPath(wedge);
            }
            edgeLight(g, c, r);
            capShadow(g, c, r * .62f);
            // Smoked glass over the middle, so the wheel reads as something under the cap rather than painted on.
            g.setGradientFill(ColourGradient(Colour(0xff2b3040), c.x - r * .25f, c.y - r * .3f,
                                             Colour(0xff0b0d14), c.x + r * .4f, c.y + r * .5f, true));
            g.fillEllipse(circle(c, r * .62f));
            g.setColour(Colours::white.withAlpha(.12f));
            g.fillEllipse(circle(c.translated(-r * .2f, -r * .24f), r * .2f));
            indexLine(g, c, angle, r * .24f, r * .58f, line,
                      spectrumColour(juce::jlimit(0.f, 1.f, (angle + 2.4f) / 4.8f)));
            break;
        }
        case 16: // Distortion: a black skirt with a red index under a scorched steel cap.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff2a2a2e));
            matte(g, c, r - 1.5f, Colour(0xff0e0e10));
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .6f, r * .92f, line, destructorRed);
            capShadow(g, c, r * .52f);
            turned(g, c, r * .52f, Colour(0xff3b3b40), Colour(0xffb9b9c0), 1.1f);
            break;
        }

        case 15: // Pitch: a dark plum skirt with a pink index under a polished silver cap.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff3a1a31));
            matte(g, c, r - 1.5f, Colour(0xff1d0c19));
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .6f, r * .92f, line, pitchPink);
            capShadow(g, c, r * .52f);
            turned(g, c, r * .52f, Colour(0xff4a3a47), Colour(0xffd9c7d4), 1.1f);
            break;
        }

        case 12: // Convolution: a dark brown skirt with a warm index under a burnished copper cap.
        {
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff33211a));
            matte(g, c, r - 1.5f, Colour(0xff1c120e));
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .6f, r * .92f, line, convolutionGlow);
            capShadow(g, c, r * .52f);
            turned(g, c, r * .52f, Colour(0xff7a3f1c), Colour(0xfff3b583), 1.1f);
            break;
        }

        default: // Reverb: broad teal anodised disc with a long index line.
            contactShadow(g, c, r);
            chamfer(g, c, r, Colour(0xff2a4447));
            matte(g, c, r - 1.5f, Colour(0xff1b3134));
            for (float ring = r - 2.5f; ring > 2.f; ring -= 1.2f)
            {
                g.setColour(Colours::white.withAlpha(.018f));
                g.drawEllipse(circle(c, ring), .5f);
            }
            edgeLight(g, c, r);
            indexLine(g, c, angle, r * .2f, r * .88f, line, paint);
            break;
    }
}

void knobShadow(juce::Graphics& g, Point centre, float diameter)
{
    const auto r = diameter * .47f;
    // Ambient occlusion spread wide around the base.
    const auto ambient = centre.translated(r * .12f, r * .25f);
    g.setGradientFill(ColourGradient(Colours::black.withAlpha(.32f), ambient.x, ambient.y,
                                     Colours::transparentBlack, ambient.x + r * 1.75f, ambient.y, true));
    g.fillEllipse(circle(ambient, r * 1.75f));
    // Cast shadow: a soft copy of the knob pushed away from the lamp in the upper left.
    const auto cast = centre.translated(r * .5f, r * .62f);
    ColourGradient shade(Colours::black.withAlpha(.75f), cast.x, cast.y, Colours::transparentBlack, cast.x + r * 1.6f, cast.y, true);
    shade.addColour(.55, Colours::black.withAlpha(.68f));
    shade.addColour(.76, Colours::black.withAlpha(.32f));
    shade.addColour(.9, Colours::black.withAlpha(.09f));
    g.setGradientFill(shade);
    g.fillEllipse(circle(cast, r * 1.6f));
}

void seatShadow(juce::Graphics& g, Area cavity)
{
    const auto area = cavity.toFloat();
    const juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(cavity);
    g.setGradientFill(ColourGradient(Colours::black.withAlpha(.7f), 0, area.getY(),
                                     Colours::transparentBlack, 0, area.getY() + 12.f, false));
    g.fillRect(area);
    for (const auto& [from, to] : { std::pair { area.getX(), area.getX() + 7.f },
                                    std::pair { area.getRight(), area.getRight() - 7.f } })
    {
        g.setGradientFill(ColourGradient(Colours::black.withAlpha(.45f), from, 0, Colours::transparentBlack, to, 0, false));
        g.fillRect(area);
    }
}

// ---------------------------------------------------------------- controls

void key(juce::Graphics& g, Key face, Area area, float opacity)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.setOpacity(opacity);
    auto body = fit(area.toFloat(), keyAspect(face)).reduced(1.f);
    // The side wall hangs below the key's face; drop the body by half of it so the face, not the body, is centred.
    body = body.translated(0, wall(body) * .5f);
    const auto radius = juce::jmin(body.getWidth(), body.getHeight()) * .2f;
    raised(g, body, radius, Colour(0xff434446), Colour(0xff151617), .2f);
    const auto cap = body.withTrimmedBottom(wall(body));
    const auto inner = cap.reduced(cap.getHeight() * .12f);
    const auto ink = palette::cream;
    const auto stroke = juce::jmax(1.4f, cap.getHeight() * .1f);
    const juce::PathStrokeType pen(stroke, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded);
    g.setColour(ink);
    switch (face)
    {
        case Key::generate:
        {
            centredText(g, "Generate", font(cap.getHeight() * .5f, true),
                        cap.withTrimmedBottom(cap.getHeight() * .22f), ink);
            const auto bar = AreaF(cap.getWidth() * .7f, juce::jmax(2.f, cap.getHeight() * .1f))
                                 .withCentre({ cap.getCentreX(), cap.getBottom() - cap.getHeight() * .22f });
            g.setColour(palette::amber.withAlpha(.18f));
            g.fillRoundedRectangle(bar.expanded(4.f, 3.f), 4.f);
            g.setColour(palette::amber.withAlpha(.3f));
            g.fillRoundedRectangle(bar.expanded(2.f, 1.5f), 3.f);
            g.setColour(palette::amber);
            g.fillRoundedRectangle(bar, 1.5f);
            break;
        }
        case Key::previous:
        case Key::next:
        {
            const auto c = cap.getCentre();
            const auto s = cap.getHeight() * .2f;
            const auto dir = face == Key::previous ? 1.f : -1.f;
            Path chevron;
            chevron.startNewSubPath(c.x + s * .5f * dir, c.y - s);
            chevron.lineTo(c.x - s * .5f * dir, c.y);
            chevron.lineTo(c.x + s * .5f * dir, c.y + s);
            g.strokePath(chevron, pen);
            break;
        }
        case Key::options:
            for (int i = -1; i <= 1; ++i)
                g.fillEllipse(AreaF(stroke * 1.4f, stroke * 1.4f).withCentre(cap.getCentre().translated(i * cap.getHeight() * .22f, 0)));
            break;
        case Key::controls:
            for (const auto& [y, x] : { std::pair { -.22f, .25f }, std::pair { .22f, -.2f } })
            {
                const auto rowY = inner.getCentreY() + inner.getHeight() * y;
                g.drawLine(inner.getX() + 1, rowY, inner.getRight() - 1, rowY, juce::jmax(1.f, stroke * .6f));
                g.fillRoundedRectangle(AreaF(stroke * 1.5f, stroke * 2.6f)
                                           .withCentre({ inner.getCentreX() + inner.getWidth() * x, rowY }), 1);
            }
            break;
        case Key::close:
        case Key::inspectorClose:
        {
            const auto cross = inner.reduced(inner.getWidth() * .18f);
            g.drawLine(juce::Line<float>(cross.getTopLeft(), cross.getBottomRight()), stroke);
            g.drawLine(juce::Line<float>(cross.getBottomLeft(), cross.getTopRight()), stroke);
            break;
        }
        case Key::toggleOn:
        case Key::toggleOff:
        {
            const auto on = face == Key::toggleOn;
            centredText(g, on ? "ON" : "OFF", readoutFont(cap.getHeight() * .42f),
                        cap.withTrimmedBottom(on ? cap.getHeight() * .18f : 0), ink);
            if (on)
            {
                g.setColour(palette::amber);
                g.fillRect(AreaF(cap.getWidth() * .5f, juce::jmax(1.5f, cap.getHeight() * .07f))
                               .withCentre({ cap.getCentreX(), cap.getBottom() - cap.getHeight() * .25f }));
            }
            break;
        }
    }
}

void lamp(juce::Graphics& g, Area area, bool on, float opacity)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.setOpacity(opacity);
    const auto bounds = fit(area.toFloat(), 1.f);
    const auto c = bounds.getCentre();
    const auto r = bounds.getWidth() * .5f;
    // Just the round lamp in its bezel: no glow outside it, which the square button would clip into a square.
    dome(g, c, r, Colour(0xff6a6e72), Colour(0xff141618));
    g.setColour(Colours::black.withAlpha(.7f));
    g.drawEllipse(bounds.reduced(.4f), .8f);
    const auto lens = bounds.reduced(r * .28f);
    if (on)
    {
        g.setGradientFill(ColourGradient(Colour(0xffd4fff3), c.x - r * .15f, c.y - r * .2f,
                                         Colour(0xff0fa985), c.x + r * .7f, c.y + r * .7f, true));
    }
    else
        g.setGradientFill(ColourGradient(Colour(0xff3e4a48), c.x - r * .15f, c.y - r * .2f,
                                         Colour(0xff111716), c.x + r * .7f, c.y + r * .7f, true));
    g.fillEllipse(lens);
    g.setColour(Colours::white.withAlpha(on ? .7f : .2f));
    g.fillEllipse(AreaF(r * .3f, r * .22f).withCentre(c.translated(-r * .15f, -r * .25f)));
}

void valueWell(juce::Graphics& g, Area area, bool compact)
{
    const auto bounds = area.toFloat().reduced(.5f);
    if (compact)
    {
        verticalFill(g, bounds, Colour(0xffd5d0c4), Colour(0xff6f6c66));
        g.fillRoundedRectangle(bounds, 3);
        g.setColour(Colours::black.withAlpha(.8f));
        g.drawRoundedRectangle(bounds, 3, 1);
        recess(g, bounds.reduced(2), 2, Colour(0xff151618), .0f);
        return;
    }
    // The full-size panels sit on dark metal, where a bare recess vanishes: the readout gets a gunmetal bezel, the
    // dark counterpart of the compact cards' silver one, around the same blue-black window as the selectors.
    const auto radius = juce::jmin(5.f, bounds.getHeight() * .28f);
    g.setColour(Colours::white.withAlpha(.07f));
    g.drawRoundedRectangle(bounds.translated(0, 1), radius, 1);
    verticalFill(g, bounds, Colour(0xff50575e), Colour(0xff1d2024));
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(Colours::black.withAlpha(.85f));
    g.drawRoundedRectangle(bounds, radius, 1);
    g.setColour(Colours::white.withAlpha(.16f));
    g.drawLine(bounds.getX() + radius, bounds.getY() + 1.f, bounds.getRight() - radius, bounds.getY() + 1.f, .8f);
    const auto window = bounds.reduced(2.5f);
    recess(g, window, juce::jmax(1.5f, radius - 2.f), Colour(0xff0d1b24), 0.f);
    g.setColour(Colour(0xff6fb6cc).withAlpha(.14f));
    g.drawRoundedRectangle(window.reduced(1.f), juce::jmax(1.f, radius - 3.f), .8f);
}

// --- The shelf's search row ------------------------------------------------------------------------------
//
// The row was the one part of the deck made of nothing: a flat box with a hairline round it and a line of
// outlined pills, laid over the machine like a web form. These four give it the same parts as everything
// else -- a rail let into the shelf, a window wearing the bezel every value readout wears, and tabs that
// are pressed in when they are on rather than merely painted a different colour.

// The strip the field and the tabs are mounted on, screwed down at each end.
void searchRail(juce::Graphics& g, Area area)
{
    const auto bounds = area.toFloat();
    constexpr auto radius = 5.f;
    g.setColour(Colours::black.withAlpha(.6f));
    g.fillRoundedRectangle(bounds.translated(0, 2.f), radius);
    // Lighter than the tabs standing on it, so they read as parts bolted to a plate rather than as panels
    // painted on the same sheet of dark.
    verticalFill(g, bounds, Colour(0xff5d646a), Colour(0xff32383c));
    g.fillRoundedRectangle(bounds, radius);
    grain(g, rounded(bounds, radius), .6f);
    topHighlight(g, bounds, radius, .22f);
    g.setColour(Colours::black.withAlpha(.9f));
    g.drawRoundedRectangle(bounds.reduced(.5f), radius, 1.f);
    const auto head = juce::jmin(3.2f, bounds.getHeight() * .16f);
    screw(g, { bounds.getX() + head * 2.1f, bounds.getCentreY() }, head, .35f);
    screw(g, { bounds.getRight() - head * 2.1f, bounds.getCentreY() }, head, 1.7f);
}

// The field's housing: the gunmetal bezel and blue-black glass of a value readout, with the magnifier
// etched on the glass at the left, where the eye goes first.
void searchWindow(juce::Graphics& g, Area area)
{
    const auto bounds = area.toFloat().reduced(.5f);
    const auto radius = juce::jmin(5.f, bounds.getHeight() * .28f);
    g.setColour(Colours::white.withAlpha(.07f));
    g.drawRoundedRectangle(bounds.translated(0, 1), radius, 1);
    verticalFill(g, bounds, Colour(0xff50575e), Colour(0xff1d2024));
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(Colours::black.withAlpha(.85f));
    g.drawRoundedRectangle(bounds, radius, 1);
    topHighlight(g, bounds, radius, .16f);
    const auto window = bounds.reduced(2.5f);
    recess(g, window, juce::jmax(1.5f, radius - 2.f), Colour(0xff0d1b24), 0.f);
    g.setColour(Colour(0xff6fb6cc).withAlpha(.14f));
    g.drawRoundedRectangle(window.reduced(1.f), juce::jmax(1.f, radius - 3.f), .8f);
    const auto gutter = window.getHeight();
    magnifier(g, AreaF(gutter, gutter).withCentre({ window.getX() + gutter * .62f, window.getCentreY() }).reduced(2.6f),
              palette::cream.withAlpha(.6f), 1.35f);
}

// Where the typing goes inside that housing: on the glass, clear of the bezel and of the magnifier. The
// thing that places the editor and the thing that draws the window have to agree, so they share this.
Area searchText(Area housing)
{
    const auto glass = housing.reduced(4, 3);
    return glass.withTrimmedLeft(juce::roundToInt(static_cast<float>(housing.getHeight()) * .92f));
}

// The key beside the shelf that opens the row: a cap that goes down and lights amber while the row is out.
void searchKey(juce::Graphics& g, Area area, bool open, bool hot, float opacity)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.setOpacity(opacity);
    const auto side = static_cast<float>(juce::jmin(area.getWidth(), area.getHeight()));
    const auto body = AreaF(side, side).withCentre(area.toFloat().getCentre());
    const auto radius = side * .26f;
    if (open)
    {
        recess(g, body, radius, Colour(0xff1d1708), .16f);
        g.setColour(palette::amber.withAlpha(.16f));
        g.fillRoundedRectangle(body.reduced(1.5f), juce::jmax(1.f, radius - 1.f));
    }
    else
        raised(g, body, radius, Colour(0xff434446), Colour(0xff151617), hot ? .3f : .18f);
    const auto cap = open ? body : body.withTrimmedBottom(wall(body));
    magnifier(g, cap.reduced(side * .24f), open ? palette::amber : palette::cream.withAlpha(hot ? 1.f : .72f),
              juce::jmax(1.2f, side * .085f));
}

// A category tab's own type face, so the thing that measures one and the thing that draws it cannot
// disagree about how wide its word is.
juce::Font tagFont() { return readoutFont(9.5f); }

int tagWidth(const juce::String& word)
{
    return juce::jmax(36, juce::roundToInt(juce::GlyphArrangement::getStringWidth(tagFont(), word)) + 18);
}

// One category tab. Up: a metal cap with the word printed on it. Down: pressed into the rail with its own
// colour lit behind the word -- a tab you can see is down does not need a second colour to say it is on.
void tag(juce::Graphics& g, Area area, const juce::String& word, Colour accent, bool on, bool hot, float opacity)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.setOpacity(opacity);
    const auto bounds = area.toFloat().reduced(.5f);
    const auto radius = juce::jmin(4.f, bounds.getHeight() * .3f);
    if (on)
    {
        recess(g, bounds, radius, accent.withMultipliedSaturation(.7f).darker(1.7f), .22f);
        // Backlit from below, like the lamps on the chain plates.
        g.setGradientFill(ColourGradient(accent.withAlpha(.4f), 0, bounds.getBottom(),
                                         accent.withAlpha(.04f), 0, bounds.getY(), false));
        g.fillRoundedRectangle(bounds.reduced(1.5f), juce::jmax(1.f, radius - 1.f));
        // The rail's edge casts into the well over that light, which is what says the cap is down and not
        // merely a lighter colour.
        g.setGradientFill(ColourGradient(Colours::black.withAlpha(.55f), 0, bounds.getY(),
                                         Colours::transparentBlack, 0, bounds.getY() + bounds.getHeight() * .6f, false));
        g.fillRoundedRectangle(bounds.reduced(1.f), radius);
        g.setColour(accent.withAlpha(hot ? .6f : .38f));
        g.drawRoundedRectangle(bounds.reduced(1.f), juce::jmax(1.f, radius - .5f), .9f);
    }
    else
    {
        raised(g, bounds, radius, Colour(0xff32373b), Colour(0xff131618), hot ? .3f : .15f);
        grain(g, rounded(bounds.withTrimmedBottom(wall(bounds)), radius), .35f);
    }
    const auto room = (on ? bounds : bounds.withTrimmedBottom(wall(bounds))).toNearestInt();
    g.setFont(tagFont());
    if (!on)
    {
        // Printed on the cap: the ink casts a hairline shadow onto the metal under it.
        g.setColour(Colours::black.withAlpha(.6f));
        g.drawText(word, room.translated(0, 1), juce::Justification::centred, false);
    }
    g.setColour(on ? accent.brighter(.8f) : palette::cream.withAlpha(hot ? .96f : .66f));
    g.drawText(word, room, juce::Justification::centred, false);
}

void selector(juce::Graphics& g, Area area, bool focused, int chevronWidth, float opacity)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.setOpacity(opacity);
    const auto bounds = area.toFloat().reduced(.5f);
    const auto radius = juce::jmin(5.f, bounds.getHeight() * .22f);
    recess(g, bounds, radius, focused ? Colour(0xff17323e) : Colour(0xff0d1b24), .12f);
    g.setColour(focused ? Colour(0xff6fb6cc).withAlpha(.8f) : Colour(0xff364753));
    g.drawRoundedRectangle(bounds.reduced(.5f), radius, 1);

    const auto box = bounds.withLeft(bounds.getRight() - static_cast<float>(chevronWidth)).reduced(2);
    raised(g, box, radius * .7f, Colour(0xff34393d), Colour(0xff181b1e), .12f);
    const auto c = box.getCentre();
    const auto s = box.getHeight() * .16f;
    Path chevron;
    chevron.startNewSubPath(c.x - s * 1.3f, c.y - s * .6f);
    chevron.lineTo(c.x, c.y + s * .7f);
    chevron.lineTo(c.x + s * 1.3f, c.y - s * .6f);
    g.setColour(palette::cream);
    g.strokePath(chevron, juce::PathStrokeType(1.6f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
}

void inspectorSwitch(juce::Graphics& g, Area area, bool on, float opacity)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.setOpacity(opacity);
    const auto bounds = area.toFloat().reduced(.5f);
    const auto radius = bounds.getHeight() * .22f;
    recess(g, bounds, radius, Colour(0xff10171b), .12f);
    auto thumb = bounds.reduced(3);
    thumb = on ? thumb.withTrimmedLeft(thumb.getWidth() * .5f) : thumb.withWidth(thumb.getWidth() * .5f);
    raised(g, thumb, radius * .8f, Colour(0xffefe6d1), Colour(0xffaaa18a), .5f);
    grain(g, rounded(thumb, radius * .8f), .4f);
}

void scrollTrack(juce::Graphics& g, Area area, bool thumb, float opacity)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.setOpacity(opacity);
    const auto bounds = area.toFloat().reduced(1);
    const auto radius = juce::jmin(bounds.getWidth(), bounds.getHeight()) * .5f;
    if (thumb)
    {
        const auto horizontal = bounds.getWidth() > bounds.getHeight();
        g.setGradientFill(ColourGradient(Colour(0xffe8e2d2), bounds.getX(), bounds.getY(), Colour(0xff8f897b),
                                         horizontal ? bounds.getX() : bounds.getRight(),
                                         horizontal ? bounds.getBottom() : bounds.getY(), false));
        g.fillRoundedRectangle(bounds, radius);
        g.setColour(Colours::black.withAlpha(.7f));
        g.drawRoundedRectangle(bounds, radius, .8f);
        return;
    }
    recess(g, bounds, radius, Colour(0xff0a0d0f), .08f);
}

// ---------------------------------------------------------------- menus and notices

void menuPanel(juce::Graphics& g, Area area)
{
    const auto bounds = area.toFloat().reduced(.5f);
    constexpr float radius = 7.f;
    verticalFill(g, bounds, Colour(0xff2d3236), Colour(0xff15181b));
    g.fillRoundedRectangle(bounds, radius);
    grain(g, rounded(bounds, radius), .6f);
    g.setGradientFill(ColourGradient(Colours::white.withAlpha(.06f), 0, bounds.getY(),
                                     Colours::transparentWhite, 0, bounds.getY() + 24, false));
    g.fillRoundedRectangle(bounds, radius);
    g.setColour(Colours::white.withAlpha(.12f));
    g.drawLine(bounds.getX() + radius, bounds.getY() + 1.2f, bounds.getRight() - radius, bounds.getY() + 1.2f, 1.f);
    g.setColour(Colours::black.withAlpha(.9f));
    g.drawRoundedRectangle(bounds, radius, 1.f);
}

void menuItem(juce::Graphics& g, Area area, const juce::String& text, bool separator, bool enabled,
              bool highlighted, bool ticked, bool hasSubMenu)
{
    const auto bounds = area.toFloat();
    if (separator)
    {
        const auto y = bounds.getCentreY();
        g.setColour(Colours::black.withAlpha(.6f));
        g.drawLine(bounds.getX() + 10, y, bounds.getRight() - 10, y, 1.f);
        g.setColour(Colours::white.withAlpha(.1f));
        g.drawLine(bounds.getX() + 10, y + 1, bounds.getRight() - 10, y + 1, 1.f);
        return;
    }

    const auto row = bounds.reduced(3.f, 1.f);
    if (highlighted && enabled)
    {
        // Lit like a backlit legend: a warm glow with an amber index bar on the left.
        g.setGradientFill(ColourGradient(palette::amber.withAlpha(.3f), row.getX(), 0,
                                         palette::amber.withAlpha(.08f), row.getRight(), 0, false));
        g.fillRoundedRectangle(row, 4);
        g.setColour(palette::amber.withAlpha(.55f));
        g.drawRoundedRectangle(row.reduced(.5f), 4, .8f);
        g.setColour(palette::amber);
        g.fillRoundedRectangle(row.withWidth(3).reduced(0, 4), 1.5f);
    }

    // A selected entry shows a lit lamp instead of a tick.
    if (ticked)
        lamp(g, Area(10, 10).withCentre({ juce::roundToInt(bounds.getX() + 16), juce::roundToInt(bounds.getCentreY()) }),
             true, enabled ? 1.f : .5f);

    auto textArea = bounds.withTrimmedLeft(28).withTrimmedRight(hasSubMenu ? 26 : 12);
    const auto ink = !enabled ? palette::cream.withAlpha(.35f) : highlighted ? Colour(0xfffff4dd) : palette::cream;
    g.setFont(font(15.f));
    g.setColour(Colours::black.withAlpha(.5f));
    g.drawFittedText(text, textArea.translated(0, 1).toNearestInt(), juce::Justification::centredLeft, 1, .8f);
    g.setColour(ink);
    g.drawFittedText(text, textArea.toNearestInt(), juce::Justification::centredLeft, 1, .8f);

    if (hasSubMenu)
    {
        const auto c = Point(bounds.getRight() - 14, bounds.getCentreY());
        Path chevron;
        chevron.startNewSubPath(c.x - 2.5f, c.y - 4.5f);
        chevron.lineTo(c.x + 2.5f, c.y);
        chevron.lineTo(c.x - 2.5f, c.y + 4.5f);
        g.setColour(ink);
        g.strokePath(chevron, juce::PathStrokeType(1.6f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
    }
}

void notice(juce::Graphics& g, Area area, const juce::String& heading, const juce::String& message, float glow)
{
    const auto bounds = area.toFloat().reduced(1);
    constexpr float radius = 9.f;
    raised(g, bounds, radius, Colour(0xff32373b), Colour(0xff15181b), .18f);
    const auto face = bounds.withTrimmedBottom(wall(bounds));
    grain(g, rounded(face, radius), .6f);
    for (auto p : { face.getTopLeft().translated(9, 9), face.getTopRight().translated(-9, 9),
                    face.getBottomLeft().translated(9, -9), face.getBottomRight().translated(-9, -9) })
        screw(g, p, 2.6f, p.x * .05f);

    // Amber warning lamp, pulsing.
    const auto lampCentre = Point(face.getX() + 34, face.getCentreY());
    const auto lampRadius = 13.f;
    dome(g, lampCentre, lampRadius, Colour(0xff6a6e72), Colour(0xff141618));
    g.setColour(Colours::black.withAlpha(.7f));
    g.drawEllipse(circle(lampCentre, lampRadius), .8f);
    const auto lit = Colour(0xffffb347).interpolatedWith(Colour(0xff7a4a10), 1.f - glow);
    g.setGradientFill(ColourGradient(Colour(0xfffff0c8).interpolatedWith(lit, .4f + .6f * (1.f - glow)),
                                     lampCentre.x - 3, lampCentre.y - 4, lit.darker(.5f), lampCentre.x + 9, lampCentre.y + 9, true));
    g.fillEllipse(circle(lampCentre, lampRadius * .7f));
    g.setColour(Colours::white.withAlpha(.25f + .4f * glow));
    g.fillEllipse(AreaF(6, 4).withCentre(lampCentre.translated(-3, -4)));
    g.setColour(Colour(0xff2a1a06).withAlpha(.85f));
    g.setFont(headingFont(14.f));
    g.drawText("!", circle(lampCentre, lampRadius * .7f).toNearestInt(), juce::Justification::centred);

    const auto text = face.withTrimmedLeft(62).reduced(10, 10);
    g.setFont(headingFont(17.f));
    g.setColour(Colours::black.withAlpha(.6f));
    g.drawText(heading, text.withHeight(22).translated(0, 1).toNearestInt(), juce::Justification::centredLeft);
    g.setColour(palette::cream);
    g.drawText(heading, text.withHeight(22).toNearestInt(), juce::Justification::centredLeft);
    g.setFont(font(13.5f));
    g.setColour(palette::cream.withAlpha(.82f));
    g.drawFittedText(message, text.withTrimmedTop(24).toNearestInt(), juce::Justification::topLeft, 2, .9f);
}

// ---------------------------------------------------------------- VCR display

void vfdReadout(juce::Graphics& g, Area area, const juce::String& caption, const juce::String& value,
                const juce::String& unit, float proportion, bool lit, bool bipolar, float brightness, VfdBloom& bloom)
{
    const auto bounds = area.toFloat().reduced(.5f);
    const auto radius = 4.f;
    // Smoked glass set into the panel, with the faint blue-green cast of a lit vacuum fluorescent tube.
    recess(g, bounds, radius, Colour(0xff050a0b), .12f);
    const auto glass = bounds.reduced(2.f);
    g.setGradientFill(ColourGradient(Colour(0xff0b1a1a), glass.getCentreX(), glass.getCentreY(),
                                     Colour(0xff040708), glass.getX(), glass.getY(), true));
    g.fillRoundedRectangle(glass, radius - 1.f);

    const Colour phosphor(lit ? 0xffc2fff6 : 0xff74f2df);
    const juce::Graphics::ScopedSaveState clip(g);
    g.reduceClipRegion(rounded(glass, radius - 1.f));

    auto inner = glass.reduced(7.f, 4.f);
    const auto bar = inner.removeFromBottom(3.f);
    inner.removeFromBottom(2.f);
    const auto captionFont = font(10.5f, true);
    const auto captionText = caption.toUpperCase();
    const auto captionWidth = juce::GlyphArrangement::getStringWidth(captionFont, captionText);
    // The digits shrink to fit the room the caption and unit leave them, so long values never run into the caption.
    const auto unitWidth = unit.isEmpty() ? 0.f
                                          : 5.f + juce::GlyphArrangement::getStringWidth(font(10.5f, false), unit.toUpperCase());
    const auto digitRoom = inner.getWidth() - captionWidth - unitWidth - 6.f;
    auto digitSize = juce::jmin(20.f, inner.getHeight() * .95f);
    while (digitSize > 8.f && juce::GlyphArrangement::getStringWidth(readoutFont(digitSize), value) > digitRoom)
        digitSize -= .5f;
    const auto digits = readoutFont(digitSize);
    // The unit follows the value at the right edge ("177 %"), its baseline level with the digits'.
    const auto unitFont = font(10.5f, false);
    const auto digitArea = inner.withTrimmedRight(unitWidth);
    const auto unitDrop = ((digits.getAscent() - digits.getDescent()) - (unitFont.getAscent() - unitFont.getDescent())) * .5f;

    // Level ladder along the bottom, lit up to the setting; a bipolar setting lights out from the centre.
    constexpr int cells = 20;
    const auto pitch = bar.getWidth() / cells;
    const auto reach = juce::roundToInt(juce::jlimit(0.f, 1.f, proportion) * cells);
    const auto from = bipolar ? juce::jmin(reach, cells / 2) : 0;
    const auto to = bipolar ? juce::jmax(reach, cells / 2) : reach;
    const auto cell = [&](int i) { return AreaF(bar.getX() + i * pitch, bar.getY(), pitch - 1.5f, bar.getHeight()); };

    // Everything that is lit: the caption, the digits with their dimmer unit after them, the ladder.
    const auto glowLevel = juce::jlimit(0.f, 1.2f, brightness);
    const auto litParts = [&](juce::Graphics& target, float strength)
    {
        target.setFont(captionFont);
        target.setColour(phosphor.withMultipliedAlpha(.85f * strength));
        target.drawText(captionText, inner, juce::Justification::centredLeft);
        target.setFont(unitFont);
        target.setColour(phosphor.withMultipliedAlpha(.5f * strength));
        target.drawText(unit.toUpperCase(), inner.translated(0.f, unitDrop), juce::Justification::centredRight);
        target.setFont(digits);
        target.setColour(phosphor.withMultipliedAlpha(strength));
        target.drawText(value, digitArea, juce::Justification::centredRight);
        target.setColour(phosphor.withMultipliedAlpha(.8f * strength));
        for (int i = from; i < to; ++i)
            target.fillRect(cell(i));
    };

    // A faint wash of light from the tube behind the digits.
    g.setGradientFill(ColourGradient(phosphor.withAlpha((lit ? .12f : .07f) * glowLevel), inner.getRight() - inner.getWidth() * .2f,
                                     inner.getCentreY(), phosphor.withAlpha(0.f), inner.getX(), inner.getCentreY(), true));
    g.fillRect(glass);

    // Unlit segments behind the digits and the ladder, as on a real display.
    juce::String ghost;
    for (auto character : value)
        ghost << (character == '.' || character == ' ' ? juce::String::charToString(character) : juce::String("8"));
    g.setFont(digits);
    g.setColour(phosphor.withAlpha(.07f));
    g.drawText(ghost, digitArea, juce::Justification::centredRight);
    for (int i = 0; i < cells; ++i)
    {
        if (i >= from && i < to)
            continue;
        const auto centreMark = bipolar && (i == cells / 2 - 1 || i == cells / 2);
        g.setColour(phosphor.withAlpha(centreMark ? .22f : .08f));
        g.fillRect(cell(i));
    }

    // Bloom: the lit parts blurred wide and soft, then tight and bright, under the sharp glyphs. The blur is
    // worked out at the panel's own resolution (it is soft anyway) and kept until the reading changes, so the
    // flicker only has to fade the pictures.
    const auto box = glass.getSmallestIntegerContainer();
    const auto key = caption + "|" + unit + "|" + value + "|" + juce::String(from) + ":" + juce::String(to) + "|"
                   + juce::String(lit ? 1 : 0) + "|" + box.toString();
    if (key != bloom.key)
    {
        bloom.key = key;
        juce::Image source(juce::Image::ARGB, juce::jmax(1, box.getWidth()), juce::jmax(1, box.getHeight()), true);
        {
            juce::Graphics painted(source);
            painted.addTransform(juce::AffineTransform::translation(static_cast<float>(-box.getX()),
                                                                    static_cast<float>(-box.getY())));
            litParts(painted, 1.f);
        }
        const auto blurred = [&source](int size, float blur)
        {
            juce::Image result(juce::Image::ARGB, source.getWidth(), source.getHeight(), true);
            juce::ImageConvolutionKernel kernel(size);
            kernel.createGaussianBlur(blur);
            kernel.applyToImage(result, source, source.getBounds());
            return result;
        };
        bloom.wide = blurred(23, 9.f);
        bloom.mid = blurred(11, 3.5f);
        bloom.tight = blurred(5, 1.2f);
    }
    // The wide halo swells and sags more than the glyphs themselves, as a tube's glow does.
    const auto layer = [&g, &box](const juce::Image& image, float opacity)
    {
        g.setOpacity(juce::jlimit(0.f, 1.f, opacity));
        g.drawImageAt(image, box.getX(), box.getY());
    };
    const auto halo = glowLevel * glowLevel;
    layer(bloom.wide, (lit ? 1.f : .8f) * halo);
    layer(bloom.mid, (lit ? .9f : .7f) * glowLevel);
    layer(bloom.tight, .6f * glowLevel);
    g.setOpacity(1.f);
    litParts(g, juce::jmin(1.f, .35f + .65f * glowLevel));

    // Reflection across the top of the glass.
    g.setGradientFill(ColourGradient(Colours::white.withAlpha(.07f), 0, glass.getY(),
                                     Colours::transparentWhite, 0, glass.getCentreY(), false));
    g.fillRoundedRectangle(glass, radius - 1.f);
}

// ---------------------------------------------------------------- CRT and video artefacts

void crtGlass(juce::Graphics& g, AreaF screen, float radius)
{
    const juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(rounded(screen, radius));
    // Scan lines: a dark line on every other row, as a small monitor shows up close.
    g.setColour(Colours::black.withAlpha(.2f));
    for (auto y = std::floor(screen.getY()) + 1.f; y < screen.getBottom(); y += 2.f)
        g.fillRect(screen.getX(), y, screen.getWidth(), .9f);
    // The tube's curved face: darker towards the corners, a soft sheen across the top.
    ColourGradient corners(Colours::transparentBlack, screen.getCentreX(), screen.getCentreY(),
                           Colours::black.withAlpha(.45f), screen.getX(), screen.getY(), true);
    corners.addColour(.6, Colours::transparentBlack);
    g.setGradientFill(corners);
    g.fillRect(screen);
    Path sheen;
    sheen.addRoundedRectangle(screen.reduced(screen.getWidth() * .04f, 2.f).withHeight(screen.getHeight() * .32f),
                              radius);
    g.setGradientFill(ColourGradient(Colours::white.withAlpha(.07f), 0, screen.getY(),
                                     Colours::transparentWhite, 0, screen.getY() + screen.getHeight() * .34f, false));
    g.fillPath(sheen);
}

void crtTrace(juce::Graphics& g, const Path& trace, Colour colour, float width)
{
    // Phosphor bloom: wide faint strokes under the line itself.
    for (const auto& [spread, alpha] : { std::pair { 7.f, .06f }, std::pair { 4.f, .12f }, std::pair { 2.2f, .22f } })
    {
        g.setColour(colour.withMultipliedAlpha(alpha));
        g.strokePath(trace, juce::PathStrokeType(width + spread, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    g.setColour(colour);
    g.strokePath(trace, juce::PathStrokeType(width, juce::PathStrokeType::mitered));
}

void trackingNoise(juce::Graphics& g, AreaF screen, float radius, float intensity, double seconds, juce::uint32 seed)
{
    intensity = juce::jlimit(0.f, 1.f, intensity);
    if (intensity <= .01f || screen.isEmpty())
        return;
    const juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(rounded(screen, radius));
    const auto frame = static_cast<juce::int64>(seconds * 30.0);
    juce::Random random(frame * 7919 + seed);

    // Snow across the whole picture.
    const auto specks = juce::roundToInt(screen.getWidth() * screen.getHeight() * .012f * intensity);
    for (int i = 0; i < specks; ++i)
    {
        g.setColour(Colours::white.withAlpha(.08f + .3f * random.nextFloat() * intensity));
        g.fillRect(screen.getX() + random.nextFloat() * screen.getWidth(), screen.getY() + random.nextFloat() * screen.getHeight(),
                   1.f + 3.f * random.nextFloat(), 1.f);
    }

    // Tracking bands rolling up the screen: a torn strip of noise with colour fringes along its edges.
    const auto bands = intensity > .55f ? 2 : 1;
    for (int b = 0; b < bands; ++b)
    {
        const auto speed = .35 + .2 * b;
        const auto travel = std::fmod(seconds * speed + .43 * b + seed * .137, 1.0);
        const auto height = (3.f + 9.f * intensity) * (1.f - .35f * b);
        const auto y = screen.getBottom() + height - static_cast<float>(travel) * (screen.getHeight() + 2.f * height);
        const AreaF band(screen.getX(), y, screen.getWidth(), height);
        g.setColour(Colours::white.withAlpha(.06f + .1f * intensity));
        g.fillRect(band);
        for (auto x = band.getX(); x < band.getRight();)
        {
            const auto length = 2.f + random.nextFloat() * 16.f;
            const auto row = band.getY() + random.nextFloat() * band.getHeight();
            g.setColour(Colours::white.withAlpha((.15f + .55f * random.nextFloat()) * intensity));
            g.fillRect(x, row, length, 1.f);
            x += length + random.nextFloat() * 10.f;
        }
        g.setColour(Colour(0xffff3b6a).withAlpha(.35f * intensity));
        g.fillRect(band.getX(), band.getY() - 1.f, band.getWidth(), 1.f);
        g.setColour(Colour(0xff3bd8ff).withAlpha(.35f * intensity));
        g.fillRect(band.getX(), band.getBottom(), band.getWidth(), 1.f);
    }

    // Now and then the whole picture tears sideways for a frame.
    if (random.nextFloat() < .12f * intensity)
    {
        const auto row = screen.getY() + random.nextFloat() * screen.getHeight();
        g.setColour(Colours::black.withAlpha(.5f * intensity));
        g.fillRect(screen.getX(), row, screen.getWidth(), 2.f + 3.f * random.nextFloat());
    }
}

void vcrScreen(juce::Graphics& g, AreaF screen, const juce::String& speed, bool on, bool playing, double counter,
               float tracking, float wear, double seconds, juce::uint32 seed)
{
    const auto radius = 5.f;
    g.setColour(Colours::white.withAlpha(.1f));
    g.drawRoundedRectangle(screen.translated(0, 1), radius, 1);
    if (!on)
    {
        g.setColour(Colour(0xff08090b));
        g.fillRoundedRectangle(screen, radius);
        crtGlass(g, screen, radius);
        return;
    }
    {
        const juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(rounded(screen, radius));
        verticalFill(g, screen, Colour(0xff2547d6), Colour(0xff10279a));
        g.fillRect(screen);

        // On-screen display: white block letters with a hard black edge, as the recorder draws them.
        const auto osd = [&g](const juce::String& text, AreaF area, juce::Justification justification, float size)
        {
            g.setFont(readoutFont(size).boldened());
            g.setColour(Colours::black.withAlpha(.75f));
            g.drawText(text, area.translated(1.2f, 1.2f), justification);
            g.setColour(Colour(0xfff4f7ff));
            g.drawText(text, area, justification);
        };
        auto inner = screen.reduced(9.f, 7.f);
        auto top = inner.removeFromTop(16.f);
        auto bottom = inner.removeFromBottom(14.f);

        // PLAY with its arrow, or STOP with a square.
        const auto icon = top.removeFromLeft(12.f).withSizeKeepingCentre(9.f, 10.f);
        Path symbol;
        if (playing)
            symbol.addTriangle(icon.getTopLeft(), icon.getBottomLeft(), { icon.getRight(), icon.getCentreY() });
        else
            symbol.addRectangle(icon.reduced(.5f, 1.f));
        g.setColour(Colours::black.withAlpha(.75f));
        g.fillPath(symbol, juce::AffineTransform::translation(1.2f, 1.2f));
        g.setColour(Colour(0xfff4f7ff));
        g.fillPath(symbol);
        top.removeFromLeft(4.f);
        osd(playing ? "PLAY" : "STOP", top, juce::Justification::centredLeft, 13.f);
        osd(speed, top, juce::Justification::centredRight, 13.f);

        // Tape counter.
        const auto total = static_cast<int>(counter);
        osd(juce::String(total / 3600) + ":" + juce::String((total / 60) % 60).paddedLeft('0', 2) + ":"
                + juce::String(total % 60).paddedLeft('0', 2),
            bottom, juce::Justification::centredRight, 11.5f);

        // Tracking meter: the worse the tracking, the further the bar is off centre.
        auto meter = bottom.removeFromLeft(bottom.getWidth() * .55f);
        osd("TRK", meter.removeFromLeft(26.f), juce::Justification::centredLeft, 9.5f);
        constexpr int cells = 9;
        const auto cellWidth = meter.getWidth() / cells;
        const auto offset = juce::roundToInt(juce::jlimit(0.f, 1.f, tracking) * (cells / 2));
        for (int i = 0; i < cells; ++i)
        {
            const AreaF cell(meter.getX() + i * cellWidth + 1.f, meter.getCentreY() - 3.f, cellWidth - 2.f, 6.f);
            const auto lit = i == cells / 2 + offset || i == cells / 2 - offset;
            g.setColour(Colours::black.withAlpha(.6f));
            g.fillRect(cell.translated(1.f, 1.f));
            g.setColour(lit ? Colour(0xfff4f7ff) : Colour(0xfff4f7ff).withAlpha(.3f));
            g.fillRect(cell);
        }
    }
    // A poorly tracked, worn tape shows it on the picture; a stopped one only faintly.
    const auto trouble = (playing ? .1f + .9f * tracking * tracking : .05f) + .25f * wear;
    trackingNoise(g, screen, radius, trouble, seconds, seed);
    crtGlass(g, screen, radius);
    g.setColour(Colours::black.withAlpha(.7f));
    g.drawRoundedRectangle(screen, radius, 1);
}
}
