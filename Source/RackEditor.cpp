#include "ModulationTargets.h"
#include "RackEditor.h"

#include "Dsp/MorphPath.h"
#include "EffectGuide.h"
#include "EffectNames.h"
#include "RackPresets.h"
#include "PresetLibrary.h"
#include "RetroArt.h"
#include "Modulation.h"
#include "TimeStretch.h"
#include "Tonewheel.h"
#include "Clutch.h"
#include "Slurry.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace rack
{
namespace
{
const juce::Colour panel { 0xff0d1317 };
const juce::Colour border { 0xff3b4650 };
const juce::Colour ink { 0xfff2f5f6 };
const juce::Colour muted { 0xffaab9c4 };
const juce::Colour accent { 0xffffa45b };
const juce::Colour metalInk = retro::palette::metalInk;

using retro::font;
using retro::headingFont;
using retro::readoutFont;

// Keeps artwork that only changes with its size as an image at the screen's pixel density. The procedural
// finishes are costly to draw, and without this every small repaint (a knob turning, the meters ticking)
// would redraw the whole panel or window behind it.
class PaintCache
{
public:
    template <typename Painter>
    void draw(juce::Graphics& g, juce::Rectangle<int> bounds, Painter&& painter)
    {
        const auto scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (!image.isValid() || bounds != area || std::abs(scale - pixelScale) > .001f)
        {
            area = bounds;
            pixelScale = scale;
            image = juce::Image(juce::Image::ARGB, juce::jmax(1, juce::roundToInt(static_cast<float>(bounds.getWidth()) * scale)),
                                juce::jmax(1, juce::roundToInt(static_cast<float>(bounds.getHeight()) * scale)), true);
            juce::Graphics painted(image);
            painted.addTransform(juce::AffineTransform::translation(static_cast<float>(-bounds.getX()),
                                                                    static_cast<float>(-bounds.getY()))
                                     .scaled(scale));
            painter(painted);
        }
        g.drawImageTransformed(image, juce::AffineTransform::scale(1.f / pixelScale)
                                          .translated(static_cast<float>(area.getX()), static_cast<float>(area.getY())));
    }

    void clear() { image = {}; }

private:
    juce::Image image;
    juce::Rectangle<int> area;
    float pixelScale = 1.f;
};

void label(juce::Label& control, float size, juce::Colour colour, bool bold = false)
{
    control.setFont(font(size, bold));
    control.setColour(juce::Label::textColourId, colour);
    control.setBorderSize({});
}

enum class ButtonFace
{
    selector, toggle, lamp, previous, next, options, controls, close, generate, presetName,
    inspectorToggle, inspectorClose, dice, search, chip, patchList
};

// A category tab is drawn by retro::tag and measured by retro::tagWidth; both live beside each other there so
// the thing that lays a row of them out and the thing that draws one cannot disagree about how wide a word is.
inline int chipWidth(const juce::String& word) { return retro::tagWidth(word); }

// The two search fields -- the shelf's and the guide's -- sit inside a drawn window (retro::searchWindow), so
// the editor itself brings no box of its own: just the typing, in the cream the machine's readouts use.
inline void styleSearchField(juce::TextEditor& field, float size, const juce::String& placeholder)
{
    field.setMultiLine(false);
    field.setReturnKeyStartsNewLine(false);
    field.setFont(readoutFont(size));
    field.setBorder({});
    field.setTextToShowWhenEmpty(placeholder, retro::palette::cream.withAlpha(.34f));
    field.setColour(juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
    field.setColour(juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    field.setColour(juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
    field.setColour(juce::TextEditor::textColourId, retro::palette::cream);
    field.setColour(juce::TextEditor::highlightColourId, juce::Colour(0x4046c4e0));
    field.setColour(juce::TextEditor::highlightedTextColourId, juce::Colours::white);
    field.setColour(juce::CaretComponent::caretColourId, retro::palette::amber);
}

void styleButton(juce::TextButton& control, ButtonFace face)
{
    control.getProperties().set("face", static_cast<int>(face));
    control.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    // Clicking keeps the hardware look; the focus ring is only for keyboard navigation.
    control.setMouseClickGrabsKeyboardFocus(false);
}

constexpr const auto& modules = rack::effectNames;
static_assert(modules.size() == editorModuleCount);

// Overshoots its end a little and settles back, like a part landing against a spring stop.
float easeOutBack(float u)
{
    constexpr float overshoot = 1.70158f;
    const auto v = u - 1.f;
    return 1.f + (overshoot + 1.f) * v * v * v + overshoot * v * v;
}

// Where a rotary knob sits inside its slider bounds and how large it is.
juce::Rectangle<float> knobArea(const juce::Slider& slider, juce::Rectangle<int> sliderBounds)
{
    const auto& properties = slider.getProperties();
    const auto compact = static_cast<bool>(properties["cassette_compact"]);
    const auto hero = static_cast<bool>(properties["cassette_hero"]);
    const auto room = juce::jmin(sliderBounds.getWidth(), sliderBounds.getHeight());
    // A dock-bar dot is a ring at the left of its bounds; the room to its right is its patch socket, which is
    // part of the dot's own component so that the socket the eye sees and the socket a cable lands in are worked
    // out by one piece of arithmetic and cannot drift apart.
    if (static_cast<bool>(properties["cassette_dot"]))
        return juce::Rectangle<float>(static_cast<float>(room), static_cast<float>(room))
            .withCentre({ static_cast<float>(sliderBounds.getX()) + static_cast<float>(room) * .5f,
                          sliderBounds.toFloat().getCentreY() });
    // A hero knob leaves room around it for its printed scale.
    const auto diameter = hero ? juce::jmin(room - 10, 70) : juce::jmin(room, compact ? 47 : 52);
    return juce::Rectangle<float>(static_cast<float>(diameter), static_cast<float>(diameter))
        .withCentre(sliderBounds.toFloat().getCentre());
}

// How high a knob hovers above its panel while it drops into place: 0 when it rests on the panel.
float knobDrop(const juce::Component& slider)
{
    return static_cast<float>(slider.getProperties().getWithDefault("cassette_drop", 0.f));
}

// A knob's shadow on the panel. Seen from above, a knob held higher throws its shadow further away, larger and
// fainter; it tightens back under the knob as the knob lands.
void droppedKnobShadow(juce::Graphics& g, juce::Point<float> centre, float diameter, float height)
{
    if (height <= .001f)
    {
        retro::knobShadow(g, centre, diameter);
        return;
    }
    g.beginTransparencyLayer(1.f - .7f * height);
    retro::knobShadow(g, centre.translated(9.f * height, 24.f * height), diameter * (1.f + .6f * height));
    g.endTransparencyLayer();
}

// Height through a drop, `u` running from 0 (released) to 1 (at rest): it falls under gravity, strikes the
// panel and hops once.
float dropHeight(float u)
{
    u = juce::jlimit(0.f, 1.f, u);
    constexpr float impact = .72f;
    if (u < impact)
    {
        const auto v = u / impact;
        return 1.f - v * v;
    }
    return .1f * std::sin(juce::MathConstants<float>::pi * (u - impact) / (1.f - impact));
}

// Bus A is cold steel, bus B is sodium: deliberately unlike any modulation source's colour, and drawn thicker on
// the rack, so a signal patch never reads as a modulation cable.
inline juce::Colour patchBusColour(int bus) { return bus == 0 ? juce::Colour(0xffe8eef2) : juce::Colour(0xffffb01f); }

// The ids of the knobs the modulation targets drive now live beside the enum, in ModulationTargets.h, so the
// editor and the tests read one table and a test can check every name in the host's target list against the
// parameter it is meant to drive.
constexpr const auto& modulationKnobs = rack::modulationKnobs;

// The modulation sources in the order of their jacks: parameter prefix and cable colour.
constexpr std::array<const char*, 9> sourcePrefixes { "lfo_1_", "lfo_2_", "macro_", "env_", "seq_", "xy_x_", "xy_y_",
                                                     "shape_", "shape2_" };
constexpr std::array<juce::uint32, 9> sourceColours { 0xffe0473c, 0xfff0b030, 0xff3c98e6, 0xff4fd18b, 0xffb07cf0,
                                                      0xffe6c15a, 0xff8ff5c4, 0xffff6fae, 0xff5ad0e6 };

// The envelope follower and the two SHAPEs only ever go up (0..1); the other sources swing from -1 to 1.
inline bool sourceIsUnipolar(size_t source) { return source == 3 || source == 7 || source == 8; }

// What a source is putting out right now, for the live marker on a patched knob's ring. SHAPE 2 used to fall
// into the same branch as SHAPE, so every ring patched from SHAPE 2 followed SHAPE 1's marker instead of its own.
inline float sourceNow(const ModulationActivity& shown, size_t source)
{
    switch (source)
    {
        case 0: return shown.lfo1;
        case 1: return shown.lfo2;
        case 2: return shown.macro;
        case 3: return shown.envelope;
        case 4: return shown.sequence;
        case 5: return shown.x;
        case 6: return shown.y;
        case 7: return shown.shape;
        default: return shown.shape2;
    }
}

// The swing a route of this depth and polarity gives a knob, as a share of the knob's travel: the two ends of
// the ring drawn round it. Bipolar reaches both ways from the knob's setting, Positive and Negative one way.
inline std::pair<float, float> routeSwing(float depthPercent, int polarity)
{
    const auto unit = depthPercent * .005f;
    const auto first = unit * polarised(-1.f, polarity, false), second = unit * polarised(1.f, polarity, false);
    return { juce::jmin(first, second), juce::jmax(first, second) };
}

// A patch socket set into a panel: a chrome nut round a dark hole, larger than a knob's input.
void paintPanelSocket(juce::Graphics& g, juce::Point<float> centre, float size, float opacity, bool hot)
{
    const auto nut = juce::Rectangle<float>(size, size).withCentre(centre);
    g.setColour(juce::Colours::black.withAlpha(.5f * opacity));
    g.fillEllipse(nut.translated(.8f, 1.4f).expanded(1.f));
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xffe4e7ea).withMultipliedAlpha(opacity), nut.getX(), nut.getY(),
                                           juce::Colour(0xff4d5156).withMultipliedAlpha(opacity), nut.getRight(), nut.getBottom(), false));
    g.fillEllipse(nut);
    g.setColour(juce::Colours::black.withAlpha(.7f * opacity));
    g.drawEllipse(nut, .8f);
    g.setColour(juce::Colour(0xff050607).withMultipliedAlpha(opacity));
    g.fillEllipse(nut.reduced(size * .28f));
    if (hot)
    {
        g.setColour(juce::Colours::white.withAlpha(.35f * opacity));
        g.drawEllipse(nut.expanded(2.f), 1.f);
    }
}

// Whether a patch cable can drive the knob with this parameter id (either copy of an effect).
bool isModulationKnob(const juce::String& id)
{
    const auto local = rack::withoutCopyPrefix(id);
    return std::any_of(modulationKnobs.begin() + 1, modulationKnobs.end(), [&local](const char* knob) { return local == knob; });
}

// Where a knob's patch input sits: a small socket beside its right edge, just above the middle, clear of the name
// above, the readout below and a large knob's printed scale.
juce::Point<float> inputSocket(const juce::Slider& slider, juce::Rectangle<float> knob)
{
    const auto hero = static_cast<bool>(slider.getProperties()["cassette_hero"]);
    // A dot's socket is level with it and close in: there is no name above or readout below to clear, and the
    // dock bar has no room for the diagonal a panel knob can afford.
    if (static_cast<bool>(slider.getProperties()["cassette_dot"]))
        return knob.getCentre() + juce::Point<float>(knob.getWidth() * .5f + 7.5f, 0.f);
    return knob.getCentre() + juce::Point<float>(.94f, -.34f) * (knob.getWidth() * .5f + (hero ? 11.f : 8.f));
}

// A knob's patch input: a chrome ring around a dark hole. `glow` (0 to 1) lights it in `colour` while a cable is
// being carried, to show where it can go.
void paintInputSocket(juce::Graphics& g, juce::Point<float> centre, float glow = 0, juce::Colour colour = {})
{
    if (glow > 0)
    {
        g.setColour(colour.withAlpha(.25f * glow));
        g.fillEllipse(juce::Rectangle<float>(16, 16).withCentre(centre));
        g.setColour(colour.withAlpha(.9f * glow));
        g.drawEllipse(juce::Rectangle<float>(12, 12).withCentre(centre), 1.5f);
    }
    const auto ring = juce::Rectangle<float>(8, 8).withCentre(centre);
    g.setColour(juce::Colours::black.withAlpha(.45f));
    g.fillEllipse(ring.translated(.6f, 1.f).expanded(.6f));
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xffe4e7ea), ring.getX(), ring.getY(),
                                           juce::Colour(0xff5a5e63), ring.getRight(), ring.getBottom(), false));
    g.fillEllipse(ring);
    g.setColour(juce::Colour(0xff050607));
    g.fillEllipse(ring.reduced(2.f));
}

class ParameterTile final : public juce::Component
{
public:
    ParameterTile(juce::AudioProcessorValueTreeState& state, juce::RangedAudioParameter& parameter,
                  const juce::String& shortName, size_t effect, juce::Colour captionColour, bool compact)
        : compactTile(compact), id(parameter.paramID)
    {
        name.setText(shortName, juce::dontSendNotification);
        name.setJustificationType(juce::Justification::centred);
        label(name, compact ? 15.f : 14.5f, captionColour, true);
        addAndMakeVisible(name);
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*>(&parameter))
        {
            for (int i = 0; i < choice->choices.size(); ++i)
                combo.addItem(choice->choices[i], i + 1);
            combo.setTitle(parameter.getName(100));
            combo.setComponentID(id);
            combo.setJustificationType(juce::Justification::centred);
            combo.setMouseClickGrabsKeyboardFocus(false);
            addAndMakeVisible(combo);
            comboAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(state, id, combo);
        }
        else if (dynamic_cast<juce::AudioParameterBool*>(&parameter))
        {
            styleButton(toggle, compact ? ButtonFace::toggle : ButtonFace::inspectorToggle);
            const auto stereo = !compact && id.endsWith("_stereo");
            toggle.getProperties().set("stereo_switch", stereo);
            toggle.setClickingTogglesState(true);
            toggle.setTitle(parameter.getName(100));
            toggle.setComponentID(id);
            toggle.onStateChange = [this, stereo]
            {
                const auto enabled = toggle.getToggleState();
                toggle.setButtonText(stereo ? (enabled ? "Stereo" : "Mono") : (enabled ? "ON" : "OFF"));
            };
            addAndMakeVisible(toggle);
            buttonAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(state, id, toggle);
            toggle.onStateChange();
        }
        else
        {
            slider.getProperties().set("cassette_effect", static_cast<int>(effect));
            slider.getProperties().set("cassette_compact", compact);
            slider.getProperties().set("cassette_ink", static_cast<juce::int64>(captionColour.getARGB()));
            slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            // A knob held up during its drop is drawn larger than its bounds; the panels repaint around it.
            slider.setPaintingIsUnclipped(true);
            setPaintingIsUnclipped(true);
            // The wheel scrolls the rack and panels instead of turning whichever knob is under the pointer.
            slider.setScrollWheelEnabled(false);
            slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 90, 22);
            slider.setTitle(parameter.getName(100));
            slider.setComponentID(id);
            addAndMakeVisible(slider);
            sliderAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state, id, slider);
            // Keep the original VST3 parameter range for existing playback automation and presets.
            if (id == "delay_feedback" || id == "delay_feedback_right")
                slider.setRange(slider.getMinimum(), 100.0, slider.getInterval());
            slider.setTextValueSuffix(parameter.getLabel().isNotEmpty() ? " " + parameter.getLabel() : juce::String{});
        }
    }

    // Progress of the power-on self test, 0 to 1; a negative value ends it.
    void setSweep(float progress)
    {
        if (sliderAttachment == nullptr)
            return;
        if (progress < 0)
            slider.getProperties().remove("cassette_sweep");
        else
            slider.getProperties().set("cassette_sweep", progress);
        slider.repaint();
    }

    // Lifts the knob `height` above the panel (0 rests on it, 1 is the top of its drop).
    void setDrop(float height)
    {
        if (sliderAttachment == nullptr || knobDrop(slider) == height)
            return;
        slider.getProperties().set("cassette_drop", height);
        slider.repaint();
        repaint();
    }

    float drop() const { return sliderAttachment != nullptr ? knobDrop(slider) : 0.f; }

    // The main control of a card: a larger knob with a printed scale and a larger caption.
    void setHero(bool hero)
    {
        if (static_cast<bool>(slider.getProperties()["cassette_hero"]) == hero)
            return;
        slider.getProperties().set("cassette_hero", hero);
        name.setFont(font(hero ? 16.5f : 15.f, true));
        slider.resized();
        slider.repaint();
    }

    // Where this tile's knob sits, in tile coordinates; empty for switches and selectors.
    juce::Rectangle<float> knob()
    {
        if (sliderAttachment == nullptr || !slider.isVisible())
            return {};
        const auto layout = slider.getLookAndFeel().getSliderLayout(slider);
        const auto area = knobArea(slider, layout.sliderBounds).translated(static_cast<float>(slider.getX()),
                                                                          static_cast<float>(slider.getY()));
        return area.getWidth() >= 12 ? area : juce::Rectangle<float>();
    }

    // Where a cable plugs into this tile's knob, in tile coordinates: the socket the tile already paints beside
    // it. A panel that runs a cable to one of its knobs ends it here, on the socket, rather than somewhere near.
    std::optional<juce::Point<float>> knobSocket()
    {
        const auto area = knob();
        if (area.isEmpty())
            return {};
        return inputSocket(slider, area);
    }

    // A narrow tile would clip its knob's long shadow, so the panel holding it can paint the shadow instead.
    void leaveShadowToParent() { ownShadow = false; }

    const juce::String& parameterId() const { return id; }
    void setCaption(const juce::String& text) { name.setText(text, juce::dontSendNotification); }

    // The knob's long shadow falls outside the slider, so the tile paints it onto the panel beneath.
    void paint(juce::Graphics& g) override
    {
        const auto area = knob();
        if (ownShadow && !area.isEmpty())
            droppedKnobShadow(g, area.getCentre(), area.getWidth(), drop());
        // Knobs that a patch cable can drive carry a small input socket, on the cards and in the controls window.
        if (!area.isEmpty() && drop() <= 0.f && isModulationKnob(slider.getComponentID()))
            paintInputSocket(g, inputSocket(slider, area));
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(7, 1);
        if (comboAttachment && !compactTile)
        {
            // A full-size selector hangs just under its caption, the pair centred in the tile, so the caption can
            // never run into it and both share one centre line.
            const auto width = juce::jmin(140, area.getWidth());
            auto group = area.withSizeKeepingCentre(width, 16 + 8 + 28);
            name.setBounds(group.removeFromTop(16));
            combo.setBounds(group.withTrimmedTop(8));
            return;
        }
        name.setBounds(area.removeFromTop(16));
        if (sliderAttachment)
            slider.setBounds(area.withTrimmedTop(2));
        if (comboAttachment)
            combo.setBounds(area.withSizeKeepingCentre(juce::jmin(140, area.getWidth()), 28)
                               .translated(0, compactTile ? -9 : -13));
        if (buttonAttachment)
        {
            const auto width = juce::jmin(compactTile ? 60 : 116, area.getWidth());
            toggle.setBounds(area.withSizeKeepingCentre(width, compactTile ? 24 : 32)
                                 .translated(0, compactTile ? 0 : -13));
        }
    }

private:
    const bool compactTile;
    const juce::String id;
    bool ownShadow = true;
    juce::Label name;
    juce::Slider slider;
    juce::ComboBox combo;
    juce::TextButton toggle;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> sliderAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> comboAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> buttonAttachment;
};

class ModuleButton : public juce::TextButton
{
public:
    std::function<void(const juce::MouseEvent&)> onDrag, onDrop;

    void mouseDown(const juce::MouseEvent& event) override
    {
        dragging = false;
        juce::TextButton::mouseDown(event);
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (!dragging && (!event.mods.isLeftButtonDown() || event.getDistanceFromDragStart() < 6))
        {
            juce::TextButton::mouseDrag(event);
            return;
        }
        if (!dragging)
        {
            dragging = true;
            setState(buttonNormal);
            setMouseCursor(juce::MouseCursor::DraggingHandCursor);
        }
        if (onDrag)
            onDrag(event);
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (!dragging)
        {
            juce::TextButton::mouseUp(event);
            return;
        }
        dragging = false;
        setState(buttonNormal);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        if (onDrop)
            onDrop(event);
    }

private:
    bool dragging = false;
};

// Echolot's two sides: the envelope draws the left repeats in the accent and the right ones in this, and the controls
// window tints its LEFT and RIGHT blocks the same way.
const juce::Colour echoRightColour { 0xff5ad0e6 };

class EchoEnvelope final : public juce::Component
{
public:
    void update(DelayPreview preview)
    {
        if (data != preview)
        {
            data = preview;
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        auto area = getLocalBounds().toFloat().reduced(.5f);
        g.setColour(panel);
        g.fillRoundedRectangle(area, 6);
        g.setColour(border);
        g.drawRoundedRectangle(area, 6, 1);
        area.reduce(12, 7);
        auto heading = area.removeFromTop(20);
        g.setColour(muted);
        g.setFont(font(13, true));
        g.drawText("Echo envelope", heading, juce::Justification::centredLeft);
        g.setFont(readoutFont(13.f));
        g.drawText(data.linked ? juce::String(juce::roundToInt(data.milliseconds)) + " ms / repeat"
                               : "L " + juce::String(juce::roundToInt(data.milliseconds)) + " / R "
                                     + juce::String(juce::roundToInt(data.millisecondsRight)) + " ms",
                   heading, juce::Justification::centredRight);
        area.removeFromTop(4);

        // A real time axis: the window steps through 1-2-5 lengths so it always holds at least four repeats, and
        // the repeats sit at n x Time, so turning Time slides them along until the window rescales. With the sides
        // unlinked the window fits the longer one.
        constexpr float floorDb = -48.f;
        const auto ms = juce::jlimit(.5f, 15900.f, data.milliseconds);
        const auto msRight = juce::jlimit(.5f, 15900.f, data.millisecondsRight);
        const auto longest = data.linked ? ms : juce::jmax(ms, msRight);
        auto span = 1.f;
        int divisions = 10;
        for (auto decade = 1.f; span < 4 * longest; decade *= 10)
            for (const auto& [factor, parts] : { std::pair { 1.f, 10 }, std::pair { 2.f, 4 }, std::pair { 5.f, 5 } })
                if (span < 4 * longest)
                    span = factor * decade, divisions = parts;
        const auto width = juce::jlimit(3.f, 8.f, area.getWidth() / 90);
        const auto first = area.getX() + width * .5f;
        const auto pixelsPerMs = (area.getRight() - width * .5f - first) / span;
        const auto bottom = area.getBottom();
        const auto label = [](float t)
        {
            return t >= 1000 ? juce::String(t / 1000, std::fmod(t, 1000.f) == 0 ? 0 : 1) + "s"
                             : juce::String(t, t < 10 && std::fmod(t, 1.f) != 0 ? 1 : 0) + "ms";
        };
        g.setFont(readoutFont(10.f));
        for (int i = 0; i <= divisions; ++i)
        {
            const auto t = span * i / divisions;
            const auto x = first + pixelsPerMs * t;
            g.setColour(border.withAlpha(.55f));
            g.drawVerticalLine(juce::roundToInt(x), area.getY(), bottom);
            if (i > 0)
            {
                g.setColour(muted.withAlpha(.5f));
                g.drawText(label(t), juce::Rectangle<float>(x - 44, area.getY(), 41, 11),
                           juce::Justification::centredRight);
            }
        }
        for (const auto db : { -12.f, -24.f, -36.f })
            g.drawHorizontalLine(juce::roundToInt(bottom - area.getHeight() * (1 - db / floorDb)),
                                 area.getX(), area.getRight());
        g.drawHorizontalLine(juce::roundToInt(bottom - 1), area.getX(), area.getRight());

        // Levels in dB above a -48 dB floor, so a soft feedback still shows its tail. Mix is a crossfade, so the
        // dry hit drops as the echoes rise.
        const auto heightFor = [&](float gain)
        {
            const auto db = juce::Decibels::gainToDecibels(gain, floorDb);
            return area.getHeight() * juce::jlimit(0.f, 1.f, 1 - db / floorDb);
        };
        const auto drawBar = [&](float x, float height, juce::Colour colour)
        {
            if (height < .5f)
                return;
            const juce::Rectangle<float> bar(x - width * .5f, bottom - height, width, height);
            // Each repeat glows on the phosphor like a trace.
            for (const auto& [spread, alpha] : { std::pair { 4.f, .08f }, std::pair { 2.f, .16f } })
            {
                g.setColour(colour.withMultipliedAlpha(alpha));
                g.fillRoundedRectangle(bar.expanded(spread, spread * .5f), 1 + spread);
            }
            g.setColour(colour);
            g.fillRoundedRectangle(bar, 1);
        };

        const auto colour = data.active ? accent : muted.withAlpha(.42f);
        const auto mix = juce::jlimit(0.f, 1.f, data.mix);
        drawBar(first, heightFor(1 - mix), muted.withAlpha(data.active ? .8f : .42f));
        // One side's repeats: bars at n x its time, each quieter by its feedback.
        const auto drawSide = [&](float sideMs, float feedback, juce::Colour sideColour)
        {
            juce::Path decay;
            auto level = mix;
            for (int repeat = 1; repeat * sideMs <= span * 1.0001f; ++repeat)
            {
                const auto x = first + pixelsPerMs * sideMs * repeat;
                const auto height = heightFor(level);
                const juce::Point<float> top(x, bottom - height);
                repeat == 1 ? decay.startNewSubPath(top) : decay.lineTo(top);
                drawBar(x, height, sideColour);
                level *= juce::jlimit(0.f, 1.f, feedback);
            }
            g.setColour(sideColour.withAlpha(.35f));
            g.strokePath(decay, juce::PathStrokeType(1.f));
        };
        if (mix > 0)
        {
            drawSide(ms, data.feedback, colour);
            if (!data.linked)
                drawSide(msRight, data.feedbackRight, data.active ? echoRightColour : muted.withAlpha(.42f));
        }
        retro::crtGlass(g, getLocalBounds().toFloat().reduced(.5f), 6);
    }

private:
    DelayPreview data { 0.0f, 0.0f, 0.0f, false };
};

// The Stretch program drawn over one pass: shaded where audio slows down, the ratio curve on a log scale above
// the LIVE rail, and a playhead following the audio thread. The compact form is the screen on the Stretch card.
// Once attached to its parameters, the START and LAND bars can be dragged along the map: they snap to sixteenths
// of the program (Alt places them freely) and a double-click returns a bar to its default.
class StretchMap final : public juce::Component
{
public:
    explicit StretchMap(bool strip) : compact(strip) { setInterceptsMouseClicks(false, false); }

    void attach(juce::RangedAudioParameter* start, juce::RangedAudioParameter* land)
    {
        bars = { start, land };
        setInterceptsMouseClicks(start != nullptr && land != nullptr, false);
    }

    void update(StretchPreview preview)
    {
        if (dragging >= 0)
            preview.start = data.start, preview.land = data.land;
        if (data != preview)
        {
            data = preview;
            repaint();
        }
    }

    void mouseMove(const juce::MouseEvent& event) override { setHovered(barAt(event.position)); }
    void mouseExit(const juce::MouseEvent&) override { setHovered(-1); }

    void mouseDown(const juce::MouseEvent& event) override
    {
        dragging = barAt(event.position);
        if (dragging < 0)
            return;
        bars[static_cast<size_t>(dragging)]->beginChangeGesture();
        moveBar(event);
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (dragging >= 0)
            moveBar(event);
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (dragging >= 0)
            bars[static_cast<size_t>(dragging)]->endChangeGesture();
        dragging = -1;
        setHovered(barAt(event.position));
        repaint();
    }

    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        const auto bar = barAt(event.position);
        if (bar < 0)
            return;
        auto* parameter = bars[static_cast<size_t>(bar)];
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(parameter->getDefaultValue());
        parameter->endChangeGesture();
        position(bar) = parameter->convertFrom0to1(parameter->getDefaultValue()) * .01f;
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        if (compact)
            paintScreen(g, getLocalBounds().toFloat().reduced(.5f));
        else
            paintPanel(g, getLocalBounds().toFloat().reduced(.5f));
    }

private:
    static constexpr float maximumRatio = 20.f;
    static constexpr int startBar = 0, landBar = 1;

    float& position(int bar) { return bar == startBar ? data.start : data.land; }
    float position(int bar) const { return bar == startBar ? data.start : data.land; }

    // The plotting area, shared by painting and by dragging the bars.
    juce::Rectangle<float> graphBounds() const
    {
        auto area = getLocalBounds().toFloat().reduced(.5f);
        if (compact)
            return area.reduced(7, 5).withTrimmedTop(13);
        area.reduce(12, 6);
        area.removeFromTop(24);
        area.removeFromRight(26);
        return area.withTrimmedBottom(1);
    }

    int barAt(juce::Point<float> point) const
    {
        if (bars[0] == nullptr || bars[1] == nullptr)
            return -1;
        const auto graph = graphBounds();
        if (point.y < graph.getY() - 6 || point.y > graph.getBottom() + 4)
            return -1;
        auto best = -1;
        auto nearest = compact ? 7.f : 8.f;
        // LAND is checked first, so when the bars meet the one pulled out is the end of the region.
        for (const auto bar : { landBar, startBar })
        {
            const auto x = graph.getX() + graph.getWidth() * position(bar);
            if (const auto distance = std::abs(point.x - x); distance < nearest)
            {
                nearest = distance;
                best = bar;
            }
        }
        return best;
    }

    void setHovered(int bar)
    {
        if (std::exchange(hovered, bar) != bar)
        {
            setMouseCursor(bar >= 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void moveBar(const juce::MouseEvent& event)
    {
        const auto graph = graphBounds();
        auto amount = juce::jlimit(0.f, 1.f, (event.position.x - graph.getX()) / juce::jmax(1.f, graph.getWidth()));
        if (!event.mods.isAltDown())
            amount = std::round(amount * 16.f) / 16.f;
        auto* parameter = bars[static_cast<size_t>(dragging)];
        parameter->setValueNotifyingHost(parameter->convertTo0to1(amount * 100.f));
        position(dragging) = amount;
        repaint();
    }

    // A draggable bar: a line through the map with a lettered tab at its top.
    void drawBar(juce::Graphics& g, juce::Rectangle<float> graph, int bar, float alpha) const
    {
        const auto colour = (bar == startBar ? amber : cream).withAlpha(alpha);
        const auto lit = bar == hovered || bar == dragging;
        const auto x = graph.getX() + graph.getWidth() * position(bar);
        g.setColour(colour.withMultipliedAlpha(lit ? 1.f : .8f));
        g.fillRect(x - (lit ? 1.f : .6f), graph.getY(), lit ? 2.f : 1.2f, graph.getHeight());
        const auto tab = juce::Rectangle<float>(compact ? 12.f : 14.f, compact ? 10.f : 11.f)
                             .withCentre({ x, graph.getY() + (compact ? 4.f : 5.f) });
        g.setColour(juce::Colours::black.withAlpha(.5f * alpha));
        g.fillRoundedRectangle(tab.translated(0, 1), 2);
        g.setColour(lit ? colour.brighter(.25f) : colour);
        g.fillRoundedRectangle(tab, 2);
        g.setColour(juce::Colour(0xff15132b).withAlpha(alpha));
        g.setFont(font(compact ? 9.f : 10.f, true));
        g.drawText(bar == startBar ? "S" : "L", tab, juce::Justification::centred, false);
    }

    juce::String draggingReadout() const
    {
        return juce::String(dragging == startBar ? "START " : "LAND ") + juce::String(juce::roundToInt(position(dragging) * 100.f)) + "%";
    }

    // Height of a ratio on the map: 0 at LIVE (1x), 1 at 20x.
    static float lift(float ratio) { return ratio <= 1 ? 0.f : std::log(ratio) / std::log(maximumRatio); }

    float ratioAt(float position) const
    {
        StretchControls controls;
        controls.ratio = data.ratio;
        controls.start = data.start;
        controls.land = data.land;
        controls.shape = data.shape;
        return TimeStretch::ratioAt(controls, position);
    }

    // Shades the columns where the program stretches and returns the outline of the ratio curve, on the same
    // fixed 1x-20x log scale everywhere so a height always means the same ratio.
    juce::Path shadeAndTrace(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour shade) const
    {
        const auto columns = juce::jmax(24, juce::roundToInt(area.getWidth()));
        juce::Path trace;
        g.setColour(shade);
        for (int i = 0; i <= columns; ++i)
        {
            const auto position = static_cast<float>(i) / static_cast<float>(columns);
            const auto ratio = ratioAt(juce::jmin(position, .9999f));
            const auto x = area.getX() + area.getWidth() * position;
            const auto y = area.getBottom() - lift(ratio) * area.getHeight();
            if (ratio > 0 && i < columns)
                g.fillRect(x, area.getY(), area.getWidth() / static_cast<float>(columns) + .5f, area.getHeight());
            i == 0 ? trace.startNewSubPath(x, y) : trace.lineTo(x, y);
        }
        return trace;
    }

    // The card's screen: a sunken indigo display with the curve scaled to the set ratio, START and LAND
    // markers, the playhead and a small status readout.
    void paintScreen(juce::Graphics& g, juce::Rectangle<float> area) const
    {
        g.setColour(juce::Colours::white.withAlpha(.1f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff0b0a1a));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(.55f), 0, area.getY(),
                                               juce::Colours::transparentBlack, 0, area.getY() + 10, false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.7f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto alpha = data.active ? 1.f : .35f;
        const auto graph = graphBounds();
        for (int i = 1; i < 8; ++i)
        {
            g.setColour(juce::Colour(0xff5a55a6).withAlpha(i % 4 == 0 ? .35f : .16f));
            g.drawVerticalLine(juce::roundToInt(graph.getX() + graph.getWidth() * static_cast<float>(i) / 8.f),
                               graph.getY(), graph.getBottom());
        }
        for (const auto ratio : { 2.f, 4.f, 8.f, 16.f })
        {
            g.setColour(juce::Colour(0xff5a55a6).withAlpha(ratio == 4.f || ratio == 16.f ? .3f : .14f));
            g.drawHorizontalLine(juce::roundToInt(graph.getBottom() - lift(ratio) * graph.getHeight()),
                                 graph.getX(), graph.getRight());
        }

        {
            const juce::Graphics::ScopedSaveState state(g);
            g.reduceClipRegion(graph.expanded(0, 1).toNearestInt());
            auto trace = shadeAndTrace(g, graph, amber.withAlpha(.07f * alpha));
            auto fill = trace;
            fill.lineTo(graph.getBottomRight());
            fill.lineTo(graph.getBottomLeft());
            fill.closeSubPath();
            g.setColour(amber.withAlpha(.24f * alpha));
            g.fillPath(fill);
            retro::crtTrace(g, trace, amber.withAlpha(alpha), 1.5f);
        }
        g.setColour(cream.withAlpha(.45f));
        g.drawLine(graph.getX(), graph.getBottom(), graph.getRight(), graph.getBottom(), 1.f);

        const auto x = graph.getX() + graph.getWidth() * data.phase;
        g.setColour(cream.withAlpha(.8f * alpha));
        g.drawLine(x, graph.getY() - 2, x, graph.getBottom(), 1.f);
        drawBar(g, graph, startBar, alpha);
        drawBar(g, graph, landBar, alpha);
        const auto y = graph.getBottom() - lift(data.stretching ? data.current : 1.f) * graph.getHeight();
        g.setColour(data.stretching ? amber.brighter(.3f) : cream);
        g.fillEllipse(x - 3, y - 3, 6, 6);

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(dragging >= 0 ? (dragging == startBar ? amber : cream) : cream.withAlpha(.55f));
        g.drawText(dragging >= 0 ? draggingReadout() : juce::String(data.ratio, 1) + "x max", status,
                   juce::Justification::centredLeft);
        g.setColour(data.stretching ? amber : cream.withAlpha(.8f));
        g.drawText(data.stretching ? juce::String(data.current, 2) + "x  " + juce::String(juce::roundToInt(data.debtSeconds * 1000)) + " ms"
                                   : juce::String("LIVE"),
                   status, juce::Justification::centredRight);
        paintTube(g, area, 5);
    }

    // The monitor's glass, and tracking trouble that grows the harder the program stretches the audio.
    void paintTube(juce::Graphics& g, juce::Rectangle<float> area, float radius) const
    {
        const auto strain = data.active && data.stretching ? .2f + .7f * lift(data.current) : 0.f;
        retro::trackingNoise(g, area, radius, strain, juce::Time::getMillisecondCounterHiRes() * .001, seed);
        retro::crtGlass(g, area, radius);
    }

    void paintPanel(juce::Graphics& g, juce::Rectangle<float> area) const
    {
        g.setColour(juce::Colour(0xff0c0b1d).withAlpha(.92f));
        g.fillRoundedRectangle(area, 6);
        g.setColour(border);
        g.drawRoundedRectangle(area, 6, 1);
        area.reduce(12, 6);
        auto heading = area.removeFromTop(20);
        g.setColour(muted);
        g.setFont(font(13, true));
        if (dragging >= 0)
            g.setColour(dragging == startBar ? amber : cream);
        g.drawText(dragging >= 0 ? draggingReadout() : juce::String("Stretch map"), heading,
                   juce::Justification::centredLeft);
        g.setFont(readoutFont(13.f));
        g.setColour(data.stretching ? amber : cream.withAlpha(.8f));
        const auto status = data.stretching
            ? juce::String(data.current, 2) + "x   debt " + juce::String(juce::roundToInt(data.debtSeconds * 1000)) + " ms"
            : juce::String("LIVE");
        g.drawText(status, heading, juce::Justification::centredRight);

        area.removeFromTop(4);
        const auto labels = area.removeFromRight(26);
        const auto graph = graphBounds();
        for (int i = 0; i <= 8; ++i)
        {
            g.setColour(border.withAlpha(i % 4 == 0 ? .7f : .35f));
            g.drawVerticalLine(juce::roundToInt(graph.getX() + graph.getWidth() * static_cast<float>(i) / 8.f),
                               graph.getY(), graph.getBottom());
        }
        g.setFont(readoutFont(10.f));
        for (const auto ratio : { 4.f, 16.f })
        {
            const auto y = graph.getBottom() - lift(ratio) * graph.getHeight();
            g.setColour(border.withAlpha(.45f));
            g.drawHorizontalLine(juce::roundToInt(y), graph.getX(), graph.getRight());
            g.setColour(muted.withAlpha(.8f));
            g.drawText(juce::String(static_cast<int>(ratio)) + "x", labels.withY(y - 6).withHeight(12),
                       juce::Justification::centredRight);
        }
        g.setColour(muted.withAlpha(.8f));
        g.drawText("LIVE", labels.withY(graph.getBottom() - 10).withHeight(12), juce::Justification::centredRight);

        const auto alpha = data.active ? 1.f : .4f;
        auto trace = shadeAndTrace(g, graph, amber.withAlpha(.08f * alpha));
        auto fill = trace;
        fill.lineTo(graph.getBottomRight());
        fill.lineTo(graph.getBottomLeft());
        fill.closeSubPath();
        g.setColour(amber.withAlpha(.22f * alpha));
        g.fillPath(fill);
        retro::crtTrace(g, trace, amber.withAlpha(alpha), 1.6f);
        g.setColour(cream.withAlpha(.6f));
        g.drawLine(graph.getX(), graph.getBottom(), graph.getRight(), graph.getBottom(), 1.2f);

        const auto x = graph.getX() + graph.getWidth() * data.phase;
        g.setColour(cream.withAlpha(.85f));
        g.drawLine(x, graph.getY(), x, graph.getBottom(), 1.2f);
        drawBar(g, graph, startBar, alpha);
        drawBar(g, graph, landBar, alpha);
        const auto y = graph.getBottom() - lift(data.stretching ? data.current : 1.f) * graph.getHeight();
        g.setColour(data.stretching ? amber.brighter(.3f) : cream);
        g.fillEllipse(x - 3.5f, y - 3.5f, 7, 7);
        paintTube(g, getLocalBounds().toFloat().reduced(.5f), 6);
    }

    const juce::Colour amber { 0xffffb347 }, cream { retro::palette::cream };
    const bool compact;
    StretchPreview data;
    const juce::uint32 seed = static_cast<juce::uint32>(juce::Random::getSystemRandom().nextInt());
    std::array<juce::RangedAudioParameter*, 2> bars {};
    int hovered = -1, dragging = -1;
};

const juce::Colour cream = retro::palette::cream;
const juce::Colour charcoal = retro::palette::charcoal;

using Area = juce::Rectangle<int>;

void drawOpticallyCentred(juce::Graphics& g, const juce::String& text, const juce::Font& typeface, Area area)
{
    if (text.isEmpty() || area.isEmpty())
        return;

    juce::GlyphArrangement glyphs;
    glyphs.addFittedText(typeface, text, static_cast<float>(area.getX()), static_cast<float>(area.getY()),
                         static_cast<float>(area.getWidth()), static_cast<float>(area.getHeight()),
                         juce::Justification::centred, 1, .76f);
    juce::Path outlines;
    glyphs.createPath(outlines);
    const auto inkBounds = outlines.getBounds();
    if (!inkBounds.isEmpty())
    {
        const auto offset = area.toFloat().getCentre() - inkBounds.getCentre();
        glyphs.moveRangeOfGlyphs(0, -1, offset.x, offset.y);
    }
    glyphs.draw(g);
}

constexpr int slotWidth = 248, slotHeight = 150;
constexpr int cavityInset = 13, cavityTop = 35, cavityBottom = 8;
constexpr int drawerOverlap = 4;
constexpr float compactDividerPosition = 90.f / 513.f; // Engraved rule across every compact face.
constexpr float cartridgeAspect = static_cast<float>(slotWidth - 2 * cavityInset)
    / (slotHeight - cavityTop - cavityBottom);

// The bar across the top of a seated cartridge's dock, in three groups on one centre line:
//
//   [power] [dice]   ( A|B  |  D o   W o )   [panel] [eject]
//
// The left pair works the card, the right pair opens or removes it, and the sunken well between them holds what
// can be patched: the bus lamps, then the two level dots, each a ring plus the socket a cable plugs into. The well
// is centred in the room between the dice and the panel key, and its contents are centred in it, so the bar reads
// as balanced whatever the card's width. The dock art paints the well from the same numbers, so the two cannot
// drift apart.
struct DockBar
{
    Area power, dice, patch, dry, wet, details, eject;
    juce::Rectangle<float> well;
    float divider = 0;

    static DockBar lay(int width)
    {
        constexpr int key = 17, line = 8;           // the 17-pixel keys, and the top of the line they sit on
        constexpr int dotWidth = key + 16, dotGap = 4, patchWidth = 26, patchGap = 10, padding = 7;
        DockBar bar;
        bar.eject = Area(width - 30, line, key, key);
        bar.details = bar.eject.translated(-23, 0);
        const auto centreY = bar.eject.getCentreY();
        bar.power = Area(16, 16).withCentre({ 16, centreY });
        bar.dice = Area(30, line, key, key);

        const auto contents = patchWidth + patchGap + dotWidth * 2 + dotGap;
        const auto wellWidth = contents + padding * 2;
        const auto room = bar.details.getX() - bar.dice.getRight();
        const auto left = bar.dice.getRight() + (room - wellWidth) / 2;
        bar.well = juce::Rectangle<float>(static_cast<float>(left), static_cast<float>(centreY) - 11.f,
                                          static_cast<float>(wellWidth), 22.f);
        auto x = left + padding;
        bar.patch = Area(x, centreY - 6, patchWidth, 12);
        x += patchWidth;
        bar.divider = static_cast<float>(x) + patchGap * .5f - .5f;
        x += patchGap;
        bar.dry = Area(x, line, dotWidth, key);
        bar.wet = bar.dry.translated(dotWidth + dotGap, 0);
        return bar;
    }
};

class CartridgeImages
{
public:
    enum Part { slot };
    enum Sprite { valueDisplay, selector, lampOn, lampOff, track, thumb };
    enum Key { generate, prev, next, options, controls, close, off, on };

    void draw(juce::Graphics& g, Part, Area bounds) const { retro::dock(g, bounds); }
    void drawSeated(juce::Graphics& g, Area bounds, juce::Rectangle<float> well, float divider) const
    {
        retro::seatedDock(g, bounds, well, divider);
    }
    void drawHeader(juce::Graphics& g, Area area) const { retro::header(g, area); }
    void drawRack(juce::Graphics& g, Area area) const { retro::rackFrame(g, area); }
    void drawConnector(juce::Graphics& g, Area area, float opacity = 1.f) const { retro::connector(g, area, opacity); }
    void drawPanel(juce::Graphics& g, Area area, size_t effect) const
    {
        retro::face(g, area, effect, compactDividerPosition);
    }

    Area fitInspector(Area area, size_t) const { return fit(area, 760.f / 397.f); }
    void drawInspector(juce::Graphics& g, Area area, size_t effect) const { retro::inspectorPlate(g, area, effect); }
    void drawInspectorClose(juce::Graphics& g, Area area, float opacity) const
    {
        retro::key(g, retro::Key::inspectorClose, area.reduced(2), opacity);
    }
    void drawInspectorValue(juce::Graphics& g, Area area) const { retro::valueWell(g, area.reduced(1), false); }
    Area inspectorSwitchBounds(Area area) const { return fit(area.reduced(1), 751.f / 157.f); }
    void drawInspectorSwitch(juce::Graphics& g, Area area, bool on, float opacity) const
    {
        retro::inspectorSwitch(g, inspectorSwitchBounds(area), on, opacity);
    }

    // The ink this card's captions are printed in. The choice and the proof that it can be read both live in
    // RetroArt beside the panel colours themselves, where a new card cannot be given an unreadable pairing
    // without failing the build. This used to be a hand-kept list of light panels here, and it was missed
    // three times: Moodring, then TIME DEBT and RICOCHET, then FERAL and ALLOY.
    static juce::Colour panelText(size_t effect) { return retro::panelInk(effect); }

    void drawAdd(juce::Graphics& g, Area area, float opacity) const { retro::addFrame(g, area, opacity); }
    void drawPreset(juce::Graphics& g, Area area) const { retro::presetHousing(g, area); }

    void drawButtonFace(juce::Graphics& g, Key key, Area area, float opacity = 1.f) const
    {
        static constexpr std::array<retro::Key, 8> faces { retro::Key::generate, retro::Key::previous,
            retro::Key::next, retro::Key::options, retro::Key::controls, retro::Key::close,
            retro::Key::toggleOff, retro::Key::toggleOn };
        retro::key(g, faces[static_cast<size_t>(key)], area, opacity);
    }

    void drawSignal(juce::Graphics& g, Area area, const std::array<float, 2>& peaks) const
    {
        retro::signal(g, area, peaks);
    }

    void drawDock(juce::Graphics& g, Area area, bool cartridge, float opacity = 1) const
    {
        retro::port(g, area, cartridge, opacity);
    }

    void drawSprite(juce::Graphics& g, Sprite sprite, Area area, float opacity = 1) const
    {
        retro::lamp(g, area, sprite != lampOff, opacity);
    }

    void drawKey(juce::Graphics& g, Sprite sprite, Area area, float opacity = 1) const
    {
        if (sprite == valueDisplay)
            retro::valueWell(g, area, true);
        else
            retro::scrollTrack(g, area, sprite == thumb, opacity);
    }

    void drawSelector(juce::Graphics& g, Area area, bool focused, float opacity = 1.f) const
    {
        const auto chevron = scaledCapWidths(area, selectorReferenceHeight, selectorLeftWidth, selectorRightWidth)[1];
        retro::selector(g, area, focused, chevron, opacity);
    }

    static Area selectorTextArea(Area area)
    {
        const auto right = scaledCapWidths(area, selectorReferenceHeight, selectorLeftWidth,
                                           selectorRightWidth)[1];
        // The text keeps clear of the chevron by the same margin on both sides, so it sits on the selector's own
        // centre line, under its caption; a long name still squeezes to fit.
        const auto inset = juce::jmax(juce::jmax(4, area.getHeight() / 6), right + 2);
        if (area.getWidth() - 2 * inset >= area.getWidth() / 2)
            return area.reduced(inset, 2);
        const auto leftInset = juce::jmax(4, area.getHeight() / 6);
        return area.withTrimmedLeft(leftInset).withTrimmedRight(right + 2).reduced(0, 2);
    }

    void drawSliderTrack(juce::Graphics& g, Sprite sprite, Area area, bool, float opacity = 1) const
    {
        retro::scrollTrack(g, area, sprite == thumb, opacity);
    }

    void drawDeck(juce::Graphics& g, Area area) const { retro::deck(g, area); }
    void drawShelf(juce::Graphics& g, Area area) const { retro::shelf(g, area); }

    static Area fitCartridge(Area available) { return fit(available, cartridgeAspect); }

    void drawKnob(juce::Graphics& g, juce::Point<float> centre, int diameter, float angle,
                  size_t effect = editorModuleCount) const
    {
        retro::knob(g, centre, static_cast<float>(diameter), angle, effect);
    }

    void drawCartridge(juce::Graphics& g, Area area, int type, bool highlighted, float opacity = 1) const
    {
        retro::seatedCartridge(g, area, static_cast<size_t>(type), highlighted ? opacity * .88f : opacity);
    }

    void drawSeatShadow(juce::Graphics& g, Area cavity) const { retro::seatShadow(g, cavity); }

private:
    static constexpr int selectorReferenceHeight = 246, selectorLeftWidth = 76, selectorRightWidth = 243;

    static Area fit(Area available, float aspectRatio)
    {
        const auto width = juce::jmin(available.getWidth(), juce::roundToInt(available.getHeight() * aspectRatio));
        return available.withSizeKeepingCentre(width, juce::roundToInt(width / aspectRatio));
    }

    static std::array<int, 2> scaledCapWidths(Area area, int sourceHeight, int left, int right)
    {
        const auto scale = juce::jmin(static_cast<float>(area.getHeight()) / sourceHeight,
                                     static_cast<float>(area.getWidth() - 1) / (left + right));
        return { juce::roundToInt(left * scale), juce::roundToInt(right * scale) };
    }

    juce::SharedResourcePointer<retro::Grain> grain; // Keeps the procedural texture alive.
};

class ValueDisplay final : public juce::Label
{
public:
    ValueDisplay(const CartridgeImages& artwork, juce::Slider& slider)
        : art(artwork), compact(static_cast<bool>(slider.getProperties()["cassette_compact"]))
    {
        setComponentID(slider.getComponentID() + "_value");
        setJustificationType(juce::Justification::centred);
        setKeyboardType(juce::TextInputTarget::decimalKeyboard);
        setFont(readoutFont(12.f));
        setBorderSize({ 1, 5, 1, 5 });
        setColour(backgroundColourId, juce::Colours::transparentBlack);
        setColour(outlineColourId, juce::Colours::transparentBlack);
        setColour(textColourId, cream);
        setColour(juce::TextEditor::textColourId, cream);
        setColour(juce::TextEditor::backgroundColourId, panel);
        setColour(juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
        setColour(juce::TextEditor::focusedOutlineColourId, accent.withAlpha(.65f));
        getProperties().set("cassette_readout", true);
    }

    void paint(juce::Graphics& g) override
    {
        if (compact)
            art.drawKey(g, CartridgeImages::valueDisplay, getLocalBounds());
        else
            art.drawInspectorValue(g, getLocalBounds());
        juce::Label::paint(g);

        // The knob above stands taller than this display, so its shadow falls across it too; the same shadow,
        // painted again over the display, carries on seamlessly from the panel.
        if (auto* slider = dynamic_cast<juce::Slider*>(getParentComponent()))
        {
            const auto layout = slider->getLookAndFeel().getSliderLayout(*slider);
            const auto knob = knobArea(*slider, layout.sliderBounds).translated(static_cast<float>(-getX()),
                                                                               static_cast<float>(-getY()));
            if (knob.getWidth() >= 12)
                droppedKnobShadow(g, knob.getCentre(), knob.getWidth(), knobDrop(*slider));
        }
    }

private:
    const CartridgeImages& art;
    const bool compact;
};

class CartridgeLook final : public juce::LookAndFeel_V4
{
public:
    explicit CartridgeLook(const CartridgeImages& artwork) : art(artwork)
    {
        setColour(juce::ComboBox::backgroundColourId, panel);
        setColour(juce::ComboBox::textColourId, cream);
        // Not quite opaque, so menu windows are transparent and their rounded corners show the app behind them.
        setColour(juce::PopupMenu::backgroundColourId, panel.withAlpha(.98f));
        setColour(juce::PopupMenu::textColourId, ink);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, muted.darker(.52f));
        setColour(juce::PopupMenu::highlightedTextColourId, ink);
        setColour(juce::TextEditor::highlightColourId, accent.withAlpha(.36f));
        setColour(juce::CaretComponent::caretColourId, cream);
    }

    juce::Font getComboBoxFont(juce::ComboBox&) override { return font(13.5f); }
    juce::Font getPopupMenuFont() override { return font(15.f); }

    int getPopupMenuBorderSizeWithOptions(const juce::PopupMenu::Options&) override { return 5; }

    void drawPopupMenuBackgroundWithOptions(juce::Graphics& g, int width, int height,
                                            const juce::PopupMenu::Options&) override
    {
        retro::menuPanel(g, { 0, 0, width, height });
    }

    void drawPopupMenuItemWithOptions(juce::Graphics& g, const juce::Rectangle<int>& area, bool highlighted,
                                      const juce::PopupMenu::Item& item, const juce::PopupMenu::Options&) override
    {
        retro::menuItem(g, area, item.text, item.isSeparator, item.isEnabled && !item.isSectionHeader,
                        highlighted && !item.isSectionHeader, item.isTicked,
                        item.subMenu != nullptr);
    }

    void getIdealPopupMenuItemSizeWithOptions(const juce::String& text, bool separator, int, int& width, int& height,
                                              const juce::PopupMenu::Options&) override
    {
        if (separator)
        {
            width = 40;
            height = 9;
            return;
        }
        height = 27;
        width = juce::roundToInt(juce::GlyphArrangement::getStringWidth(font(15.f), text)) + 66;
    }
    juce::Label* createSliderTextBox(juce::Slider& slider) override { return new ValueDisplay(art, slider); }

    juce::Slider::SliderLayout getSliderLayout(juce::Slider& slider) override
    {
        auto layout = juce::LookAndFeel_V4::getSliderLayout(slider);
        if (slider.getTextBoxPosition() == juce::Slider::TextBoxBelow)
            layout.sliderBounds = layout.sliderBounds.withTrimmedBottom(
                static_cast<bool>(slider.getProperties()["cassette_hero"]) ? 0 : 6);
        return layout;
    }

    // Tooltips are small dark metal plates like the drawer's tray: a bold name over a wrapped description, with a gold
    // edge. The first line of the text is the title.
    static juce::TextLayout tooltipLayout(const juce::String& text, float width)
    {
        const auto title = text.upToFirstOccurrenceOf("\n", false, false);
        const auto body = text.fromFirstOccurrenceOf("\n", false, false);
        juce::AttributedString string;
        string.setJustification(juce::Justification::topLeft);
        string.append(title, font(14.5f, true), cream);
        if (body.isNotEmpty())
            string.append("\n" + body, font(12.5f), cream.withAlpha(.78f));
        juce::TextLayout layout;
        layout.createLayout(string, width);
        return layout;
    }

    juce::Rectangle<int> getTooltipBounds(const juce::String& tipText, juce::Point<int> screenPos,
                                          juce::Rectangle<int> parentArea) override
    {
        constexpr float maxWidth = 250.f;
        const auto layout = tooltipLayout(tipText, maxWidth);
        const auto width = juce::roundToInt(layout.getWidth()) + 28, height = juce::roundToInt(layout.getHeight()) + 20;
        // Shelf cartridges sit low in the window, so the plate opens above the pointer; near the top it drops below.
        auto bounds = juce::Rectangle<int>(width, height).withCentre({ screenPos.x, screenPos.y - height / 2 - 20 });
        if (bounds.getY() < parentArea.getY() + 4)
            bounds.setY(screenPos.y + 24);
        return bounds.constrainedWithin(parentArea.reduced(4));
    }

    void drawTooltip(juce::Graphics& g, const juce::String& text, int width, int height) override
    {
        const auto area = juce::Rectangle<float>(static_cast<float>(width), static_cast<float>(height)).reduced(.5f);
        g.setColour(juce::Colours::black.withAlpha(.45f));
        g.fillRoundedRectangle(area.translated(0, 1.5f), 8);
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff2f353b), 0, area.getY(), juce::Colour(0xff171a1e), 0, area.getBottom(), false));
        g.fillRoundedRectangle(area, 8);
        g.setColour(juce::Colours::white.withAlpha(.07f));
        g.drawRoundedRectangle(area.reduced(1.f), 7, 1.f);
        g.setColour(juce::Colours::black.withAlpha(.85f));
        g.drawRoundedRectangle(area, 8, 1.f);
        // A gold edge down the left, the way the cards carry a rule under their headers.
        juce::Path edge;
        edge.addRoundedRectangle(area.getX() + 5.f, area.getY() + 8.f, 2.5f, area.getHeight() - 16.f, 1.2f);
        g.setColour(juce::Colour(0xffe6c15a).withAlpha(.85f));
        g.fillPath(edge);
        tooltipLayout(text, static_cast<float>(width) - 28.f).draw(g, area.reduced(14.f, 10.f).withTrimmedLeft(4.f));
    }

    void positionComboBoxText(juce::ComboBox& combo, juce::Label& text) override
    {
        text.setBounds(CartridgeImages::selectorTextArea(combo.getLocalBounds()));
        // A selector that only ever shows a prompt (it applies a choice and goes back) is dimmed and set to the left.
        const auto prompt = static_cast<bool>(combo.getProperties()["prompt"]);
        text.setJustificationType(prompt ? juce::Justification::centredLeft : juce::Justification::centred);
        text.setColour(juce::Label::textColourId, prompt ? cream.withAlpha(.5f) : combo.findColour(juce::ComboBox::textColourId));
        text.setBorderSize({});
        text.setFont(getComboBoxFont(combo));
        text.setMinimumHorizontalScale(.72f);
        text.getProperties().set("cassette_header_text", combo.getProperties()["cassette_header_text"]);
    }

    void drawLabel(juce::Graphics& g, juce::Label& text) override
    {
        if (text.isBeingEdited())
        {
            juce::LookAndFeel_V4::drawLabel(g, text);
            return;
        }

        if (const auto* card = text.getProperties().getVarPointer("cassette_title"))
        {
            retro::title(g, text.getLocalBounds(), text.getText(), static_cast<size_t>(static_cast<int>(*card)));
            return;
        }

        const auto colour = text.findColour(juce::Label::textColourId).withMultipliedAlpha(text.isEnabled() ? 1.f : .5f);
        if (static_cast<bool>(text.getProperties()["cassette_header_text"]))
        {
            drawPrinted(g, colour, [&] { drawOpticallyCentred(g, text.getText(), text.getFont(), text.getLocalBounds()); });
            return;
        }

        g.fillAll(text.findColour(juce::Label::backgroundColourId));
        const auto typeface = getLabelFont(text);
        const auto area = getLabelBorderSize(text).subtractedFrom(text.getLocalBounds());
        const auto lines = juce::jmax(1, static_cast<int>(static_cast<float>(area.getHeight()) / typeface.getHeight()));
        g.setFont(typeface);
        const auto draw = [&]
        {
            g.drawFittedText(text.getText(), area, text.getJustificationType(), lines, text.getMinimumHorizontalScale());
        };
        if (static_cast<bool>(text.getProperties()["cassette_readout"]))
            drawGlowing(g, colour, draw);
        else
            drawPrinted(g, colour, draw);
    }

    void drawComboBox(juce::Graphics& g, int width, int height, bool down, int, int, int, int,
                      juce::ComboBox& combo) override
    {
        const bool focused = down || combo.isPopupActive() || combo.hasKeyboardFocus(true);
        art.drawSelector(g, Area(width, height), focused, combo.isEnabled() ? 1.f : .45f);
    }

    void drawButtonBackground(juce::Graphics& g, juce::Button& button, const juce::Colour&,
                              bool over, bool down) override
    {
        const auto face = buttonFace(button);
        const auto bounds = button.getLocalBounds();
        const auto opacity = !button.isEnabled() ? .45f : down ? .82f : over ? .94f : 1.0f;
        switch (face)
        {
            case ButtonFace::lamp:
                // A lamp held dark by the power-on sequence stays off whatever the parameter says.
                art.drawSprite(g, button.getToggleState() && !static_cast<bool>(button.getProperties()["cassette_dark"])
                                      ? CartridgeImages::lampOn : CartridgeImages::lampOff,
                               bounds, opacity);
                break;
            case ButtonFace::presetName: break;
            case ButtonFace::selector:
                art.drawSelector(g, bounds, down || button.hasKeyboardFocus(true), opacity);
                return;
            case ButtonFace::previous: art.drawButtonFace(g, CartridgeImages::prev, bounds, opacity); break;
            case ButtonFace::next: art.drawButtonFace(g, CartridgeImages::next, bounds, opacity); break;
            case ButtonFace::options: art.drawButtonFace(g, CartridgeImages::options, bounds, opacity); break;
            case ButtonFace::controls:
                // The card's input for the knobs in its full controls; clicking it opens them.
                paintPanelSocket(g, bounds.toFloat().getCentre(), juce::jmin(bounds.getWidth(), bounds.getHeight()) * .72f,
                                 opacity, button.isOver() || button.isDown());
                break;
            case ButtonFace::close: art.drawButtonFace(g, CartridgeImages::close, bounds, opacity); break;
            case ButtonFace::dice:
            {
                // A small die: clicking it deals the card a new setting.
                const auto side = juce::jmin(bounds.getWidth(), bounds.getHeight()) * .82f;
                const auto die = bounds.toFloat().withSizeKeepingCentre(side, side);
                const auto lit = button.isOver() || button.isDown();
                g.setColour(juce::Colours::black.withAlpha(.5f * opacity));
                g.fillRoundedRectangle(die.translated(.6f, 1.2f), 3.5f);
                g.setGradientFill(juce::ColourGradient(juce::Colour(0xff3a4046).withAlpha(opacity), die.getX(), die.getY(),
                                                       juce::Colour(0xff1d2024).withAlpha(opacity), die.getX(), die.getBottom(), false));
                g.fillRoundedRectangle(die, 3.5f);
                g.setColour(cream.withAlpha((lit ? .95f : .6f) * opacity));
                g.drawRoundedRectangle(die.reduced(.5f), 3.5f, 1.f);
                const auto pip = side * .1f;
                for (const auto [fx, fy] : { std::pair { .27f, .27f }, std::pair { .73f, .27f }, std::pair { .5f, .5f },
                                             std::pair { .27f, .73f }, std::pair { .73f, .73f } })
                    g.fillEllipse(juce::Rectangle<float>(pip * 2, pip * 2).withCentre(
                        { die.getX() + die.getWidth() * fx, die.getY() + die.getHeight() * fy }));
                break;
            }
            case ButtonFace::chip:
                // A category tab: a cap that presses into its rail when it is on and lights in its own colour.
                // FLIPMATIK gets the strange cards' pink, so the tag that means "nothing else does this" is not
                // one of a row of identical blue ones.
                retro::tag(g, bounds, button.getButtonText(),
                           button.getButtonText().equalsIgnoreCase("FLIPMATIK") ? juce::Colour(0xffff6fae)
                                                                                : juce::Colour(0xff46c4e0),
                           button.getToggleState(), button.isOver() || button.isDown(), opacity);
                break;
            case ButtonFace::search:
                // The key that opens the shelf's search row: a cap that goes down and lights while it is out,
                // like every other key on the deck, rather than a bare outline floating on the shelf.
                retro::searchKey(g, bounds, button.getToggleState(), button.isOver() || button.isDown(), opacity);
                break;
            case ButtonFace::patchList:
            {
                // The key at the end of the patch bay that opens the modulation manager. Drawn as three short
                // leads over the word, so it reads as "the cables, listed" rather than as another jack: a tenth
                // socket at the end of the bay would be the one wrong thing to put here.
                const auto lit = button.getToggleState() || button.isOver() || button.isDown();
                auto plate = bounds.toFloat().reduced(.5f);
                g.setColour(juce::Colour(0xff0d1317).withAlpha(opacity));
                g.fillRoundedRectangle(plate, 4.f);
                g.setColour(juce::Colours::black.withAlpha(.75f * opacity));
                g.drawRoundedRectangle(plate, 4.f, 1.f);
                g.setColour(juce::Colours::white.withAlpha((lit ? .24f : .1f) * opacity));
                g.drawRoundedRectangle(plate.reduced(1.2f), 3.f, 1.f);
                // Two leads with room to hang, rather than three crammed into the same band: at this size the
                // third one only made the first two unreadable.
                auto bay = plate.removeFromTop(plate.getHeight() * .58f).reduced(4.f, 3.f);
                static constexpr std::array<juce::uint32, 2> wires { 0xffe0473c, 0xff5ad0e6 };
                for (int i = 0; i < 2; ++i)
                {
                    const auto inset = 1.5f * static_cast<float>(i);
                    const auto x0 = bay.getX() + inset, x1 = bay.getRight() - inset;
                    const auto y = bay.getY() + bay.getHeight() * (.2f + .34f * static_cast<float>(i));
                    juce::Path lead;
                    lead.startNewSubPath(x0, y);
                    lead.quadraticTo((x0 + x1) * .5f, y + bay.getHeight() * .46f, x1, y);
                    const juce::Colour wire(wires[static_cast<size_t>(i)]);
                    g.setColour(juce::Colours::black.withAlpha(.5f * opacity));
                    g.strokePath(lead, juce::PathStrokeType(2.6f, juce::PathStrokeType::curved));
                    g.setColour(wire.withAlpha((lit ? 1.f : .72f) * opacity));
                    g.strokePath(lead, juce::PathStrokeType(1.4f, juce::PathStrokeType::curved));
                    for (const auto end : { juce::Point<float>(x0, y), juce::Point<float>(x1, y) })
                    {
                        g.setColour(juce::Colours::black.withAlpha(.75f * opacity));
                        g.fillEllipse(juce::Rectangle<float>(4.2f, 4.2f).withCentre(end));
                        g.setColour(wire.withAlpha((lit ? 1.f : .82f) * opacity));
                        g.fillEllipse(juce::Rectangle<float>(2.8f, 2.8f).withCentre(end));
                    }
                }
                g.setColour(cream.withAlpha((lit ? .98f : .64f) * opacity));
                g.setFont(readoutFont(9.f));
                g.drawText("MODS", plate.toNearestInt(), juce::Justification::centred);
                break;
            }
            case ButtonFace::inspectorClose: art.drawInspectorClose(g, bounds, opacity); break;
            case ButtonFace::inspectorToggle:
                art.drawInspectorSwitch(g, bounds, button.getToggleState(), opacity);
                break;
            case ButtonFace::generate: art.drawButtonFace(g, CartridgeImages::generate, bounds, opacity); break;
            case ButtonFace::toggle:
                art.drawButtonFace(g, button.getToggleState() ? CartridgeImages::on : CartridgeImages::off, bounds, opacity);
                break;
        }
        drawFocus(g, button);
    }

    void drawButtonText(juce::Graphics& g, juce::TextButton& button, bool over, bool) override
    {
        const auto face = buttonFace(button);
        if (face == ButtonFace::inspectorToggle)
        {
            drawInspectorSwitchText(g, button);
            return;
        }
        // The chip draws its own word, in its own colour, with its background (see drawButtonBackground).
        if (face != ButtonFace::selector && face != ButtonFace::presetName)
            return;
        const auto bounds = button.getLocalBounds();
        const auto textArea = face == ButtonFace::selector ? CartridgeImages::selectorTextArea(bounds)
                                                           : bounds.reduced(4, 0);
        const auto colour = over ? juce::Colours::white : cream;
        if (face == ButtonFace::selector)
        {
            drawPrinted(g, colour, [&] { drawOpticallyCentred(g, button.getButtonText(), font(13.5f), textArea); });
            return;
        }

        // The preset name sits behind glass like a backlit display.
        g.setFont(font(15.f));
        drawGlowing(g, colour, [&]
            { g.drawFittedText(button.getButtonText(), textArea, juce::Justification::centred, 1, .75f); });
    }

    // Light text gets a cast shadow; dark ink on a light panel gets a letterpress highlight below it.
    template <typename Draw>
    static void drawPrinted(juce::Graphics& g, juce::Colour colour, Draw&& draw)
    {
        {
            const juce::Graphics::ScopedSaveState state(g);
            g.addTransform(juce::AffineTransform::translation(0, 1.f));
            g.setColour(colour.getPerceivedBrightness() > .5f ? juce::Colours::black.withAlpha(.6f * colour.getFloatAlpha())
                                                               : juce::Colours::white.withAlpha(.28f * colour.getFloatAlpha()));
            draw();
        }
        g.setColour(colour);
        draw();
    }

    template <typename Draw>
    static void drawGlowing(juce::Graphics& g, juce::Colour colour, Draw&& draw)
    {
        for (const auto& offset : { juce::Point<float>(-1, 0), { 1, 0 }, { 0, -1 }, { 0, 1 } })
        {
            const juce::Graphics::ScopedSaveState state(g);
            g.addTransform(juce::AffineTransform::translation(offset));
            g.setColour(colour.withMultipliedAlpha(.16f));
            draw();
        }
        g.setColour(colour);
        draw();
    }

    void drawScrollbar(juce::Graphics& g, juce::ScrollBar&, int x, int y, int w, int h, bool vertical,
                       int thumbStart, int thumbSize, bool over, bool down) override
    {
        const Area groove(x, y, w, h);
        art.drawSliderTrack(g, CartridgeImages::track, groove, vertical, .72f);
        if (thumbSize > 0)
        {
            const auto cap = vertical ? Area(x, thumbStart, w, thumbSize) : Area(thumbStart, y, thumbSize, h);
            art.drawSliderTrack(g, CartridgeImages::thumb, cap, vertical, down || over ? 1.f : .82f);
        }
    }

    void drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height,
                          float proportion, float start, float end, juce::Slider& slider) override
    {
        const auto& properties = slider.getProperties();
        const auto hero = static_cast<bool>(properties["cassette_hero"]);
        const auto knob = knobArea(slider, { x, y, width, height });
        const auto diameter = juce::roundToInt(knob.getWidth());
        if (diameter < 12)
            return;

        const auto effect = static_cast<int>(properties.getWithDefault("cassette_effect", static_cast<int>(editorModuleCount)));
        const auto centre = knob.getCentre();
        auto shown = proportion;
        if (const auto* sweep = properties.getVarPointer("cassette_sweep"))
        {
            // Power-on self test: the pointer swings up to its end stop, then falls back onto its setting.
            const auto progress = static_cast<float>(*sweep);
            constexpr float rise = .42f;
            if (progress < rise)
            {
                const auto u = progress / rise;
                shown = u * u * (3.f - 2.f * u);
            }
            else
                shown = 1.f + (proportion - 1.f) * easeOutBack((progress - rise) / (1.f - rise));
            shown = juce::jlimit(0.f, 1.f, shown);
        }
        const auto angle = std::lerp(start, end, shown);
        const auto drop = knobDrop(slider);
        const auto lifted = juce::roundToInt(static_cast<float>(diameter) * (1.f + .3f * drop));
        const auto paintKnob = [&](juce::Graphics& target)
        {
            if (hero)
            {
                const auto ink = juce::Colour(static_cast<juce::uint32>(static_cast<juce::int64>(properties["cassette_ink"])));
                retro::knobScale(target, centre, diameter * .5f + 1.f, start, end, ink);
            }
            art.drawKnob(target, centre, lifted, angle, static_cast<size_t>(effect));
        };

        // While a knob animates it is drawn directly; at rest its picture is kept until it turns or resizes,
        // since the turned-metal finishes are costly and the rack repaints often (scrolling, meters, drops).
        if (properties.contains("cassette_sweep") || drop > 0)
        {
            paintKnob(g);
            return;
        }
        const auto scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const auto pad = juce::roundToInt(static_cast<float>(diameter) * .2f) + 8;
        const auto area = juce::Rectangle<int>(x, y, width, height).getUnion(knob.toNearestInt()).expanded(pad);
        auto* cached = dynamic_cast<KnobPicture*>(properties["cassette_knob_picture"].getObject());
        if (cached == nullptr || cached->angle != angle || cached->area != area || std::abs(cached->scale - scale) > .001f)
        {
            auto picture = juce::ReferenceCountedObjectPtr<KnobPicture>(new KnobPicture());
            picture->angle = angle;
            picture->area = area;
            picture->scale = scale;
            picture->image = juce::Image(juce::Image::ARGB, juce::jmax(1, juce::roundToInt(static_cast<float>(area.getWidth()) * scale)),
                                         juce::jmax(1, juce::roundToInt(static_cast<float>(area.getHeight()) * scale)), true);
            juce::Graphics painted(picture->image);
            painted.addTransform(juce::AffineTransform::translation(static_cast<float>(-area.getX()),
                                                                    static_cast<float>(-area.getY()))
                                     .scaled(scale));
            paintKnob(painted);
            slider.getProperties().set("cassette_knob_picture", juce::var(picture.get()));
            cached = picture.get();
        }
        g.drawImageTransformed(cached->image, juce::AffineTransform::scale(1.f / cached->scale)
                                                  .translated(static_cast<float>(cached->area.getX()),
                                                              static_cast<float>(cached->area.getY())));
    }

    // A knob's last drawn picture, kept on its slider.
    struct KnobPicture final : juce::ReferenceCountedObject
    {
        juce::Image image;
        juce::Rectangle<int> area;
        float angle = 0, scale = 1;
    };

private:
    void drawInspectorSwitchText(juce::Graphics& g, const juce::Button& button) const
    {
        auto area = art.inspectorSwitchBounds(button.getLocalBounds()).reduced(5, 0);
        const auto left = area.removeFromLeft(area.getWidth() / 2);
        const bool on = button.getToggleState();
        const bool stereo = static_cast<bool>(button.getProperties()["stereo_switch"]);
        g.setFont(font(12.f, true));
        g.setColour(on ? cream : metalInk);
        g.drawFittedText(stereo ? "Mono" : "Off", left, juce::Justification::centred, 1);
        g.setColour(on ? metalInk : cream);
        g.drawFittedText(stereo ? "Stereo" : "On", area, juce::Justification::centred, 1);
    }

    static ButtonFace buttonFace(juce::Button& button)
    {
        return static_cast<ButtonFace>(static_cast<int>(button.getProperties()["face"]));
    }

    // Keyboard focus ring, drawn around the visible key rather than the whole button area. Mouse clicks do not
    // take focus (see styleButton), so it only appears while navigating with the keyboard.
    void drawFocus(juce::Graphics& g, juce::Button& button) const
    {
        if (!button.hasKeyboardFocus(true))
            return;
        const auto fitted = [](juce::Rectangle<float> area, float aspect)
        {
            const auto width = juce::jmin(area.getWidth(), area.getHeight() * aspect);
            return area.withSizeKeepingCentre(width, width / aspect);
        };
        auto area = button.getLocalBounds().toFloat();
        auto radius = 4.f;
        switch (buttonFace(button))
        {
            case ButtonFace::lamp:
                area = fitted(area, 1.f);
                radius = area.getWidth() * .5f;
                break;
            case ButtonFace::inspectorToggle: area = art.inspectorSwitchBounds(button.getLocalBounds()).toFloat(); break;
            case ButtonFace::previous: area = fitted(area, retro::keyAspect(retro::Key::previous)).reduced(1); break;
            case ButtonFace::next: area = fitted(area, retro::keyAspect(retro::Key::next)).reduced(1); break;
            case ButtonFace::options: area = fitted(area, retro::keyAspect(retro::Key::options)).reduced(1); break;
            case ButtonFace::generate: area = fitted(area, retro::keyAspect(retro::Key::generate)).reduced(1); break;
            case ButtonFace::inspectorClose: area = fitted(area.reduced(2), 1.f).reduced(1); break;
            case ButtonFace::controls:
            case ButtonFace::close:
            case ButtonFace::dice:
            case ButtonFace::search:
            case ButtonFace::toggle: area = fitted(area, 1.f).reduced(1); break;
            case ButtonFace::chip: break;
            case ButtonFace::selector:
            case ButtonFace::presetName: break;
        }
        g.setColour(accent.withAlpha(.85f));
        g.drawRoundedRectangle(area.reduced(.6f), juce::jmin(radius, area.getHeight() * .5f), 1.2f);
    }

    const CartridgeImages& art;
};

class ArtworkButton final : public ModuleButton
{
public:
    ArtworkButton() { setMouseClickGrabsKeyboardFocus(false); }

    std::function<void(juce::Graphics&, Area, bool)> artwork;
    void paintButton(juce::Graphics& g, bool highlighted, bool down) override
    {
        if (artwork)
            artwork(g, getLocalBounds(), highlighted || down || hasKeyboardFocus(false));
    }
};

constexpr int drawerHeight = 242, slotGap = 10;
constexpr int slotPitch = slotWidth + slotGap;
constexpr int rackInset = 18;
constexpr int headerHeight = 43, flowHeight = 34;
constexpr int rackTop = headerHeight + flowHeight + 2;


juce::String effectPrefix(int instance)
{
    const auto type = static_cast<size_t>(instance) % modules.size();
    return rack::copyPrefix(instance / static_cast<int>(modules.size())) + juce::String(modules[type].prefix) + "_";
}

struct FeatureKnobs
{
    std::array<const char*, 4> knobs;
};

constexpr std::array<FeatureKnobs, editorModuleCount> featured {{
    {{ "depth", "wow_rate", "flutter_rate", "flutter_amount" }},
    {{ "depth", "rate", "shape", "stereo" }},
    {{ "drive", "frequency", "tone", "mix" }},
    {{ "rate", "drive", "jitter", "bits" }},
    {{ "depth", "rate", "width", "mix" }},
    {{ "feedback", "saturation", "analog", "mix" }},
    {{ "forward", "pitch", "highpass", "mix" }},
    {{ "size", "decay", "pre_delay", "mix" }},
    {{ "ratio", "cycle", "mix", nullptr }},
    {{ "wear", "tracking", "wobble", nullptr }},
    {{ "size", "density", "pitch", "mix" }},
    {{ "amount", "size", "tone", "mix" }},
    {{ "size", "decay", "dry", "mix" }},
    {{ "decay", "tone", "width", "mix" }},
    {{ "formant", "response", "sibilance", "mix" }},
    {{ "semitones", "formant", "fine", "mix" }},
    {{ "drive", "tone", "level", "mix" }},
    {{ "low_gain", "mid1_gain", "mid2_gain", "high_gain" }},
    {{ "cutoff", "resonance", "drive", "mix" }},
    {{ "threshold", "ratio", "lean", "mix" }},
    {{ "depth", "scan", "resonance", "mix" }},
    {{ "mutation", "distance", "motion", "mix" }},
    {{ "spread", "tilt", "reverse", "mix" }},
    // Paradox and Moodring were added without a row here. A missing entry is not a build error but four null
    // ids, and a null id attaches nothing: both cards came up with a face and no knobs on it, and the only way
    // to reach either card was to open its panel. The static_assert below is what stops the next one.
    {{ "recast", "fold", "pulse", "mix" }},
    {{ "flip", "grip", "body", "mix" }},
    {{ "borrow", "pressure", "repay", "mix" }},
    // RICOCHET carries Spread rather than Speed. Speed sets the simulation's pace and Spread sets how far a
    // particle's pace carries its material from the speed it was recorded at -- and that second one is the
    // difference between a card that transforms what you feed it and a card that hands back a smeared copy.
    // Speed is still a knob, on the panel, where a second-order control belongs.
    {{ "population", "spread", "collision", "mix" }},
    {{ "forget", "rearrange", "inherit", "mix" }},
    {{ "mutation", "stages", "scatter", "mix" }},
    {{ "obedience", "tension", "fracture", "mix" }},
    {{ "reaction", "connections", "purity", "mix" }},
    {{ "pan", "width", "anchor", "mix" }},
    {{ "rotation", "width", "asymmetry", "shuffle" }},
    // Whiplash: how fast it runs, how far back it starts, how long the program is, and how much of it you hear.
    {{ "rate", "reach", "cycle", "mix" }}
}};
static_assert(featured.back().knobs[0] != nullptr, "every card needs its four face knobs named");

juce::String controlName(juce::RangedAudioParameter& parameter, const juce::String& prefix)
{
    auto name = parameter.getName(100);
    if (const auto suffix = rack::copySuffix(rack::copyOfId(prefix)); suffix.isNotEmpty() && name.endsWith(suffix))
        name = name.dropLastCharacters(suffix.length());
    const auto local = rack::withoutCopyPrefix(prefix);
    for (const auto& info : modules)
        if (local == juce::String(info.prefix) + "_" && name.startsWith(juce::String(info.name) + " "))
            return name.substring(static_cast<int>(std::strlen(info.name)) + 1);
    return name;
}

// The VHS card's screen: the recorder's on-screen display, PLAY while audio runs with the tape counter ticking,
// and tracking noise that follows the Tracking and Wear settings.
class VhsScreen final : public juce::Component
{
public:
    VhsScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active")), speed(state.getRawParameterValue(prefix + "speed")),
          wear(state.getRawParameterValue(prefix + "wear")), tracking(state.getRawParameterValue(prefix + "tracking"))
    {
        setComponentID(prefix + "screen");
        setInterceptsMouseClicks(false, false);
    }

    void setTransport(float running)
    {
        const auto now = juce::Time::getMillisecondCounterHiRes() * .001;
        if (playing && last > 0)
            counter += (now - last) * running;
        last = now;
        playing = running > 0;
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        static const juce::StringArray speeds { "SP", "LP", "EP" };
        const auto index = juce::jlimit(0, 2, juce::roundToInt(speed->load(std::memory_order_relaxed)));
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        retro::vcrScreen(g, getLocalBounds().toFloat().reduced(.5f), speeds[index], on, on && playing, counter,
                         tracking->load(std::memory_order_relaxed) * .01f, wear->load(std::memory_order_relaxed) * .01f,
                         juce::Time::getMillisecondCounterHiRes() * .001, seed);
    }

private:
    const std::atomic<float>* active;
    const std::atomic<float>* speed;
    const std::atomic<float>* wear;
    const std::atomic<float>* tracking;
    bool playing = false;
    double counter = 0, last = 0;
    const juce::uint32 seed = static_cast<juce::uint32>(juce::Random::getSystemRandom().nextInt());
};

// The Grain card's screen: the cloud as it plays. The live input enters on the right; each grain is a dot as far
// left as it reads behind the input (on the Position knob's own scale), as high as it is pitched, swelling and
// fading with its window and leaning gold or mint with its pan. Grains flash as they start and shed sparks while
// they sound, and dust drifts left with the audio flowing into the past. The screen is also the XY pad: dragging
// moves the X and Y macros, which reach whatever is patched from the X and Y jacks; a double click centres them,
// where they change nothing. Dragging an unpatched pad patches X to Position (left reaches further back in time)
// and Y to Pitch.
class GrainScreen final : public juce::Component
{
public:
    GrainScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active")), stretch(state.getRawParameterValue(prefix + "stretch")),
          voices(state.getRawParameterValue(prefix + "voices")), stretchSpeed(state.getRawParameterValue(prefix + "stretch_speed")),
          state(state), position(state.getParameter(prefix + "position")), padX(state.getParameter("xy_x_amount")),
          padY(state.getParameter("xy_y_amount"))
    {
        setComponentID(prefix + "screen");
        setTitle("Grain cloud and XY pad: drag to move the X and Y macros, double-click to centre");
        setMouseCursor(juce::MouseCursor::CrosshairCursor);
        for (auto& mote : dust)
            mote = { random.nextFloat(), random.nextFloat(), .3f + .7f * random.nextFloat(), random.nextFloat() };
    }

    std::function<GrainPicture()> source;

    void mouseDown(const juce::MouseEvent& event) override
    {
        dragging = true;
        patchIfUnused();
        padX->beginChangeGesture();
        padY->beginChangeGesture();
        moveTo(event.position);
    }

    void mouseDrag(const juce::MouseEvent& event) override { moveTo(event.position); }

    void mouseUp(const juce::MouseEvent&) override
    {
        if (!dragging)
            return;
        dragging = false;
        padX->endChangeGesture();
        padY->endChangeGesture();
        repaint();
    }

    void mouseDoubleClick(const juce::MouseEvent&) override
    {
        for (auto* parameter : { padX, padY })
        {
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost(parameter->getDefaultValue());
            parameter->endChangeGesture();
        }
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        const auto now = juce::Time::getMillisecondCounterHiRes() * .001;
        const auto dt = static_cast<float>(juce::jlimit(0.0, .1, last > 0 ? now - last : 0.0));
        last = now;

        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        const auto stretching = stretch->load(std::memory_order_relaxed) >= .5f;
        g.setColour(juce::Colours::white.withAlpha(.1f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff06120d));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(.55f), 0, area.getY(),
                                               juce::Colours::transparentBlack, 0, area.getY() + 10, false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.7f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto graph = graphBounds();
        const auto alpha = on ? 1.f : .35f;
        for (int i = 1; i < 8; ++i)
        {
            g.setColour(mint.withAlpha((i % 4 == 0 ? .22f : .09f) * alpha));
            g.drawVerticalLine(juce::roundToInt(graph.getX() + graph.getWidth() * static_cast<float>(i) / 8.f),
                               graph.getY(), graph.getBottom());
        }
        for (const auto semitones : { -12.f, 0.f, 12.f })
        {
            g.setColour(mint.withAlpha((semitones == 0 ? .3f : .12f) * alpha));
            g.drawHorizontalLine(juce::roundToInt(pitchY(semitones)), graph.getX(), graph.getRight());
        }
        g.setColour(mint.withAlpha(.6f * alpha));
        g.drawLine(graph.getRight(), graph.getY(), graph.getRight(), graph.getBottom(), 1.2f);

        int count = 0;
        {
            const juce::Graphics::ScopedSaveState state(g);
            g.reduceClipRegion(area.reduced(2).toNearestInt());
            paintDust(g, graph, dt, on, stretching);
            if (on && source)
            {
                const auto dots = source();
                for (size_t i = 0; i < dots.size(); ++i)
                {
                    const auto& dot = dots[i];
                    // A voice whose grain is younger than last frame has started a new one: it flashes.
                    const auto started = dot.active && (!seen[i] || dot.progress < progress[i]);
                    seen[i] = dot.active;
                    progress[i] = dot.progress;
                    if (!dot.active)
                        continue;
                    ++count;
                    const juce::Point<float> at { xFor(dot.ms), pitchY(dot.pitch) };
                    const auto colour = mint.interpolatedWith(gold, juce::jlimit(0.f, 1.f, .5f + .5f * dot.pan));
                    const auto swell = std::sin(juce::MathConstants<float>::pi * juce::jlimit(0.f, 1.f, dot.progress));
                    if (started)
                        burst(at, colour);
                    shed(at, colour, swell, dot.pitch, dt);
                    paintGrain(g, at, colour, swell);
                }
            }
            else
            {
                seen = {};
            }
            paintSparks(g, dt);
            paintHandle(g, graph, alpha);
        }

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        if (dragging)
        {
            g.setColour(gold.withAlpha(.95f));
            g.drawText("X " + juce::String(juce::roundToInt(padX->getValue() * 200.f - 100.f)), status,
                       juce::Justification::centredLeft);
            g.setColour(mint.withAlpha(.95f));
            g.drawText("Y " + juce::String(juce::roundToInt(padY->getValue() * 200.f - 100.f)), status,
                       juce::Justification::centredRight);
        }
        else
        {
            // LIVE while the grains follow the input, STRETCH while the read head creeps behind it; then how many
            // of the allowed voices are sounding.
            g.setColour((stretching ? gold : mint).withAlpha(.75f * alpha));
            g.drawText(stretching ? "STRETCH" : "LIVE", status, juce::Justification::centredLeft);
            g.setColour(mint.withAlpha(.85f * alpha));
            g.drawText(juce::String(count) + "/" + juce::String(juce::roundToInt(voices->load(std::memory_order_relaxed)))
                           + " GRAINS", status, juce::Justification::centredRight);
        }
        retro::crtGlass(g, area, 5);
    }

private:
    struct Spark
    {
        juce::Point<float> at, velocity;
        juce::Colour colour;
        float life = 0, age = 0, size = 1;
        bool ring = false;
    };
    struct Mote
    {
        float x, y, depth, phase;
    };

    juce::Rectangle<float> graphBounds() const
    {
        return getLocalBounds().toFloat().reduced(.5f).reduced(9, 0).withTrimmedTop(17).withTrimmedBottom(7);
    }

    // Distances behind the input sit where the Position knob would put them.
    float xFor(float ms) const
    {
        const auto graph = graphBounds();
        const auto& range = position->getNormalisableRange();
        return graph.getRight() - range.convertTo0to1(range.snapToLegalValue(ms)) * graph.getWidth();
    }

    float pitchY(float semitones) const
    {
        const auto graph = graphBounds();
        // The outer octaves stop short of the edges, so the highest and lowest grains stay clear of the readouts.
        return graph.getCentreY() - juce::jlimit(-1.f, 1.f, semitones / 24.f) * graph.getHeight() * .42f;
    }

    // A pad with nothing patched from X or Y would do nothing; the first drag gives it the Grain card's own axes.
    void patchIfUnused()
    {
        for (const auto* axis : { "xy_x_target_", "xy_y_target_" })
            for (int slot = 1; slot <= 4; ++slot)
                if (state.getRawParameterValue(axis + juce::String(slot))->load() >= .5f)
                    return;
        const auto write = [this](const juce::String& id, float value)
        {
            if (auto* p = state.getParameter(id))
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost(p->convertTo0to1(value));
                p->endChangeGesture();
            }
        };
        // A knob takes one cable: an axis whose knob already has another source patched in is left alone.
        const auto taken = [this](int target)
        {
            for (const auto* prefix : { "lfo_1_", "lfo_2_", "macro_", "env_", "seq_", "xy_x_", "xy_y_", "shape_", "shape2_" })
                for (int slot = 1; slot <= 4; ++slot)
                    if (const auto* value = state.getRawParameterValue(juce::String(prefix) + "target_" + juce::String(slot)))
                        if (juce::roundToInt(value->load()) == target)
                            return true;
            return false;
        };
        if (!taken(grainPositionTarget))
        {
            write("xy_x_target_1", static_cast<float>(grainPositionTarget));
            write("xy_x_depth_1", -60);
            write("xy_x_active_1", 1);
        }
        if (!taken(grainPitchTarget))
        {
            write("xy_y_target_1", static_cast<float>(grainPitchTarget));
            write("xy_y_depth_1", 50);
            write("xy_y_active_1", 1);
        }
    }

    // Where the pad's handle sits: the X and Y macros across the whole screen, the middle changing nothing.
    juce::Point<float> handle() const
    {
        const auto graph = graphBounds();
        return { graph.getX() + padX->getValue() * graph.getWidth(), graph.getBottom() - padY->getValue() * graph.getHeight() };
    }

    void moveTo(juce::Point<float> point)
    {
        const auto graph = graphBounds();
        padX->setValueNotifyingHost(juce::jlimit(0.f, 1.f, (point.x - graph.getX()) / graph.getWidth()));
        padY->setValueNotifyingHost(juce::jlimit(0.f, 1.f, (graph.getBottom() - point.y) / graph.getHeight()));
        repaint();
    }

    void burst(juce::Point<float> at, juce::Colour colour)
    {
        add({ at, {}, colour, .4f, 0, 3.f, true });
        for (int k = 0; k < 5; ++k)
        {
            const auto angle = random.nextFloat() * juce::MathConstants<float>::twoPi;
            const auto speed = 18.f + 22.f * random.nextFloat();
            add({ at, { std::cos(angle) * speed, std::sin(angle) * speed }, colour, .35f + .3f * random.nextFloat(), 0,
                  .9f + .6f * random.nextFloat(), false });
        }
    }

    // A sounding grain sheds sparks: more as its window swells, rising for grains pitched up and sinking for
    // grains pitched down.
    void shed(juce::Point<float> at, juce::Colour colour, float swell, float semitones, float dt)
    {
        auto expected = dt * 26.f * swell;
        while (expected > 0)
        {
            if (random.nextFloat() < expected)
            {
                const auto lift = -juce::jlimit(-1.f, 1.f, semitones / 12.f) * 10.f;
                add({ at + juce::Point<float>(random.nextFloat() * 4.f - 2.f, random.nextFloat() * 4.f - 2.f),
                      { -6.f - 14.f * random.nextFloat(), lift + 10.f * (random.nextFloat() - .5f) },
                      colour, .5f + .6f * random.nextFloat(), 0, .6f + .9f * random.nextFloat() * swell, false });
            }
            expected -= 1.f;
        }
    }

    void add(Spark spark)
    {
        if (sparks.size() < 260)
            sparks.push_back(spark);
    }

    void paintGrain(juce::Graphics& g, juce::Point<float> at, juce::Colour colour, float swell) const
    {
        const auto radius = 1.6f + 3.2f * swell;
        for (const auto& [spread, glow] : { std::pair { 3.2f, .1f }, std::pair { 1.8f, .22f } })
        {
            g.setColour(colour.withAlpha(glow * (.4f + .6f * swell)));
            g.fillEllipse(juce::Rectangle<float>(2 * radius * spread, 2 * radius * spread).withCentre(at));
        }
        g.setColour(colour.withAlpha(.45f + .55f * swell));
        g.fillEllipse(juce::Rectangle<float>(2 * radius, 2 * radius).withCentre(at));
        g.setColour(juce::Colours::white.withAlpha(.5f * swell));
        g.fillEllipse(juce::Rectangle<float>(radius * .8f, radius * .8f).withCentre(at));
    }

    void paintSparks(juce::Graphics& g, float dt)
    {
        for (auto& spark : sparks)
        {
            spark.age += dt;
            spark.at += spark.velocity * dt;
            spark.velocity *= 1.f - juce::jmin(1.f, 1.6f * dt);
        }
        sparks.erase(std::remove_if(sparks.begin(), sparks.end(), [](const Spark& s) { return s.age >= s.life; }),
                     sparks.end());
        for (const auto& spark : sparks)
        {
            const auto fade = 1.f - spark.age / spark.life;
            if (spark.ring)
            {
                const auto radius = spark.size + 9.f * (1.f - fade * fade);
                g.setColour(spark.colour.withAlpha(.4f * fade));
                g.drawEllipse(juce::Rectangle<float>(2 * radius, 2 * radius).withCentre(spark.at), 1.f);
                continue;
            }
            const auto size = spark.size * (.5f + .5f * fade);
            g.setColour(spark.colour.withAlpha(.18f * fade));
            g.fillEllipse(juce::Rectangle<float>(size * 4.f, size * 4.f).withCentre(spark.at));
            g.setColour(spark.colour.withAlpha(.85f * fade));
            g.fillEllipse(juce::Rectangle<float>(size * 1.6f, size * 1.6f).withCentre(spark.at));
        }
    }

    // Faint dust flowing from the input on the right into the past on the left; it slows while stretching.
    void paintDust(juce::Graphics& g, juce::Rectangle<float> graph, float dt, bool on, bool stretching)
    {
        const auto speed = on ? (stretching ? .015f + .06f * stretchSpeed->load(std::memory_order_relaxed) * .01f : .075f) : .01f;
        for (auto& mote : dust)
        {
            mote.x += dt * speed * (.5f + mote.depth);
            mote.phase += dt * (.6f + mote.depth);
            if (mote.x > 1.f)
            {
                mote.x -= 1.f;
                mote.y = random.nextFloat();
            }
            const juce::Point<float> at { graph.getRight() - mote.x * graph.getWidth(),
                                          graph.getY() + mote.y * graph.getHeight() + 1.5f * std::sin(mote.phase * 2.f) };
            const auto twinkle = .5f + .5f * std::sin(mote.phase * 5.f);
            g.setColour(mint.withAlpha((on ? .05f + .12f * twinkle : .04f) * mote.depth));
            const auto size = .7f + 1.1f * mote.depth;
            g.fillEllipse(juce::Rectangle<float>(size, size).withCentre(at));
        }
    }

    // The pad's handle: a ring on faint crosshairs, bright while it is held.
    void paintHandle(juce::Graphics& g, juce::Rectangle<float> graph, float alpha) const
    {
        const auto at = handle();
        const auto strength = (dragging ? 1.f : hovered ? .7f : .4f) * alpha;
        g.setColour(gold.withAlpha(.16f * strength));
        g.drawVerticalLine(juce::roundToInt(at.x), graph.getY(), graph.getBottom());
        g.drawHorizontalLine(juce::roundToInt(at.y), graph.getX(), graph.getRight());
        const auto radius = dragging ? 6.5f : 5.f;
        g.setColour(gold.withAlpha(.25f * strength));
        g.drawEllipse(juce::Rectangle<float>(2 * radius + 4, 2 * radius + 4).withCentre(at), 2.f);
        g.setColour(gold.withAlpha(.9f * strength));
        g.drawEllipse(juce::Rectangle<float>(2 * radius, 2 * radius).withCentre(at), 1.3f);
    }

    void mouseEnter(const juce::MouseEvent&) override { hovered = true; }
    void mouseExit(const juce::MouseEvent&) override { hovered = false; }

    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn || !sparks.empty())
            repaint();
        wasOn = on;
    }

    const juce::Colour mint { 0xff8ff5c4 }, gold { 0xffe6c15a };
    const std::atomic<float>* active;
    const std::atomic<float>* stretch;
    const std::atomic<float>* voices;
    const std::atomic<float>* stretchSpeed;
    juce::AudioProcessorValueTreeState& state;
    juce::RangedAudioParameter* position;
    juce::RangedAudioParameter* padX;
    juce::RangedAudioParameter* padY;
    std::vector<Spark> sparks;
    std::array<Mote, 48> dust {};
    std::array<bool, GranularCloud::voiceCount> seen {};
    std::array<float, GranularCloud::voiceCount> progress {};
    juce::Random random;
    double last = 0;
    bool dragging = false, hovered = false, wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// The Spectral card's screen: the spectrum the card is making, as 48 log-spaced bars from low to high, each with a
// peak mark that falls back slowly. An idle card shows a dim, flat floor.
class SpectralScreen final : public juce::Component
{
public:
    SpectralScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active")), mode(state.getParameter(prefix + "mode")),
          size(state.getParameter(prefix + "size"))
    {
        setComponentID(prefix + "screen");
        setTitle("Spectrum of the Spectral card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<SpectrumPicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        g.setColour(juce::Colours::white.withAlpha(.1f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff070a16));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(.55f), 0, area.getY(),
                                               juce::Colours::transparentBlack, 0, area.getY() + 10, false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.7f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto graph = area.reduced(9, 0).withTrimmedTop(17).withTrimmedBottom(7);
        const auto alpha = on ? 1.f : .35f;
        for (int i = 1; i < 4; ++i)
        {
            g.setColour(ice.withAlpha(.1f * alpha));
            g.drawHorizontalLine(juce::roundToInt(graph.getY() + graph.getHeight() * static_cast<float>(i) / 4.f), graph.getX(),
                                 graph.getRight());
        }

        const auto picture = on && source ? source() : SpectrumPicture {};
        const auto count = static_cast<float>(picture.bars.size());
        const auto slot = graph.getWidth() / count;
        for (size_t i = 0; i < picture.bars.size(); ++i)
        {
            auto level = juce::jlimit(0.f, 1.f, picture.bars[i]);
            level = level > peaks[i] ? level : juce::jmax(level, peaks[i] - .012f);
            peaks[i] = level;
            const auto height = juce::jmax(1.5f, graph.getHeight() * picture.bars[i]);
            const auto bar = juce::Rectangle<float>(graph.getX() + slot * static_cast<float>(i) + 1, graph.getBottom() - height,
                                                    slot - 2, height);
            g.setGradientFill(juce::ColourGradient(violet.withAlpha(.9f * alpha), 0, graph.getBottom(),
                                                   ice.withAlpha(.95f * alpha), 0, graph.getY(), false));
            g.fillRect(bar);
            g.setColour(juce::Colours::white.withAlpha(.65f * alpha));
            g.fillRect(bar.getX(), graph.getBottom() - graph.getHeight() * peaks[i] - 1.5f, bar.getWidth(), 1.5f);
        }

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(ice.withAlpha(.85f * alpha));
        static constexpr std::array names { "FREEZE", "SMEAR", "DRIFT", "WARP", "SPARSE", "PHASE" };
        const auto modeIndex = juce::jlimit(0, 5, juce::roundToInt(mode->convertFrom0to1(mode->getValue())));
        g.drawText(names[static_cast<size_t>(modeIndex)], status, juce::Justification::centredLeft);
        static constexpr std::array windows { "23", "46", "93" };
        const auto sizeIndex = juce::jlimit(0, 2, juce::roundToInt(size->convertFrom0to1(size->getValue())));
        g.setColour(violet.brighter(.4f).withAlpha(.85f * alpha));
        const auto windowText = picture.windowMs > 0 ? juce::String(juce::roundToInt(picture.windowMs))
                                                     : juce::String(windows[static_cast<size_t>(sizeIndex)]);
        g.drawText(windowText + " MS", status, juce::Justification::centredRight);
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour ice { 0xff9fe3ff }, violet { 0xff7a5cf0 };
    const std::atomic<float>* active;
    juce::RangedAudioParameter* mode;
    juce::RangedAudioParameter* size;
    std::array<float, SpectrumPicture {}.bars.size()> peaks {};
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// The Clutch card's screen: the last two seconds of gain reduction, hanging down from the top of the graph the way
// a meter needle falls, with the reduction happening right now read out beside the character's name. Bloom pushes a
// second trace up from the floor, so upward and downward dynamics are told apart at a glance.
class ClutchScreen final : public juce::Component
{
public:
    ClutchScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active")), grip(state.getParameter(prefix + "grip"))
    {
        setComponentID(prefix + "screen");
        setTitle("Gain reduction of the Clutch card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<ClutchPicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        g.setColour(juce::Colours::white.withAlpha(.1f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff17060b));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(.55f), 0, area.getY(),
                                               juce::Colours::transparentBlack, 0, area.getY() + 10, false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.7f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto graph = area.reduced(9, 0).withTrimmedTop(17).withTrimmedBottom(7);
        const auto alpha = on ? 1.f : .35f;
        // A line every 6 dB down to the floor, so the depth of the squeeze can be read off.
        for (int db = 6; db < floorDb; db += 6)
        {
            g.setColour(cyan.withAlpha(.1f * alpha));
            g.drawHorizontalLine(juce::roundToInt(graph.getY() + graph.getHeight() * static_cast<float>(db) / floorDb),
                                 graph.getX(), graph.getRight());
        }

        const auto picture = on && source ? source() : ClutchPicture {};
        const auto count = static_cast<int>(picture.history.size());
        const auto slot = graph.getWidth() / static_cast<float>(count);
        juce::Path trace;
        for (int i = 0; i < count; ++i)
        {
            const auto depth = juce::jlimit(0.f, 1.f, picture.history[static_cast<size_t>(i)] / floorDb);
            const juce::Point<float> p(graph.getX() + slot * (static_cast<float>(i) + .5f),
                                       graph.getY() + graph.getHeight() * depth);
            i == 0 ? trace.startNewSubPath(graph.getX(), graph.getY()), trace.lineTo(p) : trace.lineTo(p);
        }
        if (!trace.isEmpty())
        {
            auto curtain = trace;
            curtain.lineTo(graph.getRight(), graph.getY());
            curtain.closeSubPath();
            g.setGradientFill(juce::ColourGradient(cyan.withAlpha(.42f * alpha), 0, graph.getY(),
                                                   juce::Colours::transparentBlack, 0, graph.getBottom(), false));
            g.fillPath(curtain);
            g.setColour(cyan.withAlpha(.95f * alpha));
            g.strokePath(trace, juce::PathStrokeType(1.4f));
        }

        // The lift, if any, grows up off the floor in the other colour.
        if (picture.liftDb > .05f)
        {
            const auto height = graph.getHeight() * juce::jlimit(0.f, 1.f, picture.liftDb / 12.f) * .5f;
            g.setGradientFill(juce::ColourGradient(sodium.withAlpha(.5f * alpha), 0, graph.getBottom(),
                                                   juce::Colours::transparentBlack, 0, graph.getBottom() - height, false));
            g.fillRect(graph.withTop(graph.getBottom() - height));
        }

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(cyan.withAlpha(.85f * alpha));
        const auto names = Clutch::gripNames();
        const auto index = juce::jlimit(0, names.size() - 1, juce::roundToInt(grip->convertFrom0to1(grip->getValue())));
        g.drawText(names[index].toUpperCase(), status, juce::Justification::centredLeft);
        g.setColour(sodium.withAlpha(.85f * alpha));
        g.drawText("-" + juce::String(picture.reductionDb, 1) + " DB", status, juce::Justification::centredRight);
        retro::crtGlass(g, area, 5);
    }

private:
    static constexpr float floorDb = 24.f;

    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour cyan { 0xff2ff0d8 }, sodium { 0xfff5d76b };
    const std::atomic<float>* active;
    juce::RangedAudioParameter* grip;
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// The Paradox card's screen: what the card has actually learned, not a decoration.
//
// The three captured envelopes are drawn across the top, low lane at the back, each one bent into the cycle it
// has become -- so a bar with four hits in it reads as four bumps per cycle. Under them is the spectral profile
// the groove is read from, with a cursor at the place being read right now: when the cursor crosses a tall band
// the card accents, which is the causality the whole card rests on. Before a phrase has been captured the screen
// says LEARNING and the card is passing its input through.
class ParadoxScreen final : public juce::Component
{
public:
    ParadoxScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active"))
    {
        setComponentID(prefix + "screen");
        setTitle("Captured rhythm and spectral scan of the Paradox card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<ParadoxPicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        g.setColour(juce::Colours::white.withAlpha(.14f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff10140a));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(acid.withAlpha(.12f), 0, area.getBottom(),
                                               juce::Colours::transparentBlack, 0, area.getCentreY(), false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.6f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto alpha = on ? 1.f : .35f;
        const auto picture = on && source ? source() : ParadoxPicture {};
        const auto body = area.reduced(9, 0).withTrimmedTop(17).withTrimmedBottom(6);
        const auto waves = body.withHeight(body.getHeight() * .56f);
        const auto bands = body.withTrimmedTop(body.getHeight() * .62f);

        // The three learned cycles, drawn one behind the other so their relative timing can be seen.
        for (int lane = rack::paradoxLanes - 1; lane >= 0; --lane)
        {
            juce::Path trace;
            for (int i = 0; i < rack::paradoxTrace; ++i)
            {
                const auto u = static_cast<float>(i) / (rack::paradoxTrace - 1);
                const auto level = juce::jlimit(0.f, 1.f, picture.traces[static_cast<size_t>(lane)][static_cast<size_t>(i)]);
                const auto lift = waves.getHeight() * (.26f + .08f * static_cast<float>(lane));
                const auto y = waves.getBottom() - waves.getHeight() * .1f * static_cast<float>(lane) - level * lift;
                if (i == 0)
                    trace.startNewSubPath(waves.getX(), y);
                else
                    trace.lineTo(waves.getX() + waves.getWidth() * u, y);
            }
            g.setColour(acid.withAlpha((lane == 0 ? .9f : lane == 1 ? .66f : .45f) * alpha));
            g.strokePath(trace, juce::PathStrokeType(1.3f, juce::PathStrokeType::curved));
        }

        // The spectral profile, and the cursor reading across it.
        const auto slot = bands.getWidth() / static_cast<float>(rack::paradoxBands);
        for (int b = 0; b < rack::paradoxBands; ++b)
        {
            const auto level = juce::jlimit(0.f, 1.f, picture.profile[static_cast<size_t>(b)]);
            const auto height = juce::jmax(1.f, bands.getHeight() * level);
            g.setColour(acid.withAlpha(.3f * alpha));
            g.fillRect(juce::Rectangle<float>(bands.getX() + slot * static_cast<float>(b),
                                              bands.getBottom() - height, juce::jmax(1.f, slot - .6f), height));
        }
        if (on)
        {
            const auto x = bands.getX() + bands.getWidth() * juce::jlimit(0.f, 1.f, picture.scan);
            g.setColour(acid.withAlpha(.85f));
            g.fillRect(juce::Rectangle<float>(x - .7f, bands.getY(), 1.4f, bands.getHeight()));
        }

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(acid.withAlpha(.8f * alpha));
        g.drawText(picture.learned ? "RECAST" : "LEARNING", status, juce::Justification::centredLeft);
        g.setColour(acid.withAlpha(.65f * alpha));
        if (picture.learned && picture.root > 20.f)
            g.drawText(juce::String(juce::roundToInt(picture.root)) + " HZ", status, juce::Justification::centredRight);
        else
            g.drawText(juce::String(juce::roundToInt(juce::jlimit(0.f, 1.f, picture.phrase) * 100.f)) + " %",
                       status, juce::Justification::centredRight);
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour acid { 0xffe4f05c };
    const std::atomic<float>* active;
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// The Moodring card's screen: the twelve pitch classes around a ring, clockwise from the key's own root at the
// top. A class that is sounding lights up; a class the mood moves grows an arm pointing at where it is being
// sent, so the alteration can be read at a glance -- three arms for a major-to-minor, one for a Lydian. The
// classes with no arm are the ones the card is leaving alone, which is most of them.
class MoodringScreen final : public juce::Component
{
public:
    MoodringScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active"))
    {
        setComponentID(prefix + "screen");
        setTitle("Pitch classes and their alterations on the Moodring card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<MoodringPicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        g.setColour(juce::Colours::white.withAlpha(.14f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff17061f));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(glow.withAlpha(.1f), 0, area.getBottom(),
                                               juce::Colours::transparentBlack, 0, area.getCentreY(), false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.6f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto alpha = on ? 1.f : .35f;
        const auto picture = on && source ? source() : MoodringPicture {};
        const auto body = area.reduced(9, 0).withTrimmedTop(16).withTrimmedBottom(5);
        const auto centre = body.getCentre();
        const auto radius = juce::jmin(body.getWidth(), body.getHeight()) * .44f;

        g.setColour(glow.withAlpha(.12f * alpha));
        g.drawEllipse(centre.x - radius, centre.y - radius, radius * 2.f, radius * 2.f, 1.f);

        static const std::array<const char*, 12> letters { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const auto root = juce::jlimit(0, 11, picture.root);
        for (int degree = 0; degree < rack::moodClasses; ++degree)
        {
            // Clockwise from the top, starting at the key's own root, so the shape a mood makes is always the
            // same shape wherever the music happens to be.
            const auto cls = static_cast<size_t>((root + degree) % rack::moodClasses);
            const auto angle = static_cast<float>(degree) / rack::moodClasses * juce::MathConstants<float>::twoPi
                             - juce::MathConstants<float>::halfPi;
            const auto at = centre.getPointOnCircumference(radius, angle + juce::MathConstants<float>::halfPi);
            const auto level = juce::jlimit(0.f, 1.f, picture.chroma[cls]);
            const auto offset = picture.offset[cls];
            if (offset != 0.f)
            {
                // The arm: from this class to where it is being sent, a semitone being a twelfth of the ring.
                const auto to = angle + offset / rack::moodClasses * juce::MathConstants<float>::twoPi;
                const auto landed = centre.getPointOnCircumference(radius, to + juce::MathConstants<float>::halfPi);
                g.setColour(glow.withAlpha((.35f + .5f * level) * alpha));
                g.drawLine(juce::Line<float>(at, landed), 1.6f);
                g.fillEllipse(landed.x - 2.f, landed.y - 2.f, 4.f, 4.f);
            }
            const auto size = 2.f + 3.f * level;
            g.setColour(offset != 0.f ? glow.withAlpha((.5f + .5f * level) * alpha)
                                      : plum.brighter(.7f).withAlpha((.25f + .6f * level) * alpha));
            g.fillEllipse(at.x - size, at.y - size, size * 2.f, size * 2.f);
            if (degree == 0)
            {
                g.setFont(readoutFont(9.f));
                g.setColour(glow.withAlpha(.7f * alpha));
                g.drawText(letters[cls], juce::Rectangle<float>(18.f, 10.f).withCentre(at.translated(0, -9.f)),
                           juce::Justification::centred);
            }
        }

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(glow.withAlpha(.8f * alpha));
        g.drawText("KEY " + juce::String(letters[static_cast<size_t>(root)]), status, juce::Justification::centredLeft);
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour plum { 0xff3c1550 }, glow { 0xffeab6ff };
    const std::atomic<float>* active;
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// TIME DEBT's screen: the card's real schedule, not a decorative curve. The rising line is the source position
// the playhead is reading, against the phrase's own time; a straight diagonal is a plain replay. The filled area
// under it is the debt -- how far behind the material has fallen -- and it always closes before the right edge,
// because the solver reserves a settling tail so the phrase lands on its boundary exactly. The two marks are
// where the repayment begins and where the settling starts.
class TimeDebtScreen final : public juce::Component
{
public:
    TimeDebtScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active"))
    {
        setComponentID(prefix + "screen");
        setTitle("The borrowing schedule of the Time Debt card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<TimeDebtPicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        g.setColour(juce::Colours::white.withAlpha(.14f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff060a14));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(brass.withAlpha(.08f), 0, area.getBottom(),
                                               juce::Colours::transparentBlack, 0, area.getCentreY(), false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.6f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto alpha = on ? 1.f : .35f;
        const auto picture = on && source ? source() : TimeDebtPicture {};
        const auto body = area.reduced(9, 0).withTrimmedTop(15).withTrimmedBottom(5);
        const auto at = [body](float t, float v)
        {
            return juce::Point<float>(body.getX() + body.getWidth() * juce::jlimit(0.f, 1.f, t),
                                      body.getBottom() - body.getHeight() * juce::jlimit(0.f, 1.f, v));
        };

        // The plain replay, for the schedule to be read against.
        g.setColour(brass.withAlpha(.18f * alpha));
        g.drawLine(juce::Line<float>(at(0, 0), at(1, 1)), 1.f);

        // The two region marks.
        for (const auto mark : { picture.repayFrom, picture.settleFrom })
            if (mark > 0.f && mark < 1.f)
            {
                g.setColour(brass.withAlpha(.25f * alpha));
                g.drawLine(at(mark, 0).x, body.getY(), at(mark, 0).x, body.getBottom(), 1.f);
            }

        // The debt, filled under the schedule. Scaled by the plan's own peak so a small borrowing is still
        // legible; the number beside it is what says how deep it actually is.
        const auto reach = juce::jmax(.02f, picture.peakDebt);
        juce::Path owed;
        juce::Path schedule;
        owed.startNewSubPath(at(0, 0));
        schedule.startNewSubPath(at(0, picture.source[0]));
        for (size_t i = 0; i < picture.source.size(); ++i)
        {
            const auto t = static_cast<float>(i) / static_cast<float>(picture.source.size() - 1);
            schedule.lineTo(at(t, picture.source[i]));
            owed.lineTo(at(t, juce::jlimit(0.f, 1.f, picture.debt[i] / reach) * .5f));
        }
        owed.lineTo(at(1, 0));
        owed.closeSubPath();
        g.setColour(brass.withAlpha(.16f * alpha));
        g.fillPath(owed);
        g.setColour(brass.withAlpha(.85f * alpha));
        g.strokePath(schedule, juce::PathStrokeType(1.5f));

        // Where the playhead has reached, and the rate it is running at there.
        if (picture.learned)
        {
            const auto x = at(picture.position, 0).x;
            g.setColour(brass.withAlpha(.5f * alpha));
            g.drawLine(x, body.getY(), x, body.getBottom(), 1.f);
            const auto head = at(picture.position, picture.source[
                static_cast<size_t>(juce::jlimit(0, static_cast<int>(picture.source.size()) - 1,
                                                 juce::roundToInt(picture.position
                                                     * static_cast<float>(picture.source.size() - 1))))]);
            g.setColour(brass.withAlpha(alpha));
            g.fillEllipse(head.x - 2.4f, head.y - 2.4f, 4.8f, 4.8f);
        }

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(brass.withAlpha(.8f * alpha));
        g.drawText(picture.locked ? "LOCKED" : picture.learned ? "DEBT " + juce::String(juce::roundToInt(
                       picture.peakDebt * 100.f)) + "%" : "LISTENING",
                   status, juce::Justification::centredLeft);
        if (picture.learned)
        {
            g.setColour(brass.withAlpha(.6f * alpha));
            g.drawText(juce::String(picture.rate, 2) + "x  " + juce::String(juce::roundToInt(picture.cents)) + "c",
                       status, juce::Justification::centredRight);
        }
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour brass { 0xffe3a63a };
    const std::atomic<float>* active;
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// RICOCHET's screen: the line the particles run on, with each live voice on it at its own position, drawn wide
// in the direction it is travelling and bright by how loud it is. The strip along the bottom is the bank of
// stored events, one cell each, lit by how loud that event was; the two cells of the last collision flash. The
// bar on the right is how much of the per-tick collision budget is in use, which is what Population and Speed
// are really setting.
// The recipe FALSE MEMORY is playing, across the phrase: how loud it is, and how much of what is heard at each
// point came from somewhere else. The reattributed part is drawn over the level rather than beside it, because
// the card's question is always "how much of this is still the phrase I played".
class FalseMemoryScreen final : public juce::Component
{
public:
    FalseMemoryScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active"))
    {
        setComponentID(prefix + "screen");
        setTitle("Recipe timeline and generation of the False Memory card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<FalseMemoryPicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        g.setColour(juce::Colours::white.withAlpha(.14f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff17101f));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(lilac.withAlpha(.08f), 0, area.getBottom(),
                                               juce::Colours::transparentBlack, 0, area.getCentreY(), false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.6f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto alpha = on ? 1.f : .35f;
        const auto picture = on && source ? source() : FalseMemoryPicture {};
        auto body = area.reduced(9, 0).withTrimmedTop(15).withTrimmedBottom(4);
        const auto generations = body.removeFromBottom(6.f);
        const auto base = body.getBottom();

        g.setColour(deep.brighter(.4f).withAlpha(.4f * alpha));
        g.drawLine(body.getX(), base, body.getRight(), base, 1.f);

        // The timeline. Every point gets a column; the part of it that was reattributed is drawn in the bright
        // half of the pair, the part that is still the phrase as played in the dim half.
        const auto step = body.getWidth() / static_cast<float>(picture.level.size());
        for (size_t i = 0; i < picture.level.size(); ++i)
        {
            const auto level = juce::jlimit(0.f, 1.f, picture.level[i]);
            if (level <= .001f)
                continue;
            const auto changed = juce::jlimit(0.f, 1.f, picture.changed[i]);
            const auto height = body.getHeight() * level;
            const auto x = body.getX() + step * static_cast<float>(i);
            const auto column = juce::Rectangle<float>(x + .4f, base - height, juce::jmax(1.f, step - .8f), height);
            g.setColour(deep.brighter(.6f).withAlpha(.55f * alpha));
            g.fillRect(column);
            if (changed > .01f)
            {
                g.setColour(lilac.withAlpha((.35f + .55f * changed) * alpha));
                g.fillRect(column.withTrimmedTop(column.getHeight() * (1.f - changed)));
            }
        }

        // Where playback has reached.
        if (picture.learned)
        {
            const auto x = body.getX() + body.getWidth() * juce::jlimit(0.f, 1.f, picture.position);
            g.setColour(lilac.withAlpha(.7f * alpha));
            g.drawLine(x, body.getY(), x, base, 1.f);
        }

        // The accepted generations, with the selected one lit. A card that has accepted nothing is all dark.
        const auto cell = generations.getWidth() / static_cast<float>(memoryGenerations);
        for (int i = 0; i < memoryGenerations; ++i)
        {
            const auto exists = i < picture.accepted;
            const auto here = i == picture.generation;
            const auto box = juce::Rectangle<float>(generations.getX() + cell * static_cast<float>(i) + .6f,
                                                    generations.getY(), juce::jmax(1.2f, cell - 1.2f),
                                                    generations.getHeight());
            g.setColour(! exists ? deep.brighter(.2f).withAlpha(.25f * alpha)
                        : here ? lilac.withAlpha(.95f * alpha) : lilac.withAlpha(.4f * alpha));
            g.fillRect(box);
        }

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(lilac.withAlpha(.8f * alpha));
        // One word for the card's state, in the order that matters: locked beats frozen, and a card that has
        // learned nothing says so rather than showing a generation it does not have.
        g.drawText(! picture.learned ? "LISTENING" : picture.locked ? "LOCKED" : picture.frozen ? "FROZEN"
                                                   : "G" + juce::String(picture.generation + 1) + "/" + juce::String(juce::jmax(1, picture.accepted)),
                   status, juce::Justification::centredLeft);
        g.setColour(lilac.withAlpha(.6f * alpha));
        g.drawText(juce::String(picture.events) + "E  " + juce::String(picture.sources) + "S  "
                       + juce::String(picture.voices) + "V",
                   status, juce::Justification::centredRight);
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour deep { 0xff2a2038 }, lilac { 0xffe6c9f2 };
    const std::atomic<float>* active;
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// MOLTING's output over the phrase, with how far through its graph the loudest voice is at each point. The
// stage trace is a separate line rather than a colour on the level, because the two move independently: a
// voice can be at its quietest in the middle of its loudest stage.
class MoltingScreen final : public juce::Component
{
public:
    MoltingScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active"))
    {
        setComponentID(prefix + "screen");
        setTitle("Voice timeline and stage trace of the Molting card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<MoltingPicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        g.setColour(juce::Colours::white.withAlpha(.14f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff06211b));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(amber.withAlpha(.08f), 0, area.getBottom(),
                                               juce::Colours::transparentBlack, 0, area.getCentreY(), false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.6f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto alpha = on ? 1.f : .35f;
        const auto picture = on && source ? source() : MoltingPicture {};
        auto body = area.reduced(9, 0).withTrimmedTop(15).withTrimmedBottom(4);
        const auto stages = body.removeFromBottom(7.f);
        const auto base = body.getBottom();

        g.setColour(shell.brighter(.4f).withAlpha(.4f * alpha));
        g.drawLine(body.getX(), base, body.getRight(), base, 1.f);

        const auto step = body.getWidth() / static_cast<float>(picture.level.size());
        for (size_t i = 0; i < picture.level.size(); ++i)
        {
            const auto level = juce::jlimit(0.f, 1.f, picture.level[i]);
            if (level <= .001f)
                continue;
            const auto height = body.getHeight() * level;
            const auto x = body.getX() + step * static_cast<float>(i);
            g.setColour(amber.withAlpha((.3f + .5f * level) * alpha));
            g.fillRect(juce::Rectangle<float>(x + .4f, base - height, juce::jmax(1.f, step - .8f), height));
        }

        // How far through its graph the loudest voice is, as a line across the band below. A flat run is one
        // long stage; the steps are where the card moves on.
        juce::Path trace;
        auto started = false;
        for (size_t i = 0; i < picture.stage.size(); ++i)
        {
            if (picture.level[i] <= .001f)
                continue;
            const auto x = stages.getX() + stages.getWidth() * (static_cast<float>(i) + .5f)
                         / static_cast<float>(picture.stage.size());
            const auto y = stages.getBottom() - stages.getHeight() * juce::jlimit(0.f, 1.f, picture.stage[i]);
            started ? trace.lineTo(x, y) : trace.startNewSubPath(x, y);
            started = true;
        }
        g.setColour(amber.withAlpha(.75f * alpha));
        g.strokePath(trace, juce::PathStrokeType(1.2f));

        if (picture.learned)
        {
            const auto x = body.getX() + body.getWidth() * juce::jlimit(0.f, 1.f, picture.position);
            g.setColour(amber.withAlpha(.7f * alpha));
            g.drawLine(x, body.getY(), x, base, 1.f);
        }

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(amber.withAlpha(.8f * alpha));
        g.drawText(! picture.learned ? "LISTENING" : picture.locked ? "LOCKED" : picture.frozen ? "FROZEN"
                                                   : juce::String(picture.stageIndex + 1) + "/"
                                                         + juce::String(juce::jmax(1, picture.stageCount)),
                   status, juce::Justification::centredLeft);
        g.setColour(amber.withAlpha(.6f * alpha));
        g.drawText(juce::String(picture.events) + "E  " + juce::String(picture.voices) + "V  "
                       + juce::String(picture.fragments) + "F",
                   status, juce::Justification::centredRight);
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour shell { 0xff07231d }, amber { 0xffe4b94c };
    const std::atomic<float>* active;
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// FERAL's face is the network itself: three nodes in a triangle, the coupling between them drawn as the lines
// that actually carry it, and the pressure that decides the topology along the bottom with both of its
// thresholds marked. A line that thins to nothing is an edge that has been let go; the two marks are where it
// will be let go and where it will be taken back, which is the whole of the hysteresis made visible.
class FeralScreen final : public juce::Component
{
public:
    FeralScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active")),
          fracture(state.getRawParameterValue(prefix + "fracture"))
    {
        setComponentID(prefix + "screen");
        setTitle("Coupled node network and pressure of the Feral card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<FeralPicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        g.setColour(juce::Colours::white.withAlpha(.14f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff1d0c08));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(ember.withAlpha(.10f), 0, area.getBottom(),
                                               juce::Colours::transparentBlack, 0, area.getCentreY(), false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.6f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto alpha = on ? 1.f : .35f;
        const auto picture = on && source ? source() : FeralPicture {};
        auto body = area.reduced(9, 0).withTrimmedTop(15).withTrimmedBottom(3);
        const auto pressure = body.removeFromBottom(7.f);

        // The three nodes, lowest tuning at the left foot and rising clockwise.
        const std::array<juce::Point<float>, 3> at {
            juce::Point<float> { body.getX() + body.getWidth() * .16f, body.getBottom() - 3.f },
            juce::Point<float> { body.getCentreX(), body.getY() + 4.f },
            juce::Point<float> { body.getRight() - body.getWidth() * .16f, body.getBottom() - 3.f }
        };
        for (size_t i = 0; i < at.size(); ++i)
            for (size_t j = i + 1; j < at.size(); ++j)
            {
                // The live coupling is the relaxed chain fading into the fractured graph, and the picture
                // reports where the move has reached; the pair that the chain never links is the one that
                // appears only while the triangle is in play.
                const auto chained = j == i + 1 ? 1.f : 0.f;
                const auto fractured = j == i + 1 ? (i == 0 ? .15f : 0.f) : 1.f;
                const auto live = chained * (1.f - picture.transition) + fractured * picture.transition;
                if (live <= .01f)
                    continue;
                g.setColour(ember.withAlpha((.18f + .5f * live) * alpha));
                g.drawLine({ at[i], at[j] }, .6f + 2.2f * live);
            }
        for (size_t i = 0; i < at.size(); ++i)
        {
            const auto moved = juce::jlimit(0.f, 1.f, picture.node[i]);
            const auto radius = 2.6f + 3.4f * moved;
            g.setColour(ember.withAlpha((.25f + .7f * moved) * alpha));
            g.fillEllipse(juce::Rectangle<float>(radius * 2, radius * 2).withCentre(at[i]));
            g.setColour(juce::Colours::black.withAlpha(.45f * alpha));
            g.drawEllipse(juce::Rectangle<float>(radius * 2, radius * 2).withCentre(at[i]), .8f);
        }

        // Pressure, with the two thresholds. They move with Fracture, so they are read from the parameter and
        // put through the card's own mapping rather than copied into a second one that could drift from it.
        const auto far = juce::jlimit(0.f, 1.f, fracture->load(std::memory_order_relaxed) * .01f);
        const auto upper = rack::Feral::breakThreshold(far);
        g.setColour(shell.brighter(.35f).withAlpha(.5f * alpha));
        g.fillRoundedRectangle(pressure, 2);
        g.setColour(ember.withAlpha(.6f * alpha));
        g.fillRoundedRectangle(pressure.withWidth(juce::jmax(1.f, pressure.getWidth()
                                                                     * juce::jlimit(0.f, 1.f, picture.pressure))),
                               2);
        for (const auto mark : { upper, rack::Feral::healThreshold(far) })
        {
            if (mark > 1.f)
                continue;
            const auto x = pressure.getX() + pressure.getWidth() * mark;
            g.setColour(juce::Colours::white.withAlpha(.5f * alpha));
            g.drawLine(x, pressure.getY(), x, pressure.getBottom(), 1.f);
        }

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(ember.withAlpha(.85f * alpha));
        g.drawText(picture.transition > .98f ? "FRACTURED"
                                             : picture.transition < .02f
                                                   ? (picture.forcing ? "STRAINED" : "AT REST")
                                                   : juce::String(juce::roundToInt(picture.transition * 100))
                                                         + "% OVER",
                   status, juce::Justification::centredLeft);
        g.setColour(ember.withAlpha(.6f * alpha));
        g.drawText(juce::String(juce::roundToInt(picture.hz[0])) + " / "
                       + juce::String(juce::roundToInt(picture.hz[1])) + " / "
                       + juce::String(juce::roundToInt(picture.hz[2])) + " Hz",
                   status, juce::Justification::centredRight);
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour shell { 0xff21100a }, ember { 0xffe8713a };
    const std::atomic<float>* active;
    const std::atomic<float>* fracture;
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// ALLOY's face is its graph: four bars for the four regions, with how much each one holds, and an arc between
// every pair that is connected. The arc's weight is the edge in the live graph and its brightness is what that
// pair is actually producing right now -- which is not the same thing, and the difference is the useful part:
// an edge can be wide open and contributing nothing because one of its two bands is empty.
class AlloyScreen final : public juce::Component
{
public:
    AlloyScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active"))
    {
        setComponentID(prefix + "screen");
        setTitle("Band interaction graph of the Alloy card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<AlloyPicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        g.setColour(juce::Colours::white.withAlpha(.14f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff0b1522));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(steel.withAlpha(.10f), 0, area.getBottom(),
                                               juce::Colours::transparentBlack, 0, area.getCentreY(), false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.6f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto alpha = on ? 1.f : .35f;
        const auto picture = on && source ? source() : AlloyPicture {};
        auto body = area.reduced(9, 0).withTrimmedTop(15).withTrimmedBottom(3);
        const auto bars = body.removeFromBottom(body.getHeight() * .42f);

        std::array<float, rack::alloyBands> centre {};
        const auto step = bars.getWidth() / static_cast<float>(rack::alloyBands);
        for (size_t b = 0; b < rack::alloyBands; ++b)
        {
            const auto held = juce::jlimit(0.f, 1.f, picture.band[b]);
            auto slot = juce::Rectangle<float>(bars.getX() + step * static_cast<float>(b), bars.getY(),
                                               step, bars.getHeight()).reduced(2.f, 0);
            centre[b] = slot.getCentreX();
            g.setColour(shell.brighter(.3f).withAlpha(.5f * alpha));
            g.fillRoundedRectangle(slot, 1.5f);
            const auto height = juce::jmax(1.f, slot.getHeight() * held);
            g.setColour(steel.withAlpha((.35f + .5f * held) * alpha));
            g.fillRoundedRectangle(slot.removeFromBottom(height), 1.5f);
        }

        // One arc per connected pair, rising from the two bands it joins. Height is set by how far apart the
        // two bands are, so an Opposed graph draws tall arcs across the whole picture and an Adjacent one
        // draws a row of small ones.
        const auto all = rack::Alloy::pairs();
        for (size_t e = 0; e < rack::alloyEdges; ++e)
        {
            const auto weight = juce::jlimit(0.f, 1.f, picture.weight[e]);
            if (weight <= .02f)
                continue;
            const auto from = centre[static_cast<size_t>(all[e].first)];
            const auto to = centre[static_cast<size_t>(all[e].second)];
            const auto reach = std::abs(static_cast<float>(all[e].second - all[e].first))
                             / static_cast<float>(rack::alloyBands - 1);
            const auto top = body.getBottom() - body.getHeight() * (.25f + .7f * reach);
            juce::Path arc;
            arc.startNewSubPath(from, body.getBottom());
            arc.quadraticTo((from + to) * .5f, top, to, body.getBottom());
            const auto lit = juce::jlimit(0.f, 1.f, picture.edge[e]);
            g.setColour(steel.withAlpha((.12f + .65f * lit) * alpha));
            g.strokePath(arc, juce::PathStrokeType(.6f + 2.0f * weight));
        }

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(steel.withAlpha(.85f * alpha));
        g.drawText(! picture.supported ? "NO PAIR"
                                       : rack::Alloy::familyNames()[picture.family].toUpperCase(),
                   status, juce::Justification::centredLeft);
        g.setColour(steel.withAlpha(.6f * alpha));
        g.drawText(juce::String(juce::roundToInt(picture.interaction * 100)) + "%", status,
                   juce::Justification::centredRight);
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour shell { 0xff0d1a2a }, steel { 0xff86c8e8 };
    const std::atomic<float>* active;
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

class RicochetScreen final : public juce::Component
{
public:
    RicochetScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active"))
    {
        setComponentID(prefix + "screen");
        setTitle("Particles and stored events of the Ricochet card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<RicochetPicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        g.setColour(juce::Colours::white.withAlpha(.14f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff04161b));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(spark.withAlpha(.09f), 0, area.getBottom(),
                                               juce::Colours::transparentBlack, 0, area.getCentreY(), false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.6f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto alpha = on ? 1.f : .35f;
        const auto picture = on && source ? source() : RicochetPicture {};
        auto body = area.reduced(9, 0).withTrimmedTop(15).withTrimmedBottom(4);
        const auto budget = body.removeFromRight(5.f);
        const auto bank = body.removeFromBottom(7.f);
        const auto line = body.getCentreY();

        g.setColour(deep.brighter(.4f).withAlpha(.5f * alpha));
        g.drawLine(body.getX(), line, body.getRight(), line, 1.f);

        // The stored bank. A cell with nothing in it is left dark, so the card filling up is visible.
        const auto cell = bank.getWidth() / static_cast<float>(picture.stored.size());
        for (size_t i = 0; i < picture.stored.size(); ++i)
        {
            const auto held = juce::jlimit(0.f, 1.f, picture.stored[i]);
            const auto hit = static_cast<int>(i) == picture.lastPair[0] || static_cast<int>(i) == picture.lastPair[1];
            const auto box = juce::Rectangle<float>(bank.getX() + cell * static_cast<float>(i) + .6f, bank.getY(),
                                                    juce::jmax(1.2f, cell - 1.2f), bank.getHeight());
            g.setColour(held <= .001f ? deep.brighter(.2f).withAlpha(.25f * alpha)
                        : hit ? spark.withAlpha(.95f * alpha)
                              : spark.withAlpha((.25f + .5f * held) * alpha));
            g.fillRect(box);
        }

        // The live voices. Width follows the direction of travel, so a reversed voice reads at a glance.
        for (size_t v = 0; v < picture.position.size(); ++v)
        {
            if (picture.source[v] < 0)
                continue;
            const auto level = juce::jlimit(0.f, 1.f, picture.level[v]);
            const auto x = body.getX() + body.getWidth() * juce::jlimit(0.f, 1.f, picture.position[v]);
            const auto velocity = juce::jlimit(-2.f, 2.f, picture.velocity[v]);
            const auto trail = velocity * body.getWidth() * .035f;
            g.setColour(spark.withAlpha((.2f + .3f * level) * alpha));
            g.drawLine(x, line, x + trail, line, 1.2f);
            const auto radius = 1.8f + 2.6f * level;
            g.setColour(spark.withAlpha((.5f + .5f * level) * alpha));
            g.fillEllipse(x - radius, line - radius, radius * 2.f, radius * 2.f);
        }

        // The collision budget in use.
        g.setColour(deep.brighter(.3f).withAlpha(.3f * alpha));
        g.drawRect(budget, 1.f);
        const auto filled = budget.reduced(1.f).withTrimmedTop(
            budget.reduced(1.f).getHeight() * (1.f - juce::jlimit(0.f, 1.f, picture.saturation)));
        g.setColour(spark.withAlpha(.7f * alpha));
        g.fillRect(filled);

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(spark.withAlpha(.8f * alpha));
        g.drawText(picture.frozen ? "FROZEN" : juce::String(picture.learned) + " HELD",
                   status, juce::Justification::centredLeft);
        g.setColour(spark.withAlpha(.6f * alpha));
        g.drawText(juce::String(picture.active) + "V  " + juce::String(picture.collisions) + "X",
                   status, juce::Justification::centredRight);
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour deep { 0xff0b2a32 }, spark { 0xffff8a3c };
    const std::atomic<float>* active;
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// The Riptide card's screen: twenty-four columns, one per band, low on the left. Each column shows where that
// band's read head has drifted to — at the top it is reading the present, at the bottom the far end of the span —
// and a band that has just been pulled back flashes. A band running backwards is drawn in surf rather than deep,
// so which currents are reversed can be read off without turning the knob.
class RiptideScreen final : public juce::Component
{
public:
    RiptideScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active")), span(state.getParameter(prefix + "span"))
    {
        setComponentID(prefix + "screen");
        setTitle("Band drift of the Riptide card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<RiptidePicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        g.setColour(juce::Colours::white.withAlpha(.14f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff05211d));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(deep.brighter(.2f).withAlpha(.5f), 0, area.getBottom(),
                                               juce::Colours::transparentBlack, 0, area.getCentreY(), false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.6f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto graph = area.reduced(9, 0).withTrimmedTop(17).withTrimmedBottom(7);
        const auto alpha = on ? 1.f : .35f;
        const auto picture = on && source ? source() : RiptidePicture {};
        const auto slot = graph.getWidth() / static_cast<float>(rack::riptideBands);
        // The present: the line every band is pulled back towards.
        g.setColour(surf.withAlpha(.16f * alpha));
        g.drawHorizontalLine(juce::roundToInt(graph.getY()), graph.getX(), graph.getRight());

        for (int b = 0; b < rack::riptideBands; ++b)
        {
            const auto bs = static_cast<size_t>(b);
            const auto drift = juce::jlimit(0.f, 1.f, picture.offsets[bs]);
            const auto column = graph.withTrimmedLeft(slot * static_cast<float>(b)).withWidth(slot).reduced(slot * .18f, 0);
            const auto head = graph.getY() + graph.getHeight() * drift;
            g.setColour(surf.withAlpha(.1f * alpha));
            g.fillRect(column.withTop(graph.getY()).withBottom(head));
            const auto colour = picture.backwards[bs] ? surf : deep.brighter(.9f);
            g.setColour(colour.withAlpha(.95f * alpha));
            g.fillRect(column.withY(head - 1.5f).withHeight(3.f));
            // A band just pulled back flashes where it landed.
            if (const auto flash = juce::jlimit(0.f, 1.f, picture.caught[bs]); flash > .02f)
            {
                g.setColour(surf.withAlpha(.6f * flash * alpha));
                g.fillRect(column.withY(graph.getY()).withHeight(graph.getHeight()));
            }
        }

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(surf.withAlpha(.8f * alpha));
        g.drawText("DRIFT", status, juce::Justification::centredLeft);
        g.setColour(surf.withAlpha(.65f * alpha));
        g.drawText(juce::String(juce::roundToInt(span->convertFrom0to1(span->getValue()))) + " MS",
                   status, juce::Justification::centredRight);
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour deep { 0xff0d3b36 }, surf { 0xffd8fff4 };
    const std::atomic<float>* active;
    juce::RangedAudioParameter* span;
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// The SONIC CELL card's screen: the memory it has learned along the bottom, newest on the left, with the cell it
// is taking timbre from and the one it is taking movement from called out, and the gain field it is applying right
// now drawn across the top. That field is the card's whole output, so a producer can see when it is doing nothing.
class CellScreen final : public juce::Component
{
public:
    CellScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active")), mode(state.getParameter(prefix + "mode")),
          freeze(state.getRawParameterValue(prefix + "freeze"))
    {
        setComponentID(prefix + "screen");
        setTitle("Cell memory of the Sonic Cell card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<SonicCellPicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        g.setColour(juce::Colours::white.withAlpha(.1f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff1a0503));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(.55f), 0, area.getY(),
                                               juce::Colours::transparentBlack, 0, area.getY() + 10, false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.7f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto picture = on && source ? source() : SonicCellPicture {};
        const auto alpha = on ? 1.f : .35f;
        auto body = area.reduced(9, 0).withTrimmedTop(17).withTrimmedBottom(6);
        const auto strip = body.removeFromBottom(body.getHeight() * .42f);
        const auto graph = body.withTrimmedBottom(3);

        // The field, in dB, zero in the middle: above the line the card is lifting a band, below it is cutting.
        const auto middle = graph.getCentreY();
        g.setColour(bone.withAlpha(.14f * alpha));
        g.drawHorizontalLine(juce::roundToInt(middle), graph.getX(), graph.getRight());
        const auto slot = graph.getWidth() / static_cast<float>(cellBands);
        // A tick every fourth band along the zero line. Without them the screen is a blank pane until the card has
        // heard something, which reads as broken rather than as waiting.
        for (int b = 0; b <= cellBands; b += 4)
        {
            const auto x = graph.getX() + slot * static_cast<float>(b);
            g.setColour(bone.withAlpha(.1f * alpha));
            g.fillRect(juce::Rectangle<float>(x, middle - 2.f, .8f, 4.f));
        }
        for (int b = 0; b < cellBands; ++b)
        {
            const auto db = juce::jlimit(-18.f, 12.f, picture.field[static_cast<size_t>(b)]);
            const auto height = graph.getHeight() * .5f * std::abs(db) / 18.f;
            if (height < .4f)
                continue;
            const auto bar = juce::Rectangle<float>(graph.getX() + slot * static_cast<float>(b) + slot * .18f,
                                                    db >= 0 ? middle - height : middle, slot * .64f, height);
            g.setColour((db >= 0 ? coral : bone).withAlpha(.9f * alpha));
            g.fillRect(bar);
        }

        // The memory, newest on the left. Two of them are called out: the timbre donor and the motion donor.
        const auto cellSlot = strip.getWidth() / static_cast<float>(picture.cells.size());
        for (int i = 0; i < static_cast<int>(picture.cells.size()); ++i)
        {
            const auto level = picture.cells[static_cast<size_t>(i)];
            // The slot itself, drawn whether or not anything is in it, so the memory reads as somewhere events are
            // collecting and a producer can see how much of it is full.
            g.setColour(bone.withAlpha(.07f * alpha));
            g.fillRect(juce::Rectangle<float>(strip.getX() + cellSlot * static_cast<float>(i) + 1.f, strip.getY(),
                                              juce::jmax(2.f, cellSlot - 2.f), strip.getHeight()));
            const auto cell = juce::Rectangle<float>(strip.getX() + cellSlot * static_cast<float>(i) + 1.f,
                                                     strip.getBottom() - juce::jmax(1.5f, strip.getHeight() * level),
                                                     juce::jmax(2.f, cellSlot - 2.f),
                                                     juce::jmax(1.5f, strip.getHeight() * level));
            const auto timbre = i == picture.donor, moving = i == picture.motionDonor;
            g.setColour(level <= 0 ? bone.withAlpha(.08f * alpha)
                      : (timbre ? coral : moving ? juce::Colour(0xffffc07a) : bone).withAlpha((timbre || moving ? .95f : .45f) * alpha));
            g.fillRect(cell);
            if (timbre || moving)
            {
                g.setColour((timbre ? coral : juce::Colour(0xffffc07a)).withAlpha(.8f * alpha));
                g.drawRect(cell.expanded(1.f, 1.f), 1.f);
            }
        }

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(coral.withAlpha(.85f * alpha));
        const auto names = juce::StringArray { "RECOMBINE", "MOTION", "EVOLVE" };
        const auto index = juce::jlimit(0, 2, juce::roundToInt(mode->convertFrom0to1(mode->getValue())));
        g.drawText(names[index], status, juce::Justification::centredLeft);
        g.setColour(bone.withAlpha(.8f * alpha));
        // The card can only transplant what it has heard, so it says so until it has heard two events.
        const auto right = freeze->load(std::memory_order_relaxed) >= .5f ? juce::String("FROZEN ")
                                                                               + juce::String(picture.learned)
                         : picture.learned < 2 ? juce::String("LEARNING")
                         : juce::String(picture.learned) + " CELLS";
        g.drawText(right, status, juce::Justification::centredRight);
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour coral { 0xffff6a52 }, bone { 0xfff3e7dc };
    const std::atomic<float>* active;
    juce::RangedAudioParameter* mode;
    const std::atomic<float>* freeze;
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// The Pigment card's screen, and the only place in the plug-in where a file is dropped: the photograph on the left,
// the twelve hue bars it was reduced to on the right, both lit by what the card is doing to the sound right now.
//
// The picture comes from the thumbnail inside the DNA, never from the file, so it keeps showing after the file has
// been moved or deleted -- a card that showed a picture it could no longer hear would be lying. It is letterboxed
// into its panel, so a tall photograph stays tall and a wide one stays wide; nothing is ever squeezed to fit.
//
// What the parameters do to the sound is what they do to the picture. Each pixel is lit by the band its own colour
// belongs to, so a photograph full of red goes dark except where the lowest band is ringing, and Depth -- which
// decides how much of the hue histogram shapes the bands -- is visible as the picture breaking apart into the
// colours that are sounding. The bright column is where the scan has reached, and it is as wide as Focus leaves it.
class PigmentScreen final : public juce::Component, public juce::FileDragAndDropTarget,
                            public juce::SettableTooltipClient
{
public:
    PigmentScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active")),
          focusValue(state.getRawParameterValue(prefix + "focus")),
          depthValue(state.getRawParameterValue(prefix + "depth"))
    {
        setComponentID(prefix + "screen");
        setTitle("Colour bands of the Pigment card");
        setHelpText("Drop a photograph here, or click to choose one, to shape the twelve bands.");
        setTooltip("Drop a photograph here, or click to choose one");
        // It has to take clicks for a dropped file to land on it. That costs the card being dragged by its screen,
        // the same as a knob does.
        setInterceptsMouseClicks(true, false);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }

    std::function<PigmentPicture()> source;
    std::function<PigmentDna()> dna;
    std::function<void(const PigmentDna&)> onDna;

    // The panel's copy shows the photograph large; the card's shows it as a stamp.
    void showLarge() { big = true; }

    // The image formats JUCE can decode. Anything else is left to whatever else wants the drop.
    static bool isImage(const juce::String& path)
    {
        return juce::File(path).hasFileExtension("png;jpg;jpeg;gif;bmp;webp");
    }

    bool isInterestedInFileDrag(const juce::StringArray& files) override
    {
        return std::any_of(files.begin(), files.end(), [](const juce::String& f) { return isImage(f); });
    }

    void fileDragEnter(const juce::StringArray&, int, int) override { hovering = true; repaint(); }
    void fileDragExit(const juce::StringArray&) override { hovering = false; repaint(); }

    void filesDropped(const juce::StringArray& files, int, int) override
    {
        hovering = false;
        repaint();
        for (const auto& path : files)
            if (isImage(path) && take(juce::File(path)))
                return;
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (event.mouseWasDraggedSinceMouseDown())
            return;
        chooser = std::make_unique<juce::FileChooser>("Choose a photograph for Pigment", juce::File(),
                                                      "*.png;*.jpg;*.jpeg;*.gif;*.bmp;*.webp");
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe = juce::Component::SafePointer<PigmentScreen>(this)](const juce::FileChooser& dialog)
            {
                if (safe != nullptr && dialog.getResult().existsAsFile())
                    safe->take(dialog.getResult());
            });
    }

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        const auto held = dna ? dna() : PigmentDna::neutral();
        const juce::Colour accent(held.accent);
        g.setColour(juce::Colours::white.withAlpha(.1f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff0a0c12));
        g.fillRoundedRectangle(area, 5);
        // The photograph's own dominant colour washes the glass, so the card takes on the picture at a glance.
        if (held.loaded)
        {
            g.setGradientFill(juce::ColourGradient(accent.withAlpha(.26f), area.getCentreX(), area.getBottom(),
                                                   juce::Colours::transparentBlack, area.getCentreX(), area.getY(), true));
            g.fillRoundedRectangle(area, 5);
        }
        g.setColour(juce::Colours::black.withAlpha(.7f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto alpha = on ? 1.f : .35f;
        const auto picture = on && source ? source() : PigmentPicture {};
        const auto focus = focusValue != nullptr ? focusValue->load(std::memory_order_relaxed) : .5f;
        const auto depth = depthValue != nullptr ? depthValue->load(std::memory_order_relaxed) : 1.f;

        auto inner = area.reduced(7, 3);
        const auto status = inner.removeFromTop(12);
        // The picture takes a little over a quarter of the glass; the bars it was reduced to take the rest.
        auto panel = inner.withTrimmedTop(2).withTrimmedBottom(2);
        // On the card the photograph is a stamp beside the bands, because the card's job is to show the sound.
        // On the panel it is the point. The panel's copy now stands in a tall column rather than a wide band,
        // so the two stack -- picture over bars -- instead of sitting side by side: split across a column that
        // narrow, neither the photograph nor twelve bars would have been wide enough to read.
        const auto upright = big && panel.getHeight() > panel.getWidth();
        const auto frame = upright ? panel.removeFromTop(panel.getHeight() * .56f)
                                   : panel.removeFromLeft(big ? panel.getWidth() * .56f
                                                              : juce::jmin(62.f, panel.getWidth() * .3f));
        drawPhoto(g, frame, held, picture, on, focus, depth, alpha);

        const auto graph = upright ? panel.withTrimmedTop(8) : panel.withTrimmedLeft(8);
        const auto slot = graph.getWidth() / static_cast<float>(pigmentBands);
        for (int k = 0; k < pigmentBands; ++k)
        {
            const auto u = static_cast<float>(k) / static_cast<float>(pigmentBands - 1);
            const auto hue = juce::Colour::fromHSV(u * .92f, .8f, 1.f, 1.f);
            const auto profile = juce::jlimit(0.f, 1.f, held.hue[static_cast<size_t>(k)]);
            const auto live = juce::jlimit(0.f, 1.f, picture.bands[static_cast<size_t>(k)]);
            const auto bar = graph.withTrimmedLeft(slot * static_cast<float>(k)).withWidth(slot).reduced(slot * .22f, 0);
            // The hue's own weight in the photograph, drawn dim: the shape the card is working from.
            g.setColour(hue.withAlpha(.22f * alpha));
            g.fillRect(bar.withTop(bar.getBottom() - bar.getHeight() * profile));
            // What it is ringing at right now, drawn bright on top.
            g.setColour(hue.withAlpha(.95f * alpha));
            g.fillRect(bar.withTop(bar.getBottom() - bar.getHeight() * live));
        }

        // The scan position: a bright line where the picture is being read from.
        if (on)
        {
            const auto x = graph.getX() + graph.getWidth() * juce::jlimit(0.f, 1.f, picture.position);
            g.setGradientFill(juce::ColourGradient(juce::Colours::white.withAlpha(.3f), x, 0,
                                                   juce::Colours::transparentWhite, x + slot, 0, false));
            g.fillRect(graph.withX(x).withWidth(slot));
            g.setColour(juce::Colours::white.withAlpha(.7f));
            g.fillRect(juce::Rectangle<float>(x - .6f, graph.getY(), 1.2f, graph.getHeight()));
        }

        g.setFont(readoutFont(10.5f));
        g.setColour((held.loaded ? accent.withSaturation(.5f).brighter(.6f) : juce::Colour(0xff9aa3ad)).withAlpha(.9f * alpha));
        g.drawText(held.loaded ? "PICTURE" : "DROP A PHOTO", status, juce::Justification::centredLeft);
        if (held.loaded)
        {
            g.setColour(juce::Colours::white.withAlpha(.6f * alpha));
            g.drawText(juce::String(juce::roundToInt(held.brightness * 100)) + "% LIT", status, juce::Justification::centredRight);
        }
        if (hovering)
        {
            g.setColour(juce::Colours::white.withAlpha(.7f));
            g.drawRoundedRectangle(area.reduced(1.5f), 4, 1.6f);
        }
        retro::crtGlass(g, area, 5);
    }

private:
    bool big = false;
    // The photograph panel. With no picture it is the drop target, drawn as an empty slide mount; with one it is
    // the picture itself, letterboxed to its own proportions and lit by the sound.
    void drawPhoto(juce::Graphics& g, juce::Rectangle<float> frame, const PigmentDna& held,
                   const PigmentPicture& picture, bool on, float focus, float depth, float alpha)
    {
        g.setColour(juce::Colour(0xff05070b));
        g.fillRoundedRectangle(frame, 3);

        if (! held.hasThumb())
        {
            // No picture: a dashed mount with a plus in it, so it reads as somewhere to put something.
            const juce::Path dashed = [&frame]
            {
                juce::Path outline;
                outline.addRoundedRectangle(frame.reduced(2.5f), 3.f);
                juce::Path strokedPath;
                const float dashes[] { 3.f, 3.f };
                juce::PathStrokeType(1.f).createDashedStroke(strokedPath, outline, dashes, 2);
                return strokedPath;
            }();
            g.setColour(juce::Colours::white.withAlpha(hovering ? .75f : .3f));
            g.fillPath(dashed);
            const auto centre = frame.getCentre();
            const auto arm = juce::jmin(7.f, frame.getHeight() * .18f);
            g.setColour(juce::Colours::white.withAlpha(hovering ? .85f : .45f));
            g.fillRect(juce::Rectangle<float>(centre.x - arm, centre.y - .9f, arm * 2, 1.8f));
            g.fillRect(juce::Rectangle<float>(centre.x - .9f, centre.y - arm, 1.8f, arm * 2));
            return;
        }

        refreshPhoto(held, picture, on, focus, depth);
        const juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(frame.getSmallestIntegerContainer());
        g.setOpacity(alpha);
        // Letterboxed, never stretched: the photograph keeps the shape it arrived in.
        g.drawImageWithin(photo, juce::roundToInt(frame.getX()), juce::roundToInt(frame.getY()),
                          juce::roundToInt(frame.getWidth()), juce::roundToInt(frame.getHeight()),
                          juce::RectanglePlacement::centred, false);
        g.setOpacity(1.f);
        g.setColour(juce::Colours::black.withAlpha(.55f));
        g.drawRoundedRectangle(frame.reduced(.5f), 3, 1);
    }

    // Rebuilds the lit picture. The colour of each pixel decides which band it belongs to, exactly as it did when
    // the photograph was analysed, and that band's level is how brightly the pixel burns; a grey pixel belongs to
    // no band in particular, so it follows the card's overall energy instead. Depth is how far the card is letting
    // the picture shape the bands at all, so at Depth 0 the picture lights evenly and at Depth 1 it breaks apart
    // into whichever colours are sounding.
    void refreshPhoto(const PigmentDna& held, const PigmentPicture& picture, bool on, float focus, float depth)
    {
        if (bins.size() != static_cast<size_t>(held.thumbWide) * held.thumbHigh || held.thumb != binsFrom)
            mapBins(held);
        if (! photo.isValid() || photo.getWidth() != held.thumbWide || photo.getHeight() != held.thumbHigh)
            photo = juce::Image(juce::Image::ARGB, held.thumbWide, held.thumbHigh, false);

        auto mean = 0.f;
        for (const auto level : picture.bands)
            mean += level;
        mean /= static_cast<float>(pigmentBands);

        // The lit column: where the scan has reached, as wide as Focus leaves the window.
        const auto width = juce::jlimit(.06f, 1.4f, .08f + 1.1f * (1.f - focus));
        const auto position = juce::jlimit(0.f, 1.f, picture.position);
        const juce::Image::BitmapData pixels(photo, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < held.thumbHigh; ++y)
        {
            for (int x = 0; x < held.thumbWide; ++x)
            {
                const auto i = static_cast<size_t>(y) * held.thumbWide + static_cast<size_t>(x);
                const auto at = held.thumbIndex(x, y);
                auto light = .55f;
                if (on)
                {
                    const auto band = juce::jlimit(0.f, 1.f, picture.bands[bins[i]]);
                    const auto grey = greys[i];
                    const auto level = grey * mean + (1.f - grey) * band;
                    const auto u = (static_cast<float>(x) + .5f) / static_cast<float>(held.thumbWide);
                    const auto distance = (u - position) / width;
                    const auto window = std::exp(-distance * distance);
                    const auto shaped = juce::jlimit(0.f, 1.f, (1.f - depth) * .55f + depth * level);
                    // The picture is always legible and the sound lifts it, rather than the sound being the only
                    // thing that lights it: a rack sitting idle would otherwise show a dropped photograph as a
                    // black rectangle, and it would read as broken rather than as quiet.
                    light = .5f + 1.f * shaped * (.35f + .65f * window);
                }
                // Scaled in RGB rather than through withMultipliedBrightness, which converts to HSB and back: this
                // runs on every pixel of every visible Pigment card, every frame.
                const auto scale = juce::jlimit(.05f, 1.9f, light);
                const auto channel = [scale](juce::uint8 value)
                {
                    return static_cast<juce::uint8>(juce::jlimit(0, 255, juce::roundToInt(value * scale)));
                };
                pixels.setPixelColour(x, y, juce::Colour::fromRGB(channel(held.thumb[at]),
                                                                  channel(held.thumb[at + 1]),
                                                                  channel(held.thumb[at + 2])));
            }
        }
    }

    // Which of the twelve bands each thumbnail pixel belongs to, and how grey it is. Worked out once per picture:
    // the same reading of hue the analysis used, so the screen and the sound agree.
    void mapBins(const PigmentDna& held)
    {
        const auto count = static_cast<size_t>(held.thumbWide) * held.thumbHigh;
        bins.assign(count, 0);
        greys.assign(count, 0.f);
        for (size_t i = 0; i < count; ++i)
        {
            const auto at = i * 3;
            const auto colour = juce::Colour::fromRGB(held.thumb[at], held.thumb[at + 1], held.thumb[at + 2]);
            bins[i] = static_cast<juce::uint8>(juce::jlimit(0, pigmentBands - 1,
                          static_cast<int>(colour.getHue() * pigmentBands)));
            greys[i] = juce::jlimit(0.f, 1.f, 1.f - colour.getSaturation() * 1.6f);
        }
        binsFrom = held.thumb;
    }

    std::vector<juce::uint8> bins;
    std::vector<float> greys;
    std::array<juce::uint8, PigmentDna::thumbBox * PigmentDna::thumbBox * 3> binsFrom {};
    juce::Image photo;

    bool take(const juce::File& file)
    {
        const auto image = juce::ImageFileFormat::loadFrom(file);
        if (! image.isValid())
            return false;
        if (onDna)
            onDna(PigmentDna::analyse(image));
        repaint();
        return true;
    }

    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const std::atomic<float>* active;
    const std::atomic<float>* focusValue;
    const std::atomic<float>* depthValue;
    std::unique_ptr<juce::FileChooser> chooser;
    bool wasOn = true, hovering = false;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// The Convolution card's screen: the outline of the impulse the card plays, its first moment on the left and its
// tail running out to the right, so Size and Decay can be seen. The IR's name and length sit along the top.
class ImpulseScreen final : public juce::Component
{
public:
    ImpulseScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active")), impulse(state.getParameter(prefix + "ir"))
    {
        setComponentID(prefix + "screen");
        setTitle("Impulse of the Convolution card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<ImpulsePicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        g.setColour(juce::Colours::white.withAlpha(.1f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff120a07));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(.55f), 0, area.getY(),
                                               juce::Colours::transparentBlack, 0, area.getY() + 10, false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.7f));
        g.drawRoundedRectangle(area, 5, 1);

        const auto graph = area.reduced(9, 0).withTrimmedTop(17).withTrimmedBottom(7);
        const auto alpha = on ? 1.f : .35f;
        for (int i = 1; i < 4; ++i)
        {
            g.setColour(copper.withAlpha(.1f * alpha));
            g.drawVerticalLine(juce::roundToInt(graph.getX() + graph.getWidth() * static_cast<float>(i) / 4.f), graph.getY(),
                               graph.getBottom());
        }

        const auto picture = source ? source() : ImpulsePicture {};
        const auto count = picture.envelope.size();
        juce::Path outline;
        outline.startNewSubPath(graph.getX(), graph.getBottom());
        for (size_t i = 0; i < count; ++i)
        {
            const auto x = graph.getX() + graph.getWidth() * static_cast<float>(i) / static_cast<float>(count - 1);
            outline.lineTo(x, graph.getBottom() - graph.getHeight() * picture.envelope[i]);
        }
        outline.lineTo(graph.getRight(), graph.getBottom());
        outline.closeSubPath();
        g.setGradientFill(juce::ColourGradient(glow.withAlpha(.75f * alpha), 0, graph.getY(),
                                               copper.withAlpha(.25f * alpha), 0, graph.getBottom(), false));
        g.fillPath(outline);
        g.setColour(glow.withAlpha(.9f * alpha));
        g.strokePath(outline, juce::PathStrokeType(1.2f));

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(glow.withAlpha(.85f * alpha));
        g.drawText(impulse->getCurrentValueAsText().toUpperCase(), status, juce::Justification::centredLeft);
        g.setColour(copper.brighter(.3f).withAlpha(.85f * alpha));
        g.drawText(juce::String(picture.seconds, 1) + " S", status, juce::Justification::centredRight);
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        // The picture only changes when the impulse is rebuilt; a slow refresh is enough.
        if (++frame % 6 == 0)
            repaint();
    }

    const juce::Colour copper { 0xffc8743c }, glow { 0xffffc48a };
    const std::atomic<float>* active;
    juce::RangedAudioParameter* impulse;
    int frame = 0;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// The screen frame shared by the tuned cards: a dark glass well with a status line along the top.
static juce::Rectangle<float> tunedScreenWell(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour well)
{
    g.setColour(juce::Colours::white.withAlpha(.1f));
    g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
    g.setColour(well);
    g.fillRoundedRectangle(area, 5);
    g.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(.55f), 0, area.getY(),
                                           juce::Colours::transparentBlack, 0, area.getY() + 10, false));
    g.fillRoundedRectangle(area, 5);
    g.setColour(juce::Colours::black.withAlpha(.7f));
    g.drawRoundedRectangle(area, 5, 1);
    return area.reduced(9, 0).withTrimmedTop(17).withTrimmedBottom(7);
}

static juce::String choiceText(juce::RangedAudioParameter* parameter)
{
    return parameter != nullptr ? parameter->getCurrentValueAsText() : juce::String();
}

// The Resonator card's screen: one string per note of the chord, lowest on the left, glowing and bowing as it rings.
// The chord and body sit along the top.
class ResonatorScreen final : public juce::Component
{
public:
    ResonatorScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active")), chord(state.getParameter(prefix + "chord")),
          key(state.getParameter(prefix + "key")), body(state.getParameter(prefix + "body"))
    {
        setComponentID(prefix + "screen");
        setTitle("Strings of the Resonator card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<ResonatorPicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        const auto graph = tunedScreenWell(g, area, juce::Colour(0xff120d08));
        const auto alpha = on ? 1.f : .35f;
        const auto picture = on && source ? source() : ResonatorPicture {};
        const auto chordIndex = juce::roundToInt(chord->convertFrom0to1(chord->getValue()));
        const auto count = juce::jlimit(1, static_cast<int>(picture.levels.size()),
                                        static_cast<int>(Harmony::intervals(chordIndex).size()));
        const auto slot = graph.getWidth() / static_cast<float>(count);
        for (int n = 0; n < count; ++n)
        {
            const auto level = picture.levels[static_cast<size_t>(n)];
            const auto x = graph.getX() + slot * (static_cast<float>(n) + .5f);
            juce::Path string;
            string.startNewSubPath(x, graph.getY());
            string.quadraticTo(x + slot * .35f * level * (n % 2 == 0 ? 1.f : -1.f), graph.getCentreY(), x, graph.getBottom());
            g.setColour(brass.withAlpha((.25f + .75f * level) * alpha));
            g.strokePath(string, juce::PathStrokeType(1.f + 1.6f * level));
            if (level > .05f)
            {
                g.setColour(glow.withAlpha(.25f * level * alpha));
                g.strokePath(string, juce::PathStrokeType(5.f * level));
            }
        }

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(glow.withAlpha(.85f * alpha));
        g.drawText((choiceText(key) + " " + choiceText(chord)).toUpperCase(), status, juce::Justification::centredLeft);
        g.setColour(brass.withAlpha(.85f * alpha));
        g.drawText(choiceText(body).toUpperCase(), status, juce::Justification::centredRight);
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour brass { 0xffd9b25f }, glow { 0xfffff0c8 };
    const std::atomic<float>* active;
    juce::RangedAudioParameter* chord;
    juce::RangedAudioParameter* key;
    juce::RangedAudioParameter* body;
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// The Vocoder card's screen: the voice's bands, lowest on the left, as a row of glowing bars. The carrier and the
// chord it sings sit along the top.
class VocoderScreen final : public juce::Component
{
public:
    VocoderScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active")), carrier(state.getParameter(prefix + "carrier")),
          chord(state.getParameter(prefix + "chord")), key(state.getParameter(prefix + "key"))
    {
        setComponentID(prefix + "screen");
        setTitle("Bands of the Vocoder card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<VocoderPicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        const auto graph = tunedScreenWell(g, area, juce::Colour(0xff061217));
        const auto alpha = on ? 1.f : .35f;
        const auto picture = on && source ? source() : VocoderPicture {};
        const auto count = juce::jlimit(1, static_cast<int>(picture.levels.size()), picture.bands);
        const auto slot = graph.getWidth() / static_cast<float>(count);
        for (int b = 0; b < count; ++b)
        {
            auto level = picture.levels[static_cast<size_t>(b)];
            peaks[static_cast<size_t>(b)] = juce::jmax(level, peaks[static_cast<size_t>(b)] - .015f);
            const auto height = juce::jmax(1.5f, graph.getHeight() * level);
            const juce::Rectangle<float> bar(graph.getX() + slot * static_cast<float>(b) + 1, graph.getCentreY() - height * .5f,
                                             slot - 2, height);
            g.setGradientFill(juce::ColourGradient(amber.withAlpha(.95f * alpha), 0, bar.getCentreY(),
                                                   orange.withAlpha(.6f * alpha), 0, bar.getY(), true));
            g.fillRect(bar);
        }

        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(amber.withAlpha(.85f * alpha));
        g.drawText(choiceText(carrier).toUpperCase(), status, juce::Justification::centredLeft);
        g.setColour(orange.withAlpha(.85f * alpha));
        g.drawText((choiceText(key) + " " + choiceText(chord)).toUpperCase(), status, juce::Justification::centredRight);
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour orange { 0xffff8a3d }, amber { 0xffffc36b };
    const std::atomic<float>* active;
    juce::RangedAudioParameter* carrier;
    juce::RangedAudioParameter* chord;
    juce::RangedAudioParameter* key;
    std::array<float, VocoderPicture {}.levels.size()> peaks {};
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// The Pitch card's screen: the input's spectrum as dim bars, its formant curve as a thin line, and the formant curve
// after the card has moved it as a bright pink one. The pitch and formant settings sit along the top.
class PitchScreen final : public juce::Component
{
public:
    PitchScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : active(state.getRawParameterValue(prefix + "active")), semitones(state.getParameter(prefix + "semitones")),
          fine(state.getParameter(prefix + "fine")), formant(state.getParameter(prefix + "formant")),
          mode(state.getParameter(prefix + "formant_mode"))
    {
        setComponentID(prefix + "screen");
        setTitle("Spectrum and formants of the Pitch card");
        setInterceptsMouseClicks(false, false);
    }

    std::function<PitchPicture()> source;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        const auto graph = tunedScreenWell(g, area, juce::Colour(0xff160812));
        const auto alpha = on ? 1.f : .35f;
        const auto picture = on && source ? source() : PitchPicture {};
        const auto count = static_cast<float>(PitchPicture::barCount);
        const auto slot = graph.getWidth() / count;
        for (size_t b = 0; b < PitchPicture::barCount; ++b)
        {
            const auto height = juce::jmax(1.f, graph.getHeight() * picture.input[b]);
            g.setColour(blush.withAlpha(.22f * alpha));
            g.fillRect(juce::Rectangle<float>(graph.getX() + slot * static_cast<float>(b) + 1, graph.getBottom() - height, slot - 2, height));
        }
        const auto curve = [&](const std::array<float, PitchPicture::barCount>& values)
        {
            juce::Path line;
            for (size_t b = 0; b < PitchPicture::barCount; ++b)
            {
                const juce::Point<float> p(graph.getX() + slot * (static_cast<float>(b) + .5f), graph.getBottom() - graph.getHeight() * values[b]);
                b == 0 ? line.startNewSubPath(p) : line.lineTo(p);
            }
            return line;
        };
        g.setColour(blush.withAlpha(.55f * alpha));
        g.strokePath(curve(picture.formantIn), juce::PathStrokeType(1.f));
        g.setColour(pink.withAlpha(.95f * alpha));
        g.strokePath(curve(picture.formantOut), juce::PathStrokeType(1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        const auto plain = [](juce::RangedAudioParameter* p) { return p->convertFrom0to1(p->getValue()); };
        const auto signedText = [](float value, const char* unit)
        {
            const auto rounded = juce::roundToInt(value);
            return juce::String(rounded > 0 ? "+" : "") + juce::String(rounded) + unit;
        };
        const auto status = area.reduced(7, 3).removeFromTop(12);
        g.setFont(readoutFont(10.5f));
        g.setColour(pink.withAlpha(.9f * alpha));
        g.drawText("PITCH " + signedText(plain(semitones) + plain(fine) * .01f, " ST"), status, juce::Justification::centredLeft);
        g.setColour(blush.withAlpha(.85f * alpha));
        g.drawText("FORMANT " + signedText(plain(formant), " ST") + (mode->getValue() > .5f ? "  FOLLOW" : "  KEEP"), status,
                   juce::Justification::centredRight);
        retro::crtGlass(g, area, 5);
    }

private:
    void tick()
    {
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        if (on || wasOn)
            repaint();
        wasOn = on;
    }

    const juce::Colour pink { 0xffff4fa3 }, blush { 0xffffb3d9 };
    const std::atomic<float>* active;
    juce::RangedAudioParameter* semitones;
    juce::RangedAudioParameter* fine;
    juce::RangedAudioParameter* formant;
    juce::RangedAudioParameter* mode;
    bool wasOn = true;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// The cassette in the Tape card's window. Its spools turn while audio plays, swaying with the wow, slowing with a
// Stretch further down the chain and spinning up or down like a motor; a hard-worked tape shows tracking trouble.
// It can be handled: pressing on it holds the tape still, dragging sideways winds it on or pulls it back, and
// letting go hands it back to the motor.
class TapeReels final : public juce::Component
{
public:
    TapeReels()
    {
        setComponentID("tape_reels");
        setTitle("Tape reels: press to hold the tape, drag sideways to scrub");
        setMouseCursor(juce::MouseCursor::DraggingHandCursor);
    }

    // Reports a hand on the reels: engaged, and the tape speed it asks for.
    std::function<void(bool engaged, float speed)> onScrub;

    void mouseDown(const juce::MouseEvent& event) override
    {
        handled = true;
        handSpeed = 0;
        lastX = event.position.x;
        lastMove = juce::Time::getMillisecondCounterHiRes();
        if (onScrub)
            onScrub(true, 0);
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();
        const auto seconds = juce::jmax(.004, (now - lastMove) * .001);
        // About 120 pixels a second of hand movement is normal play speed; faster drags wind faster.
        const auto measured = static_cast<float>((event.position.x - lastX) / seconds / 120.0);
        handSpeed += (juce::jlimit(-4.f, 4.f, measured) - handSpeed) * .5f;
        lastX = event.position.x;
        lastMove = now;
        if (onScrub)
            onScrub(true, handSpeed);
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        handled = false;
        handSpeed = 0;
        if (onScrub)
            onScrub(false, 0);
    }

    // `speed` is 1 at normal play, less while a Stretch slows the audio and 0 when stopped. `wowDepth` (0 to 1)
    // and `wowRate` (Hz) sway it; `strain` (0 to 1) brings on tracking noise.
    void setTransport(float speed, float wowDepth, float wowRate, float strain)
    {
        target = speed;
        wow = wowDepth;
        rate = wowRate;
        noise = strain;
    }

    void paint(juce::Graphics& g) override
    {
        const auto* card = getParentComponent();
        if (card == nullptr)
            return;
        g.addTransform(juce::AffineTransform::translation(static_cast<float>(-getX()), static_cast<float>(-getY())));
        retro::tapeWindow(g, card->getLocalBounds(), left, right);
        retro::trackingNoise(g, retro::tapeWindowBounds(card->getLocalBounds()).reduced(1.f), 6,
                             noise * juce::jmin(1.f, std::abs(speed) * 2.f), juce::Time::getMillisecondCounterHiRes() * .001, seed);
    }

private:
    void tick()
    {
        const auto now = juce::Time::getMillisecondCounterHiRes() * .001;
        const auto dt = static_cast<float>(juce::jlimit(0.0, .1, now - last));
        last = now;
        // A hand that stops moving holds the tape still.
        if (handled && now * 1000.0 - lastMove > 90.0 && handSpeed != 0)
        {
            handSpeed *= .5f;
            if (std::abs(handSpeed) < .02f)
                handSpeed = 0;
            if (onScrub)
                onScrub(true, handSpeed);
        }
        // The capstan motor takes a moment to reach speed and coasts to a stop; a hand moves the reels directly.
        const auto goal = handled ? handSpeed : target;
        const auto lag = handled ? .04f : std::abs(goal) > std::abs(speed) ? .3f : .45f;
        speed += (goal - speed) * (1.f - std::exp(-dt / lag));
        if (std::abs(speed) < .002f && std::abs(goal) < .002f)
        {
            if (speed != 0)
            {
                speed = 0;
                repaint();
            }
            return;
        }
        const auto sway = 1.f + .12f * wow * std::sin(static_cast<float>(now) * rate * juce::MathConstants<float>::twoPi);
        // About half a turn a second; the fuller supply reel turns more slowly than the take-up reel.
        const auto turn = speed * sway * dt * juce::MathConstants<float>::twoPi * .55f;
        left = std::fmod(left + turn * .8f, juce::MathConstants<float>::twoPi);
        right = std::fmod(right + turn * 1.2f, juce::MathConstants<float>::twoPi);
        repaint();
    }

    float target = 0, speed = 0, wow = 0, rate = 1, noise = 0, left = 0, right = .7f, handSpeed = 0, lastX = 0;
    double last = 0, lastMove = 0;
    bool handled = false;
    const juce::uint32 seed = static_cast<juce::uint32>(juce::Random::getSystemRandom().nextInt());
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// One of the two dots on a card's dock bar: D is the level of the sound as it arrived at the card, W the level of
// what the card put on top of it. Both start at 100, where the card is exactly what it was before the dots existed.
//
// It is a real Slider, with the parameter's own id as its component id, because that is how the modulation cables
// find what they can be dropped on. Nothing in the cable code knows these exist; they are simply two more knobs,
// drawn as a ring instead of a knob because they live on the dock bar and there is no room for a knob there.
class LevelDot final : public juce::Slider
{
public:
    LevelDot(juce::AudioProcessorValueTreeState& state, const juce::String& id, bool isWet, juce::Colour tint)
        : wet(isWet), colour(tint)
    {
        setComponentID(id);
        getProperties().set("cassette_dot", true);
        setSliderStyle(juce::Slider::RotaryVerticalDrag);
        setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
        setMouseDragSensitivity(90);
        setDoubleClickReturnValue(true, 100.0);
        setWantsKeyboardFocus(false);
        if (auto* parameter = state.getParameter(id))
        {
            setTitle(parameter->getName(100));
            link = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state, id, *this);
        }
        setTooltip(juce::String(isWet ? "Wet" : "Dry") + " level of this card. Drop a modulator on it.");
    }

    // The Dry dot is a level on the dry this card's own Mix leaves standing, which is what keeps both dots at
    // full identical to the card before the dots existed. With Mix and Wet both at full the card leaves no dry
    // at all, so the dot has nothing to scale and turning it does nothing -- which reads as a dead knob unless
    // the knob says so. It goes dim and its tooltip explains where the dry went.
    void follow(float cardMix, float wetLevel)
    {
        const auto spare = 1.f - cardMix * wetLevel;
        const auto idle = !wet && spare < .001f;
        if (std::exchange(sleeping, idle) == idle)
            return;
        setAlpha(idle ? .4f : 1.f);
        setTooltip(idle ? "Dry level: nothing to pass. This card's Mix is at full, so it leaves no dry signal. "
                          "Lower the card's Mix, or this card's Wet level, to hear it."
                        : juce::String(wet ? "Wet" : "Dry") + " level of this card. Drop a modulator on it.");
        repaint();
    }

    // Only the ring takes the mouse. The socket beside it belongs to the cable layer: a drag there is a plug
    // being pulled out, not the level being turned.
    bool hitTest(int x, int y) override
    {
        return ring().expanded(1.f).contains(juce::Point<float>(static_cast<float>(x), static_cast<float>(y)));
    }

    juce::Rectangle<float> ring() const { return knobArea(*this, getLocalBounds()); }

    bool asleep() const { return sleeping; }

    void paint(juce::Graphics& g) override
    {
        const auto area = ring().reduced(1.f);
        // The same chrome ring and dark hole every other patchable knob carries, so the eye reads the dot as
        // somewhere a cable goes rather than as a reading.
        paintInputSocket(g, inputSocket(*this, ring()));
        const auto level = static_cast<float>(juce::jlimit(0.0, 1.0, (getValue() - getMinimum())
                                                                       / juce::jmax(1.0, getMaximum() - getMinimum())));
        const auto centre = area.getCentre();
        const auto radius = juce::jmin(area.getWidth(), area.getHeight()) * .5f;
        g.setColour(juce::Colours::black.withAlpha(.55f));
        g.fillEllipse(juce::Rectangle<float>(radius * 2, radius * 2).withCentre(centre));

        // The ring fills clockwise from the bottom left, so a glance says how much of this side is getting through.
        constexpr auto start = juce::MathConstants<float>::pi * 1.25f;
        constexpr auto sweep = juce::MathConstants<float>::pi * 1.5f;
        juce::Path track, fill;
        track.addCentredArc(centre.x, centre.y, radius - 1.6f, radius - 1.6f, 0, start, start + sweep, true);
        g.setColour(juce::Colours::white.withAlpha(.16f));
        g.strokePath(track, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (level > .001f)
        {
            fill.addCentredArc(centre.x, centre.y, radius - 1.6f, radius - 1.6f, 0, start, start + sweep * level, true);
            g.setColour(colour.withAlpha(isMouseOverOrDragging() ? 1.f : .85f));
            g.strokePath(fill, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.setFont(readoutFont(8.f));
        g.setColour(juce::Colours::white.withAlpha(level > .02f ? .85f : .4f));
        g.drawText(wet ? "W" : "D", ring(), juce::Justification::centred);
    }

    void mouseEnter(const juce::MouseEvent& event) override { juce::Slider::mouseEnter(event); repaint(); }
    void mouseExit(const juce::MouseEvent& event) override { juce::Slider::mouseExit(event); repaint(); }

private:
    bool wet;
    juce::Colour colour;
    bool sleeping = false;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> link;
};

// The patch key on a card's dock bar: two small lamps, one for where the card sends what it adds and one for where
// it reads its input from, lit in the bus's colour and dark when that side is not patched. Clicking it opens the
// patch bay. It is a plain component rather than a styled button because the two lamps carry the state, not a face.
class PatchKey final : public juce::Component
{
public:
    PatchKey(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : tap(state.getRawParameterValue(prefix + "tap")), feed(state.getRawParameterValue(prefix + "feed"))
    {
        setComponentID(prefix + "patch_key");
        setTitle("Patch this card");
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }

    std::function<void()> onClick;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat();
        const auto half = area.getWidth() * .5f;
        // Left lamp: where the card's own contribution goes. Right lamp: where it takes its input from.
        const int sides[2] { rack::tappedBus(raw(tap)), rack::fedBus(raw(feed)) };
        for (int i = 0; i < 2; ++i)
        {
            const auto lamp = juce::Rectangle<float>(area.getX() + half * static_cast<float>(i), area.getY(), half, area.getHeight())
                                  .reduced(1.2f);
            const auto bus = sides[i];
            g.setColour(juce::Colours::black.withAlpha(.55f));
            g.fillRoundedRectangle(lamp, 2.f);
            if (bus <= 0)
            {
                g.setColour(juce::Colours::white.withAlpha(hovered ? .22f : .12f));
                g.drawRoundedRectangle(lamp.reduced(.5f), 2.f, 1.f);
                continue;
            }
            const auto colour = patchBusColour(bus - 1);
            g.setColour(colour.withAlpha(hovered ? 1.f : .86f));
            g.fillRoundedRectangle(lamp, 2.f);
            g.setColour(juce::Colours::black.withAlpha(.8f));
            g.setFont(readoutFont(8.5f));
            g.drawText(bus == 1 ? "A" : "B", lamp.toNearestInt(), juce::Justification::centred);
        }
    }

    void refresh()
    {
        const int now[2] { rack::tappedBus(raw(tap)), rack::fedBus(raw(feed)) };
        if (now[0] != shown[0] || now[1] != shown[1])
        {
            shown[0] = now[0];
            shown[1] = now[1];
            repaint();
        }
    }

    void mouseEnter(const juce::MouseEvent&) override { hovered = true; repaint(); }
    void mouseExit(const juce::MouseEvent&) override { hovered = false; repaint(); }
    void mouseUp(const juce::MouseEvent& event) override
    {
        if (onClick && getLocalBounds().toFloat().contains(event.position))
            onClick();
    }

private:
    // The selector's index as stored, unfolded. Which rail that means is rack::tappedBus's business, not this
    // one's: clamping here is what turned "A only" into B on the lamp.
    static int raw(const std::atomic<float>* value)
    {
        return value == nullptr ? 0 : juce::roundToInt(value->load(std::memory_order_relaxed));
    }

    const std::atomic<float>* tap;
    const std::atomic<float>* feed;
    std::array<int, 2> shown { -1, -1 };
    bool hovered = false;
};

// Card faces that are drawn from their own knobs.
//
// None of these needs a word from the audio thread: everything they draw is a function of their own knobs, so they
// read the parameters straight and repaint only when one of them moves. That makes them exact rather than
// smoothed, costs the audio thread nothing, and means a card shows what it is set to even in silence -- which
// is what you want while you are still deciding what to set it to.
class KnobDrivenScreen : public juce::Component, private juce::Timer
{
public:
    KnobDrivenScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix,
                      std::initializer_list<const char*> watched)
        : on(state.getRawParameterValue(prefix + "active"))
    {
        for (const auto* id : watched)
            knobs.push_back(state.getRawParameterValue(prefix + id));
        held.assign(knobs.size(), 1.0e9f);
        setComponentID(prefix + "screen");
        setInterceptsMouseClicks(false, false);
        startTimerHz(30);
    }

protected:
    float knob(size_t i) const { return knobs[i]->load(std::memory_order_relaxed); }
    bool powered() const { return on->load(std::memory_order_relaxed) >= .5f; }

    // The sunken instrument face these are drawn on. Returns the room left inside it.
    juce::Rectangle<float> bezel(juce::Graphics& g, juce::Colour glow) const
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        g.setColour(juce::Colours::white.withAlpha(.14f));
        g.drawRoundedRectangle(area.translated(0, 1), 5, 1);
        g.setColour(juce::Colour(0xff090c16));
        g.fillRoundedRectangle(area, 5);
        g.setGradientFill(juce::ColourGradient(glow.withAlpha(.12f), area.getCentreX(), area.getBottom(),
                                               juce::Colours::transparentBlack, area.getCentreX(), area.getY(),
                                               false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::black.withAlpha(.6f));
        g.drawRoundedRectangle(area, 5, 1);
        return area.reduced(7, 5);
    }

private:
    void timerCallback() override
    {
        auto moved = powered() != wasOn;
        wasOn = powered();
        for (size_t i = 0; i < knobs.size(); ++i)
            if (held[i] != knob(i))
            {
                held[i] = knob(i);
                moved = true;
            }
        if (moved || livePictureMoved())
            repaint();
    }

protected:
    // A screen with a live feed from the audio thread says so here, and is repainted at the same 30 Hz as the
    // knobs rather than keeping a timer of its own.
    virtual bool livePictureMoved() { return false; }

private:
    const std::atomic<float>* on;
    std::vector<const std::atomic<float>*> knobs;
    std::vector<float> held;
    bool wasOn = false;
};

// AZIMUTH: the field seen from above, listener at the bottom, the sound as a cone opening away from them.
//
// The cone is the card. Its bearing is Rotation, its opening is Width, one of its two sides is shortened by
// Asymmetry, and the dimmer cone behind it is how much wider Shuffle is making the low end. Reading it tells
// you the thing the numbers do not: that Rotation TURNS the cone while Asymmetry only slides what is inside it.
class AzimuthScreen final : public KnobDrivenScreen
{
public:
    AzimuthScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : KnobDrivenScreen(state, prefix, { "rotation", "width", "asymmetry", "shuffle" })
    {
        setTitle("Stereo field of the Azimuth card");
    }

    void paint(juce::Graphics& g) override
    {
        const juce::Colour brass(0xffd9a94e), lit(0xff7fe6c4);
        auto room = bezel(g, brass);
        const auto alpha = powered() ? 1.f : .35f;
        // A half disc wants a box twice as wide as it is tall, so in the panel's tall column it leaves a band
        // of slack above it. S1 spends that space on a second reading of the same thing, and so does this: a
        // scale from hard left to hard right with the image laid across it. The cone says which way the sound
        // is pointing; the bar says how much of the field between your speakers it is actually occupying.
        const auto bar = room.getHeight() > room.getWidth() * .55f
                       ? room.removeFromTop(26.f).reduced(2.f, 6.f)
                       : juce::Rectangle<float>();

        // A half disc wants a box twice as wide as it is tall. The card's strip is wider than that and the
        // panel's column is taller, so the disc is sized to whichever of the two runs out first and then
        // centred in the room, rather than sat on its floor with the slack all above it.
        const auto reach = juce::jmin(room.getHeight() * .92f, room.getWidth() * .46f);
        const auto apex = juce::Point<float>(room.getCentreX(), room.getCentreY() + reach * .5f);
        const auto at = [apex](float angle, float radius)
        {
            return juce::Point<float>(apex.x + std::sin(angle) * radius, apex.y - std::cos(angle) * radius);
        };
        constexpr auto quarter = juce::MathConstants<float>::halfPi;

        const auto bearing = juce::jlimit(-1.f, 1.f, knob(0) * .01f) * quarter;
        const auto spread = juce::jlimit(-1.f, 2.f, knob(1) * .01f);
        const auto lean = juce::jlimit(-1.f, 1.f, knob(2) * .01f);
        const auto lift = juce::jlimit(0.f, 1.f, knob(3) * .01f);
        // Asymmetry trims one side and never boosts the other, exactly as the card does it.
        const auto nearLeft = juce::jmin(1.f, 1.f - lean), nearRight = juce::jmin(1.f, 1.f + lean);

        // A cone of a given opening, with its two edges reaching as far as Asymmetry lets them.
        const auto cone = [&](float half, float radius)
        {
            juce::Path wedge;
            wedge.startNewSubPath(apex);
            constexpr int steps = 28;
            for (int i = 0; i <= steps; ++i)
            {
                const auto t = static_cast<float>(i) / steps;
                const auto angle = juce::jlimit(-quarter, quarter, bearing - half + 2 * half * t);
                wedge.lineTo(at(angle, radius * (nearLeft + (nearRight - nearLeft) * t)));
            }
            wedge.closeSubPath();
            return wedge;
        };

        // The widest Width draws about seventy degrees of the ninety, deliberately. Shuffle widens the cone on
        // top of whatever Width has already set, and a cone pinned to the edge of the field has nowhere left to
        // be widened to -- at Width 150 % and Shuffle 70 % the two were the same shape and the card showed
        // nothing at all for Shuffle. The opening is a reading of a setting, not a measured angle, so the
        // headroom costs nothing and keeps both controls legible together at every width.
        const auto half = juce::jmin(quarter, std::abs(spread) * .39f * quarter);
        // Shuffle's cone sits behind: the same sound, as wide as its low end is being pushed.
        // Shuffle's cone sits behind the sound's own: the low end reaching further out than the rest of it.
        // Outlined rather than filled, or at a wide setting the two cones are one shape and say nothing.
        if (lift > .005f && half > .004f)
        {
            const auto wider = juce::jmin(quarter, half * (1.f + .9953f * lift));
            const auto ghost = cone(wider, reach * .97f);
            g.setColour(brass.withAlpha(.14f * alpha));
            g.fillPath(ghost);
            g.setColour(brass.withAlpha(.65f * alpha));
            const float dashes[] { 3.f, 3.f };
            juce::Path outline;
            juce::PathStrokeType(1.f).createDashedStroke(outline, ghost, dashes, 2);
            g.fillPath(outline);
        }
        if (half > .004f)
        {
            const auto body = cone(half, reach * .97f);
            juce::ColourGradient depth(lit.withAlpha(.80f * alpha), apex.x, apex.y,
                                       lit.withAlpha(.08f * alpha), apex.x, apex.y - reach, false);
            g.setGradientFill(depth);
            g.fillPath(body);
            g.setColour(lit.withAlpha(.55f * alpha));
            g.strokePath(body, juce::PathStrokeType(1.f));
        }
        else
        {
            // Width at nothing is not an empty picture: it is a single line, which is what mono looks like here.
            g.setColour(lit.withAlpha(.7f * alpha));
            g.drawLine({ apex, at(bearing, reach * .97f) }, 1.6f);
        }
        // Below zero the sides are swapped, and the card should say so rather than looking like any other width.
        if (spread < 0)
        {
            g.setColour(juce::Colour(0xffff8f6b).withAlpha(.8f * alpha));
            for (const auto side : { -1.f, 1.f })
                g.drawLine({ at(bearing + side * half * .55f, reach * .40f),
                             at(bearing - side * half * .55f, reach * .72f) }, 1.f);
        }

        // The field last, over the cones: a frame hidden behind the thing it frames gives nothing to read
        // the thing against.
        juce::Path field;
        field.addCentredArc(apex.x, apex.y, reach, reach, 0, -quarter, quarter, true);
        g.setColour(brass.withAlpha(.5f * alpha));
        g.strokePath(field, juce::PathStrokeType(1.f));
        g.drawLine(apex.x - reach, apex.y, apex.x + reach, apex.y, 1.f);
        for (const auto mark : { -1.f, -.5f, 0.f, .5f, 1.f })
        {
            const auto angle = mark * quarter;
            const auto major = mark == 0.f || std::abs(mark) == 1.f;
            g.setColour(brass.withAlpha((major ? .75f : .45f) * alpha));
            g.drawLine({ at(angle, reach * (major ? .82f : .89f)), at(angle, reach) }, major ? 1.3f : .9f);
        }

        // Where the middle of the image actually ends up, which is the bearing itself.
        g.setColour(juce::Colours::white.withAlpha(.9f * alpha));
        g.drawLine({ apex, at(bearing, reach * .97f) }, 1.f);
        const auto head = at(bearing, reach * .97f);
        g.fillEllipse(head.x - 2.2f, head.y - 2.2f, 4.4f, 4.4f);

        if (bar.isEmpty())
            return;
        // Hard left to hard right, with the ends of the image where they actually fall. The same two numbers
        // the cone is drawn from, read along the line the speakers are on instead of around the arc.
        const auto track = bar.withSizeKeepingCentre(bar.getWidth(), 7.f);
        g.setColour(juce::Colours::black.withAlpha(.45f * alpha));
        g.fillRoundedRectangle(track, 3.5f);
        const auto onBar = [&bar](float angle)
        {
            return bar.getCentreX() + juce::jlimit(-1.f, 1.f, angle / quarter) * bar.getWidth() * .5f;
        };
        const auto segment = [&](float spanL, float spanR, float height)
        {
            const auto left = onBar(bearing - spanL), right = onBar(bearing + spanR);
            return juce::Rectangle<float>(juce::jmin(left, right), track.getCentreY() - height * .5f,
                                          juce::jmax(2.f, std::abs(right - left)), height);
        };
        if (lift > .005f && half > .004f)
        {
            const auto wider = juce::jmin(quarter, half * (1.f + .9953f * lift));
            g.setColour(brass.withAlpha(.45f * alpha));
            g.drawRoundedRectangle(segment(wider * nearLeft, wider * nearRight, 7.f), 3.5f, 1.f);
        }
        g.setColour(lit.withAlpha(.75f * alpha));
        g.fillRoundedRectangle(segment(half * nearLeft, half * nearRight, 5.f), 2.5f);
        g.setColour(juce::Colours::white.withAlpha(.9f * alpha));
        g.fillRect(onBar(bearing) - .7f, track.getY() - 2.f, 1.4f, track.getHeight() + 4.f);
        g.setColour(brass.withAlpha(.5f * alpha));
        for (const auto mark : { -1.f, 0.f, 1.f })
            g.fillRect(onBar(mark * quarter) - .5f, track.getBottom() + 2.f, 1.f, 3.f);
    }
};

// SWAY: the image seen from the front, position across and frequency up.
//
// The shape is the sound. How far it reaches either side of its centre line is Width, where that line sits is
// Pan, and the taper at the bottom is Anchor holding the low end in the middle while the rest spreads. That
// taper is the whole reason the card has an Anchor at all, and a number on a knob never shows it.
class SwayScreen final : public KnobDrivenScreen
{
public:
    SwayScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : KnobDrivenScreen(state, prefix, { "pan", "width", "anchor" })
    {
        setTitle("Stereo image of the Sway card");
    }

    void paint(juce::Graphics& g) override
    {
        const juce::Colour edge(0xff5f7bd8), core(0xffd6dcff);
        const auto room = bezel(g, edge);
        const auto alpha = powered() ? 1.f : .35f;

        const auto place = juce::jlimit(-1.f, 1.f, knob(0) * .01f);
        const auto spread = juce::jlimit(0.f, 2.f, knob(1) * .02f);   // 50 % is unity, so 0..100 maps to 0..2
        const auto anchorHz = juce::jlimit(20.f, 500.f, knob(2));

        const auto centre = room.getCentreX() + place * room.getWidth() * .30f;
        const auto nominal = room.getWidth() * .145f;
        // Frequency runs up the face, twenty hertz to twenty thousand, which is where the taper has to be read.
        const auto hertzAt = [&room](float y)
        {
            const auto t = (room.getBottom() - y) / room.getHeight();
            return 20.f * std::pow(1000.f, t);
        };
        // What survives of the sides at a frequency, by the card's own law: the anchor's pole splits the side
        // signal, the part above the corner is spread and the part below it is held at unity.
        const auto halfWidthAt = [&](float y)
        {
            const auto f = hertzAt(y);
            const auto scale = std::sqrt(f * f + anchorHz * anchorHz);
            const auto above = f / scale, below = anchorHz / scale;
            return nominal * (above * spread + below * juce::jmin(spread, 1.f));
        };

        // Decade lines, so the taper can be read against a frequency rather than just looking like a shape.
        for (const auto decade : { 100.f, 1000.f, 10000.f })
        {
            const auto y = room.getBottom()
                         - room.getHeight() * std::log(decade / 20.f) / std::log(1000.f);
            g.setColour(edge.withAlpha(.16f * alpha));
            g.drawLine(room.getX(), y, room.getRight(), y, .8f);
        }

        constexpr int steps = 40;
        // The sound, twice: the whole of it faintly, and a brighter core inside it, so the picture reads as an
        // image with a density rather than a slab with an edge.
        const auto shapeOf = [&](float scale)
        {
            juce::Path path;
            for (int i = 0; i <= steps; ++i)
            {
                const auto y = room.getBottom() - room.getHeight() * static_cast<float>(i) / steps;
                const auto x = centre - juce::jmax(.6f, halfWidthAt(y) * scale);
                if (i == 0) path.startNewSubPath(x, y); else path.lineTo(x, y);
            }
            for (int i = steps; i >= 0; --i)
            {
                const auto y = room.getBottom() - room.getHeight() * static_cast<float>(i) / steps;
                path.lineTo(centre + juce::jmax(.6f, halfWidthAt(y) * scale), y);
            }
            path.closeSubPath();
            return path;
        };
        juce::Path body = shapeOf(1.f);
        juce::ColourGradient lit(core.withAlpha(.34f * alpha), centre, room.getY(),
                                 edge.withAlpha(.16f * alpha), centre, room.getBottom(), false);
        g.setGradientFill(lit);
        g.fillPath(body);
        juce::ColourGradient dense(core.withAlpha(.62f * alpha), centre, room.getY(),
                                   edge.withAlpha(.34f * alpha), centre, room.getBottom(), false);
        g.setGradientFill(dense);
        g.fillPath(shapeOf(.45f));
        g.setColour(core.withAlpha(.6f * alpha));
        g.strokePath(body, juce::PathStrokeType(1.f));

        // The centre line the sound is hung on, and the corner the anchor works below.
        g.setColour(core.withAlpha(.75f * alpha));
        g.drawLine(centre, room.getY(), centre, room.getBottom(), 1.f);
        const auto corner = room.getBottom()
                          - room.getHeight() * std::log(anchorHz / 20.f) / std::log(1000.f);
        g.setColour(juce::Colour(0xffe8c26a).withAlpha(.6f * alpha));
        for (float x = room.getX(); x < room.getRight(); x += 6.f)
            g.fillRect(x, corner - .5f, 3.f, 1.f);

        // Left, centre and right along the bottom, so the picture has somewhere to be read against.
        g.setColour(edge.withAlpha(.45f * alpha));
        for (const auto mark : { -1.f, -.5f, 0.f, .5f, 1.f })
        {
            const auto x = room.getCentreX() + mark * room.getWidth() * .46f;
            const auto major = mark == 0.f || std::abs(mark) == 1.f;
            g.fillRect(x - .6f, room.getBottom() - (major ? 5.f : 3.f), 1.2f, major ? 5.f : 3.f);
        }
    }
};

// WHIPLASH: the bar, the head thrown back into it, and the run it has to make to catch the downbeat.
//
// Read left to right. The bar is the program, the right-hand edge is live audio, the head sits back by Reach,
// and the shape rising between them is the rate it will be travelling at as it crosses -- so Shape is a curve
// you can see rather than a word in a list. Mode draws what happens at the end: Catch stops, Loop starts the
// same run again, Chase starts a shorter one each time.
class WhiplashScreen final : public KnobDrivenScreen
{
public:
    WhiplashScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
        : KnobDrivenScreen(state, prefix, { "rate", "reach", "shape", "mode" })
    {
        setTitle("The bar Whiplash runs through: drag the S and L bars to mark the run out");
    }

    // The two bars are parameters, so the screen can move them. Until they are attached it takes no clicks, the
    // way the stretcher's map does with no program on it.
    void attach(juce::RangedAudioParameter* start, juce::RangedAudioParameter* land)
    {
        bars = { start, land };
        setInterceptsMouseClicks(start != nullptr && land != nullptr, false);
    }

    void setSource(std::function<WhiplashPreview()> feed) { source = std::move(feed); }

    void mouseMove(const juce::MouseEvent& event) override { setHovered(barAt(event.position)); }
    void mouseExit(const juce::MouseEvent&) override { setHovered(-1); }

    void mouseDown(const juce::MouseEvent& event) override
    {
        dragging = barAt(event.position);
        if (dragging < 0)
            return;
        bars[static_cast<size_t>(dragging)]->beginChangeGesture();
        moveBar(event);
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (dragging >= 0)
            moveBar(event);
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (dragging >= 0)
            bars[static_cast<size_t>(dragging)]->endChangeGesture();
        dragging = -1;
        setHovered(barAt(event.position));
        repaint();
    }

    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        const auto bar = barAt(event.position);
        if (bar < 0)
            return;
        auto* parameter = bars[static_cast<size_t>(bar)];
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(parameter->getDefaultValue());
        parameter->endChangeGesture();
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        const juce::Colour ember(0xffb5591f), flare(0xffffc87a);
        const auto room = bezel(g, ember);
        const auto alpha = powered() ? 1.f : .35f;

        const auto speed = juce::jlimit(1.f, 8.f, knob(0));
        const auto reach = juce::jlimit(0.f, 1.f, knob(1) * .01f);
        const auto shape = juce::jlimit(0, 4, static_cast<int>(knob(2) + .5f));
        const auto mode = juce::jlimit(0, 2, static_cast<int>(knob(3) + .5f));

        const auto base = room.getBottom() - 9.f;
        const auto ceiling = room.getY() + 3.f;
        // The bar, and the beats in it. The downbeat on the right is what every run is aimed at.
        g.setColour(ember.withAlpha(.45f * alpha));
        g.drawLine(room.getX(), base, room.getRight(), base, 1.f);
        for (int beat = 0; beat <= 4; ++beat)
        {
            const auto x = room.getX() + room.getWidth() * static_cast<float>(beat) * .25f;
            const auto major = beat == 0 || beat == 4;
            g.setColour(ember.withAlpha((major ? .8f : .4f) * alpha));
            g.fillRect(x - .6f, base, 1.2f, major ? 6.f : 3.5f);
        }

        // The rate the program asks for across the cycle, by the card's own law.
        const auto rateAt = [&](float x)
        {
            auto exponent = 1.f;
            switch (shape)
            {
                case 1: exponent = x; break;
                case 2: exponent = 1 - x; break;
                case 3: exponent = std::sin(juce::MathConstants<float>::pi * x); break;
                case 4: exponent = (std::floor(x * 4) + 1) * .25f; break;
                default: break;
            }
            return std::pow(speed, exponent);
        };
        const auto heightFor = [&](float r)
        {
            // One through eight, drawn on a log scale, because that is how the ear takes a speed.
            return base - (base - ceiling) * juce::jlimit(0.f, 1.f, std::log2(r) / 3.f);
        };

        // One run: the ground it covers and the rate it covers it at. Chase's later runs are drawn behind.
        const auto drawRun = [&](float from, float to, float opacity)
        {
            if (to - from < 2.f)
                return;
            juce::Path run;
            run.startNewSubPath(from, base);
            constexpr int steps = 32;
            for (int i = 0; i <= steps; ++i)
            {
                const auto t = static_cast<float>(i) / steps;
                run.lineTo(from + (to - from) * t, heightFor(rateAt(t)));
            }
            run.lineTo(to, base);
            run.closeSubPath();
            juce::ColourGradient heat(flare.withAlpha(.55f * opacity * alpha), from, ceiling,
                                      ember.withAlpha(.22f * opacity * alpha), from, base, false);
            g.setGradientFill(heat);
            g.fillPath(run);
            g.setColour(flare.withAlpha(.7f * opacity * alpha));
            g.strokePath(run, juce::PathStrokeType(1.f));
        };

        const auto right = room.getRight();
        const auto span = room.getWidth() * reach;
        if (mode == 2)
        {
            // Chase: half the ground each pass, which is the picture of a card accelerating into what is next.
            auto ground = span;
            for (int pass = 0; pass < 4 && ground > 2.f; ++pass, ground *= .5f)
                drawRun(right - ground, right, 1.f - .18f * static_cast<float>(pass));
        }
        else
        {
            drawRun(right - span, right, 1.f);
            // Loop never stops: the run behind it is the one it just finished.
            if (mode == 1 && span > 2.f)
                drawRun(juce::jmax(room.getX(), right - span * 2.f), right - span, .4f);
        }

        // The head, where it was dropped, and the live edge it is running at.
        const auto head = juce::jmax(room.getX(), right - span);
        g.setColour(juce::Colours::white.withAlpha(.9f * alpha));
        g.fillRect(head - .8f, ceiling, 1.6f, base - ceiling);
        g.fillEllipse(head - 2.4f, ceiling - 2.4f, 4.8f, 4.8f);
        g.setColour(flare.withAlpha(.85f * alpha));
        g.fillRect(right - 1.4f, ceiling, 1.4f, base - ceiling + 6.f);

        // Where the program has actually got to, and the two bars marking the run out. Without these the screen
        // was a drawing of the settings and nothing else -- it never showed the card doing anything.
        const auto lane = juce::Rectangle<float>(room.getX(), base + 2.f, room.getWidth(), 5.f);
        g.setColour(juce::Colours::black.withAlpha(.45f * alpha));
        g.fillRoundedRectangle(lane, 2.5f);
        g.setColour(ember.withAlpha(.5f * alpha));
        g.fillRoundedRectangle(lane.withWidth(juce::jmax(2.f, lane.getWidth() * live.phase)), 2.5f);
        if (live.rushing)
        {
            // Lit while the head is actually rushing, so the bar reads as the card working and not just a clock.
            g.setColour(flare.withAlpha(.95f * alpha));
            g.fillRoundedRectangle(lane.withWidth(juce::jmax(2.f, lane.getWidth() * live.phase)).removeFromRight(3.f), 1.5f);
        }
        drawBar(g, room, base, startBar, alpha);
        drawBar(g, room, base, landBar, alpha);
    }

protected:
    bool livePictureMoved() override
    {
        if (source == nullptr)
            return false;
        auto now = source();
        // A bar being dragged is the editor's to show, not the processor's, or it snaps back under the pointer.
        if (dragging >= 0)
            now.start = live.start, now.land = live.land;
        if (now == live)
            return false;
        live = now;
        return true;
    }

private:
    static constexpr int startBar = 0, landBar = 1;

    float position(int bar) const { return bar == startBar ? live.start : live.land; }

    int barAt(juce::Point<float> point) const
    {
        if (bars[0] == nullptr || bars[1] == nullptr)
            return -1;
        const auto room = getLocalBounds().toFloat().reduced(.5f).reduced(7, 5);
        if (point.y < room.getY() - 4 || point.y > room.getBottom() + 4)
            return -1;
        auto best = -1;
        auto nearest = 7.f;
        // LAND first, so where the two meet it is the end of the run that comes away under the pointer.
        for (const auto bar : { landBar, startBar })
            if (const auto distance = std::abs(point.x - (room.getX() + room.getWidth() * position(bar)));
                distance < nearest)
            {
                nearest = distance;
                best = bar;
            }
        return best;
    }

    void setHovered(int bar)
    {
        if (std::exchange(hovered, bar) != bar)
        {
            setMouseCursor(bar >= 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void moveBar(const juce::MouseEvent& event)
    {
        const auto room = getLocalBounds().toFloat().reduced(.5f).reduced(7, 5);
        auto amount = juce::jlimit(0.f, 1.f, (event.position.x - room.getX()) / juce::jmax(1.f, room.getWidth()));
        // Sixteenths unless alt is held, the same grid and the same escape as the stretcher's map.
        if (!event.mods.isAltDown())
            amount = std::round(amount * 16.f) / 16.f;
        auto* parameter = bars[static_cast<size_t>(dragging)];
        parameter->setValueNotifyingHost(parameter->convertTo0to1(amount * 100.f));
        (dragging == startBar ? live.start : live.land) = amount;
        repaint();
    }

    void drawBar(juce::Graphics& g, juce::Rectangle<float> room, float base, int bar, float alpha) const
    {
        const juce::Colour amberish(0xffe6a85a), creamish(0xfff6ddb4);
        const auto colour = (bar == startBar ? amberish : creamish).withAlpha(alpha);
        const auto lit = bar == hovered || bar == dragging;
        const auto x = room.getX() + room.getWidth() * position(bar);
        g.setColour(colour.withMultipliedAlpha(lit ? 1.f : .75f));
        g.fillRect(x - (lit ? 1.f : .6f), room.getY(), lit ? 2.f : 1.2f, base - room.getY());
        const auto tab = juce::Rectangle<float>(12.f, 10.f).withCentre({ x, room.getY() + 4.f });
        g.setColour(juce::Colours::black.withAlpha(.5f * alpha));
        g.fillRoundedRectangle(tab.translated(0, 1), 2);
        g.setColour(lit ? colour.brighter(.25f) : colour);
        g.fillRoundedRectangle(tab, 2);
        g.setColour(juce::Colour(0xff2a1206).withAlpha(alpha));
        g.setFont(font(9.f, true));
        g.drawText(bar == startBar ? "S" : "L", tab, juce::Justification::centred, false);
    }

    std::array<juce::RangedAudioParameter*, 2> bars { nullptr, nullptr };
    std::function<WhiplashPreview()> source;
    WhiplashPreview live;
    int hovered = -1, dragging = -1;
};

class CartridgeDrawer final : public juce::Component
{
public:
    CartridgeDrawer(const CartridgeImages& images, juce::AudioProcessorValueTreeState& state, int instance)
        : art(images), type(static_cast<size_t>(instance) % modules.size()),
          active(state.getRawParameterValue(effectPrefix(instance) + "active")),
          // Not every card has a Mix of its own; one that has none passes all of its wet, which is the same as
          // a Mix at full for the purpose of knowing whether the Dry dot has anything left to scale.
          cardMix(state.getRawParameterValue(effectPrefix(instance) + "mix"))
    {
        const auto prefix = effectPrefix(instance);
        // The cartridge label already names the effect, so the panel carries no title. Its power lamp and the
        // key to the full controls are mounted on the dock bar by the slot (see CartridgeSlot).
        setTitle(modules[type].name);
        styleButton(power, ButtonFace::lamp);
        power.setTitle(juce::String("Toggle ") + modules[type].name);
        power.setComponentID(prefix + "power");
        styleButton(details, ButtonFace::controls);
        details.setTitle(juce::String("All ") + modules[type].name + " controls");
        details.setComponentID(prefix + "controls");
        styleButton(randomise, ButtonFace::dice);
        randomise.setTitle(juce::String("Randomise ") + modules[type].name);
        randomise.setComponentID(prefix + "randomise");
        if (prefix.endsWith("stretch_"))
        {
            strip.setComponentID(prefix + "map_screen");
            strip.attach(state.getParameter(prefix + "start"), state.getParameter(prefix + "land"));
            addAndMakeVisible(strip);
        }
        if (prefix.endsWith("vhs_"))
        {
            vhsScreen = std::make_unique<VhsScreen>(state, prefix);
            addAndMakeVisible(*vhsScreen);
        }
        if (prefix.endsWith("grain_"))
        {
            grainScreen = std::make_unique<GrainScreen>(state, prefix);
            addAndMakeVisible(*grainScreen);
        }
        if (prefix.endsWith("spectral_"))
        {
            spectralScreen = std::make_unique<SpectralScreen>(state, prefix);
            addAndMakeVisible(*spectralScreen);
        }
        if (prefix.endsWith("compressor_"))
        {
            clutchScreen = std::make_unique<ClutchScreen>(state, prefix);
            addAndMakeVisible(*clutchScreen);
        }
        if (prefix.endsWith("pigment_"))
        {
            pigmentScreen = std::make_unique<PigmentScreen>(state, prefix);
            addAndMakeVisible(*pigmentScreen);
        }
        if (prefix.endsWith("cell_"))
        {
            cellScreen = std::make_unique<CellScreen>(state, prefix);
            addAndMakeVisible(*cellScreen);
        }
        if (prefix.endsWith("riptide_"))
        {
            riptideScreen = std::make_unique<RiptideScreen>(state, prefix);
            addAndMakeVisible(*riptideScreen);
        }
        if (prefix.endsWith("paradox_"))
        {
            paradoxScreen = std::make_unique<ParadoxScreen>(state, prefix);
            addAndMakeVisible(*paradoxScreen);
        }
        if (prefix.endsWith("moodring_"))
        {
            moodringScreen = std::make_unique<MoodringScreen>(state, prefix);
            addAndMakeVisible(*moodringScreen);
        }
        if (prefix.endsWith("timedebt_"))
        {
            timeDebtScreen = std::make_unique<TimeDebtScreen>(state, prefix);
            addAndMakeVisible(*timeDebtScreen);
        }
        if (prefix.endsWith("ricochet_"))
        {
            ricochetScreen = std::make_unique<RicochetScreen>(state, prefix);
            addAndMakeVisible(*ricochetScreen);
        }
        if (prefix.endsWith("falsememory_"))
        {
            falseMemoryScreen = std::make_unique<FalseMemoryScreen>(state, prefix);
            addAndMakeVisible(*falseMemoryScreen);
        }
        if (prefix.endsWith("molting_"))
        {
            moltingScreen = std::make_unique<MoltingScreen>(state, prefix);
            addAndMakeVisible(*moltingScreen);
        }
        if (prefix.endsWith("feral_"))
        {
            feralScreen = std::make_unique<FeralScreen>(state, prefix);
            addAndMakeVisible(*feralScreen);
        }
        if (prefix.endsWith("alloy_"))
        {
            alloyScreen = std::make_unique<AlloyScreen>(state, prefix);
            addAndMakeVisible(*alloyScreen);
        }
        if (prefix.endsWith("sway_"))
        {
            swayScreen = std::make_unique<SwayScreen>(state, prefix);
            addAndMakeVisible(*swayScreen);
        }
        if (prefix.endsWith("azimuth_"))
        {
            azimuthScreen = std::make_unique<AzimuthScreen>(state, prefix);
            addAndMakeVisible(*azimuthScreen);
        }
        if (prefix.endsWith("whiplash_"))
        {
            whiplashScreen = std::make_unique<WhiplashScreen>(state, prefix);
            whiplashScreen->attach(state.getParameter(prefix + "start"), state.getParameter(prefix + "land"));
            addAndMakeVisible(*whiplashScreen);
        }
        patchKey = std::make_unique<PatchKey>(state, prefix);
        // The card's two levels, on the dock bar beside the patch key. Built unconditionally: every card has them.
        dryDot = std::make_unique<LevelDot>(state, prefix + "dry_dot", false, CartridgeImages::panelText(type));
        wetDot = std::make_unique<LevelDot>(state, prefix + "wet_dot", true, CartridgeImages::panelText(type));
        if (prefix.endsWith("convolution_"))
        {
            impulseScreen = std::make_unique<ImpulseScreen>(state, prefix);
            addAndMakeVisible(*impulseScreen);
        }
        if (prefix.endsWith("resonator_"))
        {
            resonatorScreen = std::make_unique<ResonatorScreen>(state, prefix);
            addAndMakeVisible(*resonatorScreen);
        }
        if (prefix.endsWith("vocoder_"))
        {
            vocoderScreen = std::make_unique<VocoderScreen>(state, prefix);
            addAndMakeVisible(*vocoderScreen);
        }
        if (prefix.endsWith("pitch_"))
        {
            pitchScreen = std::make_unique<PitchScreen>(state, prefix);
            addAndMakeVisible(*pitchScreen);
        }
        if (prefix.endsWith("tape_"))
        {
            for (const auto* id : { "depth", "wow_rate", "flutter_amount", "dropout_depth" })
                tapeValues.push_back(state.getRawParameterValue(prefix + id));
            addAndMakeVisible(reels);
            reels.onScrub = [this](bool engaged, float speed)
            {
                if (onScrub)
                    onScrub(engaged, speed);
            };
        }
        if (prefix.endsWith("delay_"))
        {
            note = dynamic_cast<juce::AudioParameterChoice*>(state.getParameter(prefix + "note"));
            timing = dynamic_cast<juce::AudioParameterChoice*>(state.getParameter(prefix + "timing"));
            sync = dynamic_cast<juce::AudioParameterBool*>(state.getParameter(prefix + "sync"));
            styleButton(division, ButtonFace::selector);
            division.setTitle("Delay tempo division");
            division.setComponentID(prefix + "division");
            division.onClick = [this] { showDivisions(); };
            addAndMakeVisible(division);
        }
        else
        {
            const auto* quickParameter = prefix.endsWith("reverb_") ? "type" : prefix.endsWith("stretch_") ? "engine"
                : prefix.endsWith("vhs_") ? "speed" : prefix.endsWith("grain_") ? "scale" : prefix.endsWith("spectral_") ? "mode"
                : prefix.endsWith("convolution_") ? "ir" : prefix.endsWith("resonator_") ? "chord"
                : prefix.endsWith("vocoder_") ? "carrier" : prefix.endsWith("pitch_") ? "formant_mode"
                : prefix.endsWith("distortion_") ? "mode" : prefix.endsWith("slurry_") ? "type"
                : prefix.endsWith("chorus_") ? "stereo" : prefix.endsWith("tape_") ? "noise_type"
                : prefix.endsWith("compressor_") ? "grip" : prefix.endsWith("pigment_") ? "rate"
                : prefix.endsWith("cell_") ? "mode"
                : prefix.endsWith("riptide_") ? "catch" : prefix.endsWith("paradox_") ? "pitch"
                : prefix.endsWith("moodring_") ? "mood" : prefix.endsWith("timedebt_") ? "capture"
                : prefix.endsWith("ricochet_") ? "interval"
                : prefix.endsWith("falsememory_") ? "capture" : prefix.endsWith("molting_") ? "family" : nullptr;
            if (quickParameter != nullptr)
            {
                const auto id = prefix + quickParameter;
                auto* parameter = state.getParameter(id);
                if (auto* choice = dynamic_cast<juce::AudioParameterChoice*>(parameter))
                    mode.addItemList(choice->choices, 1);
                else if (dynamic_cast<juce::AudioParameterBool*>(parameter) != nullptr)
                {
                    mode.addItem("Mono", 1);
                    mode.addItem("Stereo", 2);
                }

                if (mode.getNumItems() > 0)
                {
                    mode.setComponentID(prefix + "quick_mode");
                    mode.getProperties().set("cassette_header_text", true);
                    mode.setTitle(parameter->getName(100));
                    mode.setJustificationType(juce::Justification::centred);
                    mode.setMouseClickGrabsKeyboardFocus(false);
                    modeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
                        state, id, mode);
                    addAndMakeVisible(mode);
                }
            }
        }

        for (const auto* id : featured[type].knobs)
        {
            if (id == nullptr)
                continue;
            if (auto* parameter = state.getParameter(prefix + id))
            {
                auto tile = std::make_unique<ParameterTile>(state, *parameter, controlName(*parameter, prefix),
                                                            type, CartridgeImages::panelText(type), true);
                tile->leaveShadowToParent();
                addAndMakeVisible(*tile);
                knobs.push_back(std::move(tile));
            }
        }
    }

    void paint(juce::Graphics& g) override
    {
        // Once every knob rests on the panel their shadows are part of the cached panel; while they rise in or
        // drop, the bare panel is cached and the shadows follow them live.
        const auto settled = std::all_of(knobs.begin(), knobs.end(), [](const auto& tile)
        {
            return tile->getAlpha() >= .999f && tile->drop() <= 0.f;
        });
        panel[settled ? 1 : 0].draw(g, getLocalBounds(), [this, settled](juce::Graphics& face)
        {
            art.drawPanel(face, getLocalBounds(), type);
            // The dock above casts a shadow onto the top of the panel.
            face.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(.55f), 0, 0,
                                                      juce::Colours::transparentBlack, 0, 16, false));
            face.fillRect(getLocalBounds().removeFromTop(16).reduced(2, 0));
            if (settled)
                paintKnobShadows(face);
        });
        if (!settled)
            paintKnobShadows(g);
    }

    void paintKnobShadows(juce::Graphics& g)
    {

        // Knob shadows, painted here so the narrow tiles don't cut them off.
        for (auto& tile : knobs)
        {
            const auto local = tile->knob();
            const auto alpha = tile->getAlpha();
            if (local.isEmpty() || alpha <= .01f)
                continue;
            const auto area = getLocalArea(tile.get(), local);
            const bool fading = alpha < .99f;
            if (fading)
                g.beginTransparencyLayer(alpha);
            droppedKnobShadow(g, area.getCentre(), area.getWidth(), tile->drop());
            if (fading)
                g.endTransparencyLayer();
        }
    }

    void refresh()
    {
        const auto engaged = active->load(std::memory_order_relaxed) >= .5f;
        power.setToggleState(engaged, juce::dontSendNotification);
        if (dryDot && wetDot)
        {
            const auto reading = [](const std::atomic<float>* value, float absent)
            { return value != nullptr ? value->load(std::memory_order_relaxed) * .01f : absent; };
            dryDot->follow(reading(cardMix, 1.f), static_cast<float>(wetDot->getValue()) * .01f);
        }
        if (note != nullptr)
            division.setButtonText(sync->get() ? divisionName(note->getIndex(), timing->getIndex()) : "Free");
        if (stretchSource)
            strip.update(stretchSource());
    }

    // Supplies the live Stretch program for the screen on a Stretch card.
    std::function<StretchPreview()> stretchSource;
    // The same for WHIPLASH, whose screen shows where its program has got to.
    void setWhiplashSource(std::function<WhiplashPreview()> feed)
    {
        if (whiplashScreen != nullptr)
            whiplashScreen->setSource(std::move(feed));
    }

    // Supplies the ringing notes for the screen on a Resonator card.
    void setResonatorSource(std::function<ResonatorPicture()> source)
    {
        if (resonatorScreen)
            resonatorScreen->source = std::move(source);
    }

    // Supplies the spectrum and formant curves for the screen on a Pitch card.
    void setPitchSource(std::function<PitchPicture()> source)
    {
        if (pitchScreen)
            pitchScreen->source = std::move(source);
    }

    // Supplies the voice's bands for the screen on a Vocoder card.
    void setVocoderSource(std::function<VocoderPicture()> source)
    {
        if (vocoderScreen)
            vocoderScreen->source = std::move(source);
    }

    // Supplies the impulse outline for the screen on a Convolution card.
    void setConvolutionSource(std::function<ImpulsePicture()> source)
    {
        if (impulseScreen)
            impulseScreen->source = std::move(source);
    }

    // Supplies the live spectrum for the screen on a Spectral card.
    void setSpectralSource(std::function<SpectrumPicture()> source)
    {
        if (spectralScreen)
            spectralScreen->source = std::move(source);
    }

    // Supplies the live capture for the screen on a Paradox card.
    void setParadoxSource(std::function<ParadoxPicture()> source)
    {
        if (paradoxScreen)
            paradoxScreen->source = std::move(source);
    }

    // Supplies the live schedule for the screen on a TIME DEBT card.
    void setTimeDebtSource(std::function<TimeDebtPicture()> source)
    {
        if (timeDebtScreen)
            timeDebtScreen->source = std::move(source);
    }

    // Supplies the live particles for the screen on a RICOCHET card.
    void setFalseMemorySource(std::function<FalseMemoryPicture()> source)
    {
        if (falseMemoryScreen)
            falseMemoryScreen->source = std::move(source);
    }

    void setMoltingSource(std::function<MoltingPicture()> source)
    {
        if (moltingScreen)
            moltingScreen->source = std::move(source);
    }

    void setFeralSource(std::function<FeralPicture()> source)
    {
        if (feralScreen)
            feralScreen->source = std::move(source);
    }

    void setAlloySource(std::function<AlloyPicture()> source)
    {
        if (alloyScreen)
            alloyScreen->source = std::move(source);
    }

    void setRicochetSource(std::function<RicochetPicture()> source)
    {
        if (ricochetScreen)
            ricochetScreen->source = std::move(source);
    }

    // Supplies the live chroma for the screen on a Moodring card.
    void setMoodringSource(std::function<MoodringPicture()> source)
    {
        if (moodringScreen)
            moodringScreen->source = std::move(source);
    }

    // Supplies the live band drift for the screen on a Riptide card.
    void setRiptideSource(std::function<RiptidePicture()> source)
    {
        if (riptideScreen)
            riptideScreen->source = std::move(source);
    }

    // Supplies the live cell memory and gain field for the screen on a SONIC CELL card.
    void setCellSource(std::function<SonicCellPicture()> source)
    {
        if (cellScreen)
            cellScreen->source = std::move(source);
    }

    // Supplies the live bands, the held picture and the way back for a dropped one, on a Pigment card.
    void setPigmentSources(std::function<PigmentPicture()> picture, std::function<PigmentDna()> held,
                           std::function<void(const PigmentDna&)> dropped)
    {
        if (! pigmentScreen)
            return;
        pigmentScreen->source = std::move(picture);
        pigmentScreen->dna = std::move(held);
        pigmentScreen->onDna = std::move(dropped);
    }

    // Supplies the live gain reduction for the screen on a Clutch card.
    void setClutchSource(std::function<ClutchPicture()> source)
    {
        if (clutchScreen)
            clutchScreen->source = std::move(source);
    }

    // Supplies the live grains for the screen on a Grain card.
    void setGrainSource(std::function<GrainPicture()> source)
    {
        if (grainScreen)
            grainScreen->source = std::move(source);
    }

    // A hand on this card's reels; the surface passes it to the processor.
    std::function<void(bool engaged, float speed)> onScrub;

    // How fast the tape runs: 1 while audio plays, less while a Stretch slows it, 0 in silence.
    void setTransport(float speed)
    {
        if (vhsScreen)
            vhsScreen->setTransport(speed);
        if (tapeValues.size() < 4)
            return;
        const auto read = [this](size_t i) { return tapeValues[i]->load(std::memory_order_relaxed); };
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        const auto depth = read(0) * .01f, flutter = read(2) * .01f, dropouts = read(3) * .01f;
        // A deep, fluttering, dropping-out tape is working hard enough to show it on the picture.
        const auto strain = juce::jlimit(0.f, .8f, (depth + flutter + dropouts) * .5f - .35f);
        reels.setTransport(on ? speed : 0.f, depth, read(1), on ? strain : 0.f);
    }

    void resized() override
    {
        const auto dividerY = juce::roundToInt(getHeight() * compactDividerPosition);
        // Cards with a quick selector keep a header strip for it, centred; the cartridge covers the first
        // few pixels of the face.
        const auto heading = getLocalBounds().withTrimmedTop(drawerOverlap).withBottom(dividerY).reduced(12, 0);
        const auto selectorBounds = heading.withSizeKeepingCentre(132, 24);
        if (note != nullptr)
            division.setBounds(selectorBounds);
        if (modeAttachment != nullptr)
            mode.setBounds(selectorBounds);

        // Each card lays out its controls its own way, with a large hero knob on most of them.
        const auto layout = retro::cardLayout(type);
        for (size_t i = 0; i < knobs.size() && i < layout.size(); ++i)
        {
            knobs[i]->setHero(layout[i].hero);
            knobs[i]->setBounds(layout[i].bounds);
        }

        // The Stretch card gives the upper half of its face to the map screen.
        strip.setBounds(retro::cardScreen(type));
        if (vhsScreen)
            vhsScreen->setBounds(retro::cardScreen(type));
        if (grainScreen)
            grainScreen->setBounds(retro::cardScreen(type));
        if (spectralScreen)
            spectralScreen->setBounds(retro::cardScreen(type));
        if (clutchScreen)
            clutchScreen->setBounds(retro::cardScreen(type));
        if (impulseScreen)
            impulseScreen->setBounds(retro::cardScreen(type));
        if (resonatorScreen)
            resonatorScreen->setBounds(retro::cardScreen(type));
        if (vocoderScreen)
            vocoderScreen->setBounds(retro::cardScreen(type));
        if (pitchScreen)
            pitchScreen->setBounds(retro::cardScreen(type));
        if (pigmentScreen)
            pigmentScreen->setBounds(retro::cardScreen(type));
        if (cellScreen)
            cellScreen->setBounds(retro::cardScreen(type));
        if (riptideScreen)
            riptideScreen->setBounds(retro::cardScreen(type));
        if (paradoxScreen)
            paradoxScreen->setBounds(retro::cardScreen(type));
        if (moodringScreen)
            moodringScreen->setBounds(retro::cardScreen(type));
        if (timeDebtScreen)
            timeDebtScreen->setBounds(retro::cardScreen(type));
        if (ricochetScreen)
            ricochetScreen->setBounds(retro::cardScreen(type));
        if (falseMemoryScreen)
            falseMemoryScreen->setBounds(retro::cardScreen(type));
        if (moltingScreen)
            moltingScreen->setBounds(retro::cardScreen(type));
        if (feralScreen)
            feralScreen->setBounds(retro::cardScreen(type));
        if (alloyScreen)
            alloyScreen->setBounds(retro::cardScreen(type));
        if (swayScreen)
            swayScreen->setBounds(retro::cardScreen(type));
        if (azimuthScreen)
            azimuthScreen->setBounds(retro::cardScreen(type));
        if (whiplashScreen)
            whiplashScreen->setBounds(retro::cardScreen(type));
        if (!tapeValues.empty())
            reels.setBounds(retro::tapeWindowBounds(getLocalBounds()).getSmallestIntegerContainer());
    }

    juce::TextButton power, details { "Controls" }, randomise { "Randomise" };
    // Mounted on the dock bar by the slot, beside the dice, not inside the drawer's own face.
    std::unique_ptr<PatchKey> patchKey;
    // The card's two levels. Public, like the patch key, because the slot mounts them on its dock bar.
    std::unique_ptr<LevelDot> dryDot, wetDot;
    const std::atomic<float>* cardMix = nullptr;

    // Power-on sequence, played once the drawer has dropped into place: the lamp stutters before it holds,
    // the controls rise in one after another and every knob sweeps to its end stop before settling.
    void prepareBoot()
    {
        for (auto& tile : knobs)
        {
            tile->setAlpha(0.f);
            tile->setSweep(0.f);
            tile->setDrop(1.f);
        }
        power.getProperties().set("cassette_dark", true);
        power.repaint();
    }

    void startBoot(double now) { bootStart = now; }

    // Advances the sequence; returns false once it has finished.
    bool tickBoot(double now)
    {
        if (bootStart < 0)
            return false;
        const auto t = static_cast<float>((now - bootStart) * .001);

        static constexpr std::array<float, 4> flicker { .05f, .09f, .14f, .2f };
        const auto edges = std::count_if(flicker.begin(), flicker.end(), [t](float edge) { return t >= edge; });
        const auto dark = edges % 2 == 1;
        if (static_cast<bool>(power.getProperties()["cassette_dark"]) != dark)
        {
            power.getProperties().set("cassette_dark", dark);
            power.repaint();
        }

        constexpr float stagger = .07f, rise = .34f, sweep = .75f;
        for (size_t i = 0; i < knobs.size(); ++i)
        {
            const auto delay = stagger * static_cast<float>(i);
            const auto appear = juce::jlimit(0.f, 1.f, (t - .12f - delay) / rise);
            knobs[i]->setAlpha(juce::jmin(1.f, appear * 3.f));
            knobs[i]->setDrop(appear > 0 ? dropHeight(appear) : 1.f);
            const auto swing = (t - .2f - delay) / sweep;
            knobs[i]->setSweep(swing >= 1.f ? -1.f : juce::jmax(0.f, swing));
        }

        repaint(); // The knob shadows painted by this panel follow the rising, fading tiles.
        if (t > .2f + stagger * static_cast<float>(knobs.size()) + sweep + .05f)
        {
            finishBoot();
            return false;
        }
        return true;
    }

    void finishBoot()
    {
        bootStart = -1;
        for (auto& tile : knobs)
        {
            tile->setAlpha(1.f);
            tile->setTransform({});
            tile->setDrop(0.f);
            tile->setSweep(-1.f);
        }
        power.getProperties().remove("cassette_dark");
        power.repaint();
        repaint();
    }

private:
    double bootStart = -1;

    juce::String divisionName(int n, int feel) const
    {
        return note->choices[n] + (feel == 0 ? juce::String{} : " " + timing->choices[feel]);
    }

    void showDivisions()
    {
        juce::PopupMenu menu;
        menu.addItem(1, "Free time", true, !sync->get());
        for (int feel = 0; feel < timing->choices.size(); ++feel)
        {
            juce::PopupMenu divisions;
            for (int n = 0; n < note->choices.size(); ++n)
                divisions.addItem(2 + feel * note->choices.size() + n, divisionName(n, feel), true,
                    sync->get() && feel == timing->getIndex() && n == note->getIndex());
            menu.addSubMenu(timing->choices[feel], divisions);
        }
        menu.setLookAndFeel(&getLookAndFeel());
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(division),
            [safe = juce::Component::SafePointer<CartridgeDrawer>(this)](int id)
            {
                if (safe == nullptr || id == 0)
                    return;
                const auto write = [](juce::RangedAudioParameter& parameter, float value)
                {
                    parameter.beginChangeGesture();
                    parameter.setValueNotifyingHost(parameter.convertTo0to1(value));
                    parameter.endChangeGesture();
                };
                if (id > 1)
                {
                    const auto count = safe->note->choices.size();
                    write(*safe->note, static_cast<float>((id - 2) % count));
                    write(*safe->timing, static_cast<float>((id - 2) / count));
                }
                write(*safe->sync, id > 1 ? 1.f : 0.f);
                safe->refresh();
            });
    }

    const CartridgeImages& art;
    const size_t type;
    const std::atomic<float>* active;
    juce::AudioParameterChoice* note = nullptr;
    juce::AudioParameterChoice* timing = nullptr;
    juce::AudioParameterBool* sync = nullptr;
    juce::TextButton division;
    juce::ComboBox mode;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modeAttachment;
    std::vector<std::unique_ptr<ParameterTile>> knobs;
    StretchMap strip { true };
    TapeReels reels;
    std::unique_ptr<VhsScreen> vhsScreen;
    std::unique_ptr<GrainScreen> grainScreen;
    std::unique_ptr<SpectralScreen> spectralScreen;
    std::unique_ptr<ClutchScreen> clutchScreen;
    std::unique_ptr<PigmentScreen> pigmentScreen;
    std::unique_ptr<CellScreen> cellScreen;
    std::unique_ptr<RiptideScreen> riptideScreen;
    std::unique_ptr<ParadoxScreen> paradoxScreen;
    std::unique_ptr<MoodringScreen> moodringScreen;
    std::unique_ptr<TimeDebtScreen> timeDebtScreen;
    std::unique_ptr<RicochetScreen> ricochetScreen;
    std::unique_ptr<FalseMemoryScreen> falseMemoryScreen;
    std::unique_ptr<MoltingScreen> moltingScreen;
    std::unique_ptr<FeralScreen> feralScreen;
    std::unique_ptr<AlloyScreen> alloyScreen;
    std::unique_ptr<SwayScreen> swayScreen;
    std::unique_ptr<AzimuthScreen> azimuthScreen;
    std::unique_ptr<WhiplashScreen> whiplashScreen;
    std::unique_ptr<ImpulseScreen> impulseScreen;
    std::unique_ptr<ResonatorScreen> resonatorScreen;
    std::unique_ptr<VocoderScreen> vocoderScreen;
    std::unique_ptr<PitchScreen> pitchScreen;
    std::vector<const std::atomic<float>*> tapeValues;
    std::array<PaintCache, 2> panel;
};


class CartridgeSlot final : public juce::Component
{
public:
    CartridgeSlot(const CartridgeImages& images, juce::AudioProcessorValueTreeState& state,
                  int instanceValue, int index, bool animate)
        : art(images), instance(instanceValue)
    {
        insert.setButtonText(instance < 0 ? "Empty cartridge slot" : modules[instance % modules.size()].name);
        insert.setComponentID("slot_" + juce::String(index));
        insert.setTitle(instance < 0 ? "Drop a cartridge here" : "Drag to change signal order");
        insert.setMouseCursor(juce::MouseCursor::PointingHandCursor);
        styleButton(eject, ButtonFace::close);
        eject.setComponentID("eject_" + juce::String(index));
        eject.setTitle("Remove slot " + juce::String(index + 1));
        insert.artwork = [this](auto& g, auto bounds, bool hovered) { drawSlot(g, bounds, hovered); };
        addAndMakeVisible(insert);
        addAndMakeVisible(eject);

        if (instance >= 0)
        {
            drawer = std::make_unique<CartridgeDrawer>(art, state, instance);
            drawerWindow.addAndMakeVisible(*drawer);
            addAndMakeVisible(drawerWindow);
            drawerWindow.toBack();
            // The cartridge's power lamp and the key to its full controls sit on the dock bar, beside eject.
            addAndMakeVisible(drawer->power);
            addAndMakeVisible(drawer->details);
            addAndMakeVisible(drawer->randomise);
            if (drawer->patchKey)
                addAndMakeVisible(*drawer->patchKey);
            if (drawer->dryDot && drawer->wetDot)
            {
                addAndMakeVisible(*drawer->dryDot);
                addAndMakeVisible(*drawer->wetDot);
            }
            drawer->refresh();
            if (animate)
            {
                // Starts tucked up inside the dock, then drops out.
                offset = static_cast<float>(drawerHeight);
                dropping = true;
                drawer->prepareBoot();
            }
        }
        else if (animate)
        {
            // A new empty dock falls into the rack from above, fading in as it comes.
            dockDrop = dockFall;
            dockFalling = true;
            placeDock();
        }
    }

    void resized() override
    {
        insert.setBounds(0, 0, getWidth(), slotHeight);
        const auto bar = DockBar::lay(getWidth());
        eject.setBounds(bar.eject);
        if (drawer)
        {
            drawer->power.setBounds(bar.power);
            drawer->details.setBounds(bar.details);
            drawer->randomise.setBounds(bar.dice);
            if (drawer->patchKey)
                drawer->patchKey->setBounds(bar.patch);
            if (drawer->dryDot && drawer->wetDot)
            {
                drawer->dryDot->setBounds(bar.dry);
                drawer->wetDot->setBounds(bar.wet);
            }
        }
        drawerWindow.setBounds(4, slotHeight - drawerOverlap, getWidth() - 8, drawerHeight);
        placeDrawer();
    }

    void refresh()
    {
        // Without a window on screen no frames arrive, so show the finished state straight away.
        if (getPeer() == nullptr && (dropping || booting || dockFalling || awaiting || landedAt > 0))
        {
            offset = dockDrop = 0;
            dropping = booting = dockFalling = awaiting = false;
            landedAt = sparkStart = 0;
            placeDrawer();
            placeDock();
            if (drawer)
                drawer->finishBoot();
        }
        if (drawer)
        {
            drawer->refresh();
            if (drawer->patchKey)
                drawer->patchKey->refresh();
        }
    }

    void highlight(bool value)
    {
        if (std::exchange(target, value) != value)
            insert.repaint();
    }

    // Takes the slot out of the rack: the drawer retracts into the dock as its lamp goes dark, then the dock
    // lifts away and fades. `done` runs afterwards, once; without a window on screen it runs straight away.
    void remove(std::function<void()> done)
    {
        if (leaving)
            return;
        if (getPeer() == nullptr)
        {
            done();
            return;
        }
        onRemoved = std::move(done);
        leaving = true;
        leaveStart = juce::Time::getMillisecondCounterHiRes();
        dropping = booting = dockFalling = false;
        landedAt = sparkStart = 0;
        setInterceptsMouseClicks(false, false);
        if (drawer)
        {
            drawer->power.getProperties().set("cassette_dark", true);
            drawer->power.repaint();
        }
    }

    // A slot torn down mid-exit (the rack was rebuilt, or the editor closed) still finishes the eject it started,
    // so its effect is never left faded out in the rack.
    ~CartridgeSlot() override
    {
        if (auto done = std::exchange(onRemoved, nullptr))
            done();
    }

    // The animation may have ended while its async completion is still waiting in the message queue.
    bool isLeaving() const { return leaving || onRemoved != nullptr; }

    // Drops a pending exit without running it: the rack is about to be replaced wholesale (a preset was loaded), so
    // finishing the eject afterwards would pull a cartridge out of the new rack.
    void abandonExit() { onRemoved = nullptr; }

    // For Generate's deal: the dock falls into the rack empty and waits for its cartridge to be thrown in.
    void awaitCartridge()
    {
        if (drawer == nullptr || getPeer() == nullptr)
            return;
        awaiting = true;
        offset = static_cast<float>(drawerHeight);
        placeDrawer();
        drawer->prepareBoot();
        dockDrop = dockFall;
        dockFalling = true;
        placeDock();
        insert.repaint();
    }

    bool isAwaitingCartridge() const { return awaiting; }

    // An empty dock falls into the rack from above, fading in as it comes.
    void fallIn()
    {
        if (getPeer() == nullptr)
            return;
        dockDrop = dockFall;
        dockFalling = true;
        placeDock();
    }

    // The thrown cartridge has landed in the dock: it seats with a knock and its drawer drops out.
    void seat()
    {
        if (!std::exchange(awaiting, false))
            return;
        insert.repaint();
        speed = 0;
        dropping = true;
        jolt(.7f);
    }

    // The power-up charge: how far the arcs have run (0 to 1), how bright they are, and this frame's number.
    struct Spark
    {
        float reach = 0, intensity = 0;
        juce::uint32 frame = 0;
        juce::Rectangle<float> panel;
    };

    std::optional<Spark> spark() const
    {
        if (sparkStart <= 0 || drawer == nullptr)
            return std::nullopt;
        const auto t = static_cast<float>((juce::Time::getMillisecondCounterHiRes() - sparkStart) * .001);
        constexpr float travel = .1f, hold = .18f, fade = .22f;
        Spark result;
        result.reach = juce::jlimit(0.f, 1.f, t / travel);
        result.intensity = t < hold ? 1.f : juce::jmax(0.f, 1.f - (t - hold) / fade);
        result.frame = static_cast<juce::uint32>(t * 30.f);
        // A flicker that changes with each frame of the crackle.
        result.intensity *= .78f + .22f * juce::Random(static_cast<juce::int64>(result.frame) * 31 + instance).nextFloat();
        const auto panel = drawer->getBounds().getIntersection(drawerWindow.getLocalBounds()) + drawerWindow.getPosition();
        result.panel = panel.toFloat().reduced(1.5f);
        return result;
    }

    // The charge in the rack's coordinates; the rack draws the arcs and their light above every card
    // (see RackSparks), so neighbouring cards never cut them off.
    std::optional<Spark> sparkInRack() const
    {
        auto charge = spark();
        if (charge)
        {
            charge->panel += getPosition().toFloat().translated(slideX, 0);
            charge->frame += static_cast<juce::uint32>(instance) * 977u;
        }
        return charge;
    }

    // Glides in from `dx` pixels away, after the slots around it have changed.
    void slideFrom(float dx)
    {
        if (getPeer() == nullptr || std::abs(dx) < .5f)
            return;
        slideFromX = dx;
        slideStart = juce::Time::getMillisecondCounterHiRes();
        sliding = true;
        placeSlide();
    }

    // Called the moment a falling drawer or dock hits its stop, with how hard it landed (0 to 1).
    std::function<void(float strength)> onLanded;

    // A knock passed through the rack from a neighbour landing: after `delay` seconds the slot jumps down and
    // rings out like a sprung part.
    void jolt(float strength, double delay = 0)
    {
        if (getPeer() == nullptr || strength <= .01f)
            return;
        joltStart = juce::Time::getMillisecondCounterHiRes() + delay * 1000.0;
        joltStrength = juce::jmax(joltStrength * joltEnvelope(juce::Time::getMillisecondCounterHiRes()), strength);
        jolting = true;
    }

    // Outlines of the dock and the extended drawer, for the shadow the slot casts onto the rack.
    std::array<Area, 2> silhouette() const
    {
        const auto visible = drawer != nullptr
            ? drawer->getBounds().getIntersection(drawerWindow.getLocalBounds()) + drawerWindow.getPosition()
            : Area();
        // A falling dock's shadow follows it down and firms up as it fades in.
        const auto dock = dockDrop < dockFall * .7f ? Area(0, -juce::roundToInt(dockDrop), getWidth(), slotHeight).reduced(3, 2)
                                                    : Area();
        // A sliding or jolted slot carries its shadow with it.
        const auto at = getPosition().translated(juce::roundToInt(slideX), juce::roundToInt(joltY));
        return { dock.isEmpty() ? Area() : dock + at,
                 visible.isEmpty() ? Area() : visible.reduced(2, 0) + at };
    }

    ArtworkButton insert;
    juce::TextButton eject { juce::String::charToString(0x00d7) };
    std::unique_ptr<CartridgeDrawer> drawer;
    const int instance;

private:
    void drawSlot(juce::Graphics& g, Area bounds, bool hover)
    {
        const auto port = Area(116, 20).withCentre({ bounds.getCentreX(), bounds.getBottom() - 22 });
        if (instance >= 0 && !awaiting)
        {
            // A seated cartridge only changes when hovered, so both looks are kept as images.
            dockArt[hover ? 1 : 0].draw(g, bounds, [this, bounds, hover](juce::Graphics& dock)
            {
                const auto bar = DockBar::lay(bounds.getWidth());
                art.drawSeated(dock, bounds, bar.well.translated(static_cast<float>(bounds.getX()), static_cast<float>(bounds.getY())),
                               bar.divider + static_cast<float>(bounds.getX()));
                const auto cavity = bounds.reduced(cavityInset, 0).withTrimmedTop(cavityTop).withTrimmedBottom(cavityBottom);
                art.drawCartridge(dock, cavity, instance % modules.size(), hover);
                art.drawSeatShadow(dock, cavity);
                art.drawConnector(dock, Area(cavity.getWidth(), 19).withCentre(
                    { bounds.getCentreX(), bounds.getBottom() - 10 }));
            });
        }
        else
        {
            if (instance >= 0)
            {
                const auto bar = DockBar::lay(bounds.getWidth());
                art.drawSeated(g, bounds, bar.well.translated(static_cast<float>(bounds.getX()), static_cast<float>(bounds.getY())),
                               bar.divider + static_cast<float>(bounds.getX()));
            }
            else
                art.draw(g, CartridgeImages::slot, bounds);
            // Once a new dock lands its contacts flash and the hint fades up.
            const auto since = landedAt > 0 ? static_cast<float>((juce::Time::getMillisecondCounterHiRes() - landedAt) * .001) : -1.f;
            const auto flash = since >= 0 ? juce::jmax(0.f, 1.f - since / .7f) : 0.f;
            const auto hint = dockFalling && since < 0 ? 0.f : since >= 0 ? juce::jmin(1.f, since / .35f) : 1.f;
            if (flash > 0)
            {
                g.setColour(accent.withAlpha(.35f * flash));
                g.fillRoundedRectangle(port.toFloat().expanded(8, 5), 9);
            }
            art.drawDock(g, port, false);
            if (flash > 0)
            {
                g.setColour(juce::Colour(0xffffe3a0).withAlpha(.45f * flash));
                g.fillRoundedRectangle(port.toFloat().reduced(port.getWidth() * .2f, 6), 3);
            }
            if (instance < 0)
            {
                g.setColour(cream.withMultipliedAlpha(hint));
                g.setFont(font(15));
                g.drawText("Drag a cartridge here", bounds.reduced(16).translated(0, -9), juce::Justification::centred);
            }
        }
        if (target)
        {
            g.setColour(accent);
            g.drawRoundedRectangle(bounds.toFloat().reduced(2), 10, 2);
        }
    }

    void placeDrawer()
    {
        if (drawer)
            drawer->setBounds(0, -juce::roundToInt(offset), drawerWindow.getWidth(), drawerHeight);
    }

    void placeDock()
    {
        const auto lift = juce::AffineTransform::translation(0, -dockDrop);
        const auto opacity = juce::jlimit(0.f, 1.f, 1.f - dockDrop / dockFall);
        std::vector<juce::Component*> parts { &insert, &eject };
        if (drawer)
        {
            parts.push_back(&drawer->power);
            parts.push_back(&drawer->details);
            parts.push_back(&drawer->randomise);
        }
        for (auto* part : parts)
        {
            part->setTransform(lift);
            part->setAlpha(opacity);
        }
        repaintTray();
    }

    void placeSlide()
    {
        setTransform(juce::AffineTransform::translation(slideX, joltY));
        repaintTray();
    }

    // How much of a jolt is left at time `now` (ms), from 1 at the knock down to 0.
    float joltEnvelope(double now) const
    {
        if (!jolting || now < joltStart)
            return jolting ? 1.f : 0.f;
        return std::exp(-static_cast<float>((now - joltStart) * .001) * 11.f);
    }

    void tickJolt(double now)
    {
        if (!jolting || now < joltStart)
            return;
        const auto t = static_cast<float>((now - joltStart) * .001);
        const auto envelope = std::exp(-t * 11.f);
        // Down first, then a quick damped ring, as a sprung tray does when something lands beside it.
        joltY = 3.2f * joltStrength * envelope * std::sin(t * juce::MathConstants<float>::twoPi * 13.f);
        if (envelope < .02f)
        {
            jolting = false;
            joltY = 0;
            joltStrength = 0;
        }
        placeSlide();
    }

    // The shadow on the rack floor follows the dock and drawer.
    void repaintTray()
    {
        // A charging cartridge's bloom reaches much further than its shadow.
        const auto reach = sparkStart > 0 ? 220 : 40;
        if (auto* parent = getParentComponent())
            parent->repaint(getBounds().expanded(reach + juce::roundToInt(std::abs(slideX)), sparkStart > 0 ? 220 : 30));
    }

    // Leaving: the drawer rises back into the dock (accelerating, like it is drawn in), then the dock lifts off.
    void tickLeave(double now)
    {
        const auto t = static_cast<float>((now - leaveStart) * .001);
        const auto retract = drawer != nullptr ? .24f : 0.f;
        if (drawer)
        {
            const auto u = juce::jlimit(0.f, 1.f, t / retract);
            offset = static_cast<float>(drawerHeight) * u * u;
            placeDrawer();
        }
        const auto u = juce::jlimit(0.f, 1.f, (t - retract) / .26f);
        dockDrop = dockFall * u * u;
        placeDock();
        if (u >= 1.f)
        {
            leaving = false;
            setVisible(false);
            repaintTray();
            if (onRemoved)
                juce::MessageManager::callAsync([safe = juce::Component::SafePointer<CartridgeSlot>(this)]
                {
                    // If the slot is gone by now, its destructor has already run the completion.
                    if (safe != nullptr)
                        if (auto done = std::exchange(safe->onRemoved, nullptr))
                            done();
                });
        }
    }

    // The drawer drops out of the dock like a weighted tray, knocks against its end stop and bounces
    // twice before it rests; the first knock starts the power-on sequence.
    void tick()
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();
        // Real elapsed time in small fixed steps, so the motion keeps its timing even when frames arrive slowly.
        auto elapsed = lastTick > 0 ? juce::jlimit(0.f, .25f, static_cast<float>((now - lastTick) * .001)) : 1.f / 60.f;
        lastTick = now;
        if (sliding)
        {
            const auto u = juce::jlimit(0.f, 1.f, static_cast<float>((now - slideStart) * .001) / .4f);
            slideX = slideFromX * (1.f - easeOutBack(u));
            if (u >= 1.f)
            {
                sliding = false;
                slideX = 0;
            }
            placeSlide();
        }
        tickJolt(now);
        if (leaving)
        {
            tickLeave(now);
            return;
        }
        if (dropping)
            repaintTray(); // The drawer's shadow follows it as it drops.
        if (dockFalling)
        {
            // Lighter than a loaded drawer: it lands, hops and settles.
            constexpr float gravity = 2600.f, bounce = .32f, settle = 120.f, step = 1.f / 240.f;
            auto remaining = elapsed;
            while (remaining > 0 && dockFalling)
            {
                const auto dt = juce::jmin(step, remaining);
                remaining -= dt;
                dockSpeed += gravity * dt;
                dockDrop -= dockSpeed * dt;
                if (dockDrop > 0)
                    continue;
                dockDrop = 0;
                if (dockSpeed > settle)
                {
                    if (landedAt <= 0)
                    {
                        landedAt = now;
                        // An empty dock is lighter: a smaller knock.
                        if (onLanded)
                            onLanded(.45f * juce::jlimit(0.f, 1.f, dockSpeed / 700.f));
                    }
                    dockSpeed = -dockSpeed * bounce;
                }
                else
                {
                    dockSpeed = 0;
                    dockFalling = false;
                }
            }
            placeDock();
        }
        if (landedAt > 0)
        {
            insert.repaint();
            if (now - landedAt > 700)
                landedAt = 0;
        }
        if (dropping)
        {
            constexpr float gravity = 3400.f, bounce = .3f, settle = 160.f, step = 1.f / 240.f;
            while (elapsed > 0 && dropping)
            {
                const auto dt = juce::jmin(step, elapsed);
                elapsed -= dt;
                speed += gravity * dt;
                offset -= speed * dt;
                if (offset > 0)
                    continue;
                offset = 0;
                if (speed > settle)
                {
                    if (!booting)
                    {
                        booting = true;
                        sparkStart = now;
                        drawer->startBoot(now);
                        if (onLanded)
                            onLanded(juce::jlimit(0.f, 1.f, speed / 1400.f));
                    }
                    speed = -speed * bounce;
                }
                else
                {
                    speed = 0;
                    dropping = false;
                }
            }
            placeDrawer();
        }
        if (booting)
            booting = drawer->tickBoot(now);
        if (sparkStart > 0)
        {
            if (now - sparkStart > 430)
                sparkStart = 0;
            repaintTray();
        }
    }

    const CartridgeImages& art;

    juce::Component drawerWindow;
    std::array<PaintCache, 2> dockArt;
    float offset = 0, speed = 0;
    static constexpr float dockFall = 80.f;
    float dockDrop = 0, dockSpeed = 0;
    double lastTick = 0, landedAt = 0, sparkStart = 0;
    bool dropping = false, booting = false, dockFalling = false;
    bool leaving = false, sliding = false, awaiting = false;
    double leaveStart = 0, slideStart = 0;
    float slideX = 0, slideFromX = 0;
    bool jolting = false;
    double joltStart = 0;
    float joltStrength = 0, joltY = 0;
    std::function<void()> onRemoved;
    bool target = false;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// Layer above every card in the rack: a cartridge powering up crackles with current, and its light spills over
// the rack and the cards beside it. The charged panel itself is left out of the bloom so it doesn't wash out.
class RackSparks final : public juce::Component
{
public:
    RackSparks() { setInterceptsMouseClicks(false, false); }

    void paint(juce::Graphics& g) override
    {
        const auto* tray = getParentComponent();
        if (tray == nullptr)
            return;
        for (auto* child : tray->getChildren())
        {
            const auto* slot = dynamic_cast<CartridgeSlot*>(child);
            if (slot == nullptr || !slot->isVisible())
                continue;
            if (const auto charge = slot->sparkInRack())
            {
                {
                    const juce::Graphics::ScopedSaveState state(g);
                    g.excludeClipRegion(charge->panel.toNearestInt());
                    retro::electricBloom(g, charge->panel, charge->intensity * (.35f + .65f * charge->reach));
                }
                retro::electricFrame(g, charge->panel, charge->reach, charge->intensity, charge->frame);
            }
        }
    }
};

// Rack contents: paints the soft shadows the slots cast onto the rack floor, with the spark layer kept on top.
class RackTray final : public juce::Component
{
public:
    RackTray() { addAndMakeVisible(sparks); }

    void resized() override { sparks.setBounds(getLocalBounds()); }

    void childrenChanged() override
    {
        if (getIndexOfChildComponent(&sparks) != getNumChildComponents() - 1)
            sparks.toFront(false);
    }

    void paint(juce::Graphics& g) override
    {
        const juce::DropShadow shadow(juce::Colours::black.withAlpha(.85f), 18, { 4, 9 });
        const auto repainted = g.getClipBounds();
        for (auto* child : getChildren())
            if (auto* slot = dynamic_cast<CartridgeSlot*>(child); slot != nullptr && slot->isVisible())
                for (const auto& part : slot->silhouette())
                    if (!part.isEmpty() && part.expanded(32).intersects(repainted))
                        shadow.drawForRectangle(g, part);
    }

private:
    RackSparks sparks;
};

// The effects in the chain, in signal order, shown as plates along the Input -> Output line. Clicking one
// scrolls the rack to that cartridge.
class SignalChain final : public juce::Component
{
public:
    struct Entry
    {
        int instance;
        bool on;
        bool operator==(const Entry&) const = default;
    };

    SignalChain()
    {
        setComponentID("signal_chain");
        setTitle("Effect chain");
    }

    std::function<void(int position)> onSelect;

    void update(std::vector<Entry> chain)
    {
        if (chain != entries)
        {
            entries = std::move(chain);
            plates.clear();
            repaint();
        }
    }

    // The meters beside it repaint this bar many times a second, so the plates are kept as one picture.
    void paint(juce::Graphics& g) override
    {
        plates.draw(g, getLocalBounds(), [this](juce::Graphics& target)
        {
            for (size_t i = 0; i < entries.size(); ++i)
            {
                const auto& entry = entries[i];
                const auto type = entry.instance >= 0 ? static_cast<size_t>(entry.instance) % modules.size() : modules.size();
                const auto name = entry.instance < 0 ? juce::String("Empty")
                    : juce::String(modules[type].name) + rack::copySuffix(entry.instance / static_cast<int>(modules.size()));
                retro::chainChip(target, chip(static_cast<int>(i)), type, name, entry.on, static_cast<int>(i) == hovered);
            }
        });
    }

    void mouseMove(const juce::MouseEvent& event) override { setHovered(chipAt(event.position)); }
    void mouseExit(const juce::MouseEvent&) override { setHovered(-1); }
    void mouseUp(const juce::MouseEvent& event) override
    {
        if (const auto index = chipAt(event.position); index >= 0 && onSelect && event.mouseWasClicked())
            onSelect(index);
    }

    // A chip's place: the line is shared out evenly, each chip centred in its share.
    juce::Rectangle<float> chip(int index) const
    {
        const auto count = juce::jmax(1, static_cast<int>(entries.size()));
        const auto share = static_cast<float>(getWidth()) / static_cast<float>(count);
        const auto width = juce::jmin(118.f, share - 8.f);
        return juce::Rectangle<float>(width, static_cast<float>(getHeight()))
            .withCentre({ share * (static_cast<float>(index) + .5f), static_cast<float>(getHeight()) * .5f });
    }

private:
    int chipAt(juce::Point<float> point) const
    {
        for (int i = 0; i < static_cast<int>(entries.size()); ++i)
            if (chip(i).expanded(2.f).contains(point))
                return i;
        return -1;
    }

    void setHovered(int index)
    {
        if (std::exchange(hovered, index) != index)
        {
            setMouseCursor(index >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
            plates.clear();
            repaint();
        }
    }

    std::vector<Entry> entries;
    int hovered = -1;
    PaintCache plates;
};

// Soft shadow along the rack window's edges where cards continue out of view, so they slide under the
// housing instead of being cut off. It lies above the rack but below a carried cartridge.
class RackEdgeShade final : public juce::Component
{
public:
    explicit RackEdgeShade(const juce::Viewport& rackView) : view(rackView)
    {
        setInterceptsMouseClicks(false, false);
    }

    void paint(juce::Graphics& g) override
    {
        const auto* content = view.getViewedComponent();
        if (content == nullptr)
            return;
        const auto area = getLocalBounds().toFloat();
        const auto shade = [&g, area](float edge, float inner)
        {
            juce::ColourGradient fade(juce::Colours::black.withAlpha(.82f), edge, 0, juce::Colours::transparentBlack, inner, 0, false);
            fade.addColour(.35, juce::Colours::black.withAlpha(.45f));
            g.setGradientFill(fade);
            g.fillRect(juce::Rectangle<float>(juce::jmin(edge, inner), area.getY(), std::abs(inner - edge), area.getHeight()));
        };
        constexpr float depth = 36.f;
        const auto x = view.getViewPositionX();
        if (x + view.getViewWidth() < content->getWidth())
            shade(area.getRight(), area.getRight() - depth);
        if (x > 0)
            shade(area.getX(), area.getX() + depth);
    }

private:
    const juce::Viewport& view;
};

// The cartridge carried by the mouse. It hangs from the point where it was grabbed, trails the hand on a
// spring, swings like a pendulum when the hand accelerates sideways, is pulled towards a free slot under it
// and finally settles into its slot or drifts back to where it came from.
class DragGhost final : public juce::Component
{
public:
    using Point = juce::Point<float>;
    using Box = juce::Rectangle<float>;

    explicit DragGhost(const CartridgeImages& images) : art(images)
    {
        setComponentID("drag_ghost");
        setInterceptsMouseClicks(false, false);
        setSize(juce::roundToInt(baseWidth + margin * 2), juce::roundToInt(baseHeight + margin * 2));
    }

    // `home` is where the cartridge lies before it is lifted, `grab` the point the mouse holds it by.
    void pickUp(int cartridgeType, Box home, Point grab)
    {
        type = cartridgeType;
        homeBox = home;
        scale = home.getWidth() / baseWidth;
        pivot = { margin + juce::jlimit(0.f, baseWidth, (grab.x - home.getX()) / scale),
                  margin + juce::jlimit(0.f, baseHeight, (grab.y - home.getY()) / scale) };
        position = cursor = grab;
        velocity = {};
        angle = spin = lift = 0;
        magnet = {};
        mode = Mode::carry;
        lastTick = juce::Time::getMillisecondCounterHiRes();
        setVisible(true);
        toFront(false);
        place();
    }

    bool carrying() const { return mode == Mode::carry; }

    // `snap` is the slot the cartridge would drop into from here, or empty.
    void follow(Point mouse, Box snap)
    {
        cursor = mouse;
        magnet = snap;
        if (!animated())
        {
            position = mouse;
            place();
        }
    }

    // Settles into `slot`, the area a seated cartridge fills; an empty area sends it back home.
    void drop(Box slot)
    {
        if (mode == Mode::idle)
            return;
        mode = slot.isEmpty() ? Mode::home : Mode::land;
        landing = slot.isEmpty() ? homeBox : slot;
        if (!animated())
            finish();
    }

    void paint(juce::Graphics& g) override
    {
        const auto card = Box(margin, margin, baseWidth, baseHeight);
        // The shadow lengthens and softens the higher the cartridge is lifted off the deck.
        if (lift > .01f)
            juce::DropShadow(juce::Colours::black.withAlpha(.6f * lift), juce::roundToInt(6 + 16 * lift),
                             { juce::roundToInt(7 * lift), juce::roundToInt(16 * lift) })
                .drawForRectangle(g, card.toNearestInt());
        art.drawCartridge(g, card.toNearestInt(), type, false, 1.f);
        if (lift > .05f)
            art.drawDock(g, Area(68, 12).withCentre({ juce::roundToInt(card.getCentreX()),
                                                       juce::roundToInt(card.getBottom()) + 2 }), true, lift);
    }

private:
    enum class Mode { idle, carry, land, home };
    static constexpr float baseWidth = 140.f, baseHeight = baseWidth / cartridgeAspect, margin = 36.f;

    // Frames only arrive while the editor is on screen; elsewhere, e.g. in tests, the ghost jumps straight to its end.
    bool animated() const { return getPeer() != nullptr; }

    // Where the grabbed point sits when the cartridge lies flat, upright, filling `card`.
    Point anchorFor(Box card) const
    {
        return card.getTopLeft() + (pivot - Point(margin, margin)) * (card.getWidth() / baseWidth);
    }

    void tick()
    {
        if (mode == Mode::idle)
            return;
        const auto now = juce::Time::getMillisecondCounterHiRes();
        auto elapsed = juce::jlimit(0.f, .25f, static_cast<float>((now - lastTick) * .001));
        lastTick = now;
        // Real elapsed time in small fixed steps keeps the motion's timing even when frames arrive slowly.
        constexpr float step = 1.f / 240.f;
        while (elapsed > 0 && mode != Mode::idle)
        {
            const auto dt = juce::jmin(step, elapsed);
            elapsed -= dt;
            simulate(dt);
        }
        if (mode != Mode::idle)
            place();
    }

    void simulate(float dt)
    {
        const bool held = mode == Mode::carry;
        auto target = cursor;
        auto targetScale = 1.08f; // Lifted a little towards the viewer.
        if (held && !magnet.isEmpty())
        {
            constexpr float pull = .35f;
            target = cursor + (anchorFor(magnet) - cursor) * pull;
            targetScale += (magnet.getWidth() / baseWidth - targetScale) * pull;
        }
        if (!held)
        {
            target = anchorFor(landing);
            targetScale = landing.getWidth() / baseWidth;
        }

        // Spring towards the hand: soft with a little overshoot while carried, firm when settling.
        const auto stiffness = held ? 520.f : 900.f;
        const auto damping = 2.f * std::sqrt(stiffness) * (held ? .62f : .95f);
        const auto acceleration = (target - position) * stiffness - velocity * damping;
        velocity += acceleration * dt;
        position += velocity * dt;

        // Pendulum: sideways acceleration of the hand swings the cartridge, a spring rights it again.
        spin += (acceleration.x * .0021f - angle * 170.f - spin * (held ? 8.f : 24.f)) * dt;
        angle = juce::jlimit(-.55f, .55f, angle + spin * dt);

        const auto ease = 1.f - std::exp(-dt * (held ? 12.f : 16.f));
        scale += (targetScale - scale) * ease;
        lift += ((held ? 1.f : 0.f) - lift) * ease;

        if (!held && target.getDistanceFrom(position) < .5f && velocity.getDistanceFromOrigin() < 15.f
            && std::abs(angle) < .004f && std::abs(targetScale - scale) < .004f)
            finish();
    }

    void place()
    {
        setTransform(juce::AffineTransform::translation(-pivot.x, -pivot.y)
                         .scaled(scale)
                         .rotated(angle)
                         .translated(position.x, position.y));
        repaint();
    }

    void finish()
    {
        mode = Mode::idle;
        setVisible(false);
        setTransform({});
    }

    const CartridgeImages& art;
    Mode mode = Mode::idle;
    int type = 0;
    Box homeBox, landing, magnet;
    Point pivot, position, velocity, cursor;
    float angle = 0, spin = 0, scale = 1, lift = 0;
    double lastTick = 0;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// A cartridge Generate deals into the rack: it lifts off the shelf, arcs over and drops straight into its dock.
// Boxes are in the parent's coordinates.
class FlyingCartridge final : public juce::Component
{
public:
    using Point = juce::Point<float>;
    using Box = juce::Rectangle<float>;

    struct Flight
    {
        Box from, to;
        float turn = 1;  // Which way it tilts on the way over.
        double launch = 0; // When it leaves the shelf, in ms.
        bool fade = false; // Its slot lies outside the visible rack, so it fades on the way down.
    };

    FlyingCartridge(const CartridgeImages& images, int cartridgeType, Flight path, std::function<void()> landed)
        : art(images), type(cartridgeType), flight(path), onLanded(std::move(landed))
    {
        setInterceptsMouseClicks(false, false);
        setSize(juce::roundToInt(baseWidth + margin * 2), juce::roundToInt(baseHeight + margin * 2));
        place(flight.from, 0);
    }

    void paint(juce::Graphics& g) override
    {
        const auto card = Box(margin, margin, baseWidth, baseHeight);
        if (lift > .01f)
            juce::DropShadow(juce::Colours::black.withAlpha(.55f * lift), juce::roundToInt(6 + 18 * lift),
                             { juce::roundToInt(6 * lift), juce::roundToInt(18 * lift) })
                .drawForRectangle(g, card.toNearestInt());
        art.drawCartridge(g, card.toNearestInt(), type, false, 1.f);
    }

    static constexpr double flightTime = 780;

private:
    static constexpr float baseWidth = 140.f, baseHeight = baseWidth / cartridgeAspect, margin = 44.f;

    static float smooth(float u) { return u * u * (3.f - 2.f * u); }
    static float inOut(float u) { return u < .5f ? 4.f * u * u * u : 1.f - std::pow(-2.f * u + 2.f, 3.f) / 2.f; }
    static Box lerp(Box a, Box b, float u)
    {
        const auto width = a.getWidth() + (b.getWidth() - a.getWidth()) * u;
        return Box(width, width / cartridgeAspect);
    }

    void tick()
    {
        if (finished)
            return;
        const auto now = juce::Time::getMillisecondCounterHiRes();
        if (now < flight.launch)
            return;
        if (!isVisible())
        {
            setVisible(true);
            toFront(false);
        }
        const auto from = flight.from.getCentre(), to = flight.to.getCentre();

        // Straight from the shelf to its slot: it lifts off, arcs over and falls faster and faster into the dock.
        const auto u = juce::jlimit(0.f, 1.f, static_cast<float>((now - flight.launch) / flightTime));
        const auto across = inOut(juce::jmin(1.f, u * 1.1f));
        const auto x = from.x + (to.x - from.x) * across;
        const auto y = from.y + (to.y - from.y) * u * u - 80.f * std::sin(u * juce::MathConstants<float>::pi) * (1.f - u);
        const auto turn = flight.turn >= 0 ? 1.f : -1.f;
        const auto angle = turn * .14f * std::sin(u * juce::MathConstants<float>::pi);
        lift = smooth(juce::jmin(1.f, u * 4.f)) * (1.f - smooth(juce::jlimit(0.f, 1.f, (u - .55f) / .45f)));
        if (flight.fade)
            setAlpha(1.f - smooth(juce::jlimit(0.f, 1.f, (u - .45f) / .45f)));
        place(lerp(flight.from, flight.to, smooth(u)).withCentre({ x, y }), angle);
        if (u >= 1.f)
        {
            finished = true;
            setVisible(false);
            if (onLanded)
                onLanded();
        }
    }

    void place(Box box, float angle)
    {
        // Lifted cards come a touch towards the viewer.
        const auto scale = box.getWidth() / baseWidth * (1.f + .1f * lift);
        const Point pivot(margin + baseWidth / 2, margin + baseHeight / 2);
        setTransform(juce::AffineTransform::translation(-pivot.x, -pivot.y)
                         .scaled(scale)
                         .rotated(angle)
                         .translated(box.getCentreX(), box.getCentreY()));
        repaint();
    }

    const CartridgeImages& art;
    const int type;
    const Flight flight;
    std::function<void()> onLanded;
    float lift = 0;
    bool finished = false;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// Behind Echolot's LEFT and RIGHT controls: a tinted plate for each side with its name, in the colours the echo
// envelope draws them in. The right one dims while the sides are linked, because it then follows the left.
class SidesBackdrop final : public juce::Component
{
public:
    SidesBackdrop()
    {
        setComponentID("echo_sides");
        setInterceptsMouseClicks(false, false);
    }

    void set(juce::Rectangle<float> left, juce::Rectangle<float> right, bool isLinked)
    {
        if (leftBounds == left && rightBounds == right && linked == isLinked)
            return;
        leftBounds = left;
        rightBounds = right;
        linked = isLinked;
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        const auto side = [&g](juce::Rectangle<float> area, juce::Colour colour, const juce::String& title, float strength)
        {
            g.setColour(colour.withAlpha(.08f * strength));
            g.fillRoundedRectangle(area, 8.f);
            g.setColour(colour.withAlpha(.5f * strength));
            g.drawRoundedRectangle(area.reduced(.5f), 8.f, 1.f);
            g.setFont(font(13.f, true));
            g.setColour(colour.withAlpha(.95f * strength));
            g.drawText(title, area.withHeight(24.f).withTrimmedLeft(12.f), juce::Justification::centredLeft);
        };
        side(leftBounds, accent, "LEFT", 1.f);
        side(rightBounds, echoRightColour, linked ? "RIGHT  (follows left)" : "RIGHT", linked ? .5f : 1.f);
    }

private:
    juce::Rectangle<float> leftBounds, rightBounds;
    bool linked = true;
};

// The frequency response of the Tonewheel or Slurry card, drawn from its knobs as they turn: the gain at each pitch
// from 20 Hz to 20 kHz, so the curve is the sound's change, not a guess.
class ResponseScreen final : public juce::Component
{
public:
    ResponseScreen(juce::AudioProcessorValueTreeState& state, const juce::String& prefix, bool equaliser)
        : eq(equaliser), active(state.getRawParameterValue(prefix + "active"))
    {
        for (const auto* id : eq ? std::vector<const char*> { "low_freq", "low_gain", "mid1_freq", "mid1_gain", "mid1_q", "mid2_freq",
                                                              "mid2_gain", "mid2_q", "high_freq", "high_gain" }
                                 : std::vector<const char*> { "type", "cutoff", "resonance" })
            values.push_back(state.getRawParameterValue(prefix + id));
        setComponentID(prefix + "response");
        setTitle(eq ? "Frequency response of the Tonewheel card" : "Frequency response of the Slurry card");
        setInterceptsMouseClicks(false, false);
    }

    // Redraws when a knob has moved.
    void update()
    {
        auto signature = active->load(std::memory_order_relaxed) * 7.f;
        for (const auto* value : values)
            signature = signature * 1.37f + value->load(std::memory_order_relaxed);
        if (std::exchange(last, signature) != signature)
            repaint();
    }

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        const auto graph = tunedScreenWell(g, area, eq ? juce::Colour(0xff150d07) : juce::Colour(0xff0b1507))
                               .withTrimmedTop(-8).withTrimmedBottom(0).reduced(10, 4);
        const auto on = active->load(std::memory_order_relaxed) >= .5f;
        const auto ink = eq ? juce::Colour(0xffffb347) : juce::Colour(0xffb6e04a);
        const auto lowest = eq ? -18.f : -42.f, highest = eq ? 18.f : 18.f;
        const auto xOf = [&](double hertz)
        {
            return graph.getX() + graph.getWidth() * static_cast<float>(std::log2(hertz / 20.0) / std::log2(1000.0));
        };
        const auto yOf = [&](double decibels)
        {
            const auto u = juce::jlimit(0.f, 1.f, (static_cast<float>(decibels) - lowest) / (highest - lowest));
            return graph.getBottom() - graph.getHeight() * u;
        };
        g.setFont(readoutFont(9.f));
        for (const auto hertz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
        {
            const auto major = hertz == 100.0 || hertz == 1000.0 || hertz == 10000.0;
            g.setColour(ink.withAlpha(major ? .22f : .1f));
            g.drawVerticalLine(juce::roundToInt(xOf(hertz)), graph.getY(), graph.getBottom());
            if (major)
            {
                g.setColour(ink.withAlpha(.6f));
                g.drawText(hertz >= 1000 ? juce::String(juce::roundToInt(static_cast<float>(hertz / 1000))) + "k"
                                         : juce::String(juce::roundToInt(static_cast<float>(hertz))),
                           juce::Rectangle<float>(34.f, 10.f).withCentre({ xOf(hertz) + 1.f, graph.getBottom() - 5.f }),
                           juce::Justification::centred);
            }
        }
        for (const auto decibels : eq ? std::vector<float> { -12.f, -6.f, 0.f, 6.f, 12.f } : std::vector<float> { -36.f, -24.f, -12.f, 0.f })
        {
            g.setColour(ink.withAlpha(decibels == 0.f ? .4f : .12f));
            g.drawHorizontalLine(juce::roundToInt(yOf(decibels)), graph.getX(), graph.getRight());
            g.setColour(ink.withAlpha(.55f));
            g.drawText(juce::String(juce::roundToInt(decibels)), juce::Rectangle<float>(26.f, 10.f).withPosition(graph.getX() + 1.f, yOf(decibels) - 10.f),
                       juce::Justification::centredLeft);
        }

        const auto plain = [this](size_t i) { return values[i]->load(std::memory_order_relaxed); };
        juce::Path line;
        constexpr int steps = 160;
        for (int i = 0; i <= steps; ++i)
        {
            const auto hertz = 20.0 * std::pow(1000.0, static_cast<double>(i) / steps);
            double decibels;
            if (eq)
            {
                TonewheelControls c;
                c.lowHz = plain(0);  c.lowGainDb = plain(1);
                c.mid1Hz = plain(2); c.mid1GainDb = plain(3); c.mid1Q = plain(4);
                c.mid2Hz = plain(5); c.mid2GainDb = plain(6); c.mid2Q = plain(7);
                c.highHz = plain(8); c.highGainDb = plain(9);
                decibels = Tonewheel::responseDb(c, hertz);
            }
            else
            {
                SlurryControls c;
                c.type = juce::roundToInt(plain(0));
                c.cutoffHz = plain(1);
                c.resonance = plain(2) * .01f;
                decibels = Slurry::responseDb(c, hertz);
            }
            const juce::Point<float> p(xOf(hertz), yOf(decibels));
            i == 0 ? line.startNewSubPath(p) : line.lineTo(p);
        }
        auto fill = line;
        fill.lineTo(graph.getRight(), yOf(0));
        fill.lineTo(graph.getX(), yOf(0));
        fill.closeSubPath();
        const auto alpha = on ? 1.f : .35f;
        g.saveState();
        g.reduceClipRegion(graph.expanded(2, 4).toNearestInt());
        g.setColour(ink.withAlpha(.16f * alpha));
        if (eq)
            g.fillPath(fill);
        g.setColour(ink.withAlpha(.3f * alpha));
        g.strokePath(line, juce::PathStrokeType(4.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(ink.withAlpha(.95f * alpha));
        g.strokePath(line, juce::PathStrokeType(1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.restoreState();
        retro::crtGlass(g, area, 5);
    }

private:
    const bool eq;
    const std::atomic<float>* active;
    std::vector<const std::atomic<float>*> values;
    float last = -1.f;
};

class CartridgeInspector final : public juce::Component
{
public:
    // A live route that reaches a knob in this window: which source and route slot it is, to pull it out again.
    struct Lead { juce::Slider* knob; juce::Colour colour; size_t source; int slot; };

    CartridgeInspector(juce::AudioProcessor& processor, juce::AudioProcessorValueTreeState& state,
                       juce::String title, juce::String prefix, bool global, const CartridgeImages& artwork,
                       int delay, int stretch = -1, int pigment = -1)
        : art(artwork), routes(state), type(global ? modules.size() : moduleForPrefix(prefix)), delayInstance(delay),
          stretchInstance(stretch), pigmentInstance(pigment),
          caption(std::move(title)), active(type < modules.size() ? state.getRawParameterValue(prefix + "active")
                                                                  : nullptr)
    {
        setComponentID("effects_inspector");
        setTitle(caption);
        styleButton(close, ButtonFace::inspectorClose);
        close.setTitle("Close controls");
        close.setComponentID("close_controls");
        addAndMakeVisible(close);
        addAndMakeVisible(view);
        // Added after the window's controls so it lies over them, taking the mouse only on a lead's tip.
        addAndMakeVisible(leadTips);
        if (delayInstance >= 0)
        {
            envelope.setComponentID("echo_envelope");
            addAndMakeVisible(envelope);
        }
        if (stretchInstance >= 0)
        {
            map.setComponentID("stretch_map");
            map.attach(state.getParameter(prefix + "start"), state.getParameter(prefix + "land"));
            addAndMakeVisible(map);
        }
        // Pigment's panel carries the photograph at a size you can actually read. On the card it is the width of a
        // postage stamp, which is enough to tell you a picture is loaded and not enough to tell you which one.
        // Sway and Azimuth are pictures of where the sound is, and where the sound is cannot be read off four
        // numbers. The drawer's copy is 224 px wide; this one is the width of the panel, which is where you can
        // actually see what a degree of rotation or a hertz of anchor did.
        if (!global && type == 33)
        {
            // A band across the top rather than the left column the stereo cards take: this picture is a BAR,
            // read left to right, and a tall narrow box is the one shape it cannot be drawn in.
            whiplashBand = std::make_unique<WhiplashScreen>(state, prefix);
            whiplashBand->attach(state.getParameter(prefix + "start"), state.getParameter(prefix + "land"));
            whiplashBand->setComponentID(prefix + "panel_field");
            addAndMakeVisible(*whiplashBand);
        }
        if (!global && (type == 31 || type == 32))
        {
            if (type == 31)
                stereoField = std::make_unique<SwayScreen>(state, prefix);
            else
                stereoField = std::make_unique<AzimuthScreen>(state, prefix);
            stereoField->setComponentID(prefix + "panel_field");
            addAndMakeVisible(*stereoField);
        }
        if (pigmentInstance >= 0)
        {
            photograph = std::make_unique<PigmentScreen>(state, prefix);
            photograph->showLarge();
            photograph->setComponentID("pigment_panel");
            addAndMakeVisible(*photograph);
        }
        view.setViewedComponent(&grid, false);
        view.setScrollBarsShown(true, false);
        view.setScrollBarThickness(8);

        // Captions are printed in the ink that reads on this effect's finish.
        const auto captionColour = type < modules.size() ? CartridgeImages::panelText(type) : cream.withAlpha(.94f);
        for (auto* item : processor.getParameters())
        {
            auto* parameter = dynamic_cast<juce::RangedAudioParameter*>(item);
            if (parameter == nullptr)
                continue;
            const auto& id = parameter->paramID;
            const auto matches = global ? id.startsWith("global_") || id.startsWith("eq_")
                                                || id.startsWith("bus_")
                                                || id == "input_gain" || id == "output_gain"
                                      : id.startsWith(prefix);
            // Tap and Feed are the patch bay's, not the panel's: they are on the dock bar's patch key and in the
            // bay itself, where a card's routing can be read against every other card's rather than on its own.
            const auto patching = !global && (id == prefix + "tap" || id == prefix + "feed");
            // Postcard is the one card that carries a Dry and a Mix of its own inside its engine, from before the
            // rack grew a pair of level dots for every card. Showing both pairs put four blend knobs on one panel
            // -- Dry, Mix, Dry Level, Wet Level -- with no way to tell from the panel which of them was which.
            // The card's own pair is the one its presets move and the one the rack reads as its depth, so that is
            // the pair the panel shows; its dots are still on the dock bar, where every card's are.
            const auto doubled = !global && rack::withoutCopyPrefix(prefix) == "convolution_"
                              && (id.endsWith("dry_dot") || id.endsWith("wet_dot"));
            if (!matches || patching || doubled || id.endsWith("_slot") || (!global && id == prefix + "active"
                    && prefix != "lfo_1_" && prefix != "lfo_2_"))
                continue;
            auto tile = std::make_unique<ParameterTile>(state, *parameter, controlName(*parameter, prefix),
                                                        type, captionColour, false);
            grid.addAndMakeVisible(*tile);
            tiles.push_back(std::move(tile));
        }
        if (delayInstance >= 0)
            arrangeSides(state, prefix);
        if (!global && (type == 17 || type == 18))
        {
            response = std::make_unique<ResponseScreen>(state, prefix, type == 17);
            addAndMakeVisible(*response);
            // The Tonewheel runs one column per band; the Slurry's five controls run in one row.
            const auto find = [&](const char* id) -> ParameterTile*
            {
                for (auto& tile : tiles)
                    if (tile->parameterId() == prefix + id)
                        return tile.get();
                return nullptr;
            };
            if (type == 17)
            {
                // One column per band, low to high: Gain over Freq over Q, with Output closing the top row.
                customColumns = 5;
                arranged = { find("low_gain"), find("mid1_gain"), find("mid2_gain"), find("high_gain"), find("output"),
                             find("low_freq"), find("mid1_freq"), find("mid2_freq"), find("high_freq"), nullptr,
                             nullptr, find("mid1_q"), find("mid2_q"), find("dry_dot"), find("wet_dot") };
            }
            else
            {
                customColumns = 5;
                arranged = { find("type"), find("cutoff"), find("resonance"), find("drive"), find("mix"),
                             find("dry_dot"), find("wet_dot") };
            }
            if (std::count(arranged.begin(), arranged.end(), nullptr) > (type == 17 ? 5 : 0))
                arranged.clear(), customColumns = 0;
        }
    }

    void paint(juce::Graphics& g) override
    {
        {
            // The backdrop fades out over its last stretch, so cables and the shelf pass softly into the master
            // section below.
            const auto bounds = getLocalBounds().toFloat();
            const auto dim = juce::Colour(0xff071015).withAlpha(.68f * dimming);
            constexpr float fade = 46.f;
            g.setColour(dim);
            g.fillRect(bounds.withTrimmedBottom(fade));
            g.setGradientFill(juce::ColourGradient(dim, 0, bounds.getBottom() - fade, dim.withAlpha(0.f), 0, bounds.getBottom(), false));
            g.fillRect(bounds.withTop(bounds.getBottom() - fade));
        }
        if (presence <= .001f)
            return;
        const juce::Graphics::ScopedSaveState state(g);
        g.addTransform(motion);
        const bool fading = presence < .999f;
        if (fading)
            g.beginTransparencyLayer(presence);
        // While it opens or closes the plate is redrawn each frame at its changing size; at rest it is cached.
        if (phase == Phase::idle)
            plateArt.draw(g, plate.expanded(56), [this](juce::Graphics& cg) { paintPlate(cg); });
        else
            paintPlate(g);
        if (active != nullptr)
            art.drawSprite(g, CartridgeImages::lampOn, lampArea, engaged ? 1.f : .24f);
        retro::title(g, captionArea, caption, type, 22.f);
        if (fading)
            g.endTransparencyLayer();
    }

    // Cables from the card's input come out of the socket in the header and run to the knobs they drive.
    void paintOverChildren(juce::Graphics& g) override
    {
        // The leads come and go with the window, fading and sliding with it.
        if (presence <= .01f || type >= modules.size())
            return;
        const juce::Graphics::ScopedSaveState moving(g);
        g.addTransform(motion);
        const auto fading = presence < .999f;
        if (fading)
            g.beginTransparencyLayer(presence);
        // The socket itself is part of the plate (see paintPlate).
        const auto socket = inputPoint();
        const auto window = view.getBounds().toFloat();
        std::map<juce::Slider*, int> seen;
        const auto now = juce::Time::getMillisecondCounterHiRes();
        for (const auto& patch : leads())
        {
            auto* const slider = patch.knob;
            const auto colour = patch.colour;
            // A lead patched while the window is open waits for the rack's cable to settle, then runs out of IN.
            const auto birth = leadBirth.find({ slider, colour.getARGB() });
            // One the window has not taken in yet (patched since the last refresh) waits for it.
            const auto reach = birth == leadBirth.end() ? (knownLeads && phase == Phase::idle ? 0.f : 1.f)
                             : birth->second <= 0.0 ? 1.f
                             : juce::jlimit(0.f, 1.f, static_cast<float>((now - birth->second) * .001 / leadRun));
            if (reach <= 0.f)
                continue;
            const auto* tile = slider->getParentComponent();
            auto knob = dynamic_cast<const ParameterTile*>(tile) != nullptr
                ? const_cast<ParameterTile*>(dynamic_cast<const ParameterTile*>(tile))->knob() : juce::Rectangle<float>();
            if (knob.isEmpty())
                continue;
            const auto anchor = getLocalPoint(tile, knob.getCentre() + juce::Point<float>(.94f, -.34f) * (knob.getWidth() * .5f + 8.f))
                              + juce::Point<float>(0, 3.f * static_cast<float>(seen[slider]++));
            // A plug being dragged off its knob follows the hand, as it does on the deck: the lead stretches to
            // the pointer, and letting go clear of the knob is what takes it out.
            const auto held = heldLead(patch);
            const auto end = held ? dragged->at : anchor;
            const auto shown = held || window.contains(end);
            const auto loose = held && dragged->off;
            const auto to = shown ? end : juce::Point<float>(juce::jlimit(window.getX(), window.getRight(), end.x),
                                                             end.y < window.getY() ? window.getY() : window.getBottom());
            const auto sag = juce::jmax(20.f, std::abs(to.x - socket.x) * .18f);
            const auto c1 = socket.translated(0, sag), c2 = to.translated(0, -sag);
            const auto along = [&](float u)
            {
                const auto v = 1.f - u;
                return socket * (v * v * v) + c1 * (3.f * v * v * u) + c2 * (3.f * v * u * u) + to * (u * u * u);
            };
            const auto span = 1.f - std::pow(1.f - reach, 3.f);
            juce::Path lead;
            lead.startNewSubPath(socket);
            constexpr int steps = 28;
            for (int i = 1; i <= steps; ++i)
                lead.lineTo(along(span * static_cast<float>(i) / steps));
            const juce::Graphics::ScopedSaveState state(g);
            g.setColour(juce::Colours::black.withAlpha(.35f));
            g.strokePath(lead, juce::PathStrokeType(3.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded),
                         juce::AffineTransform::translation(1.f, 2.f));
            // Dragged clear of the knob the lead goes pale: it is about to come out, and the paling is the warning.
            g.setColour(colour.withAlpha(loose ? .4f : shown ? .95f : .5f));
            g.strokePath(lead, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            if (reach < 1.f || shown)
            {
                const auto tip = along(span);
                g.setColour(colour.darker(.3f));
                g.fillEllipse(juce::Rectangle<float>(7.f, 7.f).withCentre(tip));
                g.setColour(juce::Colours::white.withAlpha(.5f));
                g.fillEllipse(juce::Rectangle<float>(2.f, 2.f).withCentre(tip.translated(-1.f, -1.f)));
            }
            if ((shown || held) && reach >= 1.f)
                paintRing(g, patch, getLocalArea(tile, knob));
        }
        if (fading)
            g.endTransparencyLayer();
    }

    // The modulation range around a patched knob, drawn the same way the rack draws it on the card's face: an
    // arc in the source's colour from the knob's setting to where the route can push it, with a marker on it
    // where the source is pushing it right now.
    //
    // This window had the lead but not the ring. A knob here showed a cable running to it and nothing else --
    // no range, no movement, and no way to set the depth, because the rack's own rings and its scroll wheel are
    // clipped off the open panel's plate (see PatchCables::paint). Patching SHAPE to a card's Wet and drawing a
    // shape moved the sound with nothing on screen to say so.
    void paintRing(juce::Graphics& g, const Lead& lead, juce::Rectangle<float> area) const
    {
        const auto depth = routeDepth(lead);
        if (std::abs(depth) < .05f)
            return;
        const auto rotary = lead.knob->getRotaryParameters();
        const auto start = rotary.startAngleRadians, end = rotary.endAngleRadians;
        const auto set = start + (end - start)
                       * static_cast<float>(lead.knob->valueToProportionOfLength(lead.knob->getValue()));
        const auto swing = routeSwing(depth, routePolarity(lead));
        const auto radius = area.getWidth() * .47f - 1.8f;
        const auto centre = area.getCentre();
        juce::Path arc;
        arc.addCentredArc(centre.x, centre.y, radius, radius, 0,
                          juce::jlimit(start, end, set + swing.first * (end - start)),
                          juce::jlimit(start, end, set + swing.second * (end - start)), true);
        g.setColour(juce::Colours::black.withAlpha(.6f));
        g.strokePath(arc, juce::PathStrokeType(4.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(lead.colour.withAlpha(.95f));
        g.strokePath(arc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        const auto at = juce::jlimit(start, end, set + (end - start) * liveOffset(lead));
        const juce::Point<float> marker(centre.x + radius * std::sin(at), centre.y - radius * std::cos(at));
        g.setColour(juce::Colours::black.withAlpha(.85f));
        g.fillEllipse(juce::Rectangle<float>(7.f, 7.f).withCentre(marker));
        g.setColour(juce::Colours::white);
        g.fillEllipse(juce::Rectangle<float>(4.6f, 4.6f).withCentre(marker));
        g.setColour(lead.colour);
        g.fillEllipse(juce::Rectangle<float>(2.6f, 2.6f).withCentre(marker));
        // The depth in figures while the pointer is on the lead's tip, which is also where the wheel sets it.
        if (hovered && hovered->knob == lead.knob && hovered->source == lead.source && hovered->slot == lead.slot)
        {
            const auto text = (depth > 0 ? "+" : "") + juce::String(juce::roundToInt(depth)) + "%";
            const auto typeface = readoutFont(10.5f);
            const auto width = juce::GlyphArrangement::getStringWidth(typeface, text) + 10.f;
            const juce::Rectangle<float> tag(centre.x + radius + 6.f, centre.y - radius - 14.f, width, 16.f);
            g.setColour(juce::Colour(0xf00b0d10));
            g.fillRoundedRectangle(tag, 4);
            g.setColour(lead.colour.withAlpha(.9f));
            g.setFont(typeface);
            g.drawText(text, tag, juce::Justification::centred);
        }
    }

    float routeDepth(const Lead& lead) const
    {
        const auto* depth = routes.getRawParameterValue(juce::String(sourcePrefixes[lead.source]) + "depth_"
                                                        + juce::String(lead.slot));
        return depth != nullptr ? depth->load(std::memory_order_relaxed) : 0.f;
    }

    int routePolarity(const Lead& lead) const
    {
        const auto* polarity = routes.getRawParameterValue(juce::String(sourcePrefixes[lead.source]) + "polarity_"
                                                            + juce::String(lead.slot));
        return polarity != nullptr ? juce::roundToInt(polarity->load(std::memory_order_relaxed)) : 0;
    }

    // How far this route is pushing its knob right now, as a share of the knob's travel.
    float liveOffset(const Lead& lead) const
    {
        return routeDepth(lead) * .005f
             * polarised(sourceNow(live, lead.source), routePolarity(lead), sourceIsUnipolar(lead.source));
    }

    // Turns the wheel on a lead's tip into depth, as it does on the rack's own rings.
    void nudgeDepth(const Lead& lead, float by)
    {
        if (auto* parameter = routes.getParameter(juce::String(sourcePrefixes[lead.source]) + "depth_"
                                                   + juce::String(lead.slot)))
        {
            const auto wanted = juce::jlimit(-100.f, 100.f, routeDepth(lead) + by);
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost(parameter->convertTo0to1(wanted));
            parameter->endChangeGesture();
        }
    }

    // Where the header's input socket sits, left of the nameplate.
    juce::Point<float> inputPoint() const
    {
        return { static_cast<float>(plate.getRight() - 342), static_cast<float>(plate.getY() + 32) };
    }

    // The plate, while it rests open; empty while it moves.
    juce::Rectangle<float> restingPlate() const
    {
        return phase == Phase::idle && presence >= .999f ? plate.toFloat() : juce::Rectangle<float>();
    }

    // The knob in this window for a parameter id, if it has one.
    juce::Slider* knobFor(const juce::String& id) const
    {
        for (const auto& tile : tiles)
            for (int copy = 0; copy < rack::cartridgeCopies; ++copy)
                if (auto* slider = dynamic_cast<juce::Slider*>(tile->findChildWithID(rack::copyPrefix(copy) + id)))
                    return slider;
        return nullptr;
    }

    void paintPlate(juce::Graphics& g) const
    {
        juce::DropShadow(juce::Colours::black.withAlpha(.9f), 34, { 0, 14 }).drawForRectangle(g, plate.reduced(8));
        art.drawInspector(g, plate, type);
        // The card's input comes out here: an IN socket in the header, mounted with the plate.
        if (type < modules.size())
        {
            const auto socket = inputPoint();
            paintPanelSocket(g, socket, 14.f, 1.f, false);
            g.setFont(font(9.f, true));
            g.setColour(CartridgeImages::panelText(type).withAlpha(.7f));
            g.drawText("IN", juce::Rectangle<float>(20.f, 10.f).withCentre(socket.translated(0, -13.f)), juce::Justification::centred);
        }
        if (grid.getHeight() > view.getHeight())
        {
            // A long panel scrolls inside a sunken window cut into the plate, so its controls stay on the card.
            const auto well = view.getBounds().toFloat().expanded(7, 6);
            g.setColour(juce::Colours::black.withAlpha(.22f));
            g.fillRoundedRectangle(well, 7);
            g.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(.5f), 0, well.getY(),
                                                   juce::Colours::transparentBlack, 0, well.getY() + 12, false));
            g.fillRoundedRectangle(well, 7);
            g.setGradientFill(juce::ColourGradient(juce::Colours::transparentBlack, 0, well.getBottom() - 12,
                                                   juce::Colours::black.withAlpha(.45f), 0, well.getBottom(), false));
            g.fillRoundedRectangle(well, 7);
            g.setColour(juce::Colours::black.withAlpha(.6f));
            g.drawRoundedRectangle(well, 7, 1);
            g.setColour(juce::Colours::white.withAlpha(.14f));
            g.drawLine(well.getX() + 7, well.getBottom() + 1, well.getRight() - 7, well.getBottom() + 1, 1);
        }
    }

    // Opens out of `origin`, the card that was clicked (in this component's coordinates): the panel grows
    // from it to full size with a springy overshoot while the room dims, then its controls rise in one by one
    // and every knob runs its power-on sweep.
    // Fades in while sliding up a few pixels; its controls are simply there.
    void open(Area)
    {
        phase = Phase::opening;
        started = juce::Time::getMillisecondCounterHiRes();
        if (getPeer() == nullptr)
        {
            settle();
            return;
        }
        apply(0.f);
    }

    // Folds the panel back into its card, then calls `done`.
    void dismiss(std::function<void()> done)
    {
        onDismissed = std::move(done);
        if (getPeer() == nullptr || phase == Phase::closing)
        {
            finishDismiss();
            return;
        }
        phase = Phase::closing;
        started = juce::Time::getMillisecondCounterHiRes();
    }

    // Echolot keeps its two sides apart: Time, Note, Timing and Feedback for the left and again for the right each get
    // a block of their own, with Link between them, above the rest of the controls.
    void arrangeSides(juce::AudioProcessorValueTreeState& state, const juce::String& prefix)
    {
        static constexpr std::array<const char*, 4> ids { "time", "note", "timing", "feedback" };
        static constexpr std::array<const char*, 4> captions { "Time", "Note", "Timing", "Feedback" };
        for (auto& tile : tiles)
        {
            const auto& id = tile->parameterId();
            bool placed = false;
            for (size_t k = 0; k < ids.size() && !placed; ++k)
            {
                if (id == prefix + ids[k])
                    leftTiles[k] = tile.get(), placed = true;
                else if (id == prefix + ids[k] + "_right")
                {
                    rightTiles[k] = tile.get();
                    tile->setCaption(captions[k]);
                    placed = true;
                }
            }
            if (id == prefix + "link")
                linkTile = tile.get(), placed = true;
            else if (id == prefix + "sync")
                syncTile = tile.get(), placed = true;
            if (!placed)
                mainTiles.push_back(tile.get());
        }
        const auto whole = linkTile != nullptr && syncTile != nullptr
            && std::all_of(leftTiles.begin(), leftTiles.end(), [](auto* tile) { return tile != nullptr; })
            && std::all_of(rightTiles.begin(), rightTiles.end(), [](auto* tile) { return tile != nullptr; });
        if (!whole)
        {
            // Not the layout we know: leave every control to the ordinary grid.
            linkTile = syncTile = nullptr;
            mainTiles.clear();
            return;
        }
        linkValue = state.getRawParameterValue(prefix + "link");
        linked = linkValue == nullptr || linkValue->load(std::memory_order_relaxed) >= .5f;
        syncValue = state.getRawParameterValue(prefix + "sync");
        synced = syncValue == nullptr || syncValue->load(std::memory_order_relaxed) >= .5f;
        grid.addAndMakeVisible(sides);
        sides.toBack();
    }

    // Dims what has no effect right now: the right side while it follows the left, Time while Sync counts in notes,
    // and Note and Timing while it counts in milliseconds.
    void showLinked()
    {
        for (size_t k = 0; k < leftTiles.size(); ++k)
        {
            const auto unused = (k == 0 ? synced : (k == 1 || k == 2) ? !synced : false);
            leftTiles[k]->setAlpha(unused ? .45f : 1.f);
            rightTiles[k]->setAlpha(linked || unused ? .45f : 1.f);
        }
        sides.set(leftBlock, rightBlock, linked);
    }

    void resized() override
    {
        leadTips.setBounds(getLocalBounds());
        leadTips.toFront(false);
        const auto split = linkTile != nullptr;
        const auto count = static_cast<int>(split ? mainTiles.size() : !arranged.empty() ? arranged.size() : tiles.size());
        // Up to six columns, so most panels fit in two rows without scrolling; a long panel (Grain) gets up to eight,
        // on a wider plate. A card with a layout of its own (Tonewheel, Slurry) keeps it.
        // Pigment's picture stands in a column of its own (see below), so its controls get a fixed five across
        // the room that leaves -- fourteen tiles in three rows, which is what lets the panel open without a
        // scrollbar. Left to the general rule it would have asked for six narrow columns beside the picture.
        auto columns = !arranged.empty() ? customColumns
                     : pigmentInstance >= 0 ? 5
                     : count > 18 ? juce::jlimit(6, 8, (count + 2) / 3) : juce::jlimit(3, 6, (count + 1) / 2);
        // No row of one. A panel whose tile count is one past a full row leaves its last control stranded on a
        // line of its own, and since a card's last two tiles are its Dry and Wet levels, that is exactly where
        // it lands: FERAL's thirteen tiles came out six, six and then Wet by itself under Dry. One column
        // narrower is enough to fix every such case (thirteen becomes five, five and three), and a count that
        // is one past a full row at one width cannot be one past a full row at the next width down unless the
        // row is two wide, which the floor of three prevents. Cards with a layout of their own keep it.
        if (arranged.empty() && pigmentInstance < 0 && count > columns && count % columns == 1 && columns > 3)
            --columns;
        const auto rows = (count + columns - 1) / columns;
        // Three rows (Tonewheel) sit a little closer so the panel still fits without scrolling.
        const auto dense = arranged.size() > 10;
        const int rowHeight = dense ? 92 : 108, rowSpacing = dense ? 8 : 15;
        // The two sides' blocks: a title row, then two rows of controls (see arrangeSides).
        const int sidesHeight = 24 + 2 * rowHeight + 4 + 4;
        const auto gridHeight = (split ? sidesHeight + rowSpacing : 0) + rows * rowHeight + juce::jmax(0, rows - 1) * rowSpacing;
        plateArt.clear();
        const auto room = getLocalBounds().reduced(17, 11);
        // The plate keeps its proportions for short panels and grows taller, up to the room it has, for long ones.
        const auto plateWidth = juce::jmin(room.getWidth(), pigmentInstance >= 0 ? 800
                                                           : 640 + 105 * juce::jmax(0, columns - 6));
        const auto extras = (delayInstance >= 0 ? 60 : 0) + (stretchInstance >= 0 ? 84 : 0) + (response != nullptr ? responseHeight(dense) : 0);
        const auto needed = 16 + 64 + 4 + extras + 8 + gridHeight + 5 + 21;
        plate = art.fitInspector(room.withSizeKeepingCentre(plateWidth, juce::jmin(369, room.getHeight())), type);
        if (needed > plate.getHeight())
            plate = room.withSizeKeepingCentre(plateWidth, juce::jmin(needed, room.getHeight()));

        auto area = plate.reduced(25, 0).withTrimmedTop(16).withTrimmedBottom(21);
        auto heading = area.removeFromTop(38).reduced(19, 0);
        // Centred in the plate's 64 px header band (see retro::inspectorPlate).
        const auto headingY = plate.getY() + 32;
        heading.translate(0, headingY - heading.getCentreY());
        close.setBounds(heading.removeFromRight(30).withSizeKeepingCentre(30, 30));
        if (active != nullptr)
            lampArea = heading.removeFromLeft(22).withSizeKeepingCentre(12, 12);
        captionArea = heading.withTrimmedLeft(4);

        // Everything below starts clear of the plate's 64 px header band, leaving room for the rim of the sunken
        // scroll window (drawn 6 px outside the viewport) so it never cuts into the header's finish.
        constexpr int headerBand = 64, wellRim = 8;
        area.setTop(plate.getY() + headerBand + 4);
        if (delayInstance >= 0)
            envelope.setBounds(area.removeFromTop(96).reduced(4, 3));
        if (stretchInstance >= 0)
            map.setBounds(area.removeFromTop(84).reduced(4, 3));
        if (response != nullptr)
            response->setBounds(area.removeFromTop(responseHeight(dense)).reduced(4, 3));
        if (whiplashBand != nullptr)
            whiplashBand->setBounds(area.removeFromTop(dense ? 92 : 112).reduced(4, 3));
        // The picture used to be a band across the whole width of the plate, 186 px of it, which left the
        // controls below the fold: the panel opened on a photograph and a scrollbar, and the knobs you came for
        // were the part you had to go looking for. It now stands in a column down the left, a little under a
        // third of the width, beside the controls rather than on top of them. Its height is the window's, set
        // once the window is placed, so the two always end level.
        // The stereo fields take the same column for the same reason, and gain more by it than the photograph
        // does: Sway's picture runs frequency up its height, so a tall box is the shape it wanted all along,
        // and a half disc in a letterboxed band across the top is mostly empty band.
        const auto wantsColumn = photograph != nullptr || stereoField != nullptr;
        const auto pictureColumn = wantsColumn
                                 ? area.removeFromLeft(juce::roundToInt(static_cast<float>(area.getWidth()) * .3f))
                                 : juce::Rectangle<int>();
        area.removeFromTop(wellRim);
        // A scrolling window also keeps clear of the trim along the plate's bottom edge.
        if (gridHeight >= area.getHeight())
            area.removeFromBottom(5);
        if (gridHeight < area.getHeight())
            area = area.withSizeKeepingCentre(area.getWidth(), gridHeight);
        view.setBounds(area);
        const auto column = pictureColumn.withTrimmedRight(10).withY(area.getY()).withHeight(area.getHeight());
        if (photograph != nullptr)
            photograph->setBounds(column);
        if (stereoField != nullptr)
            stereoField->setBounds(column);
        const int gutter = gridHeight > view.getHeight() ? view.getScrollBarThickness() : 0;
        grid.setSize(view.getWidth() - gutter, gridHeight);
        auto top = 0;
        if (split)
        {
            const auto width = grid.getWidth();
            constexpr int gap = 8;
            const auto linkWidth = juce::jmax(96, width / 6);
            const auto blockWidth = (width - linkWidth - 2 * gap) / 2;
            const auto leftArea = juce::Rectangle<int>(0, 0, blockWidth, sidesHeight);
            const auto rightArea = juce::Rectangle<int>(width - blockWidth, 0, blockWidth, sidesHeight);
            const auto place = [rowHeight](const std::array<ParameterTile*, 4>& block, juce::Rectangle<int> area)
            {
                const auto inner = area.reduced(6, 0).withTrimmedTop(24);
                for (size_t k = 0; k < block.size(); ++k)
                {
                    const auto column = static_cast<int>(k % 2), row = static_cast<int>(k / 2);
                    const auto cell = inner.getWidth() / 2;
                    block[k]->setBounds(inner.getX() + column * cell + 2, inner.getY() + row * (rowHeight + 4),
                                        cell - 4, rowHeight);
                }
            };
            place(leftTiles, leftArea);
            place(rightTiles, rightArea);
            // Sync (one switch for both sides) on the controls' first row, Link beneath it.
            const auto middle = leftArea.getRight() + gap;
            syncTile->setBounds(middle, 24, linkWidth, rowHeight);
            linkTile->setBounds(middle, 24 + rowHeight + 4, linkWidth, rowHeight);
            leftBlock = leftArea.toFloat();
            rightBlock = rightArea.toFloat();
            sides.setBounds(grid.getLocalBounds());
            showLinked();
            top = sidesHeight + rowSpacing;
        }
        const auto laid = split ? mainTiles : !arranged.empty() ? arranged : plainTiles();
        for (size_t i = 0; i < laid.size(); ++i)
        {
            if (laid[i] == nullptr)
                continue;
            const auto index = static_cast<int>(i);
            const auto column = index % columns;
            const auto left = grid.getWidth() * column / columns;
            const auto right = grid.getWidth() * (column + 1) / columns;
            laid[i]->setBounds(left + 3, top + (index / columns) * (rowHeight + rowSpacing),
                               right - left - 6, rowHeight);
        }
    }

    static int responseHeight(bool dense) { return dense ? 90 : 118; }

    // Every tile, for a panel that has no blocks of its own.
    std::vector<ParameterTile*> plainTiles() const
    {
        std::vector<ParameterTile*> all;
        for (const auto& tile : tiles)
            all.push_back(tile.get());
        return all;
    }

    juce::TextButton close { "Close" };

    // The same three callbacks the card's own screen gets, so dropping a photograph on the big view works too.
    // Where the panel's WHIPLASH screen reads the live program from, so its bar shows the card running.
    void setWhiplashSource(std::function<WhiplashPreview()> feed)
    {
        if (whiplashBand != nullptr)
            whiplashBand->setSource(std::move(feed));
    }

    void setPigmentSources(std::function<PigmentPicture()> picture, std::function<PigmentDna()> held,
                           std::function<void(const PigmentDna&)> dropped)
    {
        if (photograph == nullptr)
            return;
        photograph->source = std::move(picture);
        photograph->dna = std::move(held);
        photograph->onDna = std::move(dropped);
    }

    void setHovered(std::optional<Lead> lead)
    {
        const auto same = (!hovered && !lead)
                       || (hovered && lead && hovered->knob == lead->knob && hovered->slot == lead->slot
                           && hovered->source == lead->source);
        if (same)
            return;
        hovered = lead;
        repaint();
    }

    void refresh(EditorModel& model)
    {
        live = model.modulationActivity();
        // Only the rings whose marker actually moved are redrawn: a panel full of tiles repainted every frame
        // for a marker that has not moved is the kind of cost that shows up as a sluggish editor.
        {
            // A ring is redrawn when its live marker moves, and also when the route's own depth or polarity
            // changes -- the wheel on a lead's tip moves the two ends of the arc without moving the marker, so a
            // check on the marker alone left the wheel doing nothing on screen until something else repainted
            // the window (taking the pointer off the tip, say, which is when the new range finally appeared).
            // The knob's own setting counts too: the arc is drawn from where the knob sits.
            std::map<std::pair<juce::Slider*, int>, Marker> moved;
            for (const auto& lead : leads())
            {
                const std::pair key { lead.knob, lead.slot };
                const Marker now { liveOffset(lead), routeDepth(lead), routePolarity(lead),
                                   static_cast<float>(lead.knob->valueToProportionOfLength(lead.knob->getValue())) };
                moved[key] = now;
                const auto was = markers.find(key);
                if (was == markers.end() || was->second.differsFrom(now))
                    if (const auto* tile = lead.knob->getParentComponent())
                        repaint(getLocalArea(tile, tile->getLocalBounds().toFloat()).getSmallestIntegerContainer());
            }
            markers = std::move(moved);
        }
        // Leads present when the window opens are simply there; one that appears while it is open is timed in.
        {
            std::map<std::pair<juce::Slider*, juce::uint32>, double> next;
            const auto animate = phase == Phase::idle && getPeer() != nullptr && knownLeads;
            for (const auto& [slider, colour] : routedKnobs())
            {
                const std::pair key { slider, colour.getARGB() };
                const auto found = leadBirth.find(key);
                next[key] = found != leadBirth.end() ? found->second
                          : animate ? juce::Time::getMillisecondCounterHiRes() + leadDelay * 1000.0 : 0.0;
            }
            leadBirth = std::move(next);
            knownLeads = knownLeads || phase == Phase::idle;
        }
        // Redraw the breakout when a route changes or the panel scrolls.
        auto signature = static_cast<double>(view.getViewPositionY());
        for (const auto& [slider, colour] : routedKnobs())
            signature = signature * 31.0 + static_cast<double>(reinterpret_cast<std::uintptr_t>(slider) % 9973) + colour.getARGB() % 101;
        if (std::exchange(routeSignature, signature) != signature)
            repaint();
        if (delayInstance >= 0)
        {
            envelope.update(model.delayPreview(delayInstance));
            if (linkValue != nullptr && syncValue != nullptr)
            {
                const auto nowLinked = linkValue->load(std::memory_order_relaxed) >= .5f;
                const auto nowSynced = syncValue->load(std::memory_order_relaxed) >= .5f;
                if (std::exchange(linked, nowLinked) != nowLinked || std::exchange(synced, nowSynced) != nowSynced)
                    showLinked();
            }
        }
        if (stretchInstance >= 0)
            map.update(model.stretchPreview(stretchInstance));
        if (photograph != nullptr)
            photograph->repaint();
        if (response != nullptr)
            response->update();
        if (active != nullptr)
        {
            const auto newState = active->load(std::memory_order_relaxed) >= .5f;
            if (std::exchange(engaged, newState) != newState)
                repaint(lampArea);
        }
    }

private:
    enum class Phase { idle, opening, closing };

    std::vector<std::pair<juce::Slider*, juce::Colour>> routedKnobs() const
    {
        std::vector<std::pair<juce::Slider*, juce::Colour>> result;
        for (const auto& lead : leads())
            result.emplace_back(lead.knob, lead.colour);
        return result;
    }

    // The knobs in this window that a live route drives, with the colour of its source.
    std::vector<Lead> leads() const
    {
        std::vector<Lead> result;
        for (size_t s = 0; s < sourcePrefixes.size(); ++s)
        {
            const juce::String prefix(sourcePrefixes[s]);
            if (const auto* on = routes.getRawParameterValue(prefix + "active"); on != nullptr && on->load() < .5f)
                continue;
            for (int slot = 1; slot <= 4; ++slot)
            {
                const auto suffix = juce::String(slot);
                const auto* target = routes.getRawParameterValue(prefix + "target_" + suffix);
                const auto* depth = routes.getRawParameterValue(prefix + "depth_" + suffix);
                const auto* active = routes.getRawParameterValue(prefix + "active_" + suffix);
                const auto* copy = routes.getRawParameterValue(prefix + "copy_" + suffix);
                if (target == nullptr || depth == nullptr || depth->load() == 0 || (active != nullptr && active->load() < .5f))
                    continue;
                const auto t = juce::roundToInt(target->load());
                if (t <= 0 || t >= static_cast<int>(modulationKnobs.size()))
                    continue;
                // A route drives one copy of the effect; this window shows the other copies' knobs when it isn't that one.
                const auto routed = copy != nullptr ? juce::roundToInt(copy->load()) : 0;
                if (auto* slider = knobFor(modulationKnobs[static_cast<size_t>(t)]);
                    slider != nullptr && rack::copyOfId(slider->getComponentID()) == routed)
                    result.push_back({ slider, juce::Colour(sourceColours[s]), s, slot });
            }
        }
        return result;
    }

    // Where a lead ends at its knob, in the window's own coordinates, when it is fully run out and in view.
    std::optional<juce::Point<float>> leadEnd(const Lead& lead, std::map<juce::Slider*, int>& seen) const
    {
        const auto* tile = lead.knob->getParentComponent();
        const auto* parameterTile = dynamic_cast<const ParameterTile*>(tile);
        if (parameterTile == nullptr)
            return std::nullopt;
        auto knob = const_cast<ParameterTile*>(parameterTile)->knob();
        if (knob.isEmpty())
            return std::nullopt;
        const auto end = getLocalPoint(tile, knob.getCentre() + juce::Point<float>(.94f, -.34f) * (knob.getWidth() * .5f + 8.f))
                       + juce::Point<float>(0, 3.f * static_cast<float>(seen[lead.knob]++));
        if (!view.getBounds().toFloat().contains(end))
            return std::nullopt;
        return end;
    }

    // Pulls a route's cable out: the route is left patched to nothing, as unplugging it in the rack does.
    void pullOut(const Lead& lead)
    {
        if (auto* parameter = routes.getParameter(juce::String(sourcePrefixes[lead.source]) + "target_" + juce::String(lead.slot)))
        {
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost(0.f);
            parameter->endChangeGesture();
        }
    }

    // A plug held in the hand: which lead, where the pointer is, and whether it is far enough from its knob that
    // letting go takes it out.
    struct Held
    {
        Lead lead;
        juce::Point<float> at;
        bool off = false;   // far enough from its knob that letting go takes it out
        bool over = false;  // over another knob, so letting go moves it there
    };

    // How far a plug has to be dragged from its knob before letting go pulls it out. Short enough that a flick
    // of the wrist does it, long enough that the click-and-wobble of setting the depth does not.
    static constexpr float pullDistance = 16.f;

    bool heldLead(const Lead& lead) const
    {
        return dragged && dragged->lead.knob == lead.knob && dragged->lead.source == lead.source
            && dragged->lead.slot == lead.slot;
    }

    void beginDrag(const Lead& lead, juce::Point<float> at)
    {
        dragged = Held { lead, at, false };
        repaint();
    }

    void dragTo(juce::Point<float> at)
    {
        if (!dragged)
            return;
        dragged->at = at;
        std::map<juce::Slider*, int> seen;
        const auto anchor = leadEnd(dragged->lead, seen);
        // Over another knob the plug is going somewhere, not coming out, so it is not drawn as loose.
        dragged->over = targetUnder(at).has_value();
        dragged->off = !dragged->over && (!anchor || anchor->getDistanceFrom(at) > pullDistance);
        repaint();
    }

    // The same three endings the deck gives a plug (see PatchCables::mouseUp): dropped on another knob it moves
    // there, dropped in the open it comes out, dropped back where it was nothing happens -- so a plug nudged by
    // accident goes back into its own socket.
    void endDrag(juce::Point<float> at)
    {
        const auto held = std::exchange(dragged, std::nullopt);
        repaint();
        if (!held)
            return;
        if (const auto moved = targetUnder(at))
        {
            if (moved->second == held->lead.knob)
                return;
            const auto copy = rack::copyOfId(moved->second->getComponentID());
            // One cable per knob, as on the deck: the plug stays where it was rather than taking a knob that
            // another modulator already drives.
            if (occupied(moved->first, copy, held->lead))
                return;
            patchTo(held->lead, moved->first, copy);
            return;
        }
        if (held->off)
            pullOut(held->lead);
    }

    // Which modulation target a point in this window is over, with the knob that answers for it.
    std::optional<std::pair<int, juce::Slider*>> targetUnder(juce::Point<float> at) const
    {
        for (int t = 1; t < static_cast<int>(modulationKnobs.size()); ++t)
            if (auto* slider = knobFor(modulationKnobs[static_cast<size_t>(t)]))
                if (auto* tile = dynamic_cast<ParameterTile*>(slider->getParentComponent()))
                {
                    const auto area = getLocalArea(tile, tile->knob());
                    if (!area.isEmpty() && view.getBounds().toFloat().contains(area.getCentre())
                        && area.expanded(5.f).contains(at))
                        return std::make_pair(t, slider);
                }
        return std::nullopt;
    }

    // Is some other route already driving this knob on this copy of the card?
    bool occupied(int target, int copy, const Lead& by) const
    {
        for (size_t s = 0; s < sourcePrefixes.size(); ++s)
            for (int slot = 1; slot <= 4; ++slot)
            {
                if (s == by.source && slot == by.slot)
                    continue;
                const juce::String prefix(sourcePrefixes[s]);
                const auto suffix = juce::String(slot);
                const auto* at = routes.getRawParameterValue(prefix + "target_" + suffix);
                const auto* which = routes.getRawParameterValue(prefix + "copy_" + suffix);
                if (at != nullptr && juce::roundToInt(at->load(std::memory_order_relaxed)) == target
                    && (which == nullptr ? 0 : juce::roundToInt(which->load(std::memory_order_relaxed))) == copy)
                    return true;
            }
        return false;
    }

    // Moves a route to another knob: the copy first, so the cable is never briefly patched to the right knob on
    // the wrong card.
    void patchTo(const Lead& lead, int target, int copy)
    {
        const juce::String prefix(sourcePrefixes[lead.source]);
        const auto suffix = juce::String(lead.slot);
        const auto write = [this](const juce::String& id, float wanted)
        {
            if (auto* parameter = routes.getParameter(id))
            {
                parameter->beginChangeGesture();
                parameter->setValueNotifyingHost(parameter->convertTo0to1(wanted));
                parameter->endChangeGesture();
            }
        };
        write(prefix + "copy_" + suffix, static_cast<float>(copy));
        write(prefix + "target_" + suffix, static_cast<float>(target));
    }

    // Sits over the whole window but takes the mouse only on the tip of a lead: drag it off the knob to pull it
    // out, as on the deck; a double-click, or right-click and Pull out, does it without the drag.
    class LeadTips final : public juce::Component
    {
    public:
        explicit LeadTips(CartridgeInspector& owner) : inspector(owner) { setComponentID("lead_tips"); }

        bool hitTest(int x, int y) override
        {
            return inspector.dragged.has_value() || tipAt({ static_cast<float>(x), static_cast<float>(y) }).has_value();
        }

        void mouseMove(const juce::MouseEvent& event) override
        {
            const auto lead = tipAt(event.position);
            setMouseCursor(lead ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
            inspector.setHovered(lead);
        }

        void mouseExit(const juce::MouseEvent&) override { inspector.setHovered(std::nullopt); }

        // The wheel on a tip sets that route's depth, which is how the two ends of the knob's ring are moved.
        void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override
        {
            if (const auto lead = tipAt(event.position))
                inspector.nudgeDepth(*lead, wheel.deltaY * 40.f);
        }

        void mouseDoubleClick(const juce::MouseEvent& event) override
        {
            if (const auto lead = tipAt(event.position))
                inspector.pullOut(*lead);
        }

        void mouseDrag(const juce::MouseEvent& event) override { inspector.dragTo(event.position); }

        void mouseUp(const juce::MouseEvent& event) override { inspector.endDrag(event.position); }

        void mouseDown(const juce::MouseEvent& event) override
        {
            const auto lead = tipAt(event.position);
            if (lead && !event.mods.isPopupMenu())
            {
                inspector.beginDrag(*lead, event.position);
                return;
            }
            if (!lead)
                return;
            juce::PopupMenu menu;
            menu.addItem(1, "Pull out");
            menu.setLookAndFeel(&getLookAndFeel());
            menu.showMenuAsync(juce::PopupMenu::Options().withMousePosition(),
                [safe = juce::Component::SafePointer<LeadTips>(this), picked = *lead](int id)
                {
                    if (safe != nullptr && id == 1)
                        safe->inspector.pullOut(picked);
                });
        }

    private:
        std::optional<Lead> tipAt(juce::Point<float> at) const
        {
            if (inspector.phase != Phase::idle || inspector.presence < .999f)
                return std::nullopt;
            std::map<juce::Slider*, int> seen;
            for (const auto& lead : inspector.leads())
                if (const auto end = inspector.leadEnd(lead, seen); end && end->getDistanceFrom(at) < 9.f)
                    return lead;
            return std::nullopt;
        }

        CartridgeInspector& inspector;
    };

    static size_t moduleForPrefix(const juce::String& prefix)
    {
        const auto local = rack::withoutCopyPrefix(prefix);
        for (size_t i = 0; i < modules.size(); ++i)
            if (local == juce::String(modules[i].prefix) + "_")
                return i;
        return modules.size();
    }

    void tick()
    {
        if (phase == Phase::idle)
        {
            // Keep drawing while a new lead runs out.
            const auto now = juce::Time::getMillisecondCounterHiRes();
            if (std::any_of(leadBirth.begin(), leadBirth.end(), [now](const auto& entry)
                    { return entry.second > 0.0 && now < entry.second + leadRun * 1000.0 + 50.0; }))
                repaint();
            return;
        }
        const auto t = static_cast<float>((juce::Time::getMillisecondCounterHiRes() - started) * .001);
        if (phase == Phase::closing)
        {
            const auto u = juce::jlimit(0.f, 1.f, t / .16f);
            apply(1.f - u, 8.f * u);
            if (u >= 1.f)
                finishDismiss();
            return;
        }
        const auto u = juce::jlimit(0.f, 1.f, t / .2f);
        const auto eased = 1.f - (1.f - u) * (1.f - u) * (1.f - u);
        apply(eased, 12.f * (1.f - eased));
        if (u >= 1.f)
            settle();
    }

    // `opacity` fades the window and the room's dimming behind it; `lift` is how far below its place it sits.
    void apply(float opacity, float lift = 0.f)
    {
        presence = opacity;
        motion = juce::AffineTransform::translation(0.f, lift);
        dimming = opacity;
        for (auto* part : { static_cast<juce::Component*>(&close), static_cast<juce::Component*>(&view),
                            static_cast<juce::Component*>(&envelope), static_cast<juce::Component*>(&map) })
        {
            part->setTransform(motion);
            part->setAlpha(opacity);
        }
        repaint();
    }

    void settle()
    {
        phase = Phase::idle;
        motion = {};
        dimming = 1.f;
        presence = 1.f;
        for (auto* part : { static_cast<juce::Component*>(&close), static_cast<juce::Component*>(&view),
                            static_cast<juce::Component*>(&envelope), static_cast<juce::Component*>(&map) })
        {
            part->setTransform({});
            part->setAlpha(1.f);
        }
        for (auto& tile : tiles)
        {
            tile->setAlpha(1.f);
            tile->setTransform({});
            tile->setDrop(0.f);
            tile->setSweep(-1.f);
        }
        // The right side stays dimmed while it follows the left.
        if (linkTile != nullptr)
            showLinked();
        repaint();
    }

    void finishDismiss()
    {
        phase = Phase::idle;
        if (auto done = std::exchange(onDismissed, nullptr))
            juce::MessageManager::callAsync(std::move(done));
    }

    const CartridgeImages& art;
    juce::AudioProcessorValueTreeState& routes;
    double routeSignature = 0;
    // When each lead in the window started to run out (0 for leads that are simply there).
    std::map<std::pair<juce::Slider*, juce::uint32>, double> leadBirth;
    bool knownLeads = false;
    // What the sources are doing now, for the live markers on the rings, and the lead whose tip the pointer is on.
    ModulationActivity live;
    std::optional<Lead> hovered;
    // Where each live marker sat when it was last drawn, so a ring is redrawn only when its own marker moves.
    // What a ring looked like on the last frame: where the marker sat, and the three things that decide the arc
    // it sits on. Any of them changing is a reason to redraw that one tile.
    struct Marker
    {
        float at = 0.f;
        float depth = 0.f;
        int polarity = 0;
        float set = 0.f;

        bool differsFrom(const Marker& other) const
        {
            return std::abs(at - other.at) > .002f || std::abs(depth - other.depth) > .05f
                || polarity != other.polarity || std::abs(set - other.set) > .0005f;
        }
    };
    std::map<std::pair<juce::Slider*, int>, Marker> markers;
    std::optional<Held> dragged;
    static constexpr double leadDelay = .45, leadRun = .3;
    const size_t type;
    const int delayInstance, stretchInstance, pigmentInstance;
    std::unique_ptr<PigmentScreen> photograph;
    const juce::String caption;
    const std::atomic<float>* active;
    bool engaged = false;
    Area plate, captionArea, lampArea, source;
    EchoEnvelope envelope;
    std::unique_ptr<ResponseScreen> response;
    std::unique_ptr<KnobDrivenScreen> stereoField;
    std::unique_ptr<WhiplashScreen> whiplashBand;
    std::vector<ParameterTile*> arranged;
    int customColumns = 0;
    StretchMap map { false };
    PaintCache plateArt;
    juce::Component grid;
    juce::Viewport view;
    // Echolot's blocks (see arrangeSides): the controls of each side, Link, and the rest.
    SidesBackdrop sides;
    std::array<ParameterTile*, 4> leftTiles {}, rightTiles {};
    ParameterTile *linkTile = nullptr, *syncTile = nullptr;
    std::vector<ParameterTile*> mainTiles;
    const std::atomic<float> *linkValue = nullptr, *syncValue = nullptr;
    bool linked = true, synced = true;
    juce::Rectangle<float> leftBlock, rightBlock;
    std::vector<std::unique_ptr<ParameterTile>> tiles;
    Phase phase = Phase::idle;
    double started = 0;
    juce::AffineTransform motion;
    float dimming = 1.f, presence = 1.f;
    std::function<void()> onDismissed;
    LeadTips leadTips { *this };
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// A notice plate that drops down over the top of the rack instead of a system dialog: an amber lamp pulses
// beside the message, and it slides away again after a few seconds or when clicked.
class NoticePlate final : public juce::Component, private juce::Timer
{
public:
    NoticePlate()
    {
        setComponentID("notice");
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }

    void show(juce::String heading, juce::String message)
    {
        title = std::move(heading);
        text = std::move(message);
        setTitle(title);
        setDescription(text);
        shownAt = juce::Time::getMillisecondCounterHiRes();
        leaving = false;
        setVisible(true);
        toFront(false);
        if (auto* handler = getAccessibilityHandler())
            handler->postAnnouncement(title + ". " + text, juce::AccessibilityHandler::AnnouncementPriority::high);
        startTimer(3600);
        place();
    }

    void paint(juce::Graphics& g) override
    {
        const auto t = static_cast<float>((juce::Time::getMillisecondCounterHiRes() - shownAt) * .001);
        const auto glow = .55f + .45f * std::cos(t * juce::MathConstants<float>::twoPi * 1.6f);
        retro::notice(g, getLocalBounds(), title, text, glow);
    }

    void mouseUp(const juce::MouseEvent&) override { dismiss(); }

private:
    void timerCallback() override { dismiss(); }

    void dismiss()
    {
        stopTimer();
        if (getPeer() == nullptr)
        {
            setVisible(false);
            return;
        }
        if (!leaving)
        {
            leaving = true;
            leftAt = juce::Time::getMillisecondCounterHiRes();
        }
    }

    // Drops in on a spring from above, then rises out of view when leaving.
    void place()
    {
        if (!isVisible())
            return;
        const auto now = juce::Time::getMillisecondCounterHiRes();
        float drop = 0, opacity = 1;
        if (leaving)
        {
            const auto u = juce::jlimit(0.f, 1.f, static_cast<float>((now - leftAt) * .001) / .22f);
            drop = -u * u * static_cast<float>(getHeight() + 20);
            opacity = 1.f - u;
            if (u >= 1.f)
            {
                setVisible(false);
                setTransform({});
                return;
            }
        }
        else if (getPeer() != nullptr)
        {
            const auto u = juce::jlimit(0.f, 1.f, static_cast<float>((now - shownAt) * .001) / .38f);
            drop = -(1.f - easeOutBack(u)) * static_cast<float>(getHeight() + 20);
            opacity = juce::jmin(1.f, u * 3.f);
        }
        setTransform(juce::AffineTransform::translation(0, drop));
        setAlpha(opacity);
        repaint();
    }

    juce::String title, text;
    double shownAt = 0, leftAt = 0;
    bool leaving = false;
    juce::VBlankAttachment frames { this, [this] { place(); } };
};

constexpr int editorDesignWidth = 1160, editorDesignHeight = 688;

// The Tape Stop key: a chunky transport key with a red lamp. Pressing it latches the stop; pressing again starts
// the tape. Held MIDI notes and automation stop the tape too.
class TransportKey final : public juce::Button
{
public:
    TransportKey() : juce::Button("Tape Stop")
    {
        setComponentID("tape_stop");
        setClickingTogglesState(true);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        setMouseClickGrabsKeyboardFocus(false);
    }

    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto stopped = getToggleState();
        auto area = getLocalBounds().toFloat().reduced(1.f);
        // The key sits a little lower while latched, like a pressed transport key.
        const auto sink = stopped || down ? 1.5f : 0.f;
        g.setColour(juce::Colours::black.withAlpha(.55f));
        g.fillRoundedRectangle(area.translated(0, 2.f), 5);
        area = area.withTrimmedBottom(2.f).translated(0, sink);
        juce::ColourGradient face(juce::Colour(over ? 0xff4a4e53 : 0xff3d4146), 0, area.getY(),
                                  juce::Colour(0xff1b1d20), 0, area.getBottom(), false);
        g.setGradientFill(face);
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::white.withAlpha(stopped ? .06f : .16f));
        g.drawHorizontalLine(juce::roundToInt(area.getY() + 1), area.getX() + 4, area.getRight() - 4);
        g.setColour(juce::Colours::black.withAlpha(.8f));
        g.drawRoundedRectangle(area, 5, 1);

        // Lamp, square stop symbol and caption.
        auto inner = area.reduced(8, 5);
        const auto lamp = inner.removeFromLeft(9).withSizeKeepingCentre(9, 9);
        const juce::Colour red(0xffff4436);
        if (stopped)
        {
            g.setColour(red.withAlpha(.3f));
            g.fillEllipse(lamp.expanded(3));
        }
        g.setColour(stopped ? red : juce::Colour(0xff40201d));
        g.fillEllipse(lamp);
        g.setColour(juce::Colours::white.withAlpha(stopped ? .6f : .15f));
        g.fillEllipse(lamp.withSizeKeepingCentre(3, 3).translated(-1, -1.5f));
        inner.removeFromLeft(6);
        const auto symbol = inner.removeFromLeft(9).withSizeKeepingCentre(8, 8);
        g.setColour(cream.withAlpha(.9f));
        g.fillRect(symbol);
        inner.removeFromLeft(5);
        g.setFont(font(11.5f, true));
        g.drawText(stopped ? "START" : "STOP", inner, juce::Justification::centredLeft);
    }
};

// The Bypass key: a latching key with an amber lamp beside the Tape Stop key. Pressed, the effects step aside for the
// dry signal (a short crossfade, not the tape slowing down).
class BypassKey final : public juce::Button
{
public:
    BypassKey() : juce::Button("Bypass")
    {
        setComponentID("bypass");
        setClickingTogglesState(true);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        setMouseClickGrabsKeyboardFocus(false);
    }

    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto engaged = getToggleState();
        auto area = getLocalBounds().toFloat().reduced(1.f);
        const auto sink = engaged || down ? 1.5f : 0.f;
        g.setColour(juce::Colours::black.withAlpha(.55f));
        g.fillRoundedRectangle(area.translated(0, 2.f), 5);
        area = area.withTrimmedBottom(2.f).translated(0, sink);
        juce::ColourGradient face(juce::Colour(over ? 0xff4a4e53 : 0xff3d4146), 0, area.getY(),
                                  juce::Colour(0xff1b1d20), 0, area.getBottom(), false);
        g.setGradientFill(face);
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::white.withAlpha(engaged ? .06f : .16f));
        g.drawHorizontalLine(juce::roundToInt(area.getY() + 1), area.getX() + 4, area.getRight() - 4);
        g.setColour(juce::Colours::black.withAlpha(.8f));
        g.drawRoundedRectangle(area, 5, 1);

        auto inner = area.reduced(8, 5);
        const auto lamp = inner.removeFromLeft(9).withSizeKeepingCentre(9, 9);
        const juce::Colour amber(0xffffb347);
        if (engaged)
        {
            g.setColour(amber.withAlpha(.3f));
            g.fillEllipse(lamp.expanded(3));
        }
        g.setColour(engaged ? amber : juce::Colour(0xff40301b));
        g.fillEllipse(lamp);
        g.setColour(juce::Colours::white.withAlpha(engaged ? .6f : .15f));
        g.fillEllipse(lamp.withSizeKeepingCentre(3, 3).translated(-1, -1.5f));
        inner.removeFromLeft(6);
        g.setFont(font(11.5f, true));
        g.setColour(cream.withAlpha(engaged ? .95f : .8f));
        g.drawText("BYPASS", inner, juce::Justification::centredLeft);
    }
};

// The master section along the bottom of the deck: the Tape Stop key, the patch bay with a jack for each
// modulation source, then input and output trims, stereo width, the global pitch shift (semitones and cents on one
// display), the generations of tape copying and the dry/wet mix, shown as glowing digital readouts like the display
// of a video recorder. Drag a readout up or down (or turn the wheel over it) to change it; double-click returns it to
// its default. On the pitch display the left part sets semitones and the right part cents.
class MasterStrip final : public juce::Component
{
public:
    static constexpr size_t jackCount = 9;
    static constexpr std::array<const char*, jackCount> jackNames { "LFO 1", "LFO 2", "MACRO", "ENV", "SEQ", "X", "Y", "SHAPE", "SHAPE 2" };
    static constexpr std::array<const char*, jackCount> jackIds { "lfo_1_jack", "lfo_2_jack", "macro_jack", "env_jack",
                                                                  "seq_jack", "xy_x_jack", "xy_y_jack", "shape_jack", "shape2_jack" };

    explicit MasterStrip(juce::AudioProcessorValueTreeState& state)
    {
        setComponentID("master_strip");
        setTitle("Master controls");
        for (size_t i = 0; i < jackMarkers.size(); ++i)
        {
            // Empty markers that only hold each socket's place; the patch cable layer handles the mouse.
            jackMarkers[i].setComponentID(jackIds[i]);
            jackMarkers[i].setInterceptsMouseClicks(false, false);
            addAndMakeVisible(jackMarkers[i]);
        }
        patches.setComponentID("open_modulation_manager_key");
        patches.setTitle("Modulation manager");
        patches.setTooltip("Every cable in the rack on one page: which knob, how deep, which way.");
        styleButton(patches, ButtonFace::patchList);
        addAndMakeVisible(patches);
        for (size_t i = 0; i < displays.size(); ++i)
        {
            const auto& entry = entries[i];
            auto& display = displays[i];
            const auto id = juce::String(entry.id);
            auto* parameter = state.getParameter(id);
            jassert(parameter != nullptr);
            display.entry = &entry;
            display.seed = static_cast<int>(i);
            display.setComponentID("master_" + id);
            display.setTitle(parameter->getName(100));
            display.setSliderStyle(juce::Slider::RotaryVerticalDrag);
            display.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
            display.setMouseDragSensitivity(220);
            display.setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
            addAndMakeVisible(display);
            display.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state, id, display);
            display.setDoubleClickReturnValue(true, parameter->convertFrom0to1(parameter->getDefaultValue()));
        }
    }

    // The key that opens the modulation manager, at the end of the patch bay: what the bay is holding, listed.
    juce::TextButton patches;

    // Where each patch jack's socket is, in this component's coordinates.
    juce::Rectangle<float> jack(size_t index) const { return jackMarkers[index].getBounds().toFloat(); }

    // A jack's whole tile in the patch bay (name, lamp and socket): clicking anywhere on it opens the source.
    juce::Rectangle<float> jackTile(size_t index) const
    {
        const auto bay = jackArea.toFloat();
        return juce::Rectangle<float>(share(), bay.getHeight()).withCentre({ jack(index).getCentreX(), bay.getCentreY() });
    }

    // The sources' activity for the lamps above the jacks.
    void setActivity(const ModulationActivity& now)
    {
        activity = now;
        repaint(jackArea.withTrimmedBottom(18));
    }

    // Highlights the jack whose panel is open in the MOD drawer (-1 for none).
    void setOpenSource(int source)
    {
        if (std::exchange(openSource, source) != source)
            repaint(jackArea);
    }

    void paint(juce::Graphics& g) override
    {
        // Patch bay: a recessed plate with a socket per source, its name and a small sign of what it is doing.
        const auto bay = jackArea.toFloat();
        g.setColour(juce::Colours::black.withAlpha(.45f));
        g.fillRoundedRectangle(bay, 5);
        g.setColour(juce::Colours::white.withAlpha(.07f));
        g.drawRoundedRectangle(bay.translated(0, 1).reduced(.5f), 5, 1);
        // X and Y are one pad: a shared plate in the pad's two colours holds their columns together.
        {
            const auto columnOf = [this, &bay](size_t i)
            {
                return juce::Rectangle<float>(share(), bay.getHeight()).withCentre({ jack(i).getCentreX(), bay.getCentreY() });
            };
            const auto group = columnOf(5).getUnion(columnOf(6)).reduced(1.f, 1.f);
            const juce::Colour gold(0xffe6c15a), mint(0xff8ff5c4);
            g.setGradientFill(juce::ColourGradient(gold.withAlpha(.1f), group.getX(), 0, mint.withAlpha(.1f), group.getRight(), 0, false));
            g.fillRoundedRectangle(group, 5);
            g.setGradientFill(juce::ColourGradient(gold.withAlpha(.55f), group.getX(), 0, mint.withAlpha(.55f), group.getRight(), 0, false));
            g.drawRoundedRectangle(group.reduced(.5f), 5, 1.2f);
        }
        for (size_t i = 0; i < jackNames.size(); ++i)
        {
            const auto socket = jack(i);
            const auto column = juce::Rectangle<float>(share(), bay.getHeight()).withCentre({ socket.getCentreX(), bay.getCentreY() });
            if (static_cast<int>(i) == openSource)
            {
                g.setColour(juce::Colour(0xff2a3a44).withAlpha(.9f));
                g.fillRoundedRectangle(column.reduced(1.5f, 1.5f), 4);
            }
            g.setFont(font(9.f, true));
            g.setColour(cream.withAlpha(.65f));
            g.drawText(jackNames[i], column.withHeight(11).translated(0, 1), juce::Justification::centred);
            paintIndicator(g, i, column.withY(bay.getY() + 12).withHeight(7).reduced(8, 0));
            juce::ColourGradient nut(juce::Colour(0xffd9dde1), socket.getX(), socket.getY(),
                                     juce::Colour(0xff55595e), socket.getRight(), socket.getBottom(), false);
            g.setGradientFill(nut);
            g.fillEllipse(socket);
            g.setColour(juce::Colours::black.withAlpha(.7f));
            g.drawEllipse(socket, .8f);
            g.setColour(juce::Colour(0xff060708));
            g.fillEllipse(socket.reduced(4.f));
        }
        // A short bridge between the X and Y sockets.
        const auto x = jack(5), y = jack(6);
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xffe6c15a).withAlpha(.7f), x.getRight(), 0,
                                               juce::Colour(0xff8ff5c4).withAlpha(.7f), y.getX(), 0, false));
        g.fillRoundedRectangle(juce::Rectangle<float>(y.getX() - x.getRight(), 2.f).withCentre({ (x.getRight() + y.getX()) * .5f, x.getCentreY() }), 1);
    }

    void resized() override
    {
        auto strip = getLocalBounds();
        jackArea = strip.removeFromLeft(42 * static_cast<int>(jackCount) + 10);
        for (size_t i = 0; i < jackMarkers.size(); ++i)
            jackMarkers[i].setBounds(juce::Rectangle<float>(14, 14).withCentre(
                { static_cast<float>(jackArea.getX()) + 5.f + share() * (static_cast<float>(i) + .5f),
                  static_cast<float>(jackArea.getBottom()) - 9.f }).toNearestInt());

        // The manager key sits between the last jack and the first readout, inside the bay's own gap rather than
        // crowding either side.
        patches.setBounds(strip.removeFromLeft(46).reduced(5, 6));
        // The readouts share what is left equally, one per control (semitones and cents each have their own).
        const auto area = strip.withTrimmedLeft(7);
        constexpr int gap = 7;
        const auto count = static_cast<int>(displays.size());
        const auto width = static_cast<float>(area.getWidth() - gap * (count - 1)) / static_cast<float>(count);
        auto x = static_cast<float>(area.getX());
        for (auto& display : displays)
        {
            display.setBounds(juce::Rectangle<float>(x, static_cast<float>(area.getY()), width,
                                                     static_cast<float>(area.getHeight())).toNearestInt());
            x += width + gap;
        }
    }

private:
    float share() const { return static_cast<float>(jackArea.getWidth() - 10) / static_cast<float>(jackCount); }

    void paintIndicator(juce::Graphics& g, size_t source, juce::Rectangle<float> area) const
    {
        static constexpr std::array<juce::uint32, jackCount> colours { 0xffe0473c, 0xfff0b030, 0xff3c98e6, 0xff4fd18b,
                                                                       0xffb07cf0, 0xffe6c15a, 0xff8ff5c4, 0xffff6fae, 0xff5ad0e6 };
        const juce::Colour colour(colours[source]);
        switch (source)
        {
            case 5:
            case 6:
            {
                // A bar from the middle, showing which way the pad leans on this axis.
                const auto value = source == 5 ? activity.x : activity.y;
                const auto bar = area.withSizeKeepingCentre(area.getWidth(), 4);
                g.setColour(juce::Colour(0xff11161b));
                g.fillRoundedRectangle(bar, 2);
                const auto mid = bar.getCentreX(), end = mid + value * bar.getWidth() * .5f;
                g.setColour(colour);
                g.fillRoundedRectangle(juce::Rectangle<float>(juce::jmin(mid, end), bar.getY(), juce::jmax(1.5f, std::abs(end - mid)),
                                                              bar.getHeight()), 2);
                break;
            }
            case 0:
            case 1:
            {
                // A lamp that pulses with the wave.
                const auto value = source == 0 ? activity.lfo1 : activity.lfo2;
                const auto lamp = juce::Rectangle<float>(6, 6).withCentre(area.getCentre());
                const auto level = .2f + .8f * (.5f + .5f * value);
                g.setColour(colour.withAlpha(.25f * level));
                g.fillEllipse(lamp.expanded(2));
                g.setColour(colour.withAlpha(level));
                g.fillEllipse(lamp);
                break;
            }
            case 2:
            {
                const auto bar = area.withSizeKeepingCentre(area.getWidth(), 4);
                g.setColour(juce::Colour(0xff11161b));
                g.fillRoundedRectangle(bar, 2);
                g.setColour(colour);
                g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * (.5f + .5f * activity.macro)), 2);
                break;
            }
            case 3:
            {
                // A small meter jumping with the envelope.
                constexpr int bars = 6;
                const auto lit = juce::roundToInt(juce::jlimit(0.f, 1.f, activity.envelope) * bars);
                const auto width = area.getWidth() / bars;
                for (int i = 0; i < bars; ++i)
                {
                    g.setColour(colour.withAlpha(i < lit ? .95f : .15f));
                    g.fillRect(area.getX() + width * static_cast<float>(i) + .5f, area.getY(), width - 1.f, area.getHeight());
                }
                break;
            }
            case 7:
            case 8:
            {
                // A dot running along a rail, as bright as the curve is high where it is.
                const auto rail = area.withSizeKeepingCentre(area.getWidth(), 2);
                g.setColour(colour.withAlpha(.2f));
                g.fillRoundedRectangle(rail, 1);
                const auto x = rail.getX() + rail.getWidth() * juce::jlimit(0.f, 1.f, source == 7 ? activity.shapePhase : activity.shape2Phase);
                const auto level = .25f + .75f * juce::jlimit(0.f, 1.f, source == 7 ? activity.shape : activity.shape2);
                g.setColour(colour.withAlpha(.3f * level));
                g.fillEllipse(juce::Rectangle<float>(8, 8).withCentre({ x, rail.getCentreY() }));
                g.setColour(colour.withAlpha(level));
                g.fillEllipse(juce::Rectangle<float>(4, 4).withCentre({ x, rail.getCentreY() }));
                break;
            }
            default:
            {
                // Eight dots, one lit for each pair of steps as the sequence runs.
                constexpr int dots = 8;
                const auto width = area.getWidth() / dots;
                for (int i = 0; i < dots; ++i)
                {
                    const auto on = i == (activity.step / 2) % dots;
                    g.setColour(colour.withAlpha(on ? 1.f : .2f));
                    g.fillEllipse(juce::Rectangle<float>(3, 3).withCentre({ area.getX() + width * (static_cast<float>(i) + .5f), area.getCentreY() }));
                }
                break;
            }
        }
    }

    struct Entry
    {
        const char* id;
        const char* caption;
        const char* unit;
        int decimals;
        bool signedValue;
    };
    static constexpr std::array<Entry, 7> entries {{
        { "input_gain", "In", "dB", 1, true }, { "output_gain", "Out", "dB", 1, true },
        { "global_width", "Width", "%", 0, false }, { "global_pitch", "Pitch", "st", 0, true },
        { "global_detune", "Tune", "ct", 0, true }, { "global_generations", "Gen", "x", 0, false },
        { "global_mix", "Mix", "%", 0, false }
    }};
    juce::Rectangle<int> jackArea;
    std::array<juce::Component, jackCount> jackMarkers;
    ModulationActivity activity;
    int openSource = -1;

    class Display final : public juce::Slider
    {
    public:
        const Entry* entry = nullptr;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
        // A second control whose value this display shows beside its own (cents beside semitones).
        Display* partner = nullptr;
        // Draws nothing itself: its value is shown by the display it sits on.
        bool silent = false;
        std::function<void()> onVisual;

        static juce::String format(const Entry& entry, double amount)
        {
            // juce::String(double, 0) prints full precision, so whole-number readouts are rounded to an int instead.
            const auto shown = std::abs(amount) < .5 * std::pow(10.0, -entry.decimals) ? 0.0 : amount;
            auto text = entry.decimals == 0 ? juce::String(juce::roundToInt(shown)) : juce::String(shown, entry.decimals);
            const auto zero = entry.decimals == 0 ? juce::String("0") : juce::String(0.0, entry.decimals);
            if (entry.signedValue && !text.startsWithChar('-') && text != zero)
                text = "+" + text;
            return text;
        }

        void paint(juce::Graphics& g) override
        {
            if (silent)
                return;
            const auto amount = getValue();
            auto text = format(*entry, amount);
            if (partner != nullptr)
                text << " " << format(*partner->entry, partner->getValue());
            const auto lit = isMouseOverOrDragging() || (partner != nullptr && partner->isMouseOverOrDragging());
            retro::vfdReadout(g, getLocalBounds(), entry->caption, text, entry->unit,
                              static_cast<float>(valueToProportionOfLength(amount)), lit, entry->signedValue,
                              brightness, bloom);
        }

        void valueChanged() override
        {
            if (onVisual)
                onVisual();
        }

        // Advances the tube's flicker to `now` (seconds). A steady tube shimmers very slightly; every few seconds
        // it stutters for a moment, and it strikes up with a burst of flashes when the window opens.
        void flicker(double now)
        {
            if (silent)
                return;
            if (nextStutter == 0)
            {
                // Each display strikes up a moment after the one before, then keeps its own rhythm.
                stutterStart = now + .08 * seed;
                stutterEnd = stutterStart + .45 + .1 * random.nextDouble();
                nextStutter = stutterEnd + 3.0 + 6.0 * random.nextDouble();
                phase = random.nextFloat() * juce::MathConstants<float>::twoPi;
            }
            float level;
            if (now < stutterStart)
                level = stutterEnd - stutterStart > .4 ? .1f : steady(now); // Dark until it strikes up.
            else if (now < stutterEnd)
            {
                // Uneven flashes, settling as the stutter runs out.
                const auto u = static_cast<float>((now - stutterStart) / (stutterEnd - stutterStart));
                level = random.nextFloat() < .45f + .4f * u ? steady(now) : .25f + .35f * random.nextFloat();
            }
            else
            {
                level = steady(now);
                if (now >= nextStutter)
                {
                    stutterStart = now;
                    stutterEnd = now + .12 + .22 * random.nextDouble();
                    nextStutter = stutterEnd + 3.5 + 7.0 * random.nextDouble();
                }
            }
            if (std::abs(level - brightness) > .004f)
            {
                brightness = level;
                repaint();
            }
        }

        int seed = 0;

        void mouseEnter(const juce::MouseEvent& e) override
        {
            juce::Slider::mouseEnter(e);
            silent && onVisual ? onVisual() : repaint();
        }

        void mouseExit(const juce::MouseEvent& e) override
        {
            juce::Slider::mouseExit(e);
            silent && onVisual ? onVisual() : repaint();
        }

    private:
        // A slow breath with a little mains hum on top.
        float steady(double now)
        {
            const auto t = static_cast<float>(now);
            return .95f + .03f * std::sin(t * 1.7f + phase) + .03f * (random.nextFloat() - .5f);
        }

        retro::VfdBloom bloom;
        juce::Random random;
        float brightness = 1.f, phase = 0;
        double stutterStart = 0, stutterEnd = 0, nextStutter = 0;
    };
    std::array<Display, entries.size()> displays;

    void tickFlicker()
    {
        const auto now = juce::Time::getMillisecondCounterHiRes() * .001;
        // About 30 changes a second is enough for the eye and keeps the repaints light.
        if (now - lastFlicker < 1.0 / 32)
            return;
        lastFlicker = now;
        for (auto& display : displays)
            display.flicker(now);
    }

    double lastFlicker = 0;
    juce::VBlankAttachment flickerFrames { this, [this] { tickFlicker(); } };
};

// A small phosphor screen that draws a source's recent values as a trace, newest on the right. Bipolar sources sit
// around a centre line; unipolar ones (the envelope) rise from the bottom.
class ScopeScreen final : public juce::Component
{
public:
    ScopeScreen(juce::Colour traceColour, bool centred) : colour(traceColour), bipolar(centred)
    {
        setInterceptsMouseClicks(false, false);
    }

    void push(float value)
    {
        history[static_cast<size_t>(head)] = value;
        head = (head + 1) % static_cast<int>(history.size());
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        g.setColour(juce::Colour(0xff060c0d));
        g.fillRoundedRectangle(area, 6);
        const auto graph = area.reduced(8, 8);
        g.setColour(colour.withAlpha(.14f));
        for (int i = 1; i < 8; ++i)
            g.drawVerticalLine(juce::roundToInt(graph.getX() + graph.getWidth() * static_cast<float>(i) / 8.f), graph.getY(), graph.getBottom());
        g.drawHorizontalLine(juce::roundToInt(bipolar ? graph.getCentreY() : graph.getBottom()), graph.getX(), graph.getRight());
        juce::Path trace;
        const auto count = static_cast<int>(history.size());
        for (int i = 0; i < count; ++i)
        {
            const auto value = juce::jlimit(-1.f, 1.f, history[static_cast<size_t>((head + i) % count)]);
            const auto x = graph.getX() + graph.getWidth() * static_cast<float>(i) / static_cast<float>(count - 1);
            const auto y = bipolar ? graph.getCentreY() - value * graph.getHeight() * .46f
                                   : graph.getBottom() - juce::jmax(0.f, value) * graph.getHeight();
            i == 0 ? trace.startNewSubPath(x, y) : trace.lineTo(x, y);
        }
        retro::crtTrace(g, trace, colour, 1.6f);
        retro::crtGlass(g, area, 6);
    }

private:
    juce::Colour colour;
    bool bipolar;
    std::array<float, 120> history {};
    int head = 0;
};

// The sequencer's sixteen steps as bars around a centre line. Drag across them to draw values, double-click a bar
// to return it to zero; steps past the sequence's length are dimmed and the playing step lights up.
class StepEditor final : public juce::Component
{
public:
    explicit StepEditor(juce::AudioProcessorValueTreeState& state)
        : length(state.getRawParameterValue("seq_length")), unit(state.getRawParameterValue("seq_unit"))
    {
        setComponentID("seq_steps");
        setTitle("Sequencer steps");
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        for (size_t i = 0; i < steps.size(); ++i)
            steps[i] = state.getParameter("seq_step_" + juce::String(static_cast<int>(i + 1)));
        for (size_t slot = 0; slot < routes.size(); ++slot)
        {
            const auto suffix = juce::String(static_cast<int>(slot + 1));
            routes[slot] = { state.getRawParameterValue("seq_target_" + suffix), state.getRawParameterValue("seq_depth_" + suffix),
                             state.getRawParameterValue("seq_polarity_" + suffix) };
        }
    }

    void setPlaying(int step)
    {
        // Called every frame, so it also notices the unit or a route changing under the steps.
        const auto grid = quantum();
        if (std::exchange(playing, step) != step || std::exchange(shownQuantum, grid) != grid)
            repaint();
    }

    // Writes new values into every step at once (for Random and Clear).
    void fill(const std::function<float(int)>& value)
    {
        for (int i = 0; i < static_cast<int>(steps.size()); ++i)
            write(i, value(i));
    }

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        g.setColour(juce::Colour(0xff0d0c1d));
        g.fillRoundedRectangle(area, 6);
        const auto graph = graphArea();
        paintGrid(g, graph);
        g.setColour(juce::Colour(0xff5a55a6).withAlpha(.7f));
        g.drawHorizontalLine(juce::roundToInt(graph.getCentreY()), graph.getX(), graph.getRight());
        const auto active = juce::jlimit(1, 16, juce::roundToInt(length->load(std::memory_order_relaxed)));
        const juce::Colour bar(0xffb07cf0);
        for (int i = 0; i < static_cast<int>(steps.size()); ++i)
        {
            const auto column = cell(i).reduced(2.f, 0);
            const auto value = stepValue(i);
            const auto top = value >= 0 ? graph.getCentreY() - value * graph.getHeight() * .5f : graph.getCentreY();
            const auto height = juce::jmax(1.5f, std::abs(value) * graph.getHeight() * .5f);
            const auto lit = i == playing && i < active;
            const auto alpha = i < active ? 1.f : .25f;
            if (lit)
            {
                g.setColour(bar.withAlpha(.18f));
                g.fillRoundedRectangle(column.withY(graph.getY()).withHeight(graph.getHeight()), 2);
            }
            g.setColour((lit ? juce::Colour(0xffe7d6ff) : bar).withAlpha(alpha));
            g.fillRoundedRectangle(column.withY(top).withHeight(height), 2);
            if (i % 4 == 0)
            {
                g.setColour(cream.withAlpha(.35f * alpha));
                g.setFont(readoutFont(9.f));
                g.drawText(juce::String(i + 1), column.withY(area.getBottom() - 12).withHeight(10), juce::Justification::centred);
            }
        }
        if (hovered >= 0)
        {
            // The step under the pointer, in the sequencer's own unit.
            g.setColour(cream.withAlpha(.85f));
            g.setFont(readoutFont(11.f));
            g.drawText("STEP " + juce::String(hovered + 1) + "   " + describe(hovered),
                       area.reduced(10, 3).withHeight(14), juce::Justification::topRight);
        }
        retro::crtGlass(g, area, 6);
    }

    void mouseDown(const juce::MouseEvent& event) override { hover(event.position); draw(event.position); }
    void mouseDrag(const juce::MouseEvent& event) override { hover(event.position); draw(event.position); }
    void mouseMove(const juce::MouseEvent& event) override { hover(event.position); }
    void mouseExit(const juce::MouseEvent&) override { hover({ -1.f, -1.f }); }

    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        if (const auto i = indexAt(event.position.x); i >= 0)
            write(i, 0.f);
    }

private:
    // Room on the left for the grid's labels while the steps are counted in semitones or octaves.
    juce::Rectangle<float> graphArea() const
    {
        auto area = getLocalBounds().toFloat().reduced(8.f, 10.f).withTrimmedBottom(8.f);
        return quantum() > 0.f ? area.withTrimmedLeft(24.f) : area;
    }

    int unitIndex() const { return unit != nullptr ? juce::jlimit(0, 2, juce::roundToInt(unit->load(std::memory_order_relaxed))) : 0; }

    // The grid the steps are held to: the same as the audio thread's, from the unit and the sequencer's routes.
    float quantum() const
    {
        std::array<Route, 4> patched;
        for (size_t slot = 0; slot < routes.size(); ++slot)
            if (routes[slot].target != nullptr)
                patched[slot] = { juce::jlimit(0, static_cast<int>(modTargetCount) - 1,
                                               juce::roundToInt(routes[slot].target->load(std::memory_order_relaxed))),
                                  routes[slot].depth->load(std::memory_order_relaxed) * .005f,
                                  juce::jlimit(0, 2, juce::roundToInt(routes[slot].polarity->load(std::memory_order_relaxed))) };
        return stepQuantum(unitIndex(), patched);
    }

    // A step's value as the sequencer plays it, and in the unit the steps are counted in.
    juce::String describe(int index) const
    {
        const auto value = stepValue(index);
        const auto grid = quantum();
        if (grid <= 0.f)
            return juce::String(juce::roundToInt(value * 100.f)) + " %";
        const auto count = juce::roundToInt(value / grid);
        return (count > 0 ? "+" : "") + juce::String(count) + (unitIndex() == 2 ? " oct" : " st");
    }

    void hover(juce::Point<float> at)
    {
        if (const auto index = indexAt(at.x); std::exchange(hovered, index) != index)
            repaint();
    }

    // Lines at the unit's steps, the whole octaves brighter and labelled. Semitone lines thin out when they would
    // crowd (every 2nd, 3rd, 6th or 12th) so they stay readable at the drawer's height.
    void paintGrid(juce::Graphics& g, juce::Rectangle<float> graph) const
    {
        const auto grid = quantum();
        if (grid <= 0.f)
            return;
        const auto octaves = unitIndex() == 2;
        const auto perOctave = octaves ? 1 : 12;
        auto every = 1;
        for (const auto candidate : { 1, 2, 3, 6, 12 })
        {
            every = candidate;
            if (octaves || grid * graph.getHeight() * .5f * static_cast<float>(candidate) >= 6.f)
                break;
        }
        g.setFont(readoutFont(9.f));
        const auto last = static_cast<int>(std::floor(1.f / grid + 1.0e-4f));
        for (int line = -last; line <= last; ++line)
        {
            if (line == 0 || line % every != 0)
                continue;
            const auto y = graph.getCentreY() - static_cast<float>(line) * grid * graph.getHeight() * .5f;
            const auto whole = line % perOctave == 0;
            g.setColour(juce::Colour(0xff5a55a6).withAlpha(whole ? .65f : .3f));
            g.drawHorizontalLine(juce::roundToInt(y), graph.getX(), graph.getRight());
            if (whole)
            {
                g.setColour(cream.withAlpha(.5f));
                g.drawText((line > 0 ? "+" : "") + juce::String(octaves ? line : line / 12 * 12),
                           juce::Rectangle<float>(graph.getX() - 24.f, y - 5.f, 22.f, 10.f), juce::Justification::centredRight);
            }
        }
        g.setColour(cream.withAlpha(.5f));
        g.drawText(octaves ? "oct" : "st", juce::Rectangle<float>(graph.getX() - 24.f, graph.getCentreY() - 5.f, 22.f, 10.f),
                   juce::Justification::centredRight);
    }

    juce::Rectangle<float> cell(int index) const
    {
        const auto graph = graphArea();
        const auto width = graph.getWidth() / static_cast<float>(steps.size());
        return { graph.getX() + width * static_cast<float>(index), graph.getY(), width, graph.getHeight() };
    }

    int indexAt(float x) const
    {
        const auto graph = graphArea();
        const auto index = static_cast<int>((x - graph.getX()) / graph.getWidth() * static_cast<float>(steps.size()));
        return juce::isPositiveAndBelow(index, static_cast<int>(steps.size())) ? index : -1;
    }

    // The step as it plays: held to the grid of the unit, as the audio thread does.
    float stepValue(int index) const
    {
        const auto* p = steps[static_cast<size_t>(index)];
        return p != nullptr ? snapStep(p->convertFrom0to1(p->getValue()) * .01f, quantum()) : 0.f;
    }

    void draw(juce::Point<float> at)
    {
        const auto index = indexAt(at.x);
        if (index < 0)
            return;
        const auto graph = graphArea();
        write(index, juce::jlimit(-1.f, 1.f, (graph.getCentreY() - at.y) / (graph.getHeight() * .5f)));
    }

    void write(int index, float value)
    {
        auto* p = steps[static_cast<size_t>(index)];
        if (p == nullptr)
            return;
        // Whole percent as before; on a grid, the nearest line of it (a tenth of a percent is the parameter's grain).
        const auto grid = quantum();
        const auto percent = grid > 0.f ? std::round(snapStep(value, grid) * 1000.f) * .1f : std::round(value * 100.f);
        p->beginChangeGesture();
        p->setValueNotifyingHost(p->convertTo0to1(percent));
        p->endChangeGesture();
        repaint();
    }

    struct RouteValues { const std::atomic<float>* target = nullptr; const std::atomic<float>* depth = nullptr;
                         const std::atomic<float>* polarity = nullptr; };
    std::array<juce::RangedAudioParameter*, 16> steps {};
    std::array<RouteValues, 4> routes {};
    const std::atomic<float>* length;
    const std::atomic<float>* unit;
    int playing = -1, hovered = -1;
    float shownQuantum = 0.f;
};

// A small hardware key with a printed caption, for one-shot actions such as the sequencer's Random and Clear.
class PanelKey final : public juce::Button
{
public:
    explicit PanelKey(const juce::String& caption, float size = 12.f) : juce::Button(caption), captionSize(size)
    {
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        setMouseClickGrabsKeyboardFocus(false);
    }

    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        auto area = getLocalBounds().toFloat().reduced(1.f);
        g.setColour(juce::Colours::black.withAlpha(.55f));
        g.fillRoundedRectangle(area.translated(0, 2.f), 5);
        area = area.withTrimmedBottom(2.f).translated(0, down ? 1.5f : 0.f);
        g.setGradientFill(juce::ColourGradient(juce::Colour(over ? 0xff4a4e53 : 0xff3d4146), 0, area.getY(),
                                               juce::Colour(0xff1b1d20), 0, area.getBottom(), false));
        g.fillRoundedRectangle(area, 5);
        g.setColour(juce::Colours::white.withAlpha(.16f));
        g.drawHorizontalLine(juce::roundToInt(area.getY() + 1), area.getX() + 4, area.getRight() - 4);
        g.setColour(juce::Colours::black.withAlpha(.8f));
        g.drawRoundedRectangle(area, 5, 1);
        g.setFont(font(captionSize, true));
        g.setColour(cream);
        g.drawText(getButtonText(), area, juce::Justification::centred);
    }

private:
    float captionSize;
};

// Keeps a serial number to capitals, digits and dashes.
// The length cap used to be 19 (XXXX-XXXX-XXXX-XXXX), which was the placeholder format from when this
// window was cosmetic. Real Producersources serials are SIX groups of four = 29 characters, so that cap
// silently truncated every real key to its first four groups and the server answered "License not found".
// Capped generously now and left to the server to validate, so a future key format cannot re-break this.
class SerialFilter final : public juce::TextEditor::InputFilter
{
public:
    // 29 would fit today's format exactly; the extra room is deliberate headroom.
    static constexpr int maxSerialLength = 64;

    juce::String filterNewText(juce::TextEditor& editor, const juce::String& incoming) override
    {
        juce::String kept;
        for (const auto character : incoming.toUpperCase())
            if (juce::CharacterFunctions::isLetterOrDigit(character) || character == '-')
                kept += juce::String::charToString(character);
        const auto room = juce::jmax(0, maxSerialLength - (editor.getText().length() - editor.getHighlightedRegion().getLength()));
        return kept.substring(0, room);
    }
};

// The sign-in window shown when the plug-in opens: a CRT terminal in a metal frame over a darkened rack, asking for a
// serial number. With a licence manager attached (attach(), from the processor) Sign in really activates against
// license.producersources.com and the window stays up until the licence is active; with none it is the cosmetic
// window it used to be, which is what the editor tests see.
class LoginOverlay final : public juce::Component, private juce::ChangeListener
{
public:
    static inline bool dismissedThisSession = false;

    LoginOverlay()
    {
        setComponentID("login_window");
        setTitle("Sign in");
        setInterceptsMouseClicks(true, true);
        setFocusContainerType(juce::Component::FocusContainerType::keyboardFocusContainer);

        const auto mint = juce::Colour(0xff8ff5c4);
        serial.setFont(readoutFont(16.f));
        serial.setMultiLine(false);
        serial.setReturnKeyStartsNewLine(false);
        serial.setSelectAllWhenFocused(true);
        serial.setIndents(0, 3);
        serial.setBorder({});
        serial.setInputFilter(new SerialFilter, true);
        serial.setColour(juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
        serial.setColour(juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
        serial.setColour(juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
        serial.setColour(juce::TextEditor::textColourId, mint);
        serial.setColour(juce::TextEditor::highlightColourId, mint.withAlpha(.3f));
        serial.setColour(juce::TextEditor::highlightedTextColourId, mint);
        serial.setColour(juce::CaretComponent::caretColourId, mint);
        serial.setComponentID("login_serial");
        serial.setTitle("Serial number");
        serial.setTextToShowWhenEmpty("XXXX-XXXX-XXXX-XXXX-XXXX-XXXX", juce::Colour(0xff3d7a66));
        serial.setExplicitFocusOrder(1);
        serial.onReturnKey = [this] { submit(); };
        addAndMakeVisible(serial);

        signIn.setComponentID("login_signin");
        signIn.setExplicitFocusOrder(2);
        signIn.onClick = [this] { submit(); };
        addAndMakeVisible(signIn);
    }

    ~LoginOverlay() override
    {
        if (manager != nullptr)
            manager->removeChangeListener(this);
    }

    std::function<void()> onDismiss;

    // Hands the window the processor's licence manager. Called once, from the surface's constructor.
    void attach(LicenseManager* newManager)
    {
        if (manager == newManager)
            return;
        if (manager != nullptr)
            manager->removeChangeListener(this);
        manager = newManager;
        if (manager != nullptr)
        {
            manager->addChangeListener(this);
            refresh();
        }
    }

    // Whether the window should be up at all. Without a manager this is the old session-dismissal behaviour.
    bool wantsToShow() const
    {
        return manager != nullptr ? !manager->isUnlocked() : !dismissedThisSession;
    }

    void dismiss()
    {
        dismissedThisSession = true;
        setVisible(false);
        if (onDismiss)
            onDismiss();
    }

    void visibilityChanged() override
    {
        if (isVisible())
            juce::MessageManager::callAsync([safe = juce::Component::SafePointer<LoginOverlay>(this)]
            {
                if (safe != nullptr && safe->isShowing())
                    safe->serial.grabKeyboardFocus();
            });
    }

    void mouseDown(const juce::MouseEvent&) override {}

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colours::black.withAlpha(.74f));
        const auto panel = panelArea();
        panelPicture.draw(g, panel.toNearestInt(), [this, panel](juce::Graphics& art) { paintPanel(art, panel); });

        // The live parts of the screen: labels, the underline and the blinking block.
        const auto glass = screenArea();
        const auto amber = juce::Colour(0xffffc36b), mint = juce::Colour(0xff8ff5c4), dim = juce::Colour(0xff4fa88a);
        const auto line = [&](int index, const juce::String& text, juce::Colour colour, float size = 16.f)
        {
            const auto row = glass.reduced(24, 0).withTop(glass.getY() + 22 + index * 30).withHeight(26);
            g.setFont(readoutFont(size));
            g.setColour(colour.withAlpha(.28f));
            g.drawText(text, row.translated(1, 0), juce::Justification::centredLeft);
            g.drawText(text, row.translated(-1, 0), juce::Justification::centredLeft);
            g.setColour(colour);
            g.drawText(text, row, juce::Justification::centredLeft);
        };
        line(0, "FLIPMATIK  OS  1.0", amber);
        line(1, "ENTER YOUR SERIAL NUMBER", dim, 14.f);
        line(3, "SERIAL>", amber);
        g.setColour(mint.withAlpha(serial.hasKeyboardFocus(true) ? .95f : .35f));
        const auto y = static_cast<float>(serial.getBottom());
        for (auto x = static_cast<float>(serial.getX()); x < static_cast<float>(serial.getRight()); x += 6.f)
            g.fillRect(x, y, 3.f, 1.f);
        // Rows 5-6 carry the licence manager's own message, so the customer sees what the server actually said
        // ("LICENSE NOT FOUND", "LICENSE IS ACTIVE ON ANOTHER MACHINE") instead of a generic failure.
        const auto message = statusText();
        const auto failed = manager != nullptr && (manager->getState() == LicenseManager::State::Expired
                                                   || message.contains("NOT ")
                                                   || message.contains("ANOTHER MACHINE")
                                                   || message.contains("DIFFERENT")
                                                   || message.contains("NO INTERNET")
                                                   || message.contains("INVALID")
                                                   || message.contains("BANNED"));
        const auto rows = glass.reduced(24, 0).withTop(glass.getY() + 22 + 5 * 30).withHeight(56);
        g.setFont(readoutFont(14.f));
        g.setColour(failed ? amber : dim);
        g.drawFittedText(message, rows, juce::Justification::topLeft, 2, 1.f);
        g.setFont(readoutFont(12.f));
        g.setColour(dim);
        const auto link = linkText();
        const auto footer = glass.reduced(24, 12).removeFromBottom(16);
        g.drawText(link, footer, juce::Justification::centredLeft);
        if (blinkOn)
        {
            g.setColour(mint);
            const auto width = juce::GlyphArrangement::getStringWidth(readoutFont(12.f), link);
            g.fillRect(juce::Rectangle<float>(static_cast<float>(footer.getX()) + width + 6.f,
                                              static_cast<float>(footer.getY()) + 1.f, 8.f, 13.f));
        }
    }

    void resized() override
    {
        const auto glass = screenArea();
        const auto labelWidth = 96;
        const auto inputX = glass.getX() + 24 + labelWidth;
        serial.setBounds(inputX, glass.getY() + 22 + 3 * 30, glass.getRight() - 24 - inputX, 26);
        signIn.setBounds(glass.getX(), glass.getBottom() + 22, glass.getWidth(), 44);
    }

private:
    // Sign in. With a manager this is the real activation call; the result comes back through changeListenerCallback.
    void submit()
    {
        if (manager == nullptr)
        {
            dismiss();
            return;
        }
        manager->activate(serial.getText());
    }

    void changeListenerCallback(juce::ChangeBroadcaster*) override { refresh(); }

    void refresh()
    {
        if (manager == nullptr)
            return;
        const auto locked = !manager->isUnlocked();
        if (!locked && isVisible())
            dismiss();
        else if (locked && rack::showLoginWindow && !isVisible())
            setVisible(true);
        signIn.setEnabled(!manager->isChecking());
        repaint();
    }

    // The two screen lines under the serial field: the manager's own message, or the idle prompt.
    juce::String statusText() const
    {
        if (manager == nullptr)
            return "PRESS [SIGN IN] TO CONNECT";
        return manager->getStatusMessage().toUpperCase();
    }

    // The bottom readout: what the link is doing.
    juce::String linkText() const
    {
        if (manager == nullptr)
            return "LINK: OFFLINE  -  SECURE";
        switch (manager->getState())
        {
            case LicenseManager::State::Checking:     return "LINK: ONLINE  -  VERIFYING";
            case LicenseManager::State::Unlocked:     return "LINK: ONLINE  -  AUTHORIZED";
            case LicenseManager::State::OfflineGrace: return "LINK: OFFLINE  -  " + juce::String(manager->getOfflineDaysLeft()) + "D GRACE";
            case LicenseManager::State::Expired:      return "LINK: OFFLINE  -  REAUTHORIZE";
            case LicenseManager::State::Locked:
            default:                                  return "LINK: READY  -  SECURE";
        }
    }

    juce::Rectangle<float> panelArea() const { return juce::Rectangle<float>(440.f, 428.f).withCentre(getLocalBounds().toFloat().getCentre()); }
    juce::Rectangle<int> screenArea() const { return panelArea().toNearestInt().reduced(30, 30).withHeight(300); }

    void paintPanel(juce::Graphics& g, juce::Rectangle<float> area) const
    {
        juce::Path body;
        body.addRoundedRectangle(area, 16.f);
        g.setColour(juce::Colours::black.withAlpha(.6f));
        g.fillRoundedRectangle(area.translated(0, 8.f).expanded(2.f), 18.f);
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff30363c), 0, area.getY(), juce::Colour(0xff14171a), 0, area.getBottom(), false));
        g.fillPath(body);
        g.setColour(juce::Colours::white.withAlpha(.08f));
        g.drawRoundedRectangle(area.reduced(1.f), 15.f, 1.f);
        g.setColour(juce::Colours::black);
        g.drawRoundedRectangle(area, 16.f, 1.5f);
        for (const auto corner : { area.getTopLeft().translated(14, 14), area.getTopRight().translated(-14, 14),
                                   area.getBottomLeft().translated(14, -14), area.getBottomRight().translated(-14, -14) })
        {
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xffcfd3d6), corner.x - 2, corner.y - 2, juce::Colour(0xff5a5f64), corner.x + 4, corner.y + 4, true));
            g.fillEllipse(juce::Rectangle<float>(11.f, 11.f).withCentre(corner));
            g.setColour(juce::Colours::black.withAlpha(.55f));
            g.drawLine(corner.x - 3.5f, corner.y + 2.f, corner.x + 3.5f, corner.y - 2.f, 1.4f);
        }

        // The glass: a deep green well, a bezel round it, scan lines, a vignette and a sheen.
        const auto glass = screenArea().toFloat();
        g.setColour(juce::Colour(0xff0a0b0c));
        g.fillRoundedRectangle(glass.expanded(5.f), 26.f);
        g.setColour(juce::Colour(0xff3a4046));
        g.drawRoundedRectangle(glass.expanded(5.5f), 26.f, 1.f);
        juce::Path screen;
        screen.addRoundedRectangle(glass, 22.f);
        g.saveState();
        g.reduceClipRegion(screen);
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff0d2a20), glass.getCentreX(), glass.getCentreY() - 30.f,
                                               juce::Colour(0xff02070a), glass.getX(), glass.getY(), true));
        g.fillRect(glass);
        g.setColour(juce::Colours::black.withAlpha(.28f));
        for (auto y = glass.getY(); y < glass.getBottom(); y += 3.f)
            g.fillRect(glass.getX(), y, glass.getWidth(), 1.f);
        g.setGradientFill(juce::ColourGradient(juce::Colours::white.withAlpha(.10f), glass.getX(), glass.getY(),
                                               juce::Colours::transparentWhite, glass.getX() + glass.getWidth() * .5f, glass.getY() + glass.getHeight() * .35f, false));
        g.fillRect(glass);
        g.restoreState();
        g.setColour(juce::Colours::black.withAlpha(.85f));
        g.drawRoundedRectangle(glass, 22.f, 2.f);
    }

    void tick()
    {
        const auto phase = static_cast<int>(juce::Time::getMillisecondCounterHiRes() / 550.0) % 2 == 0;
        const auto focus = serial.hasKeyboardFocus(true) ? 1 : 0;
        if (phase != blinkOn || focus != focusState)
        {
            blinkOn = phase;
            focusState = focus;
            repaint();
        }
    }

    LicenseManager* manager = nullptr;
    juce::TextEditor serial;
    PanelKey signIn { "Sign in", 15.f };
    PaintCache panelPicture;
    bool blinkOn = true;
    int focusState = 0;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// The MOD drawer: slides up out of the master section over the cartridge shelf and holds the settings of the
// modulation sources, one tab each (LFO 1, LFO 2, Macro, ENV, SEQ). Clicking a jack opens it on that source's tab;
// clicking the same jack again, or Hide, slides it away.
// The XY pad in the MOD drawer: one handle moving the X and Y macros together, like the Grain card's screen.
// Each axis lists the knobs it is patched to.
class XyPad final : public juce::Component
{
public:
    explicit XyPad(juce::AudioProcessorValueTreeState& parameters)
        : state(parameters), padX(parameters.getParameter("xy_x_amount")), padY(parameters.getParameter("xy_y_amount"))
    {
        setComponentID("xy_pad");
        setTitle("XY pad: drag to move the X and Y macros, double-click to centre");
        setMouseCursor(juce::MouseCursor::CrosshairCursor);
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        dragging = true;
        padX->beginChangeGesture();
        padY->beginChangeGesture();
        moveTo(event.position);
    }
    void mouseDrag(const juce::MouseEvent& event) override { moveTo(event.position); }
    void mouseUp(const juce::MouseEvent&) override
    {
        if (!std::exchange(dragging, false))
            return;
        padX->endChangeGesture();
        padY->endChangeGesture();
        repaint();
    }
    void mouseDoubleClick(const juce::MouseEvent&) override
    {
        for (auto* p : { padX, padY })
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost(p->getDefaultValue());
            p->endChangeGesture();
        }
        repaint();
    }

    // Where the engine says the handle actually is. The processor publishes the travelled position rather than
    // the dragged one, so with a path running this is the dot on the figure and without one it is the handle.
    void setTravelled(float x, float y)
    {
        if (std::abs(x - liveX) + std::abs(y - liveY) < 1e-4f)
            return;
        liveX = x;
        liveY = y;
    }

    bool pathRunning() const
    {
        auto* parameter = state.getParameter("xy_path");
        return parameter != nullptr && parameter->getValue() > .5f;
    }

    float knob(const char* id) const
    {
        auto* parameter = state.getParameter(id);
        return parameter != nullptr ? parameter->convertFrom0to1(parameter->getValue()) : 0.f;
    }

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        g.setColour(juce::Colour(0xff06120d));
        g.fillRoundedRectangle(area, 6);
        g.setColour(juce::Colours::black.withAlpha(.7f));
        g.drawRoundedRectangle(area, 6, 1);
        const auto pad = padArea();
        for (int i = 1; i < 8; ++i)
        {
            const auto t = static_cast<float>(i) / 8.f;
            g.setColour(mint.withAlpha(i == 4 ? .22f : .08f));
            g.drawVerticalLine(juce::roundToInt(pad.getX() + pad.getWidth() * t), pad.getY(), pad.getBottom());
            g.drawHorizontalLine(juce::roundToInt(pad.getY() + pad.getHeight() * t), pad.getX(), pad.getRight());
        }
        g.setColour(mint.withAlpha(.25f));
        g.drawRect(pad, 1.f);

        // The path the handle travels, drawn round the handle it orbits. Faint, because it is the ground the dot
        // moves over rather than a reading of its own, and skipped entirely when the path is switched off.
        const juce::Point<float> centre { pad.getX() + padX->getValue() * pad.getWidth(),
                                          pad.getBottom() - padY->getValue() * pad.getHeight() };
        const auto travelling = pathRunning();
        if (travelling)
        {
            rack::morph::Path figure;
            figure.xFreq = static_cast<int>(std::lround(knob("xy_x_freq")));
            figure.yFreq = static_cast<int>(std::lround(knob("xy_y_freq")));
            figure.phase = knob("xy_phase") * .01f;
            figure.size = knob("xy_size") * .01f;
            figure.rotation = knob("xy_rotation");
            juce::Path trace;
            constexpr int samples = 480;
            for (int i = 0; i <= samples; ++i)
            {
                const auto point = rack::morph::at(figure, static_cast<double>(i) / samples);
                // Clamped to the pad the same way the engine clamps what it sends, so the drawing cannot promise
                // a reach the routes will not deliver.
                const juce::Point<float> on {
                    pad.getX() + juce::jlimit(0.f, 1.f, padX->getValue() + point.x * .5f) * pad.getWidth(),
                    pad.getBottom() - juce::jlimit(0.f, 1.f, padY->getValue() + point.y * .5f) * pad.getHeight() };
                if (i == 0)
                    trace.startNewSubPath(on);
                else
                    trace.lineTo(on);
            }
            g.setColour(juce::Colour(0xffc0a6ff).withAlpha(.45f));
            g.strokePath(trace, juce::PathStrokeType(1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            // Where the handle itself is, under the travelling dot, so the centre the figure orbits stays visible.
            g.setColour(mint.withAlpha(.35f));
            g.drawEllipse(juce::Rectangle<float>(7, 7).withCentre(centre), 1.f);
        }

        // The dot rides the published position when a path is running; otherwise it is the handle itself.
        const auto at = travelling
                      ? juce::Point<float> { pad.getX() + (liveX * .5f + .5f) * pad.getWidth(),
                                             pad.getBottom() - (liveY * .5f + .5f) * pad.getHeight() }
                      : centre;
        g.setColour(gold.withAlpha(.18f));
        g.drawVerticalLine(juce::roundToInt(at.x), pad.getY(), pad.getBottom());
        g.setColour(mint.withAlpha(.18f));
        g.drawHorizontalLine(juce::roundToInt(at.y), pad.getX(), pad.getRight());
        const auto radius = dragging ? 8.f : 6.5f;
        g.setColour(gold.withAlpha(.2f));
        g.fillEllipse(juce::Rectangle<float>(4 * radius, 4 * radius).withCentre(at));
        g.setColour(gold);
        g.drawEllipse(juce::Rectangle<float>(2 * radius, 2 * radius).withCentre(at), 1.6f);

        // What each axis drives, beside the pad: one column per axis, each with its position as a badge, a number
        // and a centred meter, then the routes it feeds as name and depth rows.
        struct Route
        {
            juce::String name;
            float depth;
        };
        struct Column
        {
            const char* axis;
            juce::Colour colour;
            float position;
            std::vector<Route> routes;
        };
        std::array<Column, 2> columns;
        int mostRoutes = 1;
        for (size_t index = 0; index < columns.size(); ++index)
        {
            const auto prefix = juce::String(index == 0 ? "xy_x_" : "xy_y_");
            auto* parameter = index == 0 ? padX : padY;
            auto& column = columns[index];
            column = { index == 0 ? "X" : "Y", index == 0 ? gold : mint, parameter->getValue() * 2.f - 1.f, {} };
            for (int slot = 1; slot <= 4; ++slot)
            {
                const auto suffix = juce::String(slot);
                auto* target = dynamic_cast<juce::AudioParameterChoice*>(state.getParameter(prefix + "target_" + suffix));
                const auto* active = state.getRawParameterValue(prefix + "active_" + suffix);
                const auto depth = state.getRawParameterValue(prefix + "depth_" + suffix)->load();
                if (target != nullptr && target->getIndex() != 0 && active->load() >= .5f && depth != 0)
                    column.routes.push_back({ target->getCurrentChoiceName(), depth });
            }
            mostRoutes = juce::jmax(mostRoutes, static_cast<int>(column.routes.size()));
        }

        constexpr float headerHeight = 30.f, meterGap = 8.f, rowHeight = 18.f;
        const auto free = area.withTrimmedLeft(pad.getRight() - area.getX()).reduced(16, 10);
        const auto contentHeight = headerHeight + meterGap + 6.f + 10.f + rowHeight * static_cast<float>(mostRoutes);
        const auto top = free.getY() + juce::jmax(0.f, (free.getHeight() - contentHeight) * .5f);
        const auto gap = 22.f;
        const auto columnWidth = (free.getWidth() - gap) * .5f;
        g.setColour(mint.withAlpha(.12f));
        g.fillRect(juce::Rectangle<float>(1.f, contentHeight).withCentre({ free.getCentreX(), top + contentHeight * .5f }));

        for (size_t index = 0; index < columns.size(); ++index)
        {
            const auto& column = columns[index];
            auto box = juce::Rectangle<float>(free.getX() + static_cast<float>(index) * (columnWidth + gap), top,
                                              columnWidth, contentHeight);
            auto header = box.removeFromTop(headerHeight);
            const auto badge = header.removeFromLeft(headerHeight - 4).withSizeKeepingCentre(24.f, 24.f);
            g.setColour(column.colour.withAlpha(.16f));
            g.fillRoundedRectangle(badge, 5);
            g.setColour(column.colour.withAlpha(.7f));
            g.drawRoundedRectangle(badge.reduced(.5f), 5, 1.2f);
            g.setFont(readoutFont(14.f));
            g.setColour(column.colour);
            g.drawText(column.axis, badge, juce::Justification::centred);

            const auto value = juce::roundToInt(column.position * 100.f);
            g.setFont(readoutFont(19.f));
            g.drawText((value > 0 ? "+" : "") + juce::String(value), header.withTrimmedLeft(8), juce::Justification::centredLeft);

            // A meter from the centre to wherever the axis sits.
            box.removeFromTop(meterGap);
            const auto track = box.removeFromTop(6.f);
            g.setColour(column.colour.withAlpha(.1f));
            g.fillRoundedRectangle(track, 3);
            const auto centreX = track.getCentreX();
            const auto reach = column.position * track.getWidth() * .5f;
            g.setColour(column.colour.withAlpha(.75f));
            g.fillRect(juce::Rectangle<float>(juce::jmin(centreX, centreX + reach), track.getY(), std::abs(reach), track.getHeight()));
            g.setColour(cream.withAlpha(.45f));
            g.fillRect(juce::Rectangle<float>(1.f, track.getHeight() + 4.f).withCentre({ centreX, track.getCentreY() }));

            box.removeFromTop(10.f);
            if (column.routes.empty())
            {
                g.setFont(readoutFont(12.5f));
                g.setColour(cream.withAlpha(.4f));
                g.drawText("patch from the " + juce::String(column.axis) + " jack", box.removeFromTop(rowHeight),
                           juce::Justification::centredLeft, true);
                continue;
            }
            for (const auto& route : column.routes)
            {
                auto row = box.removeFromTop(rowHeight);
                const auto depth = (route.depth > 0 ? "+" : "") + juce::String(juce::roundToInt(route.depth)) + "%";
                g.setFont(readoutFont(12.5f));
                g.setColour(column.colour.withAlpha(.9f));
                const auto depthArea = row.removeFromRight(juce::GlyphArrangement::getStringWidth(readoutFont(12.5f), depth) + 2.f);
                g.drawText(depth, depthArea, juce::Justification::centredRight);
                g.setColour(cream.withAlpha(.78f));
                g.drawText(route.name, row.withTrimmedRight(6.f), juce::Justification::centredLeft, true);
            }
        }
        retro::crtGlass(g, area, 6);
    }

private:
    juce::Rectangle<float> padArea() const
    {
        const auto area = getLocalBounds().toFloat().reduced(10);
        const auto side = area.getHeight();
        return area.withWidth(juce::jmin(side * 1.35f, area.getWidth() * .55f));
    }

    void moveTo(juce::Point<float> point)
    {
        const auto pad = padArea();
        padX->setValueNotifyingHost(juce::jlimit(0.f, 1.f, (point.x - pad.getX()) / pad.getWidth()));
        padY->setValueNotifyingHost(juce::jlimit(0.f, 1.f, (pad.getBottom() - point.y) / pad.getHeight()));
        repaint();
    }

    juce::AudioProcessorValueTreeState& state;
    juce::RangedAudioParameter* padX;
    juce::RangedAudioParameter* padY;
    const juce::Colour mint { 0xff8ff5c4 }, gold { 0xffe6c15a };
    bool dragging = false;
    // Where the engine says the handle has travelled to. The pad already repaints every frame, so these are read
    // rather than pushed.
    float liveX = 0, liveY = 0;
    juce::VBlankAttachment frames { this, [this] { if (isShowing()) repaint(); } };
};

// The SHAPE source's curve, drawn by hand (after Sonnet's curve editor). Time runs left to right over the length set
// beside it, height is how much of each route's depth is applied.
//   drag a handle            move it (snaps to the grid; Ctrl moves freely, Shift finely)
//   drag a ring              bend that segment
//   double-click empty       add a handle
//   double-click a handle    remove it (right-click does too)
//   double-click a ring      straighten the segment
//   right-click elsewhere    ready-made shapes, or clear
// The playhead shows where the source is now.
class ShapeEditor final : public juce::Component
{
public:
    ShapeEditor(const juce::String& id, const juce::String& source, juce::Colour ink) : pink(ink)
    {
        setComponentID(id);
        setTitle(source + " curve: drag handles, double-click to add or remove, drag a ring to bend");
        setMouseCursor(juce::MouseCursor::CrosshairCursor);
    }

    // Wired by the surface to the processor's curve.
    std::function<ShapeCurve()> source;
    std::function<void(const ShapeCurve&)> sink;

    void setPlayhead(float phase, float value)
    {
        playhead = phase;
        level = value;
    }

    void apply(const ShapeCurve& next)
    {
        curve = next;
        if (sink)
            sink(curve);
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        g.setColour(juce::Colour(0xff160b13));
        g.fillRoundedRectangle(area, 6);
        const auto graph = graphArea();

        // Grid: sixteenths of the length across (each fourth brighter), quarters of the depth up.
        for (int i = 1; i < columns; ++i)
        {
            g.setColour(pink.withAlpha(i % 4 == 0 ? .16f : .06f));
            g.drawVerticalLine(juce::roundToInt(graph.getX() + graph.getWidth() * static_cast<float>(i) / columns), graph.getY(), graph.getBottom());
        }
        for (int i = 1; i < rows; ++i)
        {
            g.setColour(pink.withAlpha(i % 2 == 0 ? .14f : .06f));
            g.drawHorizontalLine(juce::roundToInt(graph.getY() + graph.getHeight() * static_cast<float>(i) / rows), graph.getX(), graph.getRight());
        }

        // The curve, filled down to the floor.
        juce::Path line, fill;
        constexpr int samples = 240;
        for (int i = 0; i <= samples; ++i)
        {
            const auto t = static_cast<float>(i) / samples;
            const auto p = toScreen(t, curve.valueAt(t));
            if (i == 0)
            {
                line.startNewSubPath(p);
                fill.startNewSubPath(graph.getX(), graph.getBottom());
            }
            else
                line.lineTo(p);
            fill.lineTo(p);
        }
        fill.lineTo(graph.getRight(), graph.getBottom());
        fill.closeSubPath();
        g.setGradientFill(juce::ColourGradient(pink.withAlpha(.35f), 0, graph.getY(), pink.withAlpha(.04f), 0, graph.getBottom(), false));
        g.fillPath(fill);
        g.setColour(pink);
        g.strokePath(line, juce::PathStrokeType(1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Playhead.
        const auto x = graph.getX() + graph.getWidth() * juce::jlimit(0.f, 1.f, playhead);
        g.setColour(cream.withAlpha(.35f));
        g.drawVerticalLine(juce::roundToInt(x), graph.getY(), graph.getBottom());
        g.setColour(cream);
        g.fillEllipse(juce::Rectangle<float>(6, 6).withCentre(toScreen(playhead, level)));

        // Bend rings at the middle of each segment that has width, then the handles.
        for (int i = 0; i + 1 < curve.size(); ++i)
        {
            if (curve.point(i + 1).t - curve.point(i).t <= 0)
                continue;
            const auto ring = juce::Rectangle<float>(9, 9).withCentre(ringAt(i));
            g.setColour(juce::Colour(0xff160b13));
            g.fillEllipse(ring);
            g.setColour(pink.withAlpha(i == draggedRing ? 1.f : (curve.point(i).bend != 0 ? .85f : .45f)));
            g.drawEllipse(ring, 1.2f);
        }
        for (int i = 0; i < curve.size(); ++i)
        {
            const auto handle = juce::Rectangle<float>(10, 10).withCentre(toScreen(curve.point(i).t, curve.point(i).value));
            g.setColour(juce::Colours::black.withAlpha(.5f));
            g.fillEllipse(handle.translated(.6f, 1.f));
            // Handles are solid dots; the bend rings stay hollow, so the two read apart.
            g.setColour(i == draggedPoint ? juce::Colour(0xffffe0ef) : pink);
            g.fillEllipse(handle);
            g.setColour(juce::Colours::white.withAlpha(.35f));
            g.fillEllipse(handle.reduced(3.f).translated(-1.f, -1.f));
        }
        g.setFont(readoutFont(9.f));
        g.setColour(cream.withAlpha(.35f));
        g.drawText("Double-click to add  -  drag rings to bend  -  right-click for shapes", area.reduced(10, 4).removeFromBottom(11),
                   juce::Justification::centredRight);
        retro::crtGlass(g, area, 6);
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        draggedPoint = draggedRing = -1;
        if (event.mods.isPopupMenu())
        {
            if (const auto i = handleAt(event.position); i >= 0)
            {
                auto next = curve;
                next.remove(i);
                apply(next);
            }
            else
                showShapes(event.getScreenPosition());
            return;
        }
        if ((draggedPoint = handleAt(event.position)) >= 0)
        {
            grabbed = curve.point(draggedPoint);
            return;
        }
        if ((draggedRing = ringAtPosition(event.position)) >= 0)
            bendAnchor = curve.point(draggedRing).bend;
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (draggedPoint >= 0)
        {
            const auto graph = graphArea();
            const auto fine = event.mods.isShiftDown() ? .25f : 1.f;
            auto t = grabbed.t + event.getDistanceFromDragStartX() / graph.getWidth() * fine;
            auto value = grabbed.value - event.getDistanceFromDragStartY() / graph.getHeight() * fine;
            if (!event.mods.isCtrlDown() && !event.mods.isCommandDown() && !event.mods.isShiftDown())
            {
                t = std::round(t * columns) / columns;
                value = std::round(value * rows * 2) / (rows * 2);
            }
            auto next = curve;
            next.move(draggedPoint, t, value);
            apply(next);
        }
        else if (draggedRing >= 0)
        {
            const auto upward = -event.getDistanceFromDragStartY() / 80.f * (event.mods.isShiftDown() ? .25f : 1.f);
            const auto rising = curve.point(draggedRing + 1).value > curve.point(draggedRing).value;
            auto next = curve;
            next.setBend(draggedRing, bendAnchor + (rising ? -upward : upward));
            apply(next);
        }
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        draggedPoint = draggedRing = -1;
        repaint();
    }

    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        auto next = curve;
        if (const auto i = handleAt(event.position); i >= 0)
            next.remove(i);
        else if (const auto ring = ringAtPosition(event.position); ring >= 0)
            next.setBend(ring, 0);
        else
        {
            const auto [t, value] = fromScreen(event.position);
            next.add(t, value);
        }
        apply(next);
    }

    // The ready-made shapes as a menu opened at the pointer.
    void showShapes(juce::Point<int> at)
    {
        juce::PopupMenu menu;
        const auto names = ShapeCurve::presetNames();
        // Sixty-seven in one list is a scroll; the same sixty-seven in their groups is a choice. The groups come
        // from the catalogue itself, in its order, so a shape added to a section lands in the right submenu.
        juce::PopupMenu group;
        juce::String open;
        for (int i = 0; i < names.size(); ++i)
        {
            if (const auto belongs = ShapeCurve::presetGroup(i); belongs != open)
            {
                if (open.isNotEmpty())
                    menu.addSubMenu(open, group);
                group.clear();
                open = belongs;
            }
            group.addItem(i + 1, names[i]);
        }
        if (open.isNotEmpty())
            menu.addSubMenu(open, group);
        menu.addSeparator();
        menu.addItem(100, "Clear");
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(juce::Rectangle<int>(at.x, at.y, 1, 1)),
            [safe = juce::Component::SafePointer<ShapeEditor>(this)](int chosen)
            {
                if (safe == nullptr || chosen == 0)
                    return;
                safe->apply(chosen == 100 ? ShapeCurve::fromText("0,0,0;1,0,0") : ShapeCurve::preset(chosen - 1));
            });
    }

private:
    static constexpr int columns = 16, rows = 4;

    void tick()
    {
        // Follow the processor's curve (a preset or Undo can replace it) while not being dragged.
        if (source && draggedPoint < 0 && draggedRing < 0)
            if (auto latest = source(); !(latest == curve))
                curve = std::move(latest);
        if (isShowing())
            repaint();
    }

    juce::Rectangle<float> graphArea() const { return getLocalBounds().toFloat().reduced(14.f, 12.f).withTrimmedBottom(10.f); }

    juce::Point<float> toScreen(float t, float value) const
    {
        const auto graph = graphArea();
        return { graph.getX() + graph.getWidth() * t, graph.getBottom() - graph.getHeight() * value };
    }

    std::pair<float, float> fromScreen(juce::Point<float> p) const
    {
        const auto graph = graphArea();
        return { juce::jlimit(0.f, 1.f, (p.x - graph.getX()) / graph.getWidth()),
                 juce::jlimit(0.f, 1.f, (graph.getBottom() - p.y) / graph.getHeight()) };
    }

    juce::Point<float> ringAt(int segment) const
    {
        const auto& a = curve.point(segment);
        const auto& b = curve.point(segment + 1);
        const auto t = (a.t + b.t) * .5f;
        return toScreen(t, curve.valueAt(t));
    }

    int handleAt(juce::Point<float> p) const
    {
        auto best = -1;
        auto nearest = 9.f;
        for (int i = 0; i < curve.size(); ++i)
            if (const auto d = toScreen(curve.point(i).t, curve.point(i).value).getDistanceFrom(p); d < nearest)
            {
                nearest = d;
                best = i;
            }
        return best;
    }

    int ringAtPosition(juce::Point<float> p) const
    {
        for (int i = 0; i + 1 < curve.size(); ++i)
            if (curve.point(i + 1).t > curve.point(i).t && ringAt(i).getDistanceFrom(p) < 8.f)
                return i;
        return -1;
    }

    const juce::Colour pink;
    ShapeCurve curve;
    ShapePoint grabbed;
    float bendAnchor = 0, playhead = 0, level = 0;
    int draggedPoint = -1, draggedRing = -1;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// One ready-made SHAPE curve, drawn on a small key: press it to give the open curve that shape.
// The numbered strip under a grid of keys: one small button a page, the one being shown lit. Both the ready-made
// shapes and the figure catalogue outgrew a single screen of ten, and they page the same way, so learning one
// teaches the other. Drawn rather than built from child buttons, because at this size a row of numbers is less
// code to draw than to assemble.
class PageStrip final : public juce::Component
{
public:
    std::function<void(int)> onPage;

    void show(int pageCount, int current)
    {
        count = juce::jmax(1, pageCount);
        shown = juce::jlimit(0, count - 1, current);
        setVisible(count > 1);
        // Published so a caller that has to press a page -- the editor test -- can find one instead of guessing
        // at the layout. It guessed before: the keys were a fixed 20 px wide, so x=30 was page two, and when
        // they grew to share the strip's width that same point stayed inside page one and the test failed on a
        // strip that works perfectly well under a finger.
        getProperties().set("pages", count);
        getProperties().set("page", shown);
        repaint();
    }

    void setAccent(juce::Colour colour) { accent = colour; repaint(); }

    void paint(juce::Graphics& g) override
    {
        for (int i = 0; i < count; ++i)
        {
            const auto box = boxFor(i).toFloat();
            const auto on = i == shown;
            g.setColour(juce::Colour(on ? 0xff343a40 : 0xff1b1e22));
            g.fillRoundedRectangle(box, 4);
            g.setColour(on ? accent.withAlpha(.9f) : juce::Colours::black.withAlpha(.7f));
            g.drawRoundedRectangle(box.reduced(.5f), 4, 1);
            g.setFont(font(12.f, true));
            g.setColour(on ? cream : cream.withAlpha(.45f));
            g.drawText(juce::String(i + 1), box, juce::Justification::centred);
        }
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        for (int i = 0; i < count; ++i)
            if (boxFor(i).contains(event.getPosition()))
            {
                if (i != shown && onPage != nullptr)
                    onPage(i);
                return;
            }
    }

    int pages() const { return count; }

private:
    juce::Rectangle<int> boxFor(int i) const
    {
        // The buttons share the strip's whole width, so a short row of pages still lines up with the grid above.
        constexpr int gap = 4;
        const auto width = (getWidth() - gap * (count - 1)) / count;
        return { i * (width + gap), 0, width, getHeight() };
    }

    int count = 1, shown = 0;
    juce::Colour accent { 0xffc0a6ff };
};

// A key drawn with the figure it gives: the Lissajous trace of one entry in the catalogue, at the size and turn
// the knobs are currently set to, so the grid shows what pressing it would actually draw rather than an icon.
// Pressing one writes the two frequencies and the phase; it is not a mode, and the knobs stay free afterwards.
class FigureButton final : public juce::Button
{
public:
    FigureButton(const rack::morph::Figure& entry, int number)
        : juce::Button(entry.name), figure(entry), index(number)
    {
        setTitle(juce::String(number) + ". " + entry.name);
        setTooltip(juce::String(number) + ". " + entry.name);
        setMouseClickGrabsKeyboardFocus(false);
    }

    void setAccent(juce::Colour colour) { accent = colour; repaint(); }
    // Drawn with a ring when the knobs are sitting on this figure, which is how the picker reads back a choice it
    // does not store.
    void setChosen(bool on)
    {
        if (std::exchange(chosen, on) != on)
            repaint();
    }

    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto face = getLocalBounds().toFloat().reduced(1.f);
        g.setGradientFill(juce::ColourGradient(juce::Colour(down ? 0xff1d2125 : 0xff343a40), 0, face.getY(),
                                               juce::Colour(down ? 0xff262b30 : 0xff1c1f23), 0, face.getBottom(), false));
        g.fillRoundedRectangle(face, 5);
        g.setColour(juce::Colours::black.withAlpha(.8f));
        g.drawRoundedRectangle(face, 5, 1.f);
        if (chosen || over)
        {
            g.setColour(accent.withAlpha(chosen ? .9f : .55f));
            g.drawRoundedRectangle(face.reduced(.5f), 5, chosen ? 1.6f : 1.2f);
        }

        // The number, small in the corner, so a figure can be named out loud and found on its page.
        g.setFont(font(9.f, true));
        g.setColour(cream.withAlpha(.4f));
        g.drawText(juce::String(index), face.reduced(5.f, 3.f), juce::Justification::topLeft);

        const auto room = face.reduced(10.f, 8.f).withTrimmedTop(4.f);
        const auto half = juce::jmin(room.getWidth(), room.getHeight()) * .5f;
        const auto middle = room.getCentre();
        rack::morph::Path path;
        path.xFreq = figure.xFreq;
        path.yFreq = figure.yFreq;
        path.phase = figure.phase;
        path.size = 1.f;
        juce::Path trace;
        // Enough samples that the busiest ratio in the catalogue, 7:8, draws as a curve and not a polygon.
        constexpr int samples = 320;
        for (int i = 0; i <= samples; ++i)
        {
            const auto point = rack::morph::at(path, static_cast<double>(i) / samples);
            const juce::Point<float> at(middle.x + point.x * half, middle.y - point.y * half);
            if (i == 0)
                trace.startNewSubPath(at);
            else
                trace.lineTo(at);
        }
        g.setColour(accent.withAlpha(down || over || chosen ? 1.f : .8f));
        g.strokePath(trace, juce::PathStrokeType(1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    const rack::morph::Figure& entry() const { return figure; }

private:
    rack::morph::Figure figure;
    int index = 1;
    bool chosen = false;
    juce::Colour accent { 0xffc0a6ff };
};

class ShapeButton final : public juce::Button, private juce::Timer
{
public:
    // A key that is "rolling" shows a different random curve every second, and pressing it gives the open curve the
    // one it shows.
    ShapeButton(const juce::String& name, ShapeCurve shown, bool rolling = false)
        : juce::Button(name), curve(std::move(shown))
    {
        if (rolling)
        {
            roll();
            startTimer(1000);
        }
        setTitle(name);
        setTooltip(name);
        setMouseClickGrabsKeyboardFocus(false);
    }

    void setAccent(juce::Colour colour)
    {
        accent = colour;
        repaint();
    }

    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto face = getLocalBounds().toFloat().reduced(1.f);
        g.setGradientFill(juce::ColourGradient(juce::Colour(down ? 0xff1d2125 : 0xff343a40), 0, face.getY(),
                                               juce::Colour(down ? 0xff262b30 : 0xff1c1f23), 0, face.getBottom(), false));
        g.fillRoundedRectangle(face, 5);
        g.setColour(juce::Colours::black.withAlpha(.8f));
        g.drawRoundedRectangle(face, 5, 1.f);
        if (over)
        {
            g.setColour(accent.withAlpha(.55f));
            g.drawRoundedRectangle(face.reduced(.5f), 5, 1.2f);
        }
        const auto graph = face.reduced(8.f, 9.f).withTrimmedBottom(4.f);
        juce::Path line, fill;
        constexpr int samples = 40;
        for (int i = 0; i <= samples; ++i)
        {
            const auto t = static_cast<float>(i) / samples;
            const juce::Point<float> p(graph.getX() + graph.getWidth() * t, graph.getBottom() - graph.getHeight() * curve.valueAt(t));
            if (i == 0)
            {
                line.startNewSubPath(p);
                fill.startNewSubPath(graph.getX(), graph.getBottom());
            }
            else
                line.lineTo(p);
            fill.lineTo(p);
        }
        fill.lineTo(graph.getRight(), graph.getBottom());
        fill.closeSubPath();
        g.setColour(accent.withAlpha(.18f));
        g.fillPath(fill);
        g.setColour(accent.withAlpha(down || over ? 1.f : .85f));
        g.strokePath(line, juce::PathStrokeType(1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    const ShapeCurve& shown() const { return curve; }

    // A new random curve: a few handles on the grid, each segment bent a little.
    void roll()
    {
        juce::Random random;
        std::vector<int> columns;
        for (int count = 1 + random.nextInt(4); count > 0; --count)
            if (const auto column = 1 + random.nextInt(15); std::find(columns.begin(), columns.end(), column) == columns.end())
                columns.push_back(column);
        std::sort(columns.begin(), columns.end());
        const auto point = [&random](float t) { return juce::String(t) + "," + juce::String(static_cast<float>(random.nextInt(9)) / 8.f)
                                                       + "," + juce::String(random.nextFloat() * 1.2f - .6f); };
        juce::StringArray points { point(0.f) };
        for (const auto column : columns)
            points.add(point(static_cast<float>(column) / 16.f));
        points.add(point(1.f));
        curve = ShapeCurve::fromText(points.joinIntoString(";"));
        repaint();
    }

private:
    void timerCallback() override
    {
        if (isShowing())
            roll();
    }

    ShapeCurve curve;
    juce::Colour accent { 0xffff6fae };
};

class ModDrawer final : public juce::Component
{
public:
    static constexpr int height = 252;
    static constexpr int pages = 9;
    // The travelling figure belongs to the pad rather than to either axis, so it lives on X and Y themselves
    // rather than on a page of its own: both show the pad, and the pad is what the figure is dialled against.
    static constexpr std::array<const char*, pages> names { "LFO 1", "LFO 2", "MACRO", "ENV", "SEQ", "X", "Y", "SHAPE", "SHAPE 2" };
    static constexpr std::array<juce::uint32, pages> colours { 0xffe0473c, 0xfff0b030, 0xff3c98e6, 0xff4fd18b, 0xffb07cf0,
                                                               0xffe6c15a, 0xff8ff5c4, 0xffff6fae, 0xff5ad0e6 };

    explicit ModDrawer(juce::AudioProcessorValueTreeState& state)
        : parameters(state), steps(state), pad(state),
          syncs { state.getRawParameterValue("lfo_1_sync"), state.getRawParameterValue("lfo_2_sync") }
    {
        setComponentID("mod_drawer");
        setTitle("Modulation drawer");
        for (size_t i = 0; i < screens.size(); ++i)
        {
            screens[i] = std::make_unique<ScopeScreen>(juce::Colour(colours[i]), i != 3);
            addChildComponent(*screens[i]);
        }
        addChildComponent(steps);
        addChildComponent(pad);
        addChildComponent(shape);
        addChildComponent(shape2);
        const std::array<std::vector<const char*>, pages> controls {{
            { "lfo_1_active", "lfo_1_shape", "lfo_1_rate", "lfo_1_sync", "lfo_1_division" },
            { "lfo_2_active", "lfo_2_shape", "lfo_2_rate", "lfo_2_sync", "lfo_2_division" },
            { "macro_amount" },
            { "env_source", "env_attack", "env_release", "env_gain" },
            { "seq_division", "seq_unit", "seq_length", "seq_glide", "seq_swing" },
            { "xy_x_amount", "xy_y_amount", "xy_path", "xy_size", "xy_rotation", "xy_x_freq", "xy_y_freq",
              "xy_phase", "xy_rate", "xy_sync", "xy_division" },
            { "xy_x_amount", "xy_y_amount" },
            { "shape_length", "shape_trigger" },
            { "shape2_length", "shape2_trigger" }
        }};
        for (size_t page = 0; page < controls.size(); ++page)
            for (const auto* id : controls[page])
                if (auto* parameter = state.getParameter(id))
                {
                    // The X and Y pages share one pair of knobs.
                    if (byId.count(id) != 0)
                        continue;
                    auto name = parameter->getName(100).fromFirstOccurrenceOf(" ", false, false);
                    // "LFO 1 Rate" and "SHAPE 2 Length" are captioned by what follows the source's name.
                    if (juce::String(id).startsWith("lfo_") || juce::String(id).startsWith("shape2_"))
                        name = name.fromFirstOccurrenceOf(" ", false, false);
                    // Full-size controls in the Tape card's finish: black skirted knobs with aluminium caps,
                    // slide switches and wide selectors.
                    // The PATH page's two switches are compact. A full-size toggle is shifted up 13 px inside
                    // its tile, so it needs about 80 of height before it clears its own caption -- and that
                    // column has four controls to fit into 174. Compact drops the shift and the switch sits in
                    // 44, which is what lets Rate keep the height to be a knob.
                    const auto tight = juce::String(id) == "xy_path" || juce::String(id) == "xy_sync";
                    auto tile = std::make_unique<ParameterTile>(state, *parameter, name, 0, cream, tight);
                    addChildComponent(*tile);
                    byId[id] = tile.get();
                    tiles[page].push_back(std::move(tile));
                }
        for (auto* button : { &random, &clear })
            addChildComponent(*button);
        random.setComponentID("seq_random");
        clear.setComponentID("seq_clear");
        random.onClick = [this]
        {
            juce::Random dice;
            steps.fill([&dice](int) { return dice.nextFloat() * 2.f - 1.f; });
        };
        clear.onClick = [this] { steps.fill([](int) { return 0.f; }); };
        // The ready-made shapes are keys drawn with their curves; pressing one gives the open curve that shape.
        addChildComponent(flatten);
        const auto names = ShapeCurve::presetNames();
        for (int i = 0; i < names.size(); ++i)
        {
            auto key = std::make_unique<ShapeButton>(names[i], ShapeCurve::preset(i));
            key->setComponentID("shape_preset_" + juce::String(i));
            key->onClick = [this, i] { shownShape().apply(ShapeCurve::preset(i)); };
            addChildComponent(*key);
            presetKeys.push_back(std::move(key));
        }
        // The last key rolls a random curve every second; pressing it keeps the one shown and rolls the next.
        auto dice = std::make_unique<ShapeButton>("Random shape", ShapeCurve {}, true);
        dice->setComponentID("shape_random");
        dice->onClick = [this]
        {
            shownShape().apply(randomKey->shown());
            randomKey->roll();
        };
        addChildComponent(*dice);
        randomKey = std::move(dice);
        // The figure catalogue: one key a figure, drawn with its own trace, ten to a page. Pressing one writes
        // the frequencies and the phase onto the knobs, the way a shape key writes a curve.
        for (size_t i = 0; i < rack::morph::figures.size(); ++i)
        {
            auto key = std::make_unique<FigureButton>(rack::morph::figures[i], static_cast<int>(i) + 1);
            key->setComponentID("xy_figure_" + juce::String(i));
            key->onClick = [this, i]
            {
                const auto& figure = rack::morph::figures[i];
                setParameter("xy_x_freq", static_cast<float>(figure.xFreq));
                setParameter("xy_y_freq", static_cast<float>(figure.yFreq));
                setParameter("xy_phase", figure.phase * 100.f);
                markChosenFigure();
            };
            addChildComponent(*key);
            figureKeys.push_back(std::move(key));
        }
        for (auto* strip : { &shapePages, &figurePages })
            addChildComponent(*strip);
        shapePages.setComponentID("shape_pages");
        figurePages.setComponentID("xy_figure_pages");
        shapePages.onPage = [this](int page) { shapePage = page; select(current); };
        figurePages.onPage = [this](int page) { figurePage = page; select(current); };

        flatten.setComponentID("shape_clear");
        flatten.onClick = [this] { shownShape().apply(ShapeCurve::fromText("0,0,0;1,0,0")); };
        setPaintingIsUnclipped(true);
        select(0);
    }

    // Tells the surface which tab was chosen or that the drawer should close.
    std::function<void(int source)> onChoose;
    std::function<void()> onHide;

    int page() const { return current; }

    void select(int source)
    {
        current = juce::jlimit(0, pages - 1, source);
        // The pad and the figure that travels over it are the whole of both axis pages.
        const auto xy = current == 5 || current == 6;
        const auto onPath = xy;
        for (size_t i = 0; i < screens.size(); ++i)
            screens[i]->setVisible(static_cast<int>(i) == current);
        steps.setVisible(current == 4);
        pad.setVisible(xy);
        const auto onShape = current == 7 || current == 8;
        shape.setVisible(current == 7);
        shape2.setVisible(current == 8);
        const auto accent = juce::Colour(colours[static_cast<size_t>(current)]);
        const auto keys = shapeKeys();
        const auto shapeSheets = (static_cast<int>(keys.size()) + keysPerPage - 1) / keysPerPage;
        shapePage = juce::jlimit(0, juce::jmax(0, shapeSheets - 1), shapePage);
        for (size_t i = 0; i < keys.size(); ++i)
        {
            keys[i]->setAccent(accent);
            keys[i]->setVisible(onShape && static_cast<int>(i) / keysPerPage == shapePage);
        }
        shapePages.setAccent(accent);
        shapePages.show(shapeSheets, shapePage);
        shapePages.setVisible(onShape && shapeSheets > 1);

        const auto figureSheets = (static_cast<int>(figureKeys.size()) + keysPerPage - 1) / keysPerPage;
        figurePage = juce::jlimit(0, juce::jmax(0, figureSheets - 1), figurePage);
        for (size_t i = 0; i < figureKeys.size(); ++i)
        {
            figureKeys[i]->setAccent(accent);
            figureKeys[i]->setVisible(onPath && static_cast<int>(i) / keysPerPage == figurePage);
        }
        figurePages.setAccent(accent);
        figurePages.show(figureSheets, figurePage);
        figurePages.setVisible(onPath && figureSheets > 1);
        if (onPath)
            markChosenFigure();

        flatten.setVisible(onShape);
        random.setVisible(current == 4);
        clear.setVisible(current == 4);
        for (size_t p = 0; p < tiles.size(); ++p)
            for (auto& tile : tiles[p])
                tile->setVisible(static_cast<int>(p) == (xy ? 5 : current));
        resized();
        repaint();
    }

    void update(const ModulationActivity& now)
    {
        // A synced LFO follows its Division and ignores Rate, and the other way round: the unused one dims.
        for (const auto* lfo : { "lfo_1_", "lfo_2_" })
        {
            const auto prefix = juce::String(lfo);
            if (auto* sync = byId[prefix + "sync"]; sync != nullptr)
            {
                const auto synced = syncs[prefix == "lfo_1_" ? 0 : 1]->load(std::memory_order_relaxed) >= .5f;
                if (auto* rate = byId[prefix + "rate"])
                    rate->setAlpha(synced ? .35f : 1.f);
                if (auto* division = byId[prefix + "division"])
                    division->setAlpha(synced ? 1.f : .35f);
            }
        }
        pad.setTravelled(now.x, now.y);
        screens[0]->push(now.lfo1);
        screens[1]->push(now.lfo2);
        screens[2]->push(now.macro);
        screens[3]->push(now.envelope);
        steps.setPlaying(now.step);
        shape.setPlayhead(now.shapePhase, now.shape);
        shape2.setPlayhead(now.shape2Phase, now.shape2);
    }

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat();
        // A dark metal tray hanging from under the master section, rounded at the bottom, with a pull grip.
        juce::Path tray;
        tray.addRoundedRectangle(area.getX(), area.getY() - 12.f, area.getWidth(), area.getHeight() + 12.f - 2.f, 10.f);
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff2b3035), 0, area.getY(), juce::Colour(0xff1a1d21), 0, area.getBottom(), false));
        g.fillPath(tray);
        g.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(.6f), 0, area.getY(),
                                               juce::Colours::transparentBlack, 0, area.getY() + 14, false));
        g.fillRect(area.withHeight(14));
        g.setColour(juce::Colours::black.withAlpha(.8f));
        g.strokePath(tray, juce::PathStrokeType(1.f));
        g.setColour(juce::Colour(0xff4a5056));
        g.fillRoundedRectangle(juce::Rectangle<float>(60, 4).withCentre({ area.getCentreX(), area.getBottom() - 9 }), 2);

        // X and Y are one pad: a shared outline in the pad's two colours holds their tabs together.
        {
            const auto group = tabArea(5).getUnion(tabArea(6)).toFloat().expanded(3.f, 3.f);
            const juce::Colour gold(colours[5]), mint(colours[6]);
            g.setGradientFill(juce::ColourGradient(gold.withAlpha(.12f), group.getX(), 0, mint.withAlpha(.12f), group.getRight(), 0, false));
            g.fillRoundedRectangle(group, 8);
            g.setGradientFill(juce::ColourGradient(gold.withAlpha(.6f), group.getX(), 0, mint.withAlpha(.6f), group.getRight(), 0, false));
            g.drawRoundedRectangle(group.reduced(.5f), 8, 1.2f);
        }
        // Tabs, each with its source's colour, and Hide on the right.
        for (int i = 0; i < pages; ++i)
        {
            const auto tab = tabArea(i).toFloat();
            const auto on = i == current;
            g.setColour(on ? juce::Colour(0xff363c42) : juce::Colour(0xff1b1e22));
            g.fillRoundedRectangle(tab, 5);
            g.setColour(juce::Colours::black.withAlpha(.7f));
            g.drawRoundedRectangle(tab.reduced(.5f), 5, 1);
            g.setColour(juce::Colour(colours[static_cast<size_t>(i)]).withAlpha(on ? 1.f : .5f));
            g.fillEllipse(juce::Rectangle<float>(7, 7).withCentre({ tab.getX() + 12, tab.getCentreY() }));
            g.setFont(font(12.f, true));
            g.setColour(on ? cream : cream.withAlpha(.5f));
            g.drawText(names[static_cast<size_t>(i)], tab.withTrimmedLeft(20), juce::Justification::centredLeft);
        }
        g.setFont(font(12.f, true));
        g.setColour(cream.withAlpha(.6f));
        g.drawText(juce::String("Hide ") + juce::String::charToString(0x25b4), hideArea(), juce::Justification::centredRight);
        // The controls sit on a recessed plate, split into the groups the layout below uses.
        const auto plate = controlArea().toFloat();
        g.setColour(juce::Colours::black.withAlpha(.35f));
        g.fillRoundedRectangle(plate, 7);
        g.setColour(juce::Colours::white.withAlpha(.06f));
        g.drawRoundedRectangle(plate.translated(0, 1).reduced(.5f), 7, 1);
        for (const auto& divider : dividers())
        {
            g.setColour(juce::Colours::black.withAlpha(.5f));
            g.drawVerticalLine(divider, plate.getY() + 12, plate.getBottom() - 12);
            g.setColour(juce::Colours::white.withAlpha(.05f));
            g.drawVerticalLine(divider + 1, plate.getY() + 12, plate.getBottom() - 12);
        }
        if (current == 2)
        {
            g.setFont(font(12.5f));
            g.setColour(cream.withAlpha(.65f));
            g.drawFittedText("Turn the Macro, or automate it, to move every knob patched from the MACRO jack at once.",
                             plate.withTrimmedLeft(170).reduced(14, 30).toNearestInt(), juce::Justification::centredLeft, 4);
        }
        if (current == 7 || current == 8)
        {
            g.setFont(font(11.5f));
            g.setColour(cream.withAlpha(.65f));
            const auto grid = shapeGridArea();
            g.drawFittedText("Draw an envelope and patch knobs from the " + juce::String(current == 7 ? "SHAPE" : "SHAPE 2")
                                 + " jack. Loop follows the transport, Bar starts it on every bar, Transient on every hit.",
                             // Below the numbered strip, which took the row this used to start on.
                             juce::Rectangle<int>(grid.getX(), grid.getBottom() + 30, grid.getWidth(), 36),
                             juce::Justification::topLeft, 3);
        }
        if (current == 5 || current == 6)
        {
            g.setFont(font(12.5f));
            g.setColour(cream.withAlpha(.65f));
            g.drawFittedText("Drag on the pad, or on a Grain card's screen, to move both at once. Patch knobs from the "
                             "X and Y jacks; the middle of the pad leaves them where they are.",
                             plate.withTrimmedLeft(300).reduced(12, 26).toNearestInt(), juce::Justification::centredLeft, 5);
        }
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (!event.mouseWasClicked())
            return;
        const auto at = event.getPosition();
        if (hideArea().contains(at))
        {
            if (onHide)
                onHide();
            return;
        }
        for (int i = 0; i < pages; ++i)
            if (tabArea(i).contains(at))
            {
                select(i);
                if (onChoose)
                    onChoose(i);
            }
    }

    void resized() override
    {
        const auto content = contentArea();
        const auto controls = controlArea();
        const auto screen = content.withRight(controls.getX() - 12);
        for (auto& s : screens)
            s->setBounds(screen);
        steps.setBounds(screen);
        pad.setBounds(screen);
        shape.setBounds(screen);
        shape2.setBounds(screen);
        // Each source's controls are laid out on the plate by hand: the main knob large on the left, switches and
        // selectors stacked beside it.
        const auto plate = controls.reduced(10, 6);
        const auto set = [this](const char* id, juce::Rectangle<int> bounds, bool hero = false)
        {
            if (auto* tile = byId[id])
            {
                tile->setHero(hero);
                tile->setBounds(bounds);
            }
        };
        auto left = plate.withWidth(150);
        auto right = plate.withTrimmedLeft(162);
        // A plain knob tile only as tall as caption, knob and readout need, centred on the plate, so the three sit
        // close together instead of spreading over the full height.
        const auto knob = [&plate](juce::Rectangle<int> column)
        {
            return column.withY(plate.getY()).withHeight(plate.getHeight()).withSizeKeepingCentre(column.getWidth(), 106);
        };
        // The same for a large knob: room for its 70 px cap and printed scale, and no more.
        const auto heroKnob = [&plate](juce::Rectangle<int> column)
        {
            return column.withY(plate.getY()).withHeight(plate.getHeight()).withSizeKeepingCentre(column.getWidth(), 132);
        };
        switch (current)
        {
            case 0:
            case 1:
            {
                const juce::String prefix = current == 0 ? "lfo_1_" : "lfo_2_";
                set((prefix + "rate").toRawUTF8(), heroKnob(left), true);
                auto top = right.removeFromTop(right.getHeight() / 2);
                set((prefix + "shape").toRawUTF8(), top.removeFromLeft(top.getWidth() / 2).withTrimmedTop(14));
                set((prefix + "division").toRawUTF8(), top.withTrimmedTop(14));
                set((prefix + "active").toRawUTF8(), right.removeFromLeft(right.getWidth() / 2).withTrimmedTop(6));
                set((prefix + "sync").toRawUTF8(), right.withTrimmedTop(6));
                break;
            }
            case 2:
                set("macro_amount", heroKnob(left), true);
                break;
            case 5:
            case 6:
            {
                // Both axes and the figure that travels over them, on one page. The eight dials go in a row
                // across the whole plate rather than down the narrow column: at 174 of height there is room
                // for one row of knobs and one block beneath it, and the figure catalogue needs the block.
                auto all = plate;
                auto knobs = all.removeFromTop(76);
                const auto wide = knobs.getWidth() / 8;
                for (const auto* id : { "xy_x_amount", "xy_y_amount", "xy_rate", "xy_size", "xy_rotation",
                                        "xy_x_freq", "xy_y_freq", "xy_phase" })
                    set(id, knobs.removeFromLeft(wide));

                auto column = all.withWidth(150);
                // The two switches share a row. Stacked, they would take the height Division needs to stay a
                // selector rather than a readout.
                auto switches = column.removeFromTop(44);
                set("xy_path", switches.removeFromLeft(switches.getWidth() / 2));
                set("xy_sync", switches);
                set("xy_division", column.removeFromTop(48));

                auto rest = all.withTrimmedLeft(162);
                constexpr int gap = 5, columns = 5, keyHeight = 38;
                const auto keyWidth = (rest.getWidth() - gap * (columns - 1)) / columns;
                for (size_t i = 0; i < figureKeys.size(); ++i)
                {
                    const auto onPage = static_cast<int>(i) % keysPerPage;
                    figureKeys[i]->setBounds(juce::Rectangle<int>(rest.getX() + (onPage % columns) * (keyWidth + gap),
                                                                  rest.getY() + (onPage / columns) * (keyHeight + gap),
                                                                  keyWidth, keyHeight));
                }
                figurePages.setBounds(rest.getX(), rest.getY() + 2 * (keyHeight + gap), rest.getWidth(), 14);
                break;
            }
            case 7:
            case 8:
            {
                const juce::String prefix = current == 7 ? "shape_" : "shape2_";
                auto column = left;
                set((prefix + "length").toRawUTF8(), column.removeFromTop(70).withTrimmedTop(10));
                column.removeFromTop(2);
                set((prefix + "trigger").toRawUTF8(), column.removeFromTop(70).withTrimmedTop(10));
                column.removeFromTop(2);
                flatten.setBounds(column.removeFromTop(26).reduced(6, 0));
                // The ready-made shapes: a grid of keys, five across, the random one last, and a hint beneath.
                const auto grid = shapeGridArea();
                constexpr int gap = 6, columns = 5, rows = 2;
                const auto keyWidth = (grid.getWidth() - gap * (columns - 1)) / columns;
                const auto keyHeight = 48;
                const auto keys = shapeKeys();
                // Ten to a page, so a key's place on the grid is its place within its own page.
                for (size_t i = 0; i < keys.size(); ++i)
                {
                    const auto onPage = static_cast<int>(i) % keysPerPage;
                    keys[i]->setBounds(juce::Rectangle<int>(grid.getX() + (onPage % columns) * (keyWidth + gap),
                                                            grid.getY() + (onPage / columns) * (keyHeight + gap), keyWidth, keyHeight));
                }
                shapePages.setBounds(grid.getX(), grid.getBottom() + 4, grid.getWidth(), 22);
                (void) rows;
                break;
            }
            case 3:
            {
                set("env_source", left.withTrimmedTop(30).withHeight(80));
                const auto third = right.getWidth() / 3;
                set("env_attack", knob(right.removeFromLeft(third)));
                set("env_release", knob(right.removeFromLeft(third)));
                set("env_gain", knob(right));
                break;
            }
            default:
            {
                auto column = left;
                set("seq_division", column.removeFromTop(66).withTrimmedTop(10));
                set("seq_unit", column.removeFromTop(66).withTrimmedTop(10));
                column.removeFromTop(4);
                // Random and Clear side by side, to leave the column's height to the two selectors.
                auto keys = column.removeFromTop(30);
                random.setBounds(keys.removeFromLeft(keys.getWidth() / 2).reduced(3, 0));
                clear.setBounds(keys.reduced(3, 0));
                const auto third = right.getWidth() / 3;
                set("seq_length", knob(right.removeFromLeft(third)));
                set("seq_glide", knob(right.removeFromLeft(third)));
                set("seq_swing", knob(right));
                break;
            }
        }
    }

    // Where the plate's group dividers fall for the open page, in this component's coordinates.
    std::vector<int> dividers() const
    {
        if (current == 2 || current == 5 || current == 6)
            return {};
        return { controlArea().reduced(10, 6).getX() + 156 };
    }

    juce::Button& randomButton() { return random; }

private:
    juce::Rectangle<int> tabArea(int i) const { return { 14 + i * 84, 12, 78, 24 }; }
    juce::Rectangle<int> hideArea() const { return { getWidth() - 110, 12, 96, 24 }; }
    // Where the ready-made shape keys sit on the plate: the part right of the Length and Trigger column.
    juce::Rectangle<int> shapeGridArea() const
    {
        return controlArea().reduced(10, 6).withTrimmedLeft(162).withTrimmedTop(6).withHeight(48 * 2 + 6);
    }
    juce::Rectangle<int> contentArea() const { return getLocalBounds().withTrimmedTop(46).reduced(14, 0).withTrimmedBottom(20); }
    juce::Rectangle<int> controlArea() const { return contentArea().removeFromRight(470); }

    juce::AudioProcessorValueTreeState& parameters;
    std::array<std::unique_ptr<ScopeScreen>, 4> screens;
    StepEditor steps;
    XyPad pad;

public:
    ShapeEditor shape { "shape_editor", "SHAPE", juce::Colour(colours[7]) },
        shape2 { "shape2_editor", "SHAPE 2", juce::Colour(colours[8]) };

private:
    ShapeEditor& shownShape() { return current == 8 ? shape2 : shape; }

    std::array<std::vector<std::unique_ptr<ParameterTile>>, pages> tiles;
    std::map<juce::String, ParameterTile*> byId;
    std::array<const std::atomic<float>*, 2> syncs;
    PanelKey random { "Random" }, clear { "Clear" }, flatten { "Clear" };
    std::vector<std::unique_ptr<ShapeButton>> presetKeys;
    std::unique_ptr<ShapeButton> randomKey;
    // Writes a knob from the picker, in the host's own normalised terms and with a gesture round it, so the move
    // lands in automation and undo the same as a drag would.
    void setParameter(const char* id, float value)
    {
        if (auto* parameter = parameters.getParameter(id))
        {
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
            parameter->endChangeGesture();
        }
    }

    // Lights whichever figure the frequencies and phase are currently sitting on, or none when the knobs have
    // been moved off every one of them. This is how the picker reads back a choice it deliberately does not store.
    void markChosenFigure()
    {
        const auto value = [this](const char* id)
        {
            auto* parameter = parameters.getParameter(id);
            return parameter != nullptr ? parameter->convertFrom0to1(parameter->getValue()) : 0.f;
        };
        const auto xFreq = static_cast<int>(std::lround(value("xy_x_freq")));
        const auto yFreq = static_cast<int>(std::lround(value("xy_y_freq")));
        const auto phase = value("xy_phase") * .01f;
        for (auto& key : figureKeys)
        {
            const auto& figure = key->entry();
            key->setChosen(figure.xFreq == xFreq && figure.yFreq == yFreq && std::abs(figure.phase - phase) < 1e-3f);
        }
    }

    std::vector<std::unique_ptr<FigureButton>> figureKeys;
    PageStrip shapePages, figurePages;
    int shapePage = 0, figurePage = 0;
    static constexpr int keysPerPage = 10;

    // Every key of the grid in order: the ready-made shapes, then the random one.
    std::vector<ShapeButton*> shapeKeys() const
    {
        std::vector<ShapeButton*> keys;
        for (const auto& key : presetKeys)
            keys.push_back(key.get());
        if (randomKey != nullptr)
            keys.push_back(randomKey.get());
        return keys;
    }
    int current = 0;
};

// The opening the MOD drawer slides through, below the master section: it clips the drawer so it seems to drop
// out from under the strip. Only the drawer itself takes the mouse.
class ModDrawerWindow final : public juce::Component
{
public:
    explicit ModDrawerWindow(juce::AudioProcessorValueTreeState& state) : drawer(state)
    {
        setInterceptsMouseClicks(false, true);
        addChildComponent(drawer);
    }

    ModDrawer drawer;
    // Called every frame with how far the drawer is out (0 to 1), so the window can grow and shrink with it.
    std::function<void(float shown)> onShown;

    bool isOpen() const { return target > .5f; }

    void open(int source)
    {
        drawer.select(source);
        setOpen(true);
    }

    void setOpen(bool shouldOpen)
    {
        target = shouldOpen ? 1.f : 0.f;
        if (shouldOpen)
            drawer.setVisible(true);
        started = juce::Time::getMillisecondCounterHiRes();
        from = amount;
        if (getPeer() == nullptr)
            amount = target; // No frames without a window: show the finished state.
        place();
    }

    void resized() override { place(); }

private:
    void place()
    {
        // Out quickly and settling (ease out), back in gathering speed (ease in). The drawer's bottom edge
        // and the window's grow together, so the whole drawer slides out as one piece.
        const auto opening = target > from;
        const auto eased = opening ? 1.f - (1.f - amount) * (1.f - amount) * (1.f - amount) : amount * amount;
        const auto height = static_cast<float>(ModDrawer::height);
        drawer.setBounds(0, juce::roundToInt(height * eased - height), getWidth(), ModDrawer::height);
        if (amount <= 0.f && target <= 0.f)
            drawer.setVisible(false);
        if (onShown)
            onShown(eased);
    }

    void tick()
    {
        if (amount == target)
            return;
        const auto u = juce::jlimit(0.f, 1.f, static_cast<float>((juce::Time::getMillisecondCounterHiRes() - started) * .001 / .36));
        amount = from + (target - from) * u;
        if (u >= 1.f)
            amount = target;
        place();
    }

    float amount = 0, target = 0, from = 0;
    double started = 0;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};


// The patch bay: one row per cartridge, with where that card sends what it adds (Tap) and where it reads its input
// from (Feed), and the two bus returns along the bottom. Only the cards seated in the rack get a row, so the panel
// is as long as the patch is. See docs/superpowers/specs/2026-12-07-patch-bus-routing-design.md.
// The cables, as a thing on its own rather than as part of the modulation layer.
//
// A hanging rope of twenty Verlet points, held at both ends, resting on the deck: it is how every lead in the rack
// is drawn, and the patch bay's own signal cables are drawn with it too. Two kinds of cable in one window that
// hung and shone differently would read as two unrelated ideas, when they are the same idea carrying different
// things -- one a control, one audio.
namespace cord
{
struct Rope
{
    static constexpr int points = 20;
    std::array<juce::Point<float>, points> now {}, before {};
    bool ready = false, asleep = false;
    float stir = 0; // Extra slack while the window is being moved; fades once it is still.
    std::optional<juce::Point<float>> dropFrom;
    void reset() { ready = false; asleep = false; stir = 0; }
};

// One frame of the rope: Verlet points under gravity, held at both ends, given some slack and resting on the
// deck's floor. Once it has settled it sleeps, untouched, until an end moves; so a rope never creeps without
// being repainted. Returns true when the rope moved this frame.
// `ease` scales the slack: 1 is a lead across the deck, and a fraction of that is a patch cable crossing a
// few dozen pixels inside a panel, which would otherwise be given a deck's worth of excess rope to dump into a
// very short gap and hang as a flat-bottomed trough with square shoulders.
bool step(Rope& rope, juce::Point<float> from, juce::Point<float> to, std::optional<juce::Point<float>> exit,
                 float floor, bool simulate, float ease = 1.f)
{
    constexpr auto count = Rope::points;
    // Held points: the jack end, the plug end and, when the plug points somewhere, the plug's stiff tail.
    const auto pinned = [&exit](int i) { return i == 0 || i == count - 1 || (exit.has_value() && i == count - 2); };
    // Without frames to swing it (a snapshot), a rope whose ends have moved is simply hung again.
    if (!simulate && rope.ready
        && (rope.now.front().getDistanceFrom(from) > .5f || rope.now.back().getDistanceFrom(to) > .5f))
        rope.ready = false;
    const auto straight = from.getDistanceFrom(to);
    // Only a little longer than the straight run: a gentle sag, never a loop lying on the deck.
    const auto slack = straight * (1.f + (.025f + .012f * rope.stir) * ease) + 6.f * ease;
    const auto segment = slack / static_cast<float>(count - 1);
    if (!rope.ready)
    {
        // Start on a sagging curve so a still picture (and the first frame) looks right.
        const auto start = rope.dropFrom.value_or(to);
        for (int i = 0; i < count; ++i)
        {
            const auto t = static_cast<float>(i) / static_cast<float>(count - 1);
            const auto end = from + (start - from) * t;
            const auto sag = end.translated(0, std::sin(t * juce::MathConstants<float>::pi) * slack * .06f);
            rope.now[static_cast<size_t>(i)] = { sag.x, juce::jmin(sag.y, floor) };
        }
        if (exit)
            rope.now[static_cast<size_t>(count - 2)] = *exit;
        rope.before = rope.now;
        rope.ready = true;
        rope.dropFrom.reset();
        if (!simulate)
        {
            rope.now.front() = from;
            rope.now.back() = to;
            return true;
        }
    }
    if (!simulate)
        return false;
    if (rope.asleep)
    {
        if (rope.now.front().getDistanceFrom(from) < .01f && rope.now.back().getDistanceFrom(to) < .01f)
            return false;
        rope.asleep = false;
    }

    auto motion = 0.f;
    constexpr float gravity = 1400.f, dt = 1.f / 60.f, damping = .965f;
    for (int i = 1; i < count - 1; ++i)
    {
        if (pinned(i))
            continue;
        auto& p = rope.now[static_cast<size_t>(i)];
        auto& q = rope.before[static_cast<size_t>(i)];
        const auto velocity = (p - q) * damping;
        q = p;
        p += velocity + juce::Point<float>(0, gravity * dt * dt);
    }
    const auto oldFirst = rope.now.front(), oldLast = rope.now.back();
    rope.now.front() = rope.before.front() = from;
    rope.now.back() = rope.before.back() = to;
    if (exit)
        rope.now[static_cast<size_t>(count - 2)] = rope.before[static_cast<size_t>(count - 2)] = *exit;
    motion = juce::jmax(oldFirst.getDistanceFrom(from), oldLast.getDistanceFrom(to));
    for (int pass = 0; pass < 14; ++pass)
    {
        for (int i = 0; i < count - 1; ++i)
        {
            auto& a = rope.now[static_cast<size_t>(i)];
            auto& b = rope.now[static_cast<size_t>(i + 1)];
            const auto delta = b - a;
            const auto length = juce::jmax(.001f, delta.getDistanceFromOrigin());
            if (length <= segment)
                continue;
            const auto fix = delta * ((length - segment) / length);
            const auto wa = pinned(i) ? 0.f : 1.f, wb = pinned(i + 1) ? 0.f : 1.f;
            if (wa + wb <= 0.f)
                continue;
            a += fix * (wa / (wa + wb));
            b -= fix * (wb / (wa + wb));
        }
        for (int i = 1; i < count - 1; ++i)
        {
            if (pinned(i))
                continue;
            auto& p = rope.now[static_cast<size_t>(i)];
            if (p.y > floor)
            {
                // Friction where the cable lies on the deck.
                p.y = floor;
                p.x += (rope.before[static_cast<size_t>(i)].x - p.x) * .3f;
            }
        }
    }
    for (int i = 1; i < count - 1; ++i)
        motion = juce::jmax(motion, rope.now[static_cast<size_t>(i)].getDistanceFrom(rope.before[static_cast<size_t>(i)]));
    rope.stir = rope.stir < .01f ? 0.f : rope.stir * .94f;
    if (motion < .02f && rope.stir == 0.f)
    {
        // Settled: stop exactly here, so what is on screen is where the rope stays.
        rope.before = rope.now;
        rope.asleep = true;
    }
    return true;
}

juce::Path ropePath(const Rope& rope)
{
    juce::Path path;
    path.startNewSubPath(rope.now.front());
    for (size_t i = 1; i + 1 < rope.now.size(); ++i)
    {
        const auto middle = (rope.now[i] + rope.now[i + 1]) * .5f;
        path.quadraticTo(rope.now[i], middle);
    }
    path.lineTo(rope.now.back());
    return path;
}

// `scale` thins the whole cable -- core, shadow and highlight together -- for a panel where a deck-weight
// lead would be half the height of the row it crosses.
void strokeCable(juce::Graphics& g, const juce::Path& path, juce::Colour colour, float alpha, float scale = 1.f)
{
    g.setColour(juce::Colours::black.withAlpha(.32f * alpha));
    g.strokePath(path, juce::PathStrokeType(5.f * scale, juce::PathStrokeType::curved, juce::PathStrokeType::rounded),
                 juce::AffineTransform::translation(3.f * scale, 6.f * scale));
    g.setColour(colour.darker(.45f).withAlpha(alpha));
    g.strokePath(path, juce::PathStrokeType(4.6f * scale, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(colour.withAlpha(alpha));
    g.strokePath(path, juce::PathStrokeType(3.2f * scale, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(juce::Colours::white.withAlpha(.3f * alpha));
    g.strokePath(path, juce::PathStrokeType(1.f * scale, juce::PathStrokeType::curved, juce::PathStrokeType::rounded),
                 juce::AffineTransform::translation(-.6f * scale, -.9f * scale));
}

// A panel socket: the same chrome ring round a dark hole the deck's knobs wear, at whatever size the panel has
// room for. Drawn whether or not anything is plugged into it, so an empty TAP or FEED is visibly a place a cable
// could go rather than simply nothing.
void paintSocket(juce::Graphics& g, juce::Point<float> centre, float size, float alpha)
{
    const auto ring = juce::Rectangle<float>(size, size).withCentre(centre);
    g.setColour(juce::Colours::black.withAlpha(.45f * alpha));
    g.fillEllipse(ring.translated(.6f, 1.f).expanded(.6f));
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xffe4e7ea).withAlpha(alpha), ring.getX(), ring.getY(),
                                           juce::Colour(0xff5a5e63).withAlpha(alpha), ring.getRight(),
                                           ring.getBottom(), false));
    g.fillEllipse(ring);
    g.setColour(juce::Colour(0xff050607).withAlpha(juce::jmin(1.f, .6f + alpha * .4f)));
    g.fillEllipse(ring.reduced(size * .26f));
}

// A jack plug: a coloured boot and a nickel sleeve pointing along the cable's last stretch.
// A jack plug pushed into a panel socket, seen from above like the rest of the deck: a round coloured boot with
// a turned metal cap, its shadow falling down and to the right. `towards` is unused for the round plug but kept
// for where the cable comes from.
void paintPlug(juce::Graphics& g, juce::Point<float> tip, juce::Point<float>, juce::Colour colour, float alpha,
               float size = 13.f)
{
    const auto scale = size / 13.f;
    const auto boot = juce::Rectangle<float>(size, size).withCentre(tip);
    g.setColour(juce::Colours::black.withAlpha(.4f * alpha));
    g.fillEllipse(boot.translated(1.5f * scale, 2.5f * scale).expanded(.5f * scale));
    g.setGradientFill(juce::ColourGradient(colour.brighter(.35f).withAlpha(alpha), boot.getX(), boot.getY(),
                                           colour.darker(.55f).withAlpha(alpha), boot.getRight(), boot.getBottom(), false));
    g.fillEllipse(boot);
    g.setColour(juce::Colours::black.withAlpha(.55f * alpha));
    g.drawEllipse(boot.reduced(.3f), .8f);
    // Knurled grip round the boot.
    g.setColour(juce::Colours::black.withAlpha(.22f * alpha));
    for (int k = 0; k < 12; ++k)
    {
        const auto a = static_cast<float>(k) * juce::MathConstants<float>::twoPi / 12.f;
        const juce::Point<float> direction(std::cos(a), std::sin(a));
        g.drawLine(juce::Line<float>(tip + direction * 4.6f * scale, tip + direction * 6.2f * scale), .7f * scale);
    }
    const auto cap = boot.reduced(3.6f * scale);
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xfff2f4f6).withAlpha(alpha), cap.getX(), cap.getY(),
                                           juce::Colour(0xff6e7378).withAlpha(alpha), cap.getRight(), cap.getBottom(), false));
    g.fillEllipse(cap);
    g.setColour(juce::Colours::white.withAlpha(.5f * alpha));
    g.fillEllipse(juce::Rectangle<float>(2.f * scale, 2.f * scale)
                      .withCentre(cap.getCentre().translated(-1.f * scale, -1.f * scale)));
}

}

// The patch bay. The two selectors a card are the whole of what it does, but two selectors a card are not a
// picture of where the sound goes -- and "where does the sound go" is the only question anybody opens this panel
// to ask. So the panel draws the answer: the chain as a line running down it, the two buses as rails beside it,
// and a cable for every tap and every feed, hung with the same physics as the leads in the rack because they are
// the same idea carrying a different thing.
//
// The line breaks above any card that feeds from a bus, because that card no longer listens to the card above it.
// That break is the one thing the old grid of combo boxes could never show.
class PatchBay final : public juce::Component, private juce::Timer
{
public:
    PatchBay(juce::AudioProcessorValueTreeState& parameters, std::vector<int> seated)
        : state(parameters), instances(std::move(seated))
    {
        setComponentID("patch_bay");
        setTitle("Patch bay");
        styleButton(close, ButtonFace::inspectorClose);
        close.setTitle("Close the patch bay");
        close.setComponentID("close_patch_bay");
        addAndMakeVisible(close);
        addAndMakeVisible(view);
        view.setViewedComponent(&rows, false);
        view.setScrollBarsShown(true, false);
        view.setScrollBarThickness(8);

        for (const auto instance : instances)
        {
            auto row = std::make_unique<Row>();
            const auto prefix = effectPrefix(instance);
            row->name = modules[static_cast<size_t>(instance) % modules.size()].name;
            if (const auto suffix = rack::copySuffix(instance / static_cast<int>(modules.size())); suffix.isNotEmpty())
                row->name += suffix;
            row->instance = instance;
            for (auto [box, id] : { std::pair { &row->tap, "tap" }, std::pair { &row->feed, "feed" } })
            {
                auto* parameter = dynamic_cast<juce::AudioParameterChoice*>(state.getParameter(prefix + id));
                if (parameter == nullptr)
                    continue;
                box->addItemList(parameter->choices, 1);
                box->setComponentID(prefix + "bay_" + id);
                box->setTitle(parameter->getName(100));
                box->setJustificationType(juce::Justification::centred);
                box->setMouseClickGrabsKeyboardFocus(false);
                box->getProperties().set("cassette_header_text", true);
                rows.addAndMakeVisible(*box);
            }
            row->tapLink = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
                state, prefix + "tap", row->tap);
            row->feedLink = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
                state, prefix + "feed", row->feed);
            // A change on any row redraws the whole panel, so the lit bus letters stay in step.
            row->tap.onChange = [this] { rows.repaint(); if (onChange) onChange(); };
            row->feed.onChange = [this] { rows.repaint(); if (onChange) onChange(); };
            list.push_back(std::move(row));
        }

        // Three routes reach the output: the main chain and the two buses. Each gets a level and a place in the
        // stereo field, so a rack can carry a mix down the middle and two more either side of it. Main is first,
        // because it is the one the sound starts on.
        const std::array<std::array<juce::String, 4>, 1 + rack::busCount> routes {{
            { "main_return", "Main Return", "main_pan", "Main Pan" },
            { "bus_a_return", "A Return", "bus_a_pan", "A Pan" },
            { "bus_b_return", "B Return", "bus_b_pan", "B Pan" } }};
        for (size_t route = 0; route < routes.size(); ++route)
        {
            const auto colour = route == 0 ? juce::Colour(0xffa8bcc6) : patchBusColour(static_cast<int>(route) - 1);
            auto* parameter = state.getParameter(routes[route][0]);
            if (parameter == nullptr)
                continue;
            auto tile = std::make_unique<ParameterTile>(state, *parameter, routes[route][1],
                                                        modules.size(), colour, false);
            addAndMakeVisible(*tile);
            returns.push_back(std::move(tile));
            // Where that route lands in the stereo field. A bus carries the wet of every card that taps it, so it
            // is a mix of its own and wants placing like one; so is what comes down the chain.
            if (auto* panning = state.getParameter(routes[route][2]))
            {
                auto knob = std::make_unique<ParameterTile>(state, *panning, routes[route][3],
                                                            modules.size(), colour, false);
                addAndMakeVisible(*knob);
                pans.push_back(std::move(knob));
            }
        }
        rows.setPaintingIsUnclipped(false);
        rows.onPaint = [this](juce::Graphics& g) { paintRows(g); };
        startTimerHz(60);
    }

    std::function<void()> onChange;
    juce::TextButton close;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        g.setColour(juce::Colour(0xff0b1216));
        g.fillRoundedRectangle(area, 8);
        g.setColour(juce::Colours::black.withAlpha(.75f));
        g.drawRoundedRectangle(area, 8, 1.4f);
        g.setColour(juce::Colours::white.withAlpha(.08f));
        g.drawRoundedRectangle(area.reduced(1.4f), 7, 1);
        retro::title(g, headerArea.toNearestInt(), "PATCH BAY", modules.size(), 20.f);
        // Two short lines in a band of their own. They used to be drawn in the header's own rectangle pushed down
        // a little, which reached into the caption row below and printed over CARD, TAP and FEED.
        // A worked example rather than a definition. Two abstract sentences about what TAP and FEED "mean" are
        // what left this panel confusing; one concrete chain anybody can picture is what it needed.
        g.setFont(readoutFont(10.f));
        const auto note = noteArea.toNearestInt();
        const auto half = note.getHeight() / 3;
        g.setColour(juce::Colour(0xffc4d4dc));
        g.drawText("TAP sends a card's wet to a bus. FEED takes a card's input from one.",
                   note.withHeight(half), juce::Justification::centred);
        g.setColour(juce::Colour(0xff8fa3ad));
        g.drawText("A card left on Main hears the card above it, as it always did.",
                   note.withHeight(half).translated(0, half), juce::Justification::centred);
        // The column captions sit over the scroll view.
        g.setFont(readoutFont(10.5f));
        g.setColour(juce::Colour(0xffb9c8d0));
        const auto captions = captionArea.toNearestInt();
        g.drawText("CARD", captions.withWidth(nameWidth).translated(10, 0), juce::Justification::centredLeft);
        g.drawText("TAP", captions.withWidth(boxWidth).withX(captions.getX() + nameWidth + 10),
                   juce::Justification::centred);
        g.drawText("FEED", captions.withWidth(boxWidth).withX(captions.getX() + nameWidth + boxWidth + 20),
                   juce::Justification::centred);
        // The diagram's own captions, lined up with the spine and the two rails below them.
        const auto diagram = captions.withX(view.getX()).withWidth(view.getWidth() - 10);
        g.setColour(juce::Colour(0xff8fa3ad));
        g.drawText("CHAIN", diagram.withWidth(52).withX(diagram.getRight() - spineRight - 26),
                   juce::Justification::centred);
        for (int bus = 0; bus < rack::busCount; ++bus)
        {
            g.setColour(patchBusColour(bus).withAlpha(.95f));
            g.drawText(bus == 0 ? "A" : "B",
                       diagram.withWidth(18).withX(diagram.getRight() - railRight(bus) - 9),
                       juce::Justification::centred);
        }
        // The rails leave the list and run to their Return knobs. The long stretch is drawn here, under the
        // footer's tiles, so it may pass behind the other Return's caption; the last stretch and the plug are
        // drawn again in paintOverChildren, on top, so the cable visibly ends in its knob's socket.
        for (int route = 0; route <= rack::busCount; ++route)
            if (const auto run = returnRun(route))
            {
                cord::strokeCable(g, run->first, routeColour(route), .9f, cableScale);
                cord::strokeCable(g, run->second, routeColour(route), .9f, cableScale);
            }
        if (list.empty())
        {
            g.setColour(juce::Colour(0xff6f8088));
            g.setFont(readoutFont(12.f));
            g.drawText("Put a cartridge in the rack to patch it.", view.getBounds(), juce::Justification::centred);
        }
    }

    // The last stretch of each Return cable and its plug, over the footer's tiles: a cable lies on top of the
    // panel it is plugged into, and the plug has to be drawn after the knob or the knob covers it.
    void paintOverChildren(juce::Graphics& g) override
    {
        for (int route = 0; route <= rack::busCount; ++route)
            if (const auto run = returnRun(route))
            {
                cord::strokeCable(g, run->second, routeColour(route), .9f, cableScale);
                cord::paintPlug(g, run->second.getCurrentPosition(), {}, routeColour(route), 1.f, plugSize);
            }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(14, 12);
        close.setBounds(area.removeFromTop(0).withSize(18, 18).withX(getWidth() - 32).withY(12));
        headerArea = area.removeFromTop(26).toFloat();
        noteArea = area.removeFromTop(30).toFloat();
        captionArea = area.removeFromTop(18).toFloat();
        auto footer = area.removeFromBottom(74);
        // The list stops short of the footer: the band left over is the lane the two Return cables run along
        // on their way to their knobs, and without it they can only cut straight across the tiles.
        view.setBounds(area.withTrimmedBottom(returnLane));
        rows.setSize(view.getWidth() - 10, juce::jmax(view.getHeight(), static_cast<int>(list.size()) * rowHeight + 4));
        for (size_t i = 0; i < list.size(); ++i)
        {
            const auto top = 2 + static_cast<int>(i) * rowHeight;
            const auto x = nameWidth + 10;
            list[i]->tap.setBounds(x, top + 4, boxWidth, rowHeight - 10);
            list[i]->feed.setBounds(x + boxWidth + 10, top + 4, boxWidth, rowHeight - 10);
        }
        const auto tiles = static_cast<int>(returns.size() + pans.size());
        const auto slot = footer.getWidth() / juce::jmax(1, tiles);
        for (size_t i = 0; i < returns.size(); ++i)
        {
            returns[i]->setBounds(footer.removeFromLeft(slot).reduced(4, 2));
            if (i < pans.size())
                pans[i]->setBounds(footer.removeFromLeft(slot).reduced(4, 2));
        }
    }

private:
    // The scroll view's content: the card names and the lit bus letters, drawn behind the two selectors a row.
    class Rows final : public juce::Component
    {
    public:
        std::function<void(juce::Graphics&)> onPaint;
        void paint(juce::Graphics& g) override { if (onPaint) onPaint(g); }
    };

    struct Row
    {
        juce::String name;
        int instance = -1;
        juce::ComboBox tap, feed;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> tapLink, feedLink;
        cord::Rope tapRope, feedRope;
    };

    // Route 0 is the main chain, 1 and 2 the buses; Main wears the chain's own grey.
    static juce::Colour routeColour(int route)
    {
        return route == 0 ? juce::Colour(0xffa8bcc6) : patchBusColour(route - 1);
    }

    // "A only" and "B only" sit after "A" and "B" in a Tap selector, so a stored index never moves. Both mean
    // the same rail; what they add is that the card comes off the main path, which the chain line shows.
    static int tappedBus(int selected) { return rack::tappedBus(selected); }
    static bool tapsOnly(int selected) { return rack::tapsOnlyToBus(selected); }

    // Where a row's own bits of the diagram sit, measured in from the right edge of the scrolling content.
    static int railRight(int bus) { return bus == 0 ? 60 : 24; }
    static constexpr int spineRight = 128;

    juce::Point<float> node(int index) const
    {
        return { static_cast<float>(rows.getWidth() - spineRight),
                 static_cast<float>(2 + index * rowHeight + rowHeight / 2) };
    }

    // The two jacks on a card's place in the chain: FEED above the node (the sound coming in), TAP below it
    // (the sound going out), both clear of the node's ring so a plug seats in a hole rather than over a dot.
    juce::Point<float> socketOn(int index, bool tap) const
    {
        return node(index).translated(17.f, tap ? 8.f : -8.f);
    }

    // The plug's stiff tail, so a cable arrives along the way it is pointing. On the deck that is a fixed 13px;
    // here a run is barely sixty, and a fixed tail would eat a quarter of it and leave the slack nowhere to go
    // but straight down.
    static float tailFor(juce::Point<float> a, juce::Point<float> b)
    {
        return juce::jmin(5.f, a.getDistanceFrom(b) * .1f);
    }

    juce::Point<float> railAt(int bus, float y) const
    {
        return { static_cast<float>(rows.getWidth() - railRight(bus)), y };
    }

    void paintRows(juce::Graphics& g)
    {
        const auto spine = static_cast<float>(rows.getWidth() - spineRight);
        const auto floor = static_cast<float>(rows.getHeight());

        // The two bus rails, the full height of the list.
        for (int bus = 0; bus < rack::busCount; ++bus)
        {
            const auto x = static_cast<float>(rows.getWidth() - railRight(bus));
            auto used = false;
            for (const auto& row : list)
                used = used || tappedBus(row->tap.getSelectedItemIndex()) == bus + 1
                            || row->feed.getSelectedItemIndex() == bus + 1;
            g.setColour(patchBusColour(bus).withAlpha(used ? .7f : .3f));
            g.drawLine(x, 0.f, x, floor, 2.6f);
        }

        // Each card's own little jack panel: a plate hung off its place on the chain, with a hole for TAP and
        // a hole for FEED whether or not anything is in them. Hung off the node rather than floating beside it,
        // because a plug seventeen pixels from a dot reads as a cable that has come loose, while a plug in a
        // plate that is plainly part of the card reads as a cable that is in. Drawn before the chain, so the
        // chain and its chevrons still run down the front of them.
        for (size_t i = 0; i < list.size(); ++i)
        {
            const auto here = node(static_cast<int>(i));
            const auto out = socketOn(static_cast<int>(i), true);
            const auto in = socketOn(static_cast<int>(i), false);
            const auto plate = juce::Rectangle<float>(here.x - 3.f, in.y - 8.f, out.x - here.x + 12.f,
                                                      out.y - in.y + 16.f);
            g.setColour(juce::Colour(0xff161f25));
            g.fillRoundedRectangle(plate, 4.f);
            g.setColour(juce::Colours::white.withAlpha(.07f));
            g.drawRoundedRectangle(plate.reduced(.5f), 4.f, 1.f);
            cord::paintSocket(g, out, socketSize, list[i]->tap.getSelectedItemIndex() > 0 ? 1.f : .55f);
            cord::paintSocket(g, in, socketSize, list[i]->feed.getSelectedItemIndex() > 0 ? 1.f : .55f);
        }

        // The chain, running down the list. The segment above a card that feeds from a bus is drawn broken,
        // because that card is not listening to the card above it any more -- which is the whole point of FEED and
        // the one thing a column of combo boxes cannot tell you.
        for (size_t i = 0; i < list.size(); ++i)
        {
            const auto here = node(static_cast<int>(i));
            if (i > 0)
            {
                const auto above = node(static_cast<int>(i) - 1);
                const auto broken = list[i]->feed.getSelectedItemIndex() > 0;
                if (broken)
                {
                    g.setColour(juce::Colour(0xff55676f));
                    const float dashes[] = { 3.f, 5.f };
                    g.drawDashedLine(juce::Line<float>(above, here), dashes, 2, 2.f);
                }
                else
                {
                    g.setColour(juce::Colour(0xffa8bcc6).withAlpha(.85f));
                    g.drawLine(above.x, above.y, here.x, here.y, 2.8f);
                    // A chevron halfway down, so which way the sound is going is never a guess.
                    const auto middle = (above + here) * .5f;
                    juce::Path arrow;
                    arrow.addTriangle(middle.x - 4.2f, middle.y - 3.4f, middle.x + 4.2f, middle.y - 3.4f,
                                      middle.x, middle.y + 4.f);
                    g.fillPath(arrow);
                }
            }
            // The card's place on the chain.
            const auto lit = list[i]->tap.getSelectedItemIndex() > 0 || list[i]->feed.getSelectedItemIndex() > 0;
            g.setColour(juce::Colour(0xff0b1216));
            g.fillEllipse(juce::Rectangle<float>(11.f, 11.f).withCentre(here));
            g.setColour(lit ? juce::Colours::white.withAlpha(.9f) : juce::Colour(0xff7b8c94));
            g.drawEllipse(juce::Rectangle<float>(9.f, 9.f).withCentre(here), 1.6f);
        }

        for (size_t i = 0; i < list.size(); ++i)
        {
            const auto top = 2 + static_cast<int>(i) * rowHeight;
            const juce::Rectangle<int> row(0, top, rows.getWidth(), rowHeight);
            if (i % 2 == 0)
            {
                g.setColour(juce::Colours::white.withAlpha(.03f));
                g.fillRect(row);
            }
            const auto tapped = tappedBus(list[i]->tap.getSelectedItemIndex());
            const auto only = tapsOnly(list[i]->tap.getSelectedItemIndex());
            const auto fed = list[i]->feed.getSelectedItemIndex();
            g.setFont(readoutFont(12.f));
            g.setColour(only ? patchBusColour(tapped - 1)
                             : tapped > 0 || fed > 0 ? juce::Colours::white.withAlpha(.95f)
                                                     : juce::Colour(0xff9fb0b8));
            g.drawText(list[i]->name, row.withWidth(nameWidth).translated(10, 0), juce::Justification::centredLeft);

            const auto here = node(static_cast<int>(i));
            const auto out = socketOn(static_cast<int>(i), true);
            const auto in = socketOn(static_cast<int>(i), false);

            // The cables. Both ends carry a plug, because both ends are plugged into something: a jack on the
            // card and a point on the rail. An earlier pass put the plug only on the end the signal arrives at,
            // which is true of the signal and says nothing to the eye -- it read as a cable that had come loose.
            // Hung, not stepped. The physics is advanced once a frame in timerCallback; integrating it here as
            // well would run gravity on every repaint, and the panel would be drawing a cable still swinging
            // from the last one.
            if (tapped > 0)
            {
                const auto colour = patchBusColour(tapped - 1);
                const auto to = railAt(tapped - 1, out.y);
                cord::step(list[i]->tapRope, out, to, to.translated(-tailFor(out, to), 0.f), floor, false, cableEase);
                // A jack on the rail as well as on the card: without it the rail simply runs on through the
                // plug, and a plug a line passes through is a bead on a wire, not a cable plugged into a bus.
                cord::paintSocket(g, to, socketSize, 1.f);
                cord::strokeCable(g, cord::ropePath(list[i]->tapRope), colour, 1.f, cableScale);
                cord::paintPlug(g, out, to, colour, 1.f, plugSize);
                cord::paintPlug(g, to, out, colour, 1.f, plugSize);
            }
            if (fed > 0)
            {
                const auto colour = patchBusColour(fed - 1);
                const auto from = railAt(fed - 1, in.y);
                cord::step(list[i]->feedRope, from, in, in.translated(tailFor(from, in), 0.f), floor, false, cableEase);
                cord::paintSocket(g, from, socketSize, 1.f);
                cord::strokeCable(g, cord::ropePath(list[i]->feedRope), colour, 1.f, cableScale);
                cord::paintPlug(g, from, in, colour, 1.f, plugSize);
                cord::paintPlug(g, in, from, colour, 1.f, plugSize);
            }
            // The jack plate is hung over the node's right side, so the node is redrawn here, on top of both
            // the plate and any cable, and stays a clean ring on the chain.
            g.setColour(juce::Colour(0xff0b1216));
            g.fillEllipse(juce::Rectangle<float>(8.f, 8.f).withCentre(here));
            g.setColour(tapped > 0 || fed > 0 ? juce::Colours::white.withAlpha(.9f) : juce::Colour(0xff7b8c94));
            g.drawEllipse(juce::Rectangle<float>(8.f, 8.f).withCentre(here), 1.6f);
        }
    }

    // The ropes swing until they settle, and then the panel stops repainting: a cable that crept without being
    // redrawn would leave its last frame behind on the panel.
    void timerCallback() override
    {
        if (list.empty())
            return;
        const auto floor = static_cast<float>(rows.getHeight());
        auto moved = false;
        for (size_t i = 0; i < list.size(); ++i)
        {
            // Folded, like the paint pass. These two disagreed: paint drew the lead to the A rail while the
            // physics settled it against the B one, so a cable on "A only" was being pulled two ways.
            if (const auto tapped = tappedBus(list[i]->tap.getSelectedItemIndex()); tapped > 0)
            {
                const auto out = socketOn(static_cast<int>(i), true);
                const auto to = railAt(tapped - 1, out.y);
                // The plug's stiff tail, so the cable arrives at the rail along the way it is pointing rather
                // than falling into it: the same thing the rack does where a lead meets a knob.
                moved = cord::step(list[i]->tapRope, out, to, to.translated(-tailFor(out, to), 0.f), floor, true,
                                   cableEase) || moved;
            }
            if (const auto fed = rack::fedBus(list[i]->feed.getSelectedItemIndex()); fed > 0)
            {
                const auto in = socketOn(static_cast<int>(i), false);
                const auto from = railAt(fed - 1, in.y);
                moved = cord::step(list[i]->feedRope, from, in, in.translated(tailFor(from, in), 0.f), floor, true,
                                   cableEase) || moved;
            }
        }
        if (moved)
            rows.repaint();
    }

    // A little more air than the selectors need, so the cables between two rows have somewhere to hang.
    // The panel is wider than it was, for the third route's knobs; the name and the two selectors take that room
    // rather than leaving a gap between FEED and the diagram, and a selector now has to hold "A only" as well.
    static constexpr int rowHeight = 34, nameWidth = 150, boxWidth = 112;
    // A panel's worth of cable rather than a deck's: a thinner lead, a smaller plug, a jack to match, and only a
    // fraction of the deck's slack, which over sixty pixels is the difference between a cable and a drainpipe.
    // The plug is smaller than the jack it sits in, so a ring of the socket shows round it: that collar is
    // the whole difference between a cable that ends somewhere and a cable that ends on something.
    static constexpr float plugSize = 8.f, socketSize = 11.f, cableScale = .66f, cableEase = .3f;
    static constexpr int returnLane = 32;

    // A Return cable, in two pieces: the long run from the rail to just above its knob, and the last stretch
    // down into the knob's socket. The run is drawn under the footer's tiles and the stretch over them, so the
    // cable passes behind the other Return's caption and still ends, visibly, in a socket.
    //
    // Each route takes its own lane out of the list -- Main the highest, because its knob is the far one and
    // its run crosses the whole panel, then A, then B, whose knob drops almost straight down. On separate lanes
    // none crosses another, and each leaves the line it belongs to: the chain's spine for Main, its own rail
    // for each bus.
    std::optional<std::pair<juce::Path, juce::Path>> returnRun(int route) const
    {
        if (returns.size() <= static_cast<size_t>(route))
            return {};
        auto* tile = returns[static_cast<size_t>(route)].get();
        const auto where = tile->knobSocket();
        if (!where)
            return {};
        const juce::Point<float> socket(where->x + static_cast<float>(tile->getX()),
                                        where->y + static_cast<float>(tile->getY()));
        const auto railX = static_cast<float>(view.getRight() - 10 - (route == 0 ? spineRight : railRight(route - 1)));
        const auto top = static_cast<float>(view.getBottom());
        const auto lane = top + 7.f + static_cast<float>(route) * 8.f;
        // The cable comes down to the right of the knob and turns in sideways, the way a hand would push a
        // plug home. Dropping straight onto the socket would run the cable through the Return's own caption,
        // which sits directly above it.
        const auto approach = socket.x + 17.f;
        const auto handoff = juce::jmax(lane + 4.f, socket.y - 11.f);
        // Room for the two corners; a run shorter than that is drawn as one curve instead of a flat line
        // between two elbows.
        const auto turn = juce::jmin(18.f, juce::jmax(2.f, (railX - approach) * .35f));

        juce::Path run;
        run.startNewSubPath(railX, top);
        run.cubicTo(railX, lane - 4.f, railX - turn * .35f, lane, railX - turn, lane);
        run.lineTo(approach + turn, lane);
        run.cubicTo(approach + turn * .35f, lane, approach, lane + 4.f, approach, handoff);

        juce::Path stretch;
        stretch.startNewSubPath(approach, handoff);
        stretch.cubicTo(approach, socket.y - 2.f, approach - 7.f, socket.y, socket.x, socket.y);
        return std::make_pair(std::move(run), std::move(stretch));
    }

    juce::AudioProcessorValueTreeState& state;
    std::vector<int> instances;
    std::vector<std::unique_ptr<Row>> list;
    std::vector<std::unique_ptr<ParameterTile>> returns, pans;
    juce::Viewport view;
    Rows rows;
    juce::Rectangle<float> headerArea, noteArea, captionArea;
};


// The Effects guide: what every card is for and what each of its knobs does, in plain words, with the
// categories beside each name and a search that reaches all of it. The text is data (see EffectGuide.h), the
// rack's own parameter list supplies every knob's name, and the editor suite checks the two against each other,
// so a card cannot grow a knob this page does not explain.
class GuidePage final : public juce::Component
{
public:
    explicit GuidePage(juce::AudioProcessorValueTreeState& parameters)
    {
        setComponentID("effects_guide");
        setTitle("Effects guide");
        styleButton(close, ButtonFace::inspectorClose);
        close.setTitle("Close the effects guide");
        close.setComponentID("close_effects_guide");
        addAndMakeVisible(close);

        search.setComponentID("guide_search");
        search.setTitle("Search the effects guide");
        styleSearchField(search, 12.f, "Search effects, categories or knobs");
        search.onTextChange = [this] { filter(); };
        addAndMakeVisible(search);

        // One chip per category. Several may be lit at once: a card has to answer to every lit chip, so
        // Reverb and FLIPMATIK together asks for the strange reverbs rather than for both lists at once.
        for (const auto& name : guide::categories())
        {
            auto chip = std::make_unique<juce::TextButton>(name);
            chip->setComponentID("guide_tag_" + name.toLowerCase());
            chip->setClickingTogglesState(true);
            styleButton(*chip, ButtonFace::chip);
            chip->onClick = [this] { filter(); };
            addAndMakeVisible(*chip);
            tags.push_back(std::move(chip));
        }

        addAndMakeVisible(view);
        view.setViewedComponent(&body, false);
        view.setScrollBarsShown(true, false);
        view.setScrollBarThickness(8);
        body.owner = this;

        // Every card, in the rack's own order, with the rack's own name for each knob.
        for (const auto& card : guide::cards())
        {
            if (card.effect >= modules.size())
                continue;
            Entry entry;
            entry.effect = card.effect;
            entry.name = juce::String(modules[card.effect].name).toUpperCase();
            entry.tags = juce::String(card.tags);
            entry.says = juce::String(card.says);
            for (const auto& knob : card.knobs)
            {
                const auto* parameter = parameters.getParameter(knob.id);
                auto name = parameter != nullptr ? parameter->getName(100) : juce::String(knob.id);
                // The rack's names carry the card's own name ("Halo Decay"); on the card's own page it is
                // already in the heading, so only the knob is left.
                const juce::String own(modules[card.effect].name);
                if (name.startsWith(own + " "))
                    name = name.substring(own.length() + 1);
                entry.knobs.push_back({ name.toUpperCase(), juce::String(knob.says) });
            }
            entries.push_back(std::move(entry));
        }
        // Then the parts of the rack that are not cards at all.
        for (const auto& part : guide::parts())
        {
            Entry entry;
            entry.effect = modules.size();
            entry.name = juce::String(part.name).toUpperCase();
            entry.tags = juce::String(part.tags);
            entry.says = juce::String(part.says);
            entries.push_back(std::move(entry));
        }
        filter();
    }

    juce::TextButton close;
    // The housing drawn behind the field (retro::searchWindow); the editor sits on its glass.
    juce::Rectangle<int> searchWell;

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        g.setColour(juce::Colour(0xff0b1216));
        g.fillRoundedRectangle(area, 8);
        g.setColour(juce::Colours::black.withAlpha(.75f));
        g.drawRoundedRectangle(area, 8, 1.4f);
        g.setColour(juce::Colours::white.withAlpha(.08f));
        g.drawRoundedRectangle(area.reduced(1.4f), 7, 1);
        retro::title(g, headerArea.toNearestInt(), "EFFECTS GUIDE", modules.size(), 20.f);
        retro::searchWindow(g, searchWell);
        g.setFont(readoutFont(10.f));
        g.setColour(juce::Colour(0xff8fa3ad));
        g.drawText(juce::String(shown) + " of " + juce::String(static_cast<int>(entries.size())) + " entries",
                   countArea.toNearestInt(), juce::Justification::centredRight);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(14, 12);
        close.setBounds(juce::Rectangle<int>(18, 18).withX(getWidth() - 32).withY(12));
        headerArea = area.removeFromTop(26).toFloat();
        area.removeFromTop(8);
        auto searchRow = area.removeFromTop(26);
        countArea = searchRow.removeFromRight(110).toFloat();
        // The page's field wears the same window as the shelf's, so the two searches are plainly one part
        // used twice rather than two widgets that happen to do the same job.
        searchWell = searchRow.removeFromLeft(juce::jmin(320, searchRow.getWidth()));
        search.setBounds(retro::searchText(searchWell));
        area.removeFromTop(8);
        // The chips wrap onto as many rows as they need, so the page does not care how many categories there are.
        auto chipRow = area.removeFromTop(0);
        auto x = area.getX();
        auto y = area.getY();
        const auto rowHeight = 20, gap = 5;
        for (auto& chip : tags)
        {
            const auto width = chipWidth(chip->getButtonText());
            if (x + width > area.getRight())
            {
                x = area.getX();
                y += rowHeight + gap;
            }
            chip->setBounds(x, y, width, rowHeight);
            x += width + gap;
        }
        juce::ignoreUnused(chipRow);
        area.removeFromTop(y + rowHeight + 10 - area.getY());
        view.setBounds(area);
        body.setSize(area.getWidth() - 10, body.wanted(area.getWidth() - 10));
    }

private:
    struct Entry
    {
        size_t effect = 0;
        juce::String name, tags, says;
        std::vector<std::pair<juce::String, juce::String>> knobs;
        bool visible = true;
    };

    // One wrapped paragraph, measured and drawn the same way, so the page's height is what it actually needs.
    static juce::TextLayout wrap(const juce::String& text, float size, juce::Colour colour, float width,
                                 bool bold = false)
    {
        juce::AttributedString attributed;
        attributed.setWordWrap(juce::AttributedString::byWord);
        attributed.append(text, bold ? readoutFont(size).boldened() : readoutFont(size), colour);
        juce::TextLayout layout;
        layout.createLayout(attributed, juce::jmax(40.f, width));
        return layout;
    }

    void filter()
    {
        const auto typed = search.getText().trim();
        juce::StringArray wanted;
        for (const auto& chip : tags)
            if (chip->getToggleState())
                wanted.add(chip->getButtonText());
        shown = 0;
        for (auto& entry : entries)
        {
            const auto isCard = entry.effect < modules.size();
            auto fits = true;
            for (const auto& tag : wanted)
                fits = fits && entry.tags.containsIgnoreCase(tag);
            if (fits && typed.isNotEmpty())
                fits = isCard ? guide::matches(entry.effect, typed)
                              : entry.name.containsIgnoreCase(typed) || entry.says.containsIgnoreCase(typed)
                                    || entry.tags.containsIgnoreCase(typed);
            entry.visible = fits;
            shown += fits ? 1 : 0;
        }
        body.setSize(view.getWidth() - 10, body.wanted(view.getWidth() - 10));
        body.repaint();
        repaint();
    }

    // The scrolled list. It measures itself from the same layouts it draws, so nothing is ever cut off.
    class Body final : public juce::Component
    {
    public:
        GuidePage* owner = nullptr;

        int wanted(int width)
        {
            return owner != nullptr ? owner->run(nullptr, static_cast<float>(width)) : 10;
        }

        void paint(juce::Graphics& g) override
        {
            if (owner != nullptr)
                owner->run(&g, static_cast<float>(getWidth()));
        }
    };

    // Lays the list out, and draws it when given a Graphics: one pass, so the measuring and the drawing can
    // never disagree about where a line goes.
    int run(juce::Graphics* g, float width)
    {
        const auto left = 4.f, textWidth = width - 16.f;
        auto y = 2.f;
        auto first = true;
        for (const auto& entry : entries)
        {
            if (!entry.visible)
                continue;
            if (!first)
            {
                if (g != nullptr)
                {
                    g->setColour(juce::Colours::white.withAlpha(.07f));
                    g->fillRect(left, y + 6.f, textWidth, 1.f);
                }
                y += 16.f;
            }
            first = false;
            const auto heading = wrap(entry.name, 13.f, juce::Colour(0xfff2f7f9), textWidth * .62f, true);
            if (g != nullptr)
            {
                heading.draw(*g, juce::Rectangle<float>(left, y, textWidth * .62f, heading.getHeight()));
                // The categories, as chips, at the right of the heading: the answer to "what kind of thing is
                // this card" without reading a word of the description.
                auto x = width - 12.f;
                const auto words = juce::StringArray::fromTokens(entry.tags, ",", "");
                for (int i = words.size(); --i >= 0;)
                {
                    const auto word = words[i].trim();
                    const auto chipWidth = juce::GlyphArrangement::getStringWidth(readoutFont(9.5f), word) + 12.f;
                    const juce::Rectangle<float> chip(x - chipWidth, y + 1.f, chipWidth, 14.f);
                    const auto accent = word.equalsIgnoreCase("FLIPMATIK") ? juce::Colour(0xffff6fae)
                                                                           : juce::Colour(0xff46c4e0);
                    g->setColour(accent.withAlpha(.16f));
                    g->fillRoundedRectangle(chip, 3.f);
                    g->setColour(accent.withAlpha(.85f));
                    g->setFont(readoutFont(9.5f));
                    g->drawText(word, chip, juce::Justification::centred);
                    x -= chipWidth + 4.f;
                }
            }
            y += juce::jmax(heading.getHeight(), 16.f) + 4.f;
            const auto says = wrap(entry.says, 11.5f, juce::Colour(0xffc4d4dc), textWidth);
            if (g != nullptr)
                says.draw(*g, juce::Rectangle<float>(left, y, textWidth, says.getHeight()));
            y += says.getHeight() + 6.f;
            for (const auto& [name, says2] : entry.knobs)
            {
                const auto nameWidth = 124.f;
                const auto label = wrap(name, 10.5f, juce::Colour(0xff8fd8e6), nameWidth - 8.f, true);
                const auto line = wrap(says2, 11.f, juce::Colour(0xffa8bcc6), textWidth - nameWidth);
                const auto height = juce::jmax(label.getHeight(), line.getHeight());
                if (g != nullptr)
                {
                    label.draw(*g, juce::Rectangle<float>(left + 6.f, y, nameWidth - 8.f, label.getHeight()));
                    line.draw(*g, juce::Rectangle<float>(left + nameWidth, y, textWidth - nameWidth, line.getHeight()));
                }
                y += height + 3.f;
            }
        }
        if (first && g != nullptr)
        {
            g->setColour(juce::Colour(0xff6f8088));
            g->setFont(readoutFont(12.f));
            g->drawText("Nothing matches that.", juce::Rectangle<float>(left, 20.f, textWidth, 20.f),
                        juce::Justification::centred);
        }
        return juce::roundToInt(y + 8.f);
    }

    std::vector<Entry> entries;
    std::vector<std::unique_ptr<juce::TextButton>> tags;
    juce::TextEditor search;
    juce::Viewport view;
    Body body;
    juce::Rectangle<float> headerArea, countArea;
    int shown = 0;
};


// The Modulation manager: every patch in the rack on one page. Which modulator, which knob, which copy of the
// card, how deep, which way and whether it is live -- all of it settable here, and a key that pulls the cable
// out. Patching is still done by dragging a cable onto a knob; this is where you see what you have patched and
// change it without hunting the deck for the knob.
class ModulationManager final : public juce::Component, private juce::Timer
{
public:
    ModulationManager(juce::AudioProcessorValueTreeState& parameters,
                      std::function<juce::String(int target)> nameOfTarget)
        : state(parameters), nameOf(std::move(nameOfTarget))
    {
        setComponentID("modulation_manager");
        setTitle("Modulation manager");
        styleButton(close, ButtonFace::inspectorClose);
        close.setTitle("Close the modulation manager");
        close.setComponentID("close_modulation_manager");
        addAndMakeVisible(close);
        addAndMakeVisible(view);
        view.setViewedComponent(&rows, false);
        view.setScrollBarsShown(true, false);
        view.setScrollBarThickness(8);
        rows.onPaint = [this](juce::Graphics& g) { paintRows(g); };

        for (size_t source = 0; source < sourcePrefixes.size(); ++source)
            for (int slot = 1; slot <= 4; ++slot)
            {
                const juce::String prefix(sourcePrefixes[source]);
                const auto suffix = juce::String(slot);
                auto row = std::make_unique<Row>();
                row->source = source;
                row->slot = slot;
                row->target = state.getRawParameterValue(prefix + "target_" + suffix);

                row->depth.setSliderStyle(juce::Slider::LinearHorizontal);
                row->depth.setTextBoxStyle(juce::Slider::TextBoxRight, false, 52, 18);
                row->depth.setComponentID("manager_depth_" + prefix + suffix);
                row->depth.setTitle(prefix.toUpperCase() + "depth " + suffix);
                row->depth.setColour(juce::Slider::thumbColourId, juce::Colour(sourceColours[source]));
                row->depth.setColour(juce::Slider::trackColourId, juce::Colour(sourceColours[source]).withAlpha(.5f));
                rows.addChildComponent(row->depth);
                row->depthLink = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                    state, prefix + "depth_" + suffix, row->depth);

                if (auto* polarity = dynamic_cast<juce::AudioParameterChoice*>(state.getParameter(prefix + "polarity_" + suffix)))
                {
                    row->way.addItemList(polarity->choices, 1);
                    row->way.setComponentID("manager_way_" + prefix + suffix);
                    row->way.setTitle(polarity->getName(100));
                    row->way.getProperties().set("cassette_header_text", true);
                    row->way.setJustificationType(juce::Justification::centred);
                    row->way.setMouseClickGrabsKeyboardFocus(false);
                    rows.addChildComponent(row->way);
                    row->wayLink = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
                        state, prefix + "polarity_" + suffix, row->way);
                }
                // Which copy of the card the route drives is shown beside the name (see paintRows), not set
                // here: a dropdown of eight copies on a rack holding one of them only confused people, and a
                // route points at the card its cable was dropped on.
                row->copy = state.getRawParameterValue(prefix + "copy_" + suffix);
                // Only the Macro and the pad's two macros have a switch on each route; for the others the
                // modulator's own Active switch covers all four, and there is nothing per-route to show.
                if (state.getParameter(prefix + "active_" + suffix) != nullptr)
                {
                    row->live.setComponentID("manager_live_" + prefix + suffix);
                    row->live.setButtonText("On");
                    row->live.setClickingTogglesState(true);
                    row->live.setMouseClickGrabsKeyboardFocus(false);
                    row->live.getProperties().set("cassette_header_text", true);
                    rows.addChildComponent(row->live);
                    row->liveLink = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
                        state, prefix + "active_" + suffix, row->live);
                }
                row->pull.setButtonText("Pull out");
                row->pull.setComponentID("manager_pull_" + prefix + suffix);
                styleButton(row->pull, ButtonFace::chip);
                row->pull.onClick = [this, prefix, suffix]
                {
                    if (auto* parameter = state.getParameter(prefix + "target_" + suffix))
                    {
                        parameter->beginChangeGesture();
                        parameter->setValueNotifyingHost(0.f);
                        parameter->endChangeGesture();
                    }
                    if (onChange)
                        onChange();
                };
                rows.addChildComponent(row->pull);
                list.push_back(std::move(row));
            }
        startTimerHz(12);
        layoutRows();
    }

    juce::TextButton close;
    // A cable pulled out here has to be taken off the deck's drawing as well.
    std::function<void()> onChange;

    // Test hook: the page follows the rack on a timer, and a test has no wall clock to wait on.
    static constexpr int refreshCommand = 0x4d4d4701;
    void handleCommandMessage(int command) override { if (command == refreshCommand) follow(); }

    void paint(juce::Graphics& g) override
    {
        // A rack faceplate: brushed metal with four screws, a dark engraved plate for the name, and the list
        // sitting in a recessed window cut into the metal.
        const auto area = getLocalBounds().toFloat().reduced(.5f);
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xffa9afb5), 0, area.getY(),
                                               juce::Colour(0xff7b8289), 0, area.getBottom(), false));
        g.fillRoundedRectangle(area, 8);
        {
            // Brushed grain: hairlines running along the plate, alternately light and dark.
            juce::Graphics::ScopedSaveState grain(g);
            juce::Path plate;
            plate.addRoundedRectangle(area, 8.f);
            g.reduceClipRegion(plate);
            for (auto y = area.getY() + 1.f; y < area.getBottom(); y += 2.f)
            {
                g.setColour((static_cast<int>(y) / 2) % 3 == 0 ? juce::Colours::white.withAlpha(.07f)
                                                                : juce::Colours::black.withAlpha(.035f));
                g.drawHorizontalLine(static_cast<int>(y), area.getX(), area.getRight());
            }
        }
        g.setColour(juce::Colours::black.withAlpha(.8f));
        g.drawRoundedRectangle(area, 8, 1.4f);
        g.setColour(juce::Colours::white.withAlpha(.4f));
        g.drawRoundedRectangle(area.reduced(1.6f), 7, 1);
        {
            const auto corner = 12.f;
            const juce::Point<float> screws[] = { { corner, corner }, { area.getRight() - corner, corner },
                                                  { corner, area.getBottom() - corner },
                                                  { area.getRight() - corner, area.getBottom() - corner } };
            auto turn = 0.4f;
            for (const auto& at : screws)
            {
                const auto head = juce::Rectangle<float>(10.f, 10.f).withCentre(at);
                g.setColour(juce::Colours::black.withAlpha(.35f));
                g.fillEllipse(head.translated(.8f, 1.2f));
                g.setGradientFill(juce::ColourGradient(juce::Colour(0xff7d848a), head.getX(), head.getY(),
                                                       juce::Colour(0xff3c4146), head.getRight(), head.getBottom(), false));
                g.fillEllipse(head);
                g.setColour(juce::Colours::black.withAlpha(.7f));
                g.drawEllipse(head, 1.f);
                const juce::Point<float> along(std::cos(turn) * 3.4f, std::sin(turn) * 3.4f);
                g.setColour(juce::Colour(0xff15181b));
                g.drawLine(juce::Line<float>(at - along, at + along), 1.6f);
                turn += 0.9f;
            }
        }
        // The engraved plate behind the page's name and what it is for.
        const auto plate = headerArea.expanded(8.f, 4.f);
        g.setColour(juce::Colour(0xff1d2126));
        g.fillRoundedRectangle(plate, 4);
        g.setColour(juce::Colours::black.withAlpha(.85f));
        g.drawRoundedRectangle(plate.reduced(.5f), 4, 1.2f);
        g.setColour(juce::Colours::white.withAlpha(.1f));
        g.drawRoundedRectangle(plate.reduced(1.7f), 3, 1);
        // The recessed window: shadow on the top and left lips, a lit lip along the bottom.
        const auto window = windowArea;
        g.setColour(juce::Colour(0xff0b1216));
        g.fillRoundedRectangle(window, 5);
        g.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(.55f), 0, window.getY(),
                                               juce::Colours::transparentBlack, 0, window.getY() + 12.f, false));
        g.fillRoundedRectangle(window.withHeight(12.f), 5);
        g.setColour(juce::Colours::black.withAlpha(.85f));
        g.drawRoundedRectangle(window.reduced(.5f), 5, 2.f);
        g.setColour(juce::Colours::white.withAlpha(.35f));
        g.drawLine(window.getX() + 6.f, window.getBottom() + 1.5f, window.getRight() - 6.f, window.getBottom() + 1.5f, 1.f);
        // The page's own name and what it is for share one row, and the rest of the telling is one line under
        // it: the list is what the page is, and it used to start a third of the way down the panel.
        const auto head = headerArea.toNearestInt();
        retro::title(g, head, "MODULATION", modules.size(), 20.f);
        g.setFont(readoutFont(10.f));
        g.setColour(juce::Colour(0xffc4d4dc));
        g.drawText("Drag a cable from a modulator's jack onto a knob to patch it. Everything patched is here.",
                   head.withTrimmedLeft(190).withTrimmedRight(28), juce::Justification::centredRight);

        g.setFont(readoutFont(10.5f));
        g.setColour(juce::Colour(0xffb9c8d0));
        const auto captions = captionArea.toNearestInt();
        auto x = captions.getX();
        for (const auto& [caption, width] : columns())
        {
            g.drawText(caption, captions.withX(x).withWidth(width),
                       caption == "FROM" || caption == "KNOB" ? juce::Justification::centredLeft
                                                              : juce::Justification::centred);
            x += width + columnGap;
        }
        if (patched == 0)
        {
            g.setColour(juce::Colour(0xff6f8088));
            g.setFont(readoutFont(12.f));
            g.drawText("Nothing is patched. Drag a cable from a jack onto any knob.", view.getBounds(),
                       juce::Justification::centred);
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(sidePad, topPad);
        headerArea = area.removeFromTop(headRow).toFloat();
        close.setBounds(juce::Rectangle<int>(18, 18).withX(getWidth() - sidePad - 20)
                            .withY(juce::roundToInt(headerArea.getCentreY()) - 9));
        area.removeFromTop(10);
        captionArea = area.removeFromTop(captionRow).toFloat();
        view.setBounds(area);
        windowArea = captionArea.getUnion(area.toFloat()).expanded(8.f, 4.f);
        rows.setSize(area.getWidth() - 10, juce::jmax(area.getHeight(), 30 + patched * rowHeight));
        layoutRows();
    }

private:
    static constexpr int rowHeight = 24, columnGap = 6;
    static constexpr int fixedColumns = 96 + 150 + 86 + 96 + 4 * columnGap;
    static constexpr int sidePad = 26, topPad = 18, headRow = 24, captionRow = 15;

    struct Row
    {
        size_t source = 0;
        int slot = 1;
        const std::atomic<float>* target = nullptr;
        const std::atomic<float>* copy = nullptr;
        juce::Slider depth;
        juce::ComboBox way;
        juce::ToggleButton live;
        juce::TextButton pull;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> depthLink;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> wayLink;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> liveLink;
        int shownAt = -1;  // which line it is on, or -1 while this route is patched to nothing
    };

    class Rows final : public juce::Component
    {
    public:
        std::function<void(juce::Graphics&)> onPaint;
        void paint(juce::Graphics& g) override { if (onPaint) onPaint(g); }
    };

    std::vector<std::pair<juce::String, int>> columns() const
    {
        const auto width = juce::jmax(360, view.getWidth() - 10);
        // Everything but the knob's name is a fixed width; the name takes what is left, because it is the one
        // column whose content has no bound. Getting this wrong pushed Direction and the Pull out key off the
        // right of the page.
        return { { "FROM", 96 }, { "KNOB", juce::jmax(120, width - fixedColumns) },
                 { "DEPTH", 150 }, { "DIRECTION", 86 }, { "", 96 } };
    }

    void layoutRows()
    {
        const auto places = columns();
        auto line = 0;
        for (auto& row : list)
        {
            const auto on = row->shownAt >= 0;
            for (auto* part : { static_cast<juce::Component*>(&row->depth), static_cast<juce::Component*>(&row->way),
                                static_cast<juce::Component*>(&row->live),
                                static_cast<juce::Component*>(&row->pull) })
                part->setVisible(on && part->getParentComponent() != nullptr);
            if (!on)
                continue;
            const auto y = 4 + line * rowHeight;
            auto x = 0;
            for (size_t column = 0; column < places.size(); ++column)
            {
                const auto place = juce::Rectangle<int>(x, y, places[column].second, rowHeight - 5);
                if (column == 2)
                    row->depth.setBounds(place);
                else if (column == 3)
                    row->way.setBounds(place.reduced(2, 1));
                else if (column == 4)
                {
                    // The per-route switch, where the modulator has one, sits in front of the Pull out key.
                    const auto hasSwitch = row->live.getParentComponent() != nullptr;
                    row->live.setBounds(place.withWidth(22).reduced(1, 2));
                    row->pull.setBounds(place.withTrimmedLeft(hasSwitch ? 26 : 0).withWidth(66).reduced(1, 2));
                }
                x += places[column].second + columnGap;
            }
            ++line;
        }
    }

    void paintRows(juce::Graphics& g)
    {
        const auto places = columns();
        for (const auto& row : list)
        {
            if (row->shownAt < 0)
                continue;
            const auto y = 4 + row->shownAt * rowHeight;
            const auto colour = juce::Colour(sourceColours[row->source]);
            const juce::Rectangle<int> band(0, y, rows.getWidth(), rowHeight - 5);
            g.setColour(juce::Colours::white.withAlpha(row->shownAt % 2 == 0 ? .035f : .015f));
            g.fillRoundedRectangle(band.toFloat(), 3.f);
            // The modulator's own colour, so a row is recognised by the same colour as its cable on the deck.
            g.setColour(colour);
            g.fillRoundedRectangle(juce::Rectangle<float>(4.f, static_cast<float>(y) + 5.f, 3.f, 11.f), 1.5f);
            g.setFont(readoutFont(10.5f));
            g.drawText(juce::String(ModDrawer::names[row->source]) + " " + juce::String(row->slot),
                       band.withX(12).withWidth(places[0].second - 12), juce::Justification::centredLeft);
            g.setColour(juce::Colour(0xffdfe9ed));
            const auto typeface = readoutFont(11.f);
            g.setFont(typeface);
            const auto target = row->target != nullptr
                                  ? juce::roundToInt(row->target->load(std::memory_order_relaxed)) : 0;
            const auto name = nameOf != nullptr ? nameOf(target) : juce::String(target);
            const auto names = band.withX(places[0].second + columnGap).withWidth(places[1].second);
            g.drawText(name, names, juce::Justification::centredLeft, true);
            // Which of the card's copies, where there is more than one of it: a small tag after the name, in
            // the rack's own counting, rather than a control to set. Where the cable goes is decided by the
            // knob it was dropped on, and a second way of saying it was one way too many.
            if (const auto copy = row->copy != nullptr
                                    ? juce::roundToInt(row->copy->load(std::memory_order_relaxed)) : 0; copy > 0)
            {
                const auto after = juce::GlyphArrangement::getStringWidth(typeface, name) + 8.f;
                const juce::String mark(copy + 1);
                const auto width = juce::GlyphArrangement::getStringWidth(typeface, mark) + 12.f;
                const juce::Rectangle<float> tag(static_cast<float>(names.getX()) + after,
                                                 static_cast<float>(band.getY()) + 3.f, width,
                                                 static_cast<float>(band.getHeight()) - 6.f);
                if (tag.getRight() < static_cast<float>(names.getRight()))
                {
                    g.setColour(colour.withAlpha(.22f));
                    g.fillRoundedRectangle(tag, 3.f);
                    g.setColour(colour.brighter(.4f));
                    g.setFont(readoutFont(9.5f));
                    g.drawText(mark, tag.toNearestInt(), juce::Justification::centred);
                }
            }
        }
    }

    void timerCallback() override { follow(); }

    void follow()
    {
        // Which routes are patched changes while this page is open: a cable dropped on a knob on the deck
        // behind it has to show up here.
        auto line = 0, live = 0;
        auto moved = false;
        for (auto& row : list)
        {
            const auto target = row->target != nullptr
                                  ? juce::roundToInt(row->target->load(std::memory_order_relaxed)) : 0;
            const auto place = target > 0 ? line++ : -1;
            moved = moved || std::exchange(row->shownAt, place) != place;
            live += target > 0 ? 1 : 0;
        }
        if (!moved && live == patched)
            return;
        patched = live;
        rows.setSize(juce::jmax(360, view.getWidth() - 10),
                     juce::jmax(view.getHeight(), 10 + patched * rowHeight));
        layoutRows();
        rows.repaint();
        repaint();
    }

    juce::AudioProcessorValueTreeState& state;
    std::function<juce::String(int)> nameOf;
    std::vector<std::unique_ptr<Row>> list;
    juce::Viewport view;
    Rows rows;
    juce::Rectangle<float> headerArea, captionArea, windowArea;
    int patched = 0;
};

// Patch cables from the master section's jacks to the knobs on the cards. Each cable is one of the four routes of
// LFO 1, LFO 2 or the Macro, so it is saved, recalled and automated like any other setting. Drag from a jack to a
// knob to patch it; drag a plug to another knob to move it, or off into the open to pull it out. Over a plug the
// wheel (or Alt-drag) sets how deep it modulates, a right-click offers depths and removal, and a double-click
// pulls it. Clicking a jack opens that source's panel. The cables hang on a simple rope model and swing as the
// rack scrolls under them.
class PatchCables final : public juce::Component
{
public:
    // One drawn signal patch: from the dock bar of a card that taps a bus to the dock bar of a card that feeds
    // from it. The surface works these out, because it is the thing that knows where the cards are.
    struct PatchLink
    {
        juce::Point<float> from, to;
        int bus = 0;
    };

    struct Host
    {
        // The signal patches to draw across the rack, from the cards that tap a bus to the cards that feed from it.
        std::function<std::vector<PatchLink>()> patchLinks;
        // Every knob in the rack for a parameter: both copies of an effect when two are seated.
        std::function<std::vector<juce::Slider*>(const juce::String& id)> findKnobs;
        // Where a seated card keeps its key to the full controls, for knobs that live only in that panel; copy picks
        // the first (0) or second (1) copy of the effect.
        std::function<std::optional<juce::Point<float>>(const juce::String& id, int copy)> findControlsKey;
        // The knob for a parameter in the open controls window, and that window's plate (empty when none is open).
        std::function<juce::Slider*(const juce::String& id)> findPanelKnob;
        std::function<juce::Rectangle<float>()> panelPlate;
        // Lifts the cables over the controls window while one is carried, and lets them back under it after.
        std::function<void(bool carrying)> raise;
        // The card whose input socket is under a point (its instance), or -1; and opening that card's controls.
        std::function<int(juce::Point<float>)> controlsKeyAt;
        std::function<void(int instance)> openControls;
        // While a card's controls are open: its input socket on the card and the window's IN socket.
        std::function<std::optional<std::pair<juce::Point<float>, juce::Point<float>>>()> panelInputs;
        std::function<juce::Rectangle<float>()> rackWindow;
        std::function<juce::Point<float>(size_t source)> jack;
        std::function<juce::Rectangle<float>(size_t source)> jackTile;
        std::function<void(size_t source)> openSource;
        std::function<void(const juce::String& heading, const juce::String& text)> notify;
        // What the sources are doing now, for the live marker on a patched knob's ring.
        std::function<ModulationActivity()> activity;
    };

    PatchCables(juce::AudioProcessorValueTreeState& parameters, Host callbacks)
        : state(parameters), host(std::move(callbacks))
    {
        setComponentID("patch_cables");
        setTitle("Modulation patch cables");
        setPaintingIsUnclipped(true);
    }

    static constexpr size_t sourceCount = 9, routesPerSource = 4;

    // The Macro and the XY pad's two macros have a switch on every route.
    static bool isMacro(size_t source) { return source == 2 || source >= 5; }

    bool hitTest(int x, int y) override
    {
        const juce::Point<float> at(static_cast<float>(x), static_cast<float>(y));
        if (carrying.has_value())
            return true;
        // On the open controls window only the window's own controls take the mouse.
        if (plate().contains(at))
            return false;
        return jackAt(at).has_value() || plugAt(at).has_value();
    }

    juce::Rectangle<float> plate() const { return host.panelPlate ? host.panelPlate() : juce::Rectangle<float>(); }

    // Knobs a carried cable can go into: those in the rack, and those in the open controls window.
    std::vector<juce::Slider*> dropKnobs(const juce::String& id) const
    {
        auto knobs = host.findKnobs(id);
        if (host.findPanelKnob)
            if (auto* knob = host.findPanelKnob(id))
                knobs.push_back(knob);
        return knobs;
    }

    // Whether a knob's input can take a cable here: in view in the rack, or on the open window's plate.
    bool reachable(juce::Slider& knob) const
    {
        const auto socket = socketOf(knob);
        const auto onPlate = plate().contains(socket);
        const auto inPanel = host.findPanelKnob && host.findPanelKnob(rack::withoutCopyPrefix(knob.getComponentID())) == &knob;
        return inPanel ? onPlate : host.rackWindow().contains(socket) && !onPlate;
    }

    void mouseMove(const juce::MouseEvent& event) override
    {
        // A hand over a jack's tile or a plug shows they can be clicked and dragged.
        const auto jack = jackAt(event.position);
        const auto plug = plugAt(event.position);
        const auto over = jack.has_value() || plug.has_value();
        setMouseCursor(over ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        std::optional<juce::Point<float>> dock;
        for (const auto& cable : cables)
            if (cable.docked && !cable.offscreen && (cable.to.getDistanceFrom(event.position) < 10.f
                    ))
                dock = cable.to;
        // The depth tag shows while a plug is hovered, so entering or leaving a plug must repaint: no repaint
        // is guaranteed otherwise, and the tag would only show (or linger) when something else redraws the cables.
        if (std::exchange(hoveredJack, jack) != jack | std::exchange(hoveredDock, dock) != dock
            | std::exchange(hoveredPlug, plug) != plug)
            repaint();
    }

    void mouseExit(const juce::MouseEvent&) override
    {
        if (std::exchange(hoveredJack, std::nullopt).has_value() | std::exchange(hoveredDock, std::nullopt).has_value()
            | std::exchange(hoveredPlug, std::nullopt).has_value())
            repaint();
    }

    void mouseDown(const juce::MouseEvent& event) override
    {
        pressedAt = event.position;
        moved = false;
        if (const auto plug = plugAt(event.position))
        {
            if (event.mods.isPopupMenu())
            {
                showPlugMenu(*plug);
                return;
            }
            carrying = *plug;
            tuning = event.mods.isAltDown();
            tuneStart = depth(*plug);
            if (!tuning)
                carryingNew = false;
            return;
        }
        if (const auto source = jackAt(event.position))
        {
            pressedJack = *source;
            const auto slot = freeSlot(*source);
            if (!slot)
                return;
            carrying = Key { *source, *slot };
            carryingNew = true;
            tuning = false;
        }
    }

    void mouseDrag(const juce::MouseEvent& event) override
    {
        if (event.getDistanceFromDragStart() > 4)
            moved = true;
        if (!carrying)
        {
            if (moved && pressedJack)
                host.notify("All routes in use", "Each source can drive four knobs. Pull a plug out first.");
            pressedJack.reset();
            return;
        }
        if (tuning)
        {
            setDepth(*carrying, tuneStart - (event.position.y - pressedAt.y) * .8f);
            return;
        }
        hand = event.position;
        hover = knobAt(event.position);
        if (moved && !raised && host.raise)
        {
            raised = true;
            host.raise(true);
        }
        const auto key = host.controlsKeyAt ? host.controlsKeyAt(hand) : -1;
        if (key != restingKey)
        {
            restingKey = key;
            restingSince = juce::Time::getMillisecondCounterHiRes();
        }
        openRestingKey();
        wake();
    }

    // A cable held on a card's input for a moment opens that card's controls, so it can go into one of them.
    void openRestingKey()
    {
        if (!carrying || tuning || restingKey < 0 || restingKey == openedKey || !host.openControls)
            return;
        if (juce::Time::getMillisecondCounterHiRes() - restingSince < 300.0)
            return;
        openedKey = restingKey;
        host.openControls(restingKey);
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        const auto wasCarrying = carrying;
        const auto wasNew = carryingNew;
        carrying.reset();
        hover = {};
        restingKey = openedKey = -1;
        if (std::exchange(raised, false) && host.raise)
            host.raise(false);
        if (!moved)
        {
            if (pressedJack && host.openSource)
                host.openSource(*pressedJack);
            pressedJack.reset();
            wake();
            return;
        }
        pressedJack.reset();
        if (!wasCarrying || tuning)
        {
            tuning = false;
            return;
        }
        if (const auto target = knobAt(event.position))
        {
            auto copy = 0;
            juce::Slider* droppedKnob = nullptr;
            for (auto* knob : dropKnobs(targetKnobs[static_cast<size_t>(target->first)]))
                if (knobBounds(*knob) == target->second)
                {
                    droppedKnob = knob;
                    copy = rack::copyOfId(knob->getComponentID());
                }
            if (occupied(target->first, copy, *wasCarrying))
            {
                // The plug stays where it was (a plug being moved was never unplugged), a new one is not made.
                host.notify("Knob already patched", "A knob takes one cable. Pull the other plug out first.");
                wake();
                return;
            }
            if (droppedKnob != nullptr)
                droppedOn[index(*wasCarrying)] = droppedKnob;
            connect(*wasCarrying, target->first, wasNew ? 50.f : depth(*wasCarrying), copy);
            // The new plug drops in from where the hand let go.
            ropes[index(*wasCarrying)].reset();
            ropes[index(*wasCarrying)].dropFrom = event.position;
        }
        else if (!wasNew)
            disconnect(*wasCarrying);
        wake();
    }

    void mouseDoubleClick(const juce::MouseEvent& event) override
    {
        if (const auto plug = plugAt(event.position))
            disconnect(*plug);
        wake();
    }

    void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override
    {
        if (const auto plug = plugAt(event.position))
            setDepth(*plug, depth(*plug) + wheel.deltaY * 40.f);
    }

    // A signal patch: a heavier lead than a modulation rope, sagging between the two dock bars, with a plug at
    // each end. It is drawn rather than dragged, because the routing is set in the patch bay.
    void paintPatchLink(juce::Graphics& g, const PatchLink& link, const cord::Rope& rope) const
    {
        const auto colour = patchBusColour(link.bus);
        const auto from = rope.ready ? rope.now.front() : link.from;
        const auto to = rope.ready ? rope.now.back() : link.to;
        const auto lead = rope.ready ? ropePath(rope) : [&]
        {
            const auto sag = juce::jmax(26.f, std::abs(to.x - from.x) * .22f);
            juce::Path drawn;
            drawn.startNewSubPath(from);
            drawn.cubicTo(from.translated(0, sag), to.translated(0, sag), to);
            return drawn;
        }();
        g.setColour(juce::Colours::black.withAlpha(.55f));
        g.strokePath(lead, juce::PathStrokeType(5.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(colour.withAlpha(.9f));
        g.strokePath(lead, juce::PathStrokeType(3.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(juce::Colours::white.withAlpha(.3f));
        g.strokePath(lead, juce::PathStrokeType(1.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        for (const auto end : { from, to })
        {
            g.setColour(juce::Colours::black.withAlpha(.7f));
            g.fillEllipse(juce::Rectangle<float>(9.f, 9.f).withCentre(end));
            g.setColour(colour);
            g.fillEllipse(juce::Rectangle<float>(5.4f, 5.4f).withCentre(end));
        }
    }

    void paint(juce::Graphics& g) override
    {
        // On screen the ropes are moved only by the frame callback, so every part of the window drawn in the same
        // frame shows the same rope. Without a window (a snapshot) there are no frames, so place them here.
        if (getPeer() == nullptr)
            update(false);
        {
            // The rack's cables stay off the open controls window's plate, which shows its own leads. Under the
            // window its backdrop dims them; only a carried cable lifts them over it.
            const juce::Graphics::ScopedSaveState rackLayer(g);
            const auto panel = plate();
            if (!panel.isEmpty())
                g.excludeClipRegion(panel.toNearestInt());
            // Depth rings around the patched knobs, under the cables.
            for (const auto& cable : cables)
                if (cable.knob != nullptr)
                    paintRing(g, cable);
            for (const auto& cable : cables)
                paintCable(g, cable);
            // Signal patches go over the modulation ropes: they carry audio, so they read as the heavier lead.
            for (size_t i = 0; i < links.size() && i < patchRopes.size(); ++i)
                paintPatchLink(g, links[i], patchRopes[i]);
        }
        // While a cable is carried, every free input it can reach glows in its colour, the controls window's
        // included; the one under the hand most.
        if (carrying && !tuning && moved)
        {
            const juce::Colour colour(colours[carrying->source]);
            for (int t = 1; t < static_cast<int>(targetKnobs.size()); ++t)
                for (auto* knob : dropKnobs(targetKnobs[static_cast<size_t>(t)]))
                    if (reachable(*knob) && !occupied(t, rack::copyOfId(knob->getComponentID()), *carrying))
                    {
                        const auto under = hover && hover->first == t && hover->second == knobBounds(*knob);
                        paintInputSocket(g, socketOf(*knob), under ? 1.f : .45f, colour);
                    }
        }
        paintLooseNames(g);
        paintDockedNames(g);
        if (carrying && !tuning && moved)
            paintCarried(g);
        for (size_t s = 0; s < sourceCount; ++s)
            paintJackLamp(g, s);
    }

private:
    struct Key
    {
        size_t source, slot;
        bool operator==(const Key&) const = default;
    };

    // The rope and its look now live in `cord`, so the patch bay's signal cables can be drawn with the same
    // physics and the same plug. These keep the call sites here as they were.
    using Rope = cord::Rope;
    static bool step(Rope& rope, juce::Point<float> from, juce::Point<float> to,
                     std::optional<juce::Point<float>> exit, float floor, bool simulate)
    { return cord::step(rope, from, to, exit, floor, simulate); }
    static juce::Path ropePath(const Rope& rope) { return cord::ropePath(rope); }
    static void strokeCable(juce::Graphics& g, const juce::Path& path, juce::Colour colour, float alpha)
    { cord::strokeCable(g, path, colour, alpha); }
    static void paintPlug(juce::Graphics& g, juce::Point<float> tip, juce::Point<float> towards,
                          juce::Colour colour, float alpha)
    { cord::paintPlug(g, tip, towards, colour, alpha); }

    struct Cable
    {
        Key key;
        int target = 0;
        float amount = 0;
        int polarity = 0;
        juce::Point<float> from, to;
        std::optional<juce::Point<float>> exit;
        // Tracked, not raw: a cable is drawn up to a frame after its card was torn down (a preset, an eject).
        juce::Component::SafePointer<juce::Slider> knob;
        juce::Rectangle<float> knobBounds;
        bool loose = false, docked = false, offscreen = false, lit = true;
        int stack = 0, shared = 1; // This plug's place among the plugs sharing its key, and how many share it.
    };

    static constexpr std::array<juce::uint32, sourceCount> colours { 0xffe0473c, 0xfff0b030, 0xff3c98e6, 0xff4fd18b,
                                                                      0xffb07cf0, 0xffe6c15a, 0xff8ff5c4, 0xffff6fae,
                                                                      0xff5ad0e6 };
    static constexpr std::array<const char*, sourceCount> prefixes { "lfo_1_", "lfo_2_", "macro_", "env_", "seq_",
                                                                      "xy_x_", "xy_y_", "shape_", "shape2_" };

    static constexpr const auto& targetKnobs = modulationKnobs;

    static size_t index(Key key) { return key.source * routesPerSource + key.slot; }

    juce::RangedAudioParameter* parameter(Key key, const char* field) const
    {
        return state.getParameter(juce::String(prefixes[key.source]) + field + "_" + juce::String(static_cast<int>(key.slot + 1)));
    }

    int target(Key key) const
    {
        const auto* p = parameter(key, "target");
        return p != nullptr ? juce::roundToInt(p->convertFrom0to1(p->getValue())) : 0;
    }

    // Which copy of the effect (0 first, 1 second, ...) the route drives.
    int copyOf(Key key) const
    {
        const auto* p = parameter(key, "copy");
        return p != nullptr ? juce::jlimit(0, rack::cartridgeCopies - 1, juce::roundToInt(p->convertFrom0to1(p->getValue()))) : 0;
    }

    float depth(Key key) const
    {
        const auto* p = parameter(key, "depth");
        return p != nullptr ? p->convertFrom0to1(p->getValue()) : 0.f;
    }

    int polarity(Key key) const
    {
        const auto* p = parameter(key, "polarity");
        return p != nullptr ? juce::jlimit(0, 2, juce::roundToInt(p->convertFrom0to1(p->getValue()))) : 0;
    }

    void setPolarity(Key key, int mode)
    {
        write(parameter(key, "polarity"), static_cast<float>(mode));
        wake();
    }

    static bool isUnipolar(size_t source) { return sourceIsUnipolar(source); }

    float sourceValue(size_t source) const { return sourceNow(shown, source); }

    // How far a route moves its knob right now, as a share of the knob's range (the audio side's own arithmetic).
    float liveOffset(const Cable& cable) const
    {
        if (!cable.lit)
            return 0.f;
        return cable.amount * .005f * polarised(sourceValue(cable.key.source), cable.polarity, isUnipolar(cable.key.source));
    }

    // Whether another plug already drives this knob: a knob takes one cable.
    bool occupied(int knobTarget, int knobCopy, Key except) const
    {
        for (size_t s = 0; s < sourceCount; ++s)
            for (size_t slot = 0; slot < routesPerSource; ++slot)
                if (const Key key { s, slot }; !(key == except) && target(key) == knobTarget && copyOf(key) == knobCopy)
                    return true;
        return false;
    }

    static void write(juce::RangedAudioParameter* p, float value)
    {
        if (p == nullptr)
            return;
        p->beginChangeGesture();
        p->setValueNotifyingHost(p->convertTo0to1(value));
        p->endChangeGesture();
    }

    void setDepth(Key key, float amount)
    {
        write(parameter(key, "depth"), juce::jlimit(-100.f, 100.f, std::round(amount)));
        wake();
    }

    void connect(Key key, int knobTarget, float amount, int copy)
    {
        write(parameter(key, "target"), static_cast<float>(knobTarget));
        write(parameter(key, "copy"), static_cast<float>(copy));
        write(parameter(key, "depth"), amount);
        if (isMacro(key.source))
            write(parameter(key, "active"), 1.f);
        wake();
    }

public:
    // Pulls out every cable going to one card (an instance: its effect and which copy of it), so a card that leaves
    // the rack takes its cables with it and a card put in starts with none.
    void unplug(int instance)
    {
        if (instance < 0)
            return;
        const auto type = static_cast<size_t>(instance) % modules.size();
        const auto copy = static_cast<int>(static_cast<size_t>(instance) / modules.size());
        const auto effect = juce::String(modules[type].prefix) + "_";
        for (size_t s = 0; s < sourceCount; ++s)
            for (size_t slot = 0; slot < routesPerSource; ++slot)
            {
                const Key key { s, slot };
                const auto t = target(key);
                if (t > 0 && t < static_cast<int>(targetKnobs.size()) && copyOf(key) == copy
                    && juce::String(targetKnobs[static_cast<size_t>(t)]).startsWith(effect))
                    disconnect(key);
            }
    }

private:

    void disconnect(Key key)
    {
        write(parameter(key, "target"), 0.f);
        ropes[index(key)].reset();
        wake();
    }

    std::optional<size_t> freeSlot(size_t source) const
    {
        for (size_t slot = 0; slot < routesPerSource; ++slot)
            if (target({ source, slot }) == 0)
                return slot;
        return std::nullopt;
    }

    std::optional<size_t> jackAt(juce::Point<float> at) const
    {
        // The whole tile counts, not just the socket, so the jack is easy to hit.
        for (size_t s = 0; s < sourceCount; ++s)
            if ((host.jackTile && host.jackTile(s).contains(at)) || (host.jack && host.jack(s).getDistanceFrom(at) < 11.f))
                return s;
        return std::nullopt;
    }

    std::optional<Key> plugAt(juce::Point<float> at) const
    {
        for (const auto& cable : cables)
            if (cable.to.getDistanceFrom(at) < 10.f && !cable.offscreen)
                return cable.key;
        return std::nullopt;
    }

    // The knob under a point that a cable can drive, as its modulation target and knob bounds.
    std::optional<std::pair<int, juce::Rectangle<float>>> knobAt(juce::Point<float> at) const
    {
        for (int t = 1; t < static_cast<int>(targetKnobs.size()); ++t)
            for (auto* knob : dropKnobs(targetKnobs[static_cast<size_t>(t)]))
            {
                const auto bounds = knobBounds(*knob);
                const auto near = bounds.expanded(10.f).contains(at) || socketOf(*knob).getDistanceFrom(at) < 12.f;
                if (near && reachable(*knob))
                    return std::pair { t, bounds };
            }
        return std::nullopt;
    }

    // Which of an effect's copies a route's cable goes to. A route drives only the copy it was dropped on, so the cable sits
    // on that copy's knob; it stays on the copy it was dropped on (or first landed on) for as long as that copy is in the rack,
    // scrolled into view or not, so scrolling never makes it jump to a neighbouring copy. Only a cable with no
    // copy of its own yet takes the first one in view, else the first in the rack.
    juce::Slider* choose(Key key, std::vector<juce::Slider*> knobs) const
    {
        // The route drives only the copy it was dropped on, so only that copy's knob can hold its plug.
        const auto copy = copyOf(key);
        std::erase_if(knobs, [copy](juce::Slider* knob) { return rack::copyOfId(knob->getComponentID()) != copy; });
        if (knobs.empty())
            return nullptr;
        auto& home = droppedOn[index(key)];
        if (auto* held = home.getComponent())
            if (std::find(knobs.begin(), knobs.end(), held) != knobs.end())
                return held;
        const auto window = host.rackWindow();
        auto* pick = knobs.front();
        for (auto* knob : knobs)
            if (window.contains(socketOf(*knob)))
            {
                pick = knob;
                break;
            }
        home = pick;
        return pick;
    }

    juce::Rectangle<float> knobBounds(juce::Slider& knob) const
    {
        const auto layout = knob.getLookAndFeel().getSliderLayout(knob);
        return getLocalArea(&knob, knobArea(knob, layout.sliderBounds));
    }

    // The knob's input socket, where a plug goes, in this layer's coordinates.
    juce::Point<float> socketOf(juce::Slider& knob) const
    {
        const auto layout = knob.getLookAndFeel().getSliderLayout(knob);
        const auto local = knobArea(knob, layout.sliderBounds);
        return getLocalPoint(&knob, inputSocket(knob, local));
    }

    // Reads the routes and places every cable's ends; returns true when anything moved.
    bool update(bool simulate)
    {
        auto changed = false;
        std::vector<Cable> next;
        for (size_t s = 0; s < sourceCount; ++s)
        {
            const auto* active = state.getRawParameterValue(juce::String(prefixes[s]) + "active");
            for (size_t slot = 0; slot < routesPerSource; ++slot)
            {
                const Key key { s, slot };
                if (carrying && *carrying == key && !tuning && moved)
                    continue;
                Cable cable;
                cable.key = key;
                cable.target = target(key);
                if (cable.target <= 0 || cable.target >= static_cast<int>(targetKnobs.size()))
                    continue;
                cable.amount = depth(key);
                cable.polarity = polarity(key);
                cable.lit = (active == nullptr || active->load(std::memory_order_relaxed) >= .5f)
                         && (!isMacro(s) || parameter(key, "active") == nullptr || parameter(key, "active")->getValue() >= .5f);
                cable.from = host.jack(s);
                cable.knob = choose(key, host.findKnobs(targetKnobs[static_cast<size_t>(cable.target)]));
                if (cable.knob != nullptr)
                {
                    cable.knobBounds = knobBounds(*cable.knob);
                    // The plug sits in the knob's input socket; seen from above, the cable leaves from under its round
                    // boot in whatever direction it hangs.
                    cable.to = socketOf(*cable.knob);
                    const auto window = host.rackWindow();
                    // Scrolled out of view the plug stays in its socket and travels with the card; the rope just
                    // stretches to it, and paintCable hides what lies outside the rack window.
                    if (!window.contains(cable.to))
                        cable.offscreen = true;
                }
                else if (const auto controls = host.findControlsKey ? host.findControlsKey(targetKnobs[static_cast<size_t>(cable.target)], copyOf(key))
                                                               : std::nullopt)
                {
                    // The knob is on the card but only in its full controls: the plug goes into the card's key to
                    // that panel.
                    cable.docked = true;
                    cable.to = *controls;
                    cable.offscreen = !host.rackWindow().contains(cable.to);
                    cable.stack = static_cast<int>(std::count_if(next.begin(), next.end(), [&cable](const Cable& other)
                        { return other.docked && other.to.getDistanceFrom(cable.to) < 1.f; }));
                }
                else
                {
                    // The cartridge isn't in the rack: the plug rests just left of its own jack, below the jack's
                    // name and clear of its neighbours; hovering the jack names where it would go.
                    cable.loose = true;
                    cable.to = cable.from + juce::Point<float>(-13.f, -1.f - 5.f * static_cast<float>(slot));
                }
                next.push_back(cable);
            }
        }
        for (auto& cable : next)
            if (cable.docked)
                cable.shared = static_cast<int>(std::count_if(next.begin(), next.end(), [&cable](const Cable& other)
                    { return other.docked && other.to.getDistanceFrom(cable.to) < 1.f; }));
        const auto floor = static_cast<float>(getHeight()) - 5.f;
        for (auto& cable : next)
            changed = step(ropes[index(cable.key)], cable.from, cable.to, cable.offscreen ? std::nullopt : cable.exit,
                           floor, simulate) || changed;
        changed = changed || next.size() != cables.size();
        cables = std::move(next);

        // The signal patches are ropes too. They used to be drawn straight from host.patchLinks() inside paint,
        // with no state here at all, so nothing ever asked this layer to repaint them: seating a card between
        // two linked ones left the old lead painted across the new gap until something else -- a scroll, a
        // modulator moving -- happened to repaint the deck. Stepped here they follow their cards as they slide
        // into place, sag, sway with the window and settle, like every other cable on the deck.
        auto nextLinks = host.patchLinks ? host.patchLinks() : std::vector<PatchLink> {};
        if (nextLinks.size() != links.size())
        {
            patchRopes.resize(nextLinks.size());
            for (auto& rope : patchRopes)
                if (!rope.ready)
                    rope.reset();
            changed = true;
        }
        for (size_t i = 0; i < nextLinks.size(); ++i)
        {
            // A lead that now joins a different pair of cards starts again rather than whipping across the deck.
            if (i < links.size() && (links[i].bus != nextLinks[i].bus
                                     || links[i].from.getDistanceFrom(nextLinks[i].from) > 220.f
                                     || links[i].to.getDistanceFrom(nextLinks[i].to) > 220.f))
                patchRopes[i].reset();
            changed = step(patchRopes[i], nextLinks[i].from, nextLinks[i].to, std::nullopt, floor, simulate) || changed;
        }
        links = std::move(nextLinks);
        return changed;
    }

    void paintCable(juce::Graphics& g, const Cable& cable) const
    {
        const auto& rope = ropes[index(cable.key)];
        if (!rope.ready)
            return;
        const auto colour = juce::Colour(colours[cable.key.source]);
        const auto alpha = (cable.lit ? 1.f : .45f) * (cable.offscreen ? .5f : 1.f);
        const auto path = ropePath(rope);
        {
            juce::Graphics::ScopedSaveState state(g);
            if (cable.offscreen)
            {
                // The plug's card is scrolled out of view: the cable runs on under the rack window's edge and the
                // plug stays hidden with its card. Below the window lies the open deck, which has no frame to tuck
                // a cable under, so there it runs the full width instead of being cut off at the window's sides.
                const auto window = host.rackWindow().toNearestInt();
                juce::RectangleList<int> visible(window);
                visible.addWithoutMerging(juce::Rectangle<int>(0, window.getBottom(), getWidth(), getHeight() - window.getBottom()));
                g.reduceClipRegion(visible);
            }
            // Cables lie on top of everything on the cards, readouts included.
            strokeCable(g, path, colour, alpha);
        }
        {
            juce::Graphics::ScopedSaveState state(g);
            if (cable.offscreen)
                g.reduceClipRegion(host.rackWindow().toNearestInt());
            paintPlug(g, rope.now.back(), rope.now[rope.now.size() - 2], colour, alpha);
        }
        // Where the cable leaves the jack, its boot covers the socket.
        g.setColour(colour.darker(.35f).withAlpha(alpha));
        g.fillEllipse(juce::Rectangle<float>(11.f, 11.f).withCentre(cable.from));
        g.setColour(juce::Colours::white.withAlpha(.25f * alpha));
        g.drawEllipse(juce::Rectangle<float>(11.f, 11.f).withCentre(cable.from), .8f);
        // Plugs in a card's input carry no label; hovering the input lists the knobs they reach.
    }

    // Hovering a card's controls key with plugs in it lists the knobs they reach, below the key.
    void paintDockedNames(juce::Graphics& g) const
    {
        if (!hoveredDock)
            return;
        auto row = 0;
        for (const auto& cable : cables)
            if (cable.docked && !cable.offscreen && cable.to.getDistanceFrom(*hoveredDock) < 1.f)
                paintTag(g, juce::Rectangle<float>(80.f, 12.f).withPosition(cable.to.x + 8.f, cable.to.y + 4.f + 14.f * static_cast<float>(row++)),
                         knobName(cable.target), juce::Colour(colours[cable.key.source]), 1.f);
    }

    // The knob a route reaches, without the effect's name: VOICES for grain_voices.
    static juce::String knobName(int target)
    {
        const auto id = juce::String(targetKnobs[static_cast<size_t>(target)]);
        return id.fromFirstOccurrenceOf("_", false, false).replaceCharacter('_', ' ').toUpperCase();
    }

    static void paintTag(juce::Graphics& g, juce::Rectangle<float> tag, const juce::String& text, juce::Colour colour, float alpha)
    {
        g.setFont(font(8.5f, true));
        const auto width = juce::GlyphArrangement::getStringWidth(g.getCurrentFont(), text) + 8.f;
        tag.setWidth(width);
        g.setColour(juce::Colour(0xff11161b).withAlpha(.85f * alpha));
        g.fillRoundedRectangle(tag, 3.f);
        g.setColour(colour.withAlpha(.6f * alpha));
        g.drawRoundedRectangle(tag.reduced(.5f), 3.f, .8f);
        g.setColour(cream.withAlpha(.9f * alpha));
        g.drawText(text, tag, juce::Justification::centred);
    }

    // Hovering a jack lists the knobs its loose plugs would reach, stacked above the jack's tile.
    void paintLooseNames(juce::Graphics& g) const
    {
        if (!hoveredJack)
            return;
        auto row = 0;
        const auto tile = host.jackTile ? host.jackTile(*hoveredJack) : juce::Rectangle<float>();
        for (const auto& cable : cables)
            if (cable.loose && cable.key.source == *hoveredJack)
            {
                const auto tag = juce::Rectangle<float>(80.f, 12.f).withPosition(tile.getX(), tile.getY() - 30.f - 14.f * static_cast<float>(row++));
                paintTag(g, tag, juce::String(targetKnobs[static_cast<size_t>(cable.target)]).replaceCharacter('_', ' ').toUpperCase(),
                         juce::Colour(colours[cable.key.source]), 1.f);
            }
    }

    // The modulation range around a patched knob: an arc in the cable's colour from the knob's setting to where the
    // source can push it, with a dot on it where the knob is being pushed to right now.
    void paintRing(juce::Graphics& g, const Cable& cable) const
    {
        auto* const knob = cable.knob.getComponent();
        if (cable.offscreen || knob == nullptr)
            return;
        const auto rotary = knob->getRotaryParameters();
        const auto proportion = static_cast<float>(knob->valueToProportionOfLength(knob->getValue()));
        const auto start = rotary.startAngleRadians, end = rotary.endAngleRadians;
        const auto from = start + (end - start) * proportion;
        // Both ends of the swing follow the route's polarity: bipolar goes both ways, positive and negative one way.
        const auto swing = routeSwing(cable.amount, cable.polarity);
        const auto a0 = from + swing.first * (end - start), a1 = from + swing.second * (end - start);
        // Drawn on the knob itself, just inside its rim, so it never reaches the card's lettering or scales.
        const auto radius = cable.knobBounds.getWidth() * .47f - 1.8f;
        const auto centre = cable.knobBounds.getCentre();
        juce::Path arc;
        arc.addCentredArc(centre.x, centre.y, radius, radius, 0,
                          juce::jlimit(start, end, a0), juce::jlimit(start, end, a1), true);
        const auto colour = juce::Colour(colours[cable.key.source]).withAlpha(cable.lit ? .95f : .4f);
        // A dark edge under the coloured arc keeps it readable on light and bright card finishes alike.
        g.setColour(juce::Colours::black.withAlpha(cable.lit ? .7f : .35f));
        g.strokePath(arc, juce::PathStrokeType(4.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(colour);
        g.strokePath(arc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (cable.lit)
        {
            const auto now = juce::jlimit(start, end, from + (end - start) * liveOffset(cable));
            const juce::Point<float> dot(centre.x + radius * std::sin(now), centre.y - radius * std::cos(now));
            g.setColour(juce::Colours::black.withAlpha(.85f));
            g.fillEllipse(juce::Rectangle<float>(7.f, 7.f).withCentre(dot));
            g.setColour(juce::Colours::white);
            g.fillEllipse(juce::Rectangle<float>(4.6f, 4.6f).withCentre(dot));
            g.setColour(colour);
            g.fillEllipse(juce::Rectangle<float>(2.6f, 2.6f).withCentre(dot));
        }
        if (hoveredPlug == cable.key)
        {
            // The depth on a small dark tag beside the plug, so it never prints over the card's own lettering.
            const auto text = (cable.amount > 0 ? "+" : "") + juce::String(juce::roundToInt(cable.amount)) + "%";
            const auto typeface = readoutFont(10.5f);
            const auto width = juce::GlyphArrangement::getStringWidth(typeface, text) + 10.f;
            const juce::Rectangle<float> tag(cable.to.x + 10.f, cable.to.y - 8.f, width, 16.f);
            g.setColour(juce::Colour(0xf00b0d10));
            g.fillRoundedRectangle(tag, 4);
            g.setColour(colour.withAlpha(.9f));
            g.drawRoundedRectangle(tag.reduced(.5f), 4, 1);
            g.setFont(typeface);
            g.setColour(cream);
            g.drawText(text, tag, juce::Justification::centred);
        }
    }

    // The input socket of the knob under the hand while a cable is carried.
    juce::Point<float> targetSocket() const
    {
        if (hover)
            for (auto* knob : dropKnobs(targetKnobs[static_cast<size_t>(hover->first)]))
                if (knobBounds(*knob) == hover->second)
                    return socketOf(*knob);
        return hand;
    }

    void paintCarried(juce::Graphics& g) const
    {
        const auto colour = juce::Colour(colours[carrying->source]);
        const auto from = host.jack(carrying->source);
        // With a card's controls open the carried cable is only hinted: a small plug at the hand on a fine dotted
        // thread, from the jack while the hand is over the rack and from the window's IN socket over the window.
        // Over a knob it can go into, the thread becomes a thin preview of the lead it will make.
        if (const auto inputs = host.panelInputs ? host.panelInputs() : std::nullopt)
        {
            const auto in = inputs->second;
            const auto onPlate = plate().contains(hand);
            const auto start = onPlate ? in : from;
            const auto target = hover ? std::optional<juce::Point<float>>(targetSocket()) : std::nullopt;
            const auto end = target ? *target : hand;
            juce::Path thread;
            thread.startNewSubPath(start);
            const auto sag = juce::jmax(16.f, std::abs(end.x - start.x) * .15f);
            if (onPlate)
                thread.cubicTo(start.translated(0, sag), end.translated(0, -sag), end);
            else
                thread.quadraticTo((start + end) * .5f + juce::Point<float>(0, sag), end);
            if (target)
            {
                g.setColour(colour.withAlpha(.85f));
                g.strokePath(thread, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            else
            {
                juce::Path dotted;
                const float pattern[] { 2.f, 4.f };
                juce::PathStrokeType(1.2f).createDashedStroke(dotted, thread, pattern, 2);
                g.setColour(colour.withAlpha(.6f));
                g.fillPath(dotted);
            }
            if (onPlate)
                paintPanelSocket(g, in, 14.f, 1.f, true);
            g.setColour(colour.withAlpha(.25f));
            g.fillEllipse(juce::Rectangle<float>(14.f, 14.f).withCentre(hand));
            g.setColour(colour.darker(.25f));
            g.fillEllipse(juce::Rectangle<float>(7.f, 7.f).withCentre(hand));
            g.setColour(juce::Colours::white.withAlpha(.5f));
            g.fillEllipse(juce::Rectangle<float>(2.f, 2.f).withCentre(hand.translated(-1.f, -1.f)));
            return;
        }
        const auto slack = from.getDistanceFrom(hand) * 1.1f + 20.f;
        juce::Path path;
        path.startNewSubPath(from);
        const auto middle = (from + hand) * .5f;
        path.quadraticTo(middle.translated(0, slack * .22f), hand);
        strokeCable(g, path, colour, 1.f);
        paintPlug(g, hand, middle.translated(0, slack * .22f), colour, 1.f);
    }

    void paintJackLamp(juce::Graphics& g, size_t source) const
    {
        if (!host.jack)
            return;
        const auto busy = std::any_of(cables.begin(), cables.end(), [source](const Cable& c) { return c.key.source == source; });
        const auto centre = host.jack(source).translated(12.f, -9.f);
        const auto colour = juce::Colour(colours[source]);
        if (busy)
        {
            g.setColour(colour.withAlpha(.3f));
            g.fillEllipse(juce::Rectangle<float>(8.f, 8.f).withCentre(centre));
        }
        g.setColour(busy ? colour : colour.withAlpha(.25f));
        g.fillEllipse(juce::Rectangle<float>(4.f, 4.f).withCentre(centre));
    }

    void showPlugMenu(Key key)
    {
        juce::PopupMenu menu, depths;
        for (const auto amount : { 100, 75, 50, 25, 10, -10, -25, -50, -75, -100 })
            depths.addItem(1000 + amount, (amount > 0 ? "+" : "") + juce::String(amount) + "%", true,
                           juce::roundToInt(depth(key)) == amount);
        menu.addSubMenu("Depth", depths);
        juce::PopupMenu polarities;
        for (int mode = 0; mode < 3; ++mode)
            polarities.addItem(2000 + mode, std::array { "Bipolar", "Positive", "Negative" }[static_cast<size_t>(mode)], true,
                               polarity(key) == mode);
        menu.addSubMenu("Polarity", polarities);
        menu.addItem(1, "Invert");
        menu.addSeparator();
        menu.addItem(2, "Pull out");
        menu.setLookAndFeel(&getLookAndFeel());
        menu.showMenuAsync(juce::PopupMenu::Options().withMousePosition(),
            [safe = juce::Component::SafePointer<PatchCables>(this), key](int id)
            {
                if (safe == nullptr || id == 0)
                    return;
                if (id == 1)
                    safe->setDepth(key, -safe->depth(key));
                else if (id == 2)
                    safe->disconnect(key);
                else if (id >= 2000)
                    safe->setPolarity(key, id - 2000);
                else
                    safe->setDepth(key, static_cast<float>(id - 1000));
            });
    }

    // Keeps the ropes swinging until they settle. While anything moves the whole layer is repainted at once:
    // repainting only the cables' surroundings left pieces of older frames behind on some systems.
    void tick()
    {
        openRestingKey();
        followWindow();
        const auto moving = update(true);
        if (moving || std::exchange(wasMoving, false) || carrying)
            repaint();
        else
            refreshLive();
    }

    // The dot on each patched knob's ring follows its source: only the rings whose dot moved are redrawn.
    void refreshLive()
    {
        if (cables.empty() || !host.activity)
            return;
        shown = host.activity();
        for (const auto& cable : cables)
            if (cable.knob != nullptr && !cable.offscreen)
            {
                const auto now = liveOffset(cable);
                if (std::abs(std::exchange(drawnLive[index(cable.key)], now) - now) > .0005f)
                    repaint(cable.knobBounds.expanded(6.f).toNearestInt());
            }
    }

    void wake()
    {
        wasMoving = true;
        repaint();
    }

    // The cables hang in the world while the window moves: the jacks and plugs travel with the window but the rope
    // between them lags, swings and settles. Costs a position read per frame and nothing more while the window is still.
    void followWindow()
    {
        if (getPeer() == nullptr)
            return;
        const auto position = getScreenPosition().toFloat();
        if (lastScreen.has_value() && position != *lastScreen)
            sway(position - *lastScreen);
        lastScreen = position;
    }

    // Leaves the rope where it was on screen while its local frame moved by `delta` (screen pixels), so the ends
    // carry it along and it swings behind them. A jump (a window snapped across the desktop) is capped.
    void sway(juce::Point<float> delta)
    {
        constexpr auto cap = 30.f, drag = .18f;
        const auto length = delta.getDistanceFromOrigin();
        if (length > cap)
            delta = delta * (cap / length);
        const auto shift = delta * drag;
        // The faster the window goes, the more the air drags the cable: it gets a kick against the motion, strongest
        // mid-span, and a little extra length to swing with, both growing with the speed.
        const auto speed = juce::jmin(1.f, delta.getDistanceFromOrigin() / 40.f);
        const auto stir = [&](cord::Rope& rope)
        {
            if (!rope.ready)
                return;
            for (size_t i = 1; i + 1 < rope.now.size(); ++i)
            {
                const auto t = static_cast<float>(i) / static_cast<float>(rope.now.size() - 1);
                const auto kick = delta * (.04f * std::sin(t * juce::MathConstants<float>::pi));
                rope.now[i] -= shift;
                rope.before[i] -= shift - kick;
            }
            rope.stir = juce::jmin(1.f, rope.stir + speed);
            rope.asleep = false;
        };
        for (auto& rope : ropes)
            stir(rope);
        for (auto& rope : patchRopes)
            stir(rope);
        wasMoving = true;
    }

public:
    // Test hook: a window move without a window. "sway_x"/"sway_y" hold the move; after a step the first cable's
    // middle point is left in "mid_x"/"mid_y" and "moving" says whether any rope is still in motion.
    static constexpr int swayCommand = 0x4d535701, stepCommand = 0x4d535702;

    void handleCommandMessage(int command) override
    {
        auto& props = getProperties();
        if (command == swayCommand)
            sway({ static_cast<float>(props.getWithDefault("sway_x", 0.0)), static_cast<float>(props.getWithDefault("sway_y", 0.0)) });
        else if (command == stepCommand)
        {
            props.set("moving", update(true));
            // The signal patches, for the test that they follow their cards: how many there are and where the
            // first one's middle hangs.
            props.set("patch_links", static_cast<int>(links.size()));
            if (!patchRopes.empty() && patchRopes.front().ready)
            {
                props.set("patch_mid_x", patchRopes.front().now[cord::Rope::points / 2].x);
                props.set("patch_mid_y", patchRopes.front().now[cord::Rope::points / 2].y);
            }
            for (size_t i = 0; i < ropes.size(); ++i)
                if (ropes[i].ready)
                {
                    props.set("mid_x", ropes[i].now[Rope::points / 2].x);
                    props.set("mid_y", ropes[i].now[Rope::points / 2].y);
                    break;
                }
        }
    }

private:
    juce::AudioProcessorValueTreeState& state;
    Host host;
    std::vector<Cable> cables;
    // The signal patches between cards, and a rope for each: kept here so the deck knows when one has moved.
    std::vector<PatchLink> links;
    std::vector<cord::Rope> patchRopes;
    ModulationActivity shown;
    std::array<float, sourceCount * routesPerSource> drawnLive {};
    std::array<Rope, sourceCount * routesPerSource> ropes;
    std::optional<size_t> hoveredJack;
    std::optional<juce::Point<float>> hoveredDock;
    std::optional<Key> hoveredPlug;
    mutable std::array<juce::Component::SafePointer<juce::Slider>, sourceCount * routesPerSource> droppedOn;
    std::optional<Key> carrying;
    std::optional<size_t> pressedJack;
    std::optional<std::pair<int, juce::Rectangle<float>>> hover;
    juce::Point<float> hand, pressedAt;
    std::optional<juce::Point<float>> lastScreen;
    bool carryingNew = false, tuning = false, moved = false, wasMoving = true, raised = false;
    float tuneStart = 0;
    int restingKey = -1, openedKey = -1;
    double restingSince = 0;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// Finds a component by its ID anywhere below `root`.
juce::Component* findById(juce::Component& root, const juce::String& id)
{
    for (auto* child : root.getChildren())
    {
        if (child->getComponentID() == id)
            return child;
        if (auto* found = findById(*child, id))
            return found;
    }
    return nullptr;
}

// The Producersources badge left of the logo (header() draws it): a click opens the maker's site.
class MakerLink final : public juce::Component, public juce::SettableTooltipClient
{
public:
    MakerLink()
    {
        setComponentID("maker_link");
        setTitle("Producersources: open producersources.com");
        setTooltip("producersources.com");
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }

    void place(Area header) { setBounds(retro::makerBadgeBounds(header)); }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (event.mouseWasClicked() && getLocalBounds().contains(event.getPosition()))
            juce::URL("https://producersources.com/").launchInDefaultBrowser();
    }
};

// The header's logo: FLIPMATIK on a split-flap display. Every so often, and whenever it is clicked, every flap runs
// through a few random characters and settles back on its letter, one after another from left to right like a
// departures board.
class HeaderBadge final : public juce::Component
{
public:
    HeaderBadge()
    {
        setComponentID("header_badge");
        setTitle("FLIPMATIK logo: click to turn the flaps");
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        for (size_t i = 0; i < frame.flaps.size(); ++i)
            frame.flaps[i].shown = frame.flaps[i].next = retro::logoWord[i];
    }

    void place(Area header)
    {
        headerArea = header;
        setBounds(retro::headerBadgeArea(header));
    }

    // Sets every flap turning, unless it already is.
    void flip()
    {
        const auto now = juce::Time::getMillisecondCounterHiRes() * .001;
        for (size_t i = 0; i < runs.size(); ++i)
        {
            auto& run = runs[i];
            if (run.active)
                continue;
            run.active = true;
            run.begin = now + static_cast<double>(i) * .055;
            run.spins = 5 + static_cast<int>((i * 7) % 4) + random.nextInt(2);
            run.started = -1;
        }
        nextFlip = now + 9.0 + random.nextDouble() * 3.0;
    }

    bool isFlipping() const
    {
        return std::any_of(runs.begin(), runs.end(), [](const Run& run) { return run.active; });
    }

    void mouseUp(const juce::MouseEvent& event) override
    {
        if (event.mouseWasClicked() && getLocalBounds().contains(event.getPosition()))
            flip();
    }

    void paint(juce::Graphics& g) override
    {
        g.addTransform(juce::AffineTransform::translation((float) -getX(), (float) -getY()));
        retro::headerBadge(g, headerArea, frame);
    }

private:
    struct Run
    {
        bool active = false;
        int spins = 0;        // random characters still to show before the flap's own letter
        double begin = 0;     // when this flap starts, staggered so the wave runs left to right
        double started = -1;  // when the current turn began
        double length = .11;  // how long the current turn takes, in seconds
    };

    static constexpr std::string_view characters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";

    void tick()
    {
        const auto now = juce::Time::getMillisecondCounterHiRes() * .001;
        if (nextFlip <= 0)
            nextFlip = now + 4.0;
        if (now >= nextFlip)
            flip();
        auto moving = false;
        for (size_t i = 0; i < runs.size(); ++i)
        {
            auto& run = runs[i];
            auto& flap = frame.flaps[i];
            if (!run.active || now < run.begin)
                continue;
            moving = true;
            if (run.started < 0)
            {
                // Start the next turn: a random character, or the flap's own letter at the end.
                const auto last = run.spins == 0;
                flap.next = last ? retro::logoWord[i] : characters[static_cast<size_t>(random.nextInt(static_cast<int>(characters.size())))];
                run.length = last ? .15 : .11;
                run.started = now;
            }
            flap.progress = static_cast<float>(juce::jlimit(1.0e-4, 1.0, (now - run.started) / run.length));
            if (flap.progress >= 1.f)
            {
                flap.shown = flap.next;
                flap.progress = 0;
                run.started = -1;
                if (run.spins-- == 0)
                    run.active = false;
            }
        }
        if (moving || std::exchange(wasMoving, moving))
            repaint();
        wasMoving = moving;
        getProperties().set("flipping", moving); // for the editor test
    }

    Area headerArea;
    retro::BadgeState frame;
    std::array<Run, retro::logoWord.size()> runs;
    juce::Random random;
    double nextFlip = 0;
    bool wasMoving = false;
    juce::VBlankAttachment frames { this, [this] { tick(); } };
};

// The row of cartridges lying on the shelf. It is wider than the shelf once the cards are a readable size, so it
// sits in a viewport and scrolls sideways; each card casts its own shadow so the shadows travel with it.
class ShelfStrip final : public juce::Component
{
public:
    void paint(juce::Graphics& g) override
    {
        const juce::DropShadow cardShadow(juce::Colours::black.withAlpha(.9f), 12, { 3, 6 });
        for (auto* child : getChildren())
            if (child->isVisible())
                cardShadow.drawForRectangle(g, child->getBounds().reduced(4, 3));
    }
};

class CartridgeSurface final : public juce::Component, private juce::Timer
{
public:
    CartridgeSurface(juce::AudioProcessor& processor, juce::AudioProcessorValueTreeState& parameters, EditorModel& editor)
        : processor(processor), state(parameters), model(editor), look(art)
    {
        setLookAndFeel(&look);
        setOpaque(true);
        styleButton(previous, ButtonFace::previous);
        styleButton(next, ButtonFace::next);
        styleButton(preset, ButtonFace::presetName);
        styleButton(generate, ButtonFace::generate);
        styleButton(options, ButtonFace::options);
        previous.setComponentID("previous_preset");
        previous.setTitle("Previous preset");
        next.setComponentID("next_preset");
        next.setTitle("Next preset");
        preset.setComponentID("presets");
        generate.setComponentID("generate");
        options.setComponentID("options");
        addAndMakeVisible(badge);
        addAndMakeVisible(maker);
        for (auto* button : { &previous, &next, &preset, &generate, &options })
            addAndMakeVisible(*button);
        previous.onClick = [this] { stepPreset(-1); };
        next.onClick = [this] { stepPreset(1); };
        preset.onClick = [this] { showPresets(); };
        generate.onClick = [this] { generateRack(static_cast<uint32_t>(juce::Random::getSystemRandom().nextInt())); };
        options.onClick = [this] { showOptions(); };
        // Tape Stop sits in the header beside the options, where it can be reached whatever the drawer shows.
        stopKey.setTitle("Tape Stop");
        addAndMakeVisible(stopKey);
        stopAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(state, "transport_stop", stopKey);
        bypassKey.setTitle("Bypass the effects");
        addAndMakeVisible(bypassKey);
        bypassAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(state, "global_bypass", bypassKey);

        addAndMakeVisible(chain);
        chain.onSelect = [this](int position) { showSlot(position); };

        viewport.setComponentID("rack_viewport");
        viewport.setViewedComponent(&rack, false);
        viewport.setScrollBarsShown(false, true);
        viewport.setScrollBarThickness(8);
        viewport.setScrollOnDragEnabled(false);
        addAndMakeVisible(viewport);
        addAndMakeVisible(edgeShade);

        added.setComponentID("add_slot");
        added.setButtonText("+");
        added.setTitle("Click to add an empty slot or drop a cartridge here");
        added.setMouseCursor(juce::MouseCursor::PointingHandCursor);
        added.artwork = [this](auto& g, auto area, bool hovered) { drawAdd(g, area, hovered); };
        added.onClick = [this] { insertAt(emptyCartridge, static_cast<int>(slots.size())); };
        addAndMakeVisible(added);

        for (size_t i = 0; i < modules.size(); ++i)
        {
            auto& card = shelf[i];
            card.setButtonText(modules[i].name);
            card.setTitle(juce::String("Drag ") + modules[i].name + " into the rack");
            // Held over for three seconds, the cartridge says what it does.
            card.setTooltip(juce::String(modules[i].name) + "\n" + modules[i].about);
            card.setComponentID(juce::String(modules[i].prefix) + "_cartridge");
            card.setMouseCursor(juce::MouseCursor::PointingHandCursor);
            card.artwork = [this, i](auto& g, auto area, bool over)
                { art.drawCartridge(g, area, static_cast<int>(i), over); };
            card.onDrag = [this, i](const auto& e) { drag(e, static_cast<int>(i), -1, false); };
            card.onDrop = [this, i](const auto& e) { drag(e, static_cast<int>(i), -1, true); };
            card.onClick = [this, i]
            {
                const auto empty = std::find(order.begin(), order.end(), emptyCartridge);
                const auto position = empty == order.end() ? static_cast<int>(slots.size())
                                                           : static_cast<int>(empty - order.begin());
                insertAt(static_cast<int>(i), position);
            };
            shelfStrip.addAndMakeVisible(card);
        }
        // The shelf's search: a key at the left of the tray, outside the scrolling strip, that opens a row of
        // its own with a field and the guide's own category tags. Thirty-one cartridges is more than a producer
        // can scan, and the useful question is usually "what have I got that is a reverb" or "where are the
        // strange ones" -- which is what the tags answer in one click.
        styleButton(shelfSearchKey, ButtonFace::search);
        shelfSearchKey.setComponentID("shelf_search_key");
        shelfSearchKey.setTitle("Search the cartridge shelf");
        shelfSearchKey.setTooltip("Search the shelf by name, by category or by what a knob does.");
        shelfSearchKey.setClickingTogglesState(true);
        shelfSearchKey.setMouseClickGrabsKeyboardFocus(false);
        shelfSearchKey.onClick = [this]
        {
            const auto open = shelfSearchKey.getToggleState();
            if (!open)
            {
                shelfSearch.setText({}, false);
                for (auto& chip : shelfTags)
                    chip->setToggleState(false, juce::dontSendNotification);
            }
            filterShelf();
            if (open)
                shelfSearch.grabKeyboardFocus();
        };
        addAndMakeVisible(shelfSearchKey);
        shelfSearch.setComponentID("shelf_search");
        shelfSearch.setTitle("Search the cartridge shelf");
        styleSearchField(shelfSearch, 11.f, "Name, category or knob");
        shelfSearch.onTextChange = [this] { filterShelf(); };
        shelfSearch.onEscapeKey = [this] { shelfSearchKey.setToggleState(false, juce::sendNotificationSync); };
        addChildComponent(shelfSearch);
        for (const auto& name : guide::categories())
        {
            auto chip = std::make_unique<juce::TextButton>(name);
            chip->setComponentID("shelf_tag_" + name.toLowerCase());
            chip->setClickingTogglesState(true);
            styleButton(*chip, ButtonFace::chip);
            chip->onClick = [this] { filterShelf(); };
            addChildComponent(*chip);
            shelfTags.push_back(std::move(chip));
        }

        shelfView.setComponentID("shelf_viewport");
        shelfView.setViewedComponent(&shelfStrip, false);
        shelfView.setScrollBarsShown(false, true);
        shelfView.setScrollBarThickness(shelfScrollBar);
        shelfView.setScrollOnDragEnabled(false);
        addAndMakeVisible(shelfView);
        addAndMakeVisible(master);
        addAndMakeVisible(modWindow);
        // The sign-in window covers the whole plug-in until the licence is active. Attaching the processor's manager
        // is what makes Sign in real; without one (a model that has no licence, e.g. a test double) the window keeps
        // its old cosmetic behaviour.
        addChildComponent(login);
        login.attach(model.licenceManager());
        login.setVisible(rack::showLoginWindow && login.wantsToShow());
        // The drawer's knobs were built before this surface had its look, so their value boxes were made by the
        // default one; telling them about the look now rebuilds those boxes as the skinned readouts.
        modWindow.sendLookAndFeelChange();
        modWindow.drawer.onChoose = [this](int source) { master.setOpenSource(source); };
        master.patches.onClick = [this] { showModulationManager(); };
        modWindow.drawer.onHide = [this] { toggleDrawer(-1); };
        modWindow.drawer.shape.source = [this] { return model.shapeCurve(0); };
        modWindow.drawer.shape.sink = [this](const ShapeCurve& curve) { model.setShapeCurve(0, curve); };
        modWindow.drawer.shape2.source = [this] { return model.shapeCurve(1); };
        modWindow.drawer.shape2.sink = [this](const ShapeCurve& curve) { model.setShapeCurve(1, curve); };
        modWindow.onShown = [this](float shown) { setDrawerSpace(juce::roundToInt(static_cast<float>(drawerSpace) * shown)); };
        PatchCables::Host host;
        host.findKnobs = [this](const juce::String& id)
        {
            // Either copy's knob takes a cable; the route remembers which copy it was dropped on.
            //
            // The search starts at the slot and not at its drawer, because two of a card's knobs -- the Dry and
            // Wet dots -- are mounted on the dock bar by the slot rather than on the drawer's face. Searching the
            // drawer alone never found them, so a cable patched to a dot had no knob to end in: it was drawn
            // loose by its own jack, could not be unplugged at the card, and the dots looked like two sockets
            // that did nothing while plainly being heard.
            std::vector<juce::Slider*> knobs;
            for (const auto& slot : slots)
                if (slot->isVisible() && !slot->isLeaving() && slot->drawer != nullptr)
                    for (int copy = 0; copy < rack::cartridgeCopies; ++copy)
                        if (auto* knob = dynamic_cast<juce::Slider*>(findById(*slot, rack::copyPrefix(copy) + id)))
                            knobs.push_back(knob);
            return knobs;
        };
        host.patchLinks = [this]
        {
            std::vector<PatchCables::PatchLink> links;
            // Where each seated card's patch key sits, and which bus each side of it is on.
            struct Seated { juce::Point<float> at; int tap, feed; };
            std::vector<Seated> seated;
            for (const auto& slot : slots)
            {
                if (!slot->isVisible() || slot->isLeaving() || slot->drawer == nullptr || slot->drawer->patchKey == nullptr)
                    continue;
                const auto& key = *slot->drawer->patchKey;
                const auto prefix = effectPrefix(slot->instance);
                const auto raw = [this, &prefix](const char* id)
                {
                    const auto* value = state.getRawParameterValue(prefix + id);
                    return value == nullptr ? 0 : juce::roundToInt(value->load(std::memory_order_relaxed));
                };
                // Folded, not clamped. A card on "A only" stored 3; clamped it read as B, so the search below
                // looked for someone feeding from B, found nobody, and the deck drew no lead while the audio
                // was going to A the whole time.
                seated.push_back({ getLocalArea(&key, key.getLocalBounds()).toFloat().getCentre(),
                                   rack::tappedBus(raw("tap")), rack::fedBus(raw("feed")) });
            }
            // A lead for every card that taps a bus to every card that feeds from the same one. The rack's own
            // order decides which end is upstream; the lead only says the two are on one bus.
            for (int bus = 1; bus <= rack::busCount; ++bus)
                for (const auto& tapper : seated)
                {
                    if (tapper.tap != bus)
                        continue;
                    for (const auto& feeder : seated)
                        if (feeder.feed == bus && feeder.at != tapper.at)
                            links.push_back({ tapper.at, feeder.at, bus - 1 });
                }
            return links;
        };
        host.findControlsKey = [this](const juce::String& id, int copy) -> std::optional<juce::Point<float>>
        {
            // Effect names are single words, so the knob's id starts with its card's prefix: grain_voices on Grain.
            // Only the copy the route drives can take the plug: with that copy gone the cable rests by its jack.
            const auto effect = id.upToFirstOccurrenceOf("_", true, false);
            const auto wanted = rack::copyPrefix(copy) + effect + "controls";
            for (const auto& slot : slots)
                if (slot->isVisible() && !slot->isLeaving() && slot->drawer != nullptr)
                {
                    const auto& key = slot->drawer->details;
                    if (key.getComponentID() == wanted)
                        return getLocalArea(&key, key.getLocalBounds()).toFloat().getCentre();
                }
            return std::nullopt;
        };
        host.findPanelKnob = [this](const juce::String& id) -> juce::Slider*
        {
            return inspector != nullptr ? inspector->knobFor(id) : nullptr;
        };
        host.panelPlate = [this]
        {
            return inspector != nullptr ? inspector->restingPlate() + inspector->getPosition().toFloat() : juce::Rectangle<float>();
        };
        host.raise = [this](bool carrying)
        {
            if (carrying && cables != nullptr)
                cables->toFront(false);
            else if (inspector != nullptr)
                inspector->toFront(false);
        };
        host.controlsKeyAt = [this](juce::Point<float> at)
        {
            for (const auto& slot : slots)
                if (slot->isVisible() && !slot->isLeaving() && slot->drawer != nullptr)
                {
                    const auto& key = slot->drawer->details;
                    if (getLocalArea(&key, key.getLocalBounds()).toFloat().expanded(8.f).contains(at))
                        return slot->instance;
                }
            return -1;
        };
        host.openControls = [this](int instance)
        {
            inspectCartridge(instance);
            // The cable is still in the hand: keep it over the window that just opened.
            if (cables != nullptr)
                cables->toFront(false);
        };
        host.panelInputs = [this]() -> std::optional<std::pair<juce::Point<float>, juce::Point<float>>>
        {
            if (inspector == nullptr || inspectedInstance < 0 || inspector->restingPlate().isEmpty())
                return std::nullopt;
            for (const auto& slot : slots)
                if (slot->instance == inspectedInstance && slot->drawer != nullptr)
                {
                    const auto& key = slot->drawer->details;
                    return std::pair { getLocalArea(&key, key.getLocalBounds()).toFloat().getCentre(),
                                       inspector->inputPoint() + inspector->getPosition().toFloat() };
                }
            return std::nullopt;
        };
        host.rackWindow = [this] { return viewport.getBounds().toFloat(); };
        host.jack = [this](size_t source) { return master.jack(source).getCentre() + master.getPosition().toFloat(); };
        host.jackTile = [this](size_t source) { return master.jackTile(source) + master.getPosition().toFloat(); };
        host.openSource = [this](size_t source) { toggleDrawer(static_cast<int>(source)); };
        host.notify = [this](const juce::String& heading, const juce::String& text) { notice.show(heading, text); };
        host.activity = [this] { return model.modulationActivity(); };
        cables = std::make_unique<PatchCables>(state, std::move(host));
        addAndMakeVisible(*cables);
        addChildComponent(ghost);
        addChildComponent(notice);
        ghost.setInterceptsMouseClicks(false, false);
        order.fill(noCartridge);
        setSize(editorDesignWidth, editorDesignHeight);
        refresh();
        startTimerHz(30);
    }

    ~CartridgeSurface() override
    {
        finishTweens();
        stopTimer();
        setLookAndFeel(nullptr);
    }

    // The deck itself, without the space the MOD drawer opens below it.
    Area deckBounds() const { return getLocalBounds().withHeight(editorDesignHeight); }

    void paint(juce::Graphics& g) override
    {
        // Behind the drawer: the dark cavity it slides out of.
        if (getHeight() > editorDesignHeight)
        {
            g.setColour(juce::Colour(0xff0a0c0e));
            g.fillRect(getLocalBounds().withTrimmedTop(editorDesignHeight));
        }
        background.draw(g, deckBounds(), [this](juce::Graphics& cg)
        {
            cg.fillAll(charcoal);
            art.drawDeck(cg, deckBounds());
            art.drawHeader(cg, getLocalBounds().removeFromTop(headerHeight));
            art.drawRack(cg, { 3, rackTop - 3, getWidth() - 6, tray.getY() - rackTop + 3 });
            art.drawPreset(cg, presetHousing);
            art.drawShelf(cg, tray.withX(3).withWidth(getWidth() - 6));
            art.drawRack(cg, masterHousing);
        });
        art.drawSignal(g, { 0, headerHeight, getWidth(), flowHeight }, peaks);
        // The search row comes and goes, so it is painted here rather than into the deck's cached picture.
        if (!shelfRail.isEmpty())
        {
            retro::searchRail(g, shelfRail);
            retro::searchWindow(g, shelfWell);
        }
    }

    // Studio lighting: a warm wash from above and darker corners pull the eye to the rack.
    void paintOverChildren(juce::Graphics& g) override
    {
        const auto bounds = deckBounds().toFloat();
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xffffe2b0).withAlpha(.05f), 0, bounds.getY(),
                                               juce::Colours::transparentWhite, 0, bounds.getHeight() * .45f, false));
        g.fillRect(bounds);
        juce::ColourGradient vignette(juce::Colours::transparentBlack, bounds.getCentreX(), bounds.getHeight() * .45f,
                                      juce::Colours::black.withAlpha(.42f), 0, 0, true);
        vignette.addColour(.55, juce::Colours::transparentBlack);
        g.setGradientFill(vignette);
        g.fillRect(bounds);
    }

    void resized() override
    {
        // The deck's picture only changes with its width; the drawer opening below it leaves it as it is.
        if (std::exchange(laidOutWidth, getWidth()) != getWidth())
            background.clear();
        badge.place(getLocalBounds().removeFromTop(headerHeight));
        maker.place(getLocalBounds().removeFromTop(headerHeight));
        auto header = getLocalBounds().removeFromTop(headerHeight).reduced(19, 5);
        options.setBounds(header.removeFromRight(40));
        header.removeFromRight(10);
        stopKey.setBounds(header.removeFromRight(72).reduced(0, 3));
        header.removeFromRight(8);
        bypassKey.setBounds(header.removeFromRight(86).reduced(0, 3));
        header.removeFromRight(18);
        generate.setBounds(header.removeFromRight(115));
        // The preset browser sits centred in the gap between the wordmark and Generate.
        const auto logoRight = juce::roundToInt(retro::headerLogoRight(getLocalBounds().removeFromTop(headerHeight)));
        header.setLeft(juce::jmin(logoRight, header.getRight()));
        auto browser = header.withSizeKeepingCentre(juce::jmin(272, header.getWidth()), header.getHeight());
        presetHousing = browser;
        previous.setBounds(browser.removeFromLeft(39).reduced(2));
        next.setBounds(browser.removeFromRight(39).reduced(2));
        preset.setBounds(browser.reduced(6, 2));

        // Along the bottom: the master section, with the cartridge shelf above it.
        // The deck keeps its own height; while the MOD drawer is out, the surface grows below it.
        masterHousing = getLocalBounds().withHeight(editorDesignHeight).reduced(3, 0).withTrimmedBottom(6).removeFromBottom(54);
        master.setBounds(masterHousing.reduced(10, 7));
        tray = getLocalBounds().reduced(14, 0).withBottom(masterHousing.getY() - 5).removeFromBottom(120);
        layoutShelf();
        // The chain plates sit on the signal line, clear of the arrow head.
        const auto line = retro::signalLine({ 0, headerHeight, getWidth(), flowHeight });
        chain.setBounds(line.withTrimmedRight(18).reduced(0, 6).toNearestInt());
        layoutRack();
        // The full controls cover the shelf too: more room for them, and no cartridges go in while they are open.
        if (inspector)
            inspector->setBounds(rackArea().withBottom(tray.getBottom()));
        if (patchBay)
        {
            const auto over = rackArea().withBottom(tray.getBottom());
            // Wide enough for the routing diagram beside the two selectors: the diagram is the panel's answer to
            // "where does the sound go", so it gets room rather than the leftovers. Wider again since the footer
            // carries three routes rather than two: six knobs in 640 left each of them a thumbnail.
            patchBay->setBounds(over.withSizeKeepingCentre(juce::jmin(800, over.getWidth() - 20),
                                                           juce::jmin(470, over.getHeight() - 10)));
            patchBay->toFront(false);
        }
        // The guide and the manager are read rather than played with, so they take the whole room the rack and
        // the shelf leave: a wide page needs fewer lines per entry and far less scrolling.
        for (auto* page : { static_cast<juce::Component*>(manager.get()), static_cast<juce::Component*>(guide.get()) })
            if (page != nullptr)
            {
                const auto over = rackArea().withBottom(tray.getBottom());
                page->setBounds(over.withSizeKeepingCentre(juce::jmin(900, over.getWidth() - 20),
                                                           juce::jmin(520, over.getHeight() - 10)));
                page->toFront(false);
            }
        notice.setBounds(Area(380, 78).withCentre({ getWidth() / 2, rackTop + 16 + 39 }));
        modWindow.setBounds(masterHousing.getX() + 6, masterHousing.getBottom(), masterHousing.getWidth() - 12, ModDrawer::height);
        if (cables)
            cables->setBounds(getLocalBounds());
        login.setBounds(getLocalBounds());
        if (login.isVisible())
            login.toFront(false);
    }

private:
    void timerCallback() override { refresh(); }

    // Cards on the shelf keep a readable size; when they don't all fit, the strip scrolls sideways under a
    // scroll bar along the shelf's lower edge. When they do fit, they sit centred on the shelf.
    static constexpr int shelfCardHeight = 80, shelfCardGap = 12, shelfScrollBar = 10, shelfPad = 10;

    // Which cartridges the shelf is showing: everything, or what answers the field and every lit tag.
    void filterShelf()
    {
        const auto typed = shelfSearch.getText().trim();
        juce::StringArray wanted;
        for (const auto& chip : shelfTags)
            if (chip->getToggleState())
                wanted.add(chip->getButtonText());
        for (size_t i = 0; i < shelf.size(); ++i)
        {
            auto fits = guide::matches(i, typed);
            for (const auto& tag : wanted)
                fits = fits && guide::tagsOf(i).contains(tag);
            shelf[i].setVisible(fits);
        }
        layoutShelf();
        repaint();
    }

    void layoutShelf()
    {
        auto area = tray;
        // The key sits outside the strip, so it never scrolls away from under the hand.
        shelfSearchKey.setBounds(area.removeFromLeft(26).withSizeKeepingCentre(19, 19));
        if (shelfSearchKey.getToggleState())
        {
            // The field and the tabs are mounted on a rail let into the shelf rather than floating on it; the
            // surface paints the rail and the field's window behind them (see paint()).
            shelfRail = area.removeFromTop(30).reduced(3, 1);
            auto row = shelfRail.reduced(9, 3);
            shelfWell = row.removeFromLeft(juce::jmin(186, row.getWidth() / 3));
            shelfSearch.setBounds(retro::searchText(shelfWell));
            row.removeFromLeft(10);
            // The tabs share what the field leaves, in one row, each as wide as its own word needs. They stand
            // shorter than the window beside them so the rail shows above and below them: a row of caps filling
            // the rail edge to edge hides the thing they are bolted to, which is the whole point of it.
            auto x = row.getX();
            const auto tabs = row.reduced(0, 2);
            for (auto& chip : shelfTags)
            {
                const auto width = chipWidth(chip->getButtonText());
                chip->setVisible(x + width <= tabs.getRight());
                chip->setBounds(x, tabs.getY(), width, tabs.getHeight());
                x += width + 3;
            }
            shelfSearch.setVisible(true);
        }
        else
        {
            shelfRail = shelfWell = {};
            shelfSearch.setVisible(false);
            for (auto& chip : shelfTags)
                chip->setVisible(false);
        }
        // The cards keep the height they had before the row existed: what the taller rail takes, the shelf's
        // own padding gives back.
        const auto view = area.reduced(8, shelfSearchKey.getToggleState() ? 4 : 6);
        shelfView.setBounds(view);
        const auto cardWidth = juce::roundToInt(static_cast<float>(shelfCardHeight) * cartridgeAspect);
        // Only what is on the shelf is laid out on it: a filtered shelf closes its gaps rather than leaving
        // holes where the cartridges that did not match used to be.
        std::vector<size_t> showing;
        for (size_t i = 0; i < shelf.size(); ++i)
            if (shelf[i].isVisible())
                showing.push_back(i);
        const auto count = static_cast<int>(showing.size());
        const auto rowWidth = juce::jmax(0, count * cardWidth + (count - 1) * shelfCardGap + 2 * shelfPad);
        const auto stripHeight = view.getHeight() - shelfScrollBar - 2;
        shelfStrip.setSize(juce::jmax(view.getWidth(), rowWidth), stripHeight);
        const auto left = (shelfStrip.getWidth() - rowWidth) / 2 + shelfPad;
        const auto top = (stripHeight - juce::jmin(shelfCardHeight, stripHeight)) / 2 - 2;
        const auto height = juce::jmin(shelfCardHeight, juce::jmax(24, stripHeight));
        for (int i = 0; i < count; ++i)
            shelf[showing[static_cast<size_t>(i)]].setBounds(left + i * (cardWidth + shelfCardGap), top,
                                                             cardWidth, height);
        shelfView.setViewPosition(juce::jmin(shelfView.getViewPositionX(), shelfStrip.getWidth() - view.getWidth()), 0);
    }

    Area shelfCard(size_t type) const
    {
        const auto& card = shelf[type];
        return getLocalArea(&card, card.getLocalBounds());
    }

    // Brings a cartridge into view: the rack glides until the slot is centred, then its dock lights up briefly.
    void showSlot(int position)
    {
        if (position < 0 || position >= static_cast<int>(slots.size()))
            return;
        auto& slot = *slots[static_cast<size_t>(position)];
        const auto widest = juce::jmax(0, rack.getWidth() - viewport.getWidth());
        scrollTo = juce::jlimit(0, widest, slot.getBounds().getCentreX() - viewport.getWidth() / 2);
        scrollFrom = viewport.getViewPositionX();
        if (getPeer() == nullptr || scrollFrom == scrollTo)
            viewport.setViewPosition(scrollTo, 0);
        else
        {
            scrollStart = juce::Time::getMillisecondCounterHiRes();
            scrolling = true;
        }
        slot.highlight(true);
        juce::Timer::callAfterDelay(650, [safe = juce::Component::SafePointer<CartridgeSlot>(&slot)]
        {
            if (safe != nullptr)
                safe->highlight(false);
        });
    }

    void tickScroll()
    {
        if (!scrolling)
            return;
        const auto u = juce::jlimit(0.f, 1.f, static_cast<float>((juce::Time::getMillisecondCounterHiRes() - scrollStart) * .001) / .38f);
        const auto eased = 1.f - (1.f - u) * (1.f - u) * (1.f - u);
        viewport.setViewPosition(juce::roundToInt(static_cast<float>(scrollFrom) + static_cast<float>(scrollTo - scrollFrom) * eased), 0);
        scrolling = u < 1.f;
    }

    Area rackArea() const
    {
        return { 7, rackTop, getWidth() - 14, tray.getY() - rackTop - 4 };
    }

    void layoutRack()
    {
        constexpr int plusWidth = 68, topInset = 7;
        const auto area = rackArea();
        const auto length = static_cast<int>(slots.size());
        for (int i = 0; i < length; ++i)
            slots[i]->setBounds(rackInset + i * slotPitch, topInset, slotWidth, slotHeight + drawerHeight);

        const bool canAdd = length < cartridgeSlots;
        const auto inlineX = rackInset + length * slotPitch;
        const bool pinPlus = canAdd && length > 0 && inlineX + plusWidth + rackInset > area.getWidth();
        auto cardsArea = area;
        if (pinPlus)
            cardsArea.removeFromRight(plusWidth + slotGap + rackInset);

        const auto lastCardRight = slots.empty() ? 0 : slots.back()->getRight();
        const auto contentWidth = juce::jmax(cardsArea.getWidth(), lastCardRight + (pinPlus ? 0 : rackInset));
        viewport.setBounds(cardsArea);
        edgeShade.setBounds(cardsArea);
        rack.setSize(contentWidth, juce::jmax(cardsArea.getHeight(), slotHeight + drawerHeight + 10));

        Area destination;
        if (length == 0)
        {
            const auto width = juce::jmin(440, area.getWidth() - 60);
            destination = Area(width, 161).withCentre({ area.getCentreX(), area.getY() + 140 });
        }
        else if (canAdd)
        {
            const auto scroll = contentWidth > cardsArea.getWidth() ? viewport.getScrollBarThickness() : 0;
            const auto x = pinPlus ? area.getRight() - rackInset - plusWidth : area.getX() + inlineX;
            const auto height = juce::jmax(slotHeight, area.getHeight() - scroll - 2 * topInset);
            destination = Area(x, area.getY() + topInset, plusWidth, height);
        }

        // When slots come or go the plus section glides to its new place; any other relayout, such as resizing
        // the window, puts it there at once.
        const auto slotsChanged = std::exchange(laidOutSlots, length) != length;
        const auto wasShown = added.isVisible() && !added.getBounds().isEmpty();
        if (canAdd && wasShown && getPeer() != nullptr && (slotsChanged || addMoving) && added.getBounds() != destination)
        {
            if (slotsChanged)
            {
                addFrom = added.getBounds().toFloat();
                addStarted = juce::Time::getMillisecondCounterHiRes();
            }
            addTo = destination.toFloat();
            addMoving = true;
        }
        else
        {
            addMoving = false;
            if (canAdd)
                added.setBounds(destination);
        }
        added.setVisible(canAdd);
    }

    // Eases the plus section towards its place, overshooting a touch like a sliding carriage hitting its stop.
    void tickAdd()
    {
        if (!addMoving)
            return;
        const auto u = juce::jlimit(0.f, 1.f, static_cast<float>((juce::Time::getMillisecondCounterHiRes() - addStarted) * .001) / .42f);
        const auto e = easeOutBack(u);
        const auto mix = [e](float a, float b) { return a + (b - a) * e; };
        added.setBounds(juce::Rectangle<float>(mix(addFrom.getX(), addTo.getX()), mix(addFrom.getY(), addTo.getY()),
                                               mix(addFrom.getWidth(), addTo.getWidth()),
                                               mix(addFrom.getHeight(), addTo.getHeight())).toNearestInt());
        if (u >= 1.f)
        {
            addMoving = false;
            added.setBounds(addTo.toNearestInt());
        }
    }

    void drawAdd(juce::Graphics& g, Area area, bool hovered) const
    {
        const bool active = target == static_cast<int>(slots.size()) || hovered;
        if (!slots.empty())
        {
            art.drawAdd(g, area, active ? 1.f : .94f);
            return;
        }

        art.draw(g, CartridgeImages::slot, area);
        g.setColour(cream);
        g.setFont(font(21, true));
        g.drawText("Drag a cartridge here", area.translated(0, -8), juce::Justification::centred);
        art.drawDock(g, Area(128, 23).withCentre({ area.getCentreX(), area.getCentreY() + 30 }), false);
        if (active)
        {
            g.setColour(accent.withAlpha(.85f));
            g.drawRoundedRectangle(area.toFloat().reduced(2), 11, 2);
        }
    }

    // Generate clears the rack with a flourish: the cartridges in it play their way out, then the new variation's
    // docks fall in empty while its cartridges lift off the shelf one after another and drop straight into their slots. Without a window on screen the rack changes at once.
    void generateRack(uint32_t seed)
    {
        if (dealing)
            return;
        finishTweens();
        rememberRack(false);
        if (getPeer() == nullptr)
        {
            model.generate(tag, seed, strength);
            rememberRack(true);
            refresh();
            return;
        }
        dealing = true;
        int leaving = 0;
        for (auto& slot : slots)
        {
            if (!slot->isVisible() || slot->isLeaving())
                continue;
            juce::Timer::callAfterDelay(45 * leaving++, [safe = juce::Component::SafePointer<CartridgeSlot>(slot.get())]
            {
                if (safe != nullptr)
                    safe->remove([] {});
            });
        }
        // A slot's exit takes half a second; the deal starts once the last one has gone.
        const auto wait = leaving == 0 ? 0 : 45 * (leaving - 1) + 560;
        juce::Timer::callAfterDelay(wait, [safe = juce::Component::SafePointer<CartridgeSurface>(this), seed]
        {
            if (safe != nullptr)
                safe->deal(seed);
        });
    }

    void deal(uint32_t seed)
    {
        model.generate(tag, seed, strength);
        rememberRack(true);
        // The old slots have all played out, so rebuild even if the variation keeps the same chain.
        order.fill(noCartridge);
        dealPending = true;
        refresh();
        dealPending = false;
        viewport.setViewPosition(0, 0);

        std::vector<int> waiting;
        for (int i = 0; i < static_cast<int>(slots.size()); ++i)
            if (slots[static_cast<size_t>(i)]->isAwaitingCartridge())
                waiting.push_back(i);
        if (waiting.empty())
        {
            dealing = false;
            return;
        }

        const auto now = juce::Time::getMillisecondCounterHiRes();
        const auto count = static_cast<int>(waiting.size());
        const auto window = viewport.getBounds().toFloat();
        constexpr double launchGap = 110;
        const auto shelfWindow = shelfView.getBounds().toFloat();
        flights.clear();
        landed = 0;
        for (int k = 0; k < count; ++k)
        {
            const auto index = waiting[static_cast<size_t>(k)];
            auto* slot = slots[static_cast<size_t>(index)].get();
            const auto type = static_cast<size_t>(slot->instance) % modules.size();
            // Cards scrolled off the shelf leave from its nearest edge.
            auto from = CartridgeImages::fitCartridge(shelfCard(type)).toFloat();
            from.setCentre(juce::jlimit(shelfWindow.getX() + from.getWidth() * .5f,
                                        shelfWindow.getRight() - from.getWidth() * .5f, from.getCentreX()),
                           from.getCentreY());
            const auto fan = static_cast<float>(k) - static_cast<float>(count - 1) * .5f;
            FlyingCartridge::Flight flight;
            flight.from = from;
            flight.to = cavityOf(index).toFloat();
            flight.turn = fan;
            flight.launch = now + launchGap * k;
            flight.fade = !window.contains(flight.to);
            auto card = std::make_unique<FlyingCartridge>(art, static_cast<int>(type), flight,
                [this, safe = juce::Component::SafePointer<CartridgeSlot>(slot)]
                {
                    if (safe != nullptr)
                        safe->seat();
                    if (++landed < static_cast<int>(flights.size()))
                        return;
                    // The last card is down; the cards are let go once their frame has finished.
                    juce::MessageManager::callAsync([surface = juce::Component::SafePointer<CartridgeSurface>(this)]
                    {
                        if (surface == nullptr)
                            return;
                        surface->flights.clear();
                        surface->dealing = false;
                    });
                });
            addChildComponent(*card);
            flights.push_back(std::move(card));
        }
    }

    void insertAt(int type, int position)
    {
        const auto before = model.cartridges();
        if (model.insertCartridge(type, position))
        {
            // A cable left over from an earlier copy of this card (an older version kept them) must not plug itself in.
            if (const auto now = model.cartridges(); position < static_cast<int>(now.size()) && cables != nullptr
                && std::find(before.begin(), before.end(), now[static_cast<size_t>(position)]) == before.end())
                cables->unplug(now[static_cast<size_t>(position)]);
            animatePosition = position;
            refresh();
            if (position < static_cast<int>(slots.size()))
            {
                const auto x = slots[position]->getRight() + rackInset - viewport.getWidth();
                if (x > viewport.getViewPositionX())
                    viewport.setViewPosition(x, 0);
            }
        }
        else
        {
            notice.show("Rack is full", "Each effect fits " + juce::String(rack::cartridgeCopies) + " times, and the rack holds " + juce::String(cartridgeSlots) + " cards.");
        }
    }

    void drag(const juce::MouseEvent& event, int type, int source, bool release)
    {
        const auto pt = getLocalPoint(event.eventComponent, event.getPosition());
        const auto rackPoint = rack.getLocalPoint(this, pt);
        const auto count = static_cast<int>(slots.size());
        int destination = -1;
        if (source < 0 && added.isVisible() && added.getBounds().contains(pt))
            destination = count;
        else if (viewport.getBounds().contains(pt))
        {
            for (int i = 0; i < count; ++i)
            {
                if ((source >= 0 || slots[i]->instance == emptyCartridge)
                    && slots[i]->getBounds().withHeight(slotHeight).contains(rackPoint))
                    destination = i;
            }
        }

        target = release ? -1 : destination;
        for (int i = 0; i < count; ++i)
            slots[i]->highlight(i == target);
        added.repaint();
        dragging = !release;
        const auto mouse = event.getEventRelativeTo(this).position;
        if (!release)
        {
            if (!ghost.carrying())
            {
                const auto home = source >= 0 ? cavityOf(source)
                                              : CartridgeImages::fitCartridge(shelfCard(static_cast<size_t>(type)));
                ghost.pickUp(type, home.toFloat(), mouse);
            }
            // Only pull towards a slot the user can see. The slot the plus button would add often lies past the
            // right edge of the rack, and pulling towards it dragged the cartridge out of the window.
            auto snap = destination >= 0 ? predictedCavity(destination) : Area();
            if (!viewport.getBounds().contains(snap))
                snap = {};
            ghost.follow(mouse, snap.toFloat());
        }
        else if (destination >= 0)
        {
            juce::MessageManager::callAsync([safe = juce::Component::SafePointer<CartridgeSurface>(this),
                                             source, type, destination]
            {
                if (safe == nullptr)
                    return;
                if (source >= 0)
                {
                    safe->model.moveCartridge(source, destination);
                    safe->refresh();
                }
                else
                    safe->insertAt(type, destination);
                // Let the carried cartridge settle into the slot it now occupies.
                const auto placed = destination < static_cast<int>(safe->slots.size())
                                    && safe->slots[static_cast<size_t>(destination)]->instance >= 0;
                safe->ghost.drop(placed ? safe->cavityOf(destination).toFloat() : DragGhost::Box());
            });
        }
        else
            ghost.drop({});
    }

    // Where a seated cartridge sits in slot `index`, in this component's coordinates.
    Area cavityOf(int index) const
    {
        const auto slot = getLocalArea(&rack, slots[static_cast<size_t>(index)]->getBounds().withHeight(slotHeight));
        return slot.reduced(cavityInset, 0).withTrimmedTop(cavityTop).withTrimmedBottom(cavityBottom);
    }

    // Where the cartridge will sit after dropping it on `destination`, which may be the slot the plus button adds.
    Area predictedCavity(int destination) const
    {
        if (destination < static_cast<int>(slots.size()))
            return cavityOf(destination);
        const auto slot = getLocalArea(&rack, Area(rackInset + destination * slotPitch, 7, slotWidth, slotHeight));
        return slot.reduced(cavityInset, 0).withTrimmedTop(cavityTop).withTrimmedBottom(cavityBottom);
    }

    void refresh()
    {
        auto level = model.takeOutputPeaks();
        for (size_t channel = 0; channel < peaks.size(); ++channel)
            level[channel] = level[channel] < .002f && peaks[channel] < .003f
                ? 0 : std::max(level[channel], .78f * peaks[channel]);
        if (peaks != level)
        {
            peaks = level;
            repaint(0, headerHeight, getWidth(), flowHeight);
        }
        const auto now = juce::Time::getMillisecondCounterHiRes() * .001;
        if (std::max(level[0], level[1]) > .003f)
            lastSound = now;
        const auto activity = model.modulationActivity();
        master.setActivity(activity);
        if (modWindow.isOpen())
            modWindow.drawer.update(activity);
        const auto revision = model.rackRevision();
        if (std::exchange(displayedRevision, revision) != revision)
            cancelPendingExits();
        const auto current = model.cartridges();
        if (!dragging && order != current)
        {
            order = current;
            inspector.reset();
            // Remember where each cartridge stood, so the ones that stay can glide to their new places.
            std::vector<std::pair<int, int>> previous;
            for (const auto& slot : slots)
                if (slot->isVisible())
                    previous.emplace_back(slot->instance, slot->getX());
            slots.clear();
            for (const auto instance : order)
            {
                if (instance == noCartridge)
                    break;
                const auto index = static_cast<int>(slots.size());
                auto slot = std::make_unique<CartridgeSlot>(art, state, instance, index, index == animatePosition);
                slot->eject.onClick = [this, index, instance, safe = juce::Component::SafePointer<CartridgeSlot>(slot.get())]
                {
                    if (safe == nullptr || safe->isLeaving())
                        return;
                    // The slot plays its way out first, its sound fading with it; eject only if the rack hasn't changed
                    // meanwhile, and otherwise bring the sound back.
                    if (instance >= 0)
                    {
                        model.fadeOutCartridge(instance, true);
                        if (cables != nullptr)
                            cables->unplug(instance);
                    }
                    // Captures the model itself, not this surface: the completion may run from the slot's destructor.
                    // Cartridges are found by instance, since an earlier eject may have shifted their positions.
                    safe->remove([&rackModel = model, index, instance, revision = model.rackRevision()]
                    {
                        // A host restore can replace the rack before the UI has a chance to cancel this exit.
                        if (rackModel.rackRevision() != revision)
                            return;
                        const auto current = rackModel.cartridges();
                        auto position = static_cast<int>(std::find(current.begin(), current.end(), instance) - current.begin());
                        if (instance < 0)
                            position = current[static_cast<size_t>(index)] == instance ? index : cartridgeSlots;
                        if (position < cartridgeSlots)
                            rackModel.ejectCartridge(position);
                        else if (instance >= 0)
                            rackModel.fadeOutCartridge(instance, false);
                    });
                };
                if (instance >= 0)
                {
                    const auto type = instance % modules.size();
                    slot->insert.onDrag = [this, type, index](const auto& event)
                        { drag(event, static_cast<int>(type), index, false); };
                    slot->insert.onDrop = [this, type, index](const auto& event)
                        { drag(event, static_cast<int>(type), index, true); };
                    slot->insert.onClick = [this, instance] { inspectCartridge(instance); };
                    slot->drawer->details.onClick = [this, instance] { inspectCartridge(instance); };
                    if (slot->drawer->patchKey)
                        slot->drawer->patchKey->onClick = [this] { showPatchBay(); };
                    slot->drawer->randomise.onClick = [this, instance] { randomiseCartridge(instance); };
                    slot->drawer->power.onClick = [this, index] { model.toggleCartridge(index); };
                    slot->drawer->onScrub = [this](bool engaged, float speed) { model.scrubTape(engaged, speed); };
                    if (juce::String(modules[type].prefix) == "stretch")
                        slot->drawer->stretchSource = [this, instance] { return model.stretchPreview(instance); };
                        slot->drawer->setWhiplashSource([this, instance] { return model.whiplashPreview(instance); });
                    if (juce::String(modules[type].prefix) == "grain")
                        slot->drawer->setGrainSource([this, instance] { return model.grainPicture(instance); });
                    if (juce::String(modules[type].prefix) == "spectral")
                        slot->drawer->setSpectralSource([this, instance] { return model.spectralPicture(instance); });
                    if (juce::String(modules[type].prefix) == "compressor")
                        slot->drawer->setClutchSource([this, instance] { return model.clutchPicture(instance); });
                    if (juce::String(modules[type].prefix) == "riptide")
                        slot->drawer->setRiptideSource([this, instance] { return model.riptidePicture(instance); });
                    if (juce::String(modules[type].prefix) == "paradox")
                        slot->drawer->setParadoxSource([this, instance] { return model.paradoxPicture(instance); });
                    if (juce::String(modules[type].prefix) == "moodring")
                        slot->drawer->setMoodringSource([this, instance] { return model.moodringPicture(instance); });
                    if (juce::String(modules[type].prefix) == "timedebt")
                        slot->drawer->setTimeDebtSource([this, instance] { return model.timeDebtPicture(instance); });
                    if (juce::String(modules[type].prefix) == "ricochet")
                        slot->drawer->setRicochetSource([this, instance] { return model.ricochetPicture(instance); });
                    if (juce::String(modules[type].prefix) == "falsememory")
                        slot->drawer->setFalseMemorySource([this, instance] { return model.falseMemoryPicture(instance); });
                    if (juce::String(modules[type].prefix) == "molting")
                        slot->drawer->setMoltingSource([this, instance] { return model.moltingPicture(instance); });
                    if (juce::String(modules[type].prefix) == "feral")
                        slot->drawer->setFeralSource([this, instance] { return model.feralPicture(instance); });
                    if (juce::String(modules[type].prefix) == "alloy")
                        slot->drawer->setAlloySource([this, instance] { return model.alloyPicture(instance); });
                    if (juce::String(modules[type].prefix) == "cell")
                        slot->drawer->setCellSource([this, instance] { return model.cellPicture(instance); });
                    if (juce::String(modules[type].prefix) == "pigment")
                        slot->drawer->setPigmentSources([this, instance] { return model.pigmentPicture(instance); },
                                                        [this] { return model.pigmentDna(); },
                                                        [this](const PigmentDna& dropped) { model.setPigmentDna(dropped); });
                    if (juce::String(modules[type].prefix) == "convolution")
                        slot->drawer->setConvolutionSource([this, instance] { return model.convolutionPicture(instance); });
                    if (juce::String(modules[type].prefix) == "resonator")
                        slot->drawer->setResonatorSource([this, instance] { return model.resonatorPicture(instance); });
                    if (juce::String(modules[type].prefix) == "vocoder")
                        slot->drawer->setVocoderSource([this, instance] { return model.vocoderPicture(instance); });
                    if (juce::String(modules[type].prefix) == "pitch")
                        slot->drawer->setPitchSource([this, instance] { return model.pitchPicture(instance); });
                }
                // A cartridge landing in its dock knocks the rack: the cards beside it jump and ring out, the
                // nearest first and hardest.
                slot->onLanded = [this, index](float strength)
                {
                    for (int other = 0; other < static_cast<int>(slots.size()); ++other)
                    {
                        const auto distance = std::abs(other - index);
                        if (distance == 0)
                            continue;
                        slots[static_cast<size_t>(other)]->jolt(strength / (1.f + .9f * static_cast<float>(distance - 1)),
                                                                .025 * distance);
                    }
                };
                rack.addAndMakeVisible(*slot);
                slot->sendLookAndFeelChange();
                if (dealPending)
                {
                    if (instance >= 0)
                        slot->awaitCartridge();
                    else
                        slot->fallIn();
                }
                slots.push_back(std::move(slot));
            }
            added.setTitle(slots.empty() ? "Drag a cartridge here"
                                         : "Add an empty slot or drop a cartridge here");
            animatePosition = -1;
            layoutRack();
            // The slots' shadows reach past their bounds, so removing a slot alone would leave them behind on the
            // rack floor (switching to Initialize showed faint outlines of the previous cards).
            rack.repaint();
            edgeShade.repaint();
            // Slots that were already in the rack slide from where they stood; new ones play their own entrance.
            for (auto& slot : slots)
            {
                const auto match = std::find_if(previous.begin(), previous.end(),
                                                [&slot](const auto& entry) { return entry.first == slot->instance; });
                if (match == previous.end())
                    continue;
                slot->slideFrom(static_cast<float>(match->second - slot->getX()));
                previous.erase(match);
            }
        }
        // The tape runs while there is sound, at the speed the transport has it (stopped, scrubbed, rewound), and as
        // slowly as the most stretched Stretch in the chain.
        auto transport = now - lastSound < .6 ? model.tapeSpeed() : 0.f;
        for (const auto instance : order)
            if (instance >= 0 && juce::String(modules[static_cast<size_t>(instance) % modules.size()].prefix) == "stretch")
                if (const auto program = model.stretchPreview(instance); program.active && program.stretching)
                    transport *= 1.f / juce::jmax(1.f, program.current);
        for (auto& slot : slots)
        {
            slot->refresh();
            if (slot->drawer)
                slot->drawer->setTransport(transport);
        }
        if (inspector)
            inspector->refresh(model);
        std::vector<SignalChain::Entry> entries;
        for (const auto instance : order)
        {
            if (instance == noCartridge)
                break;
            const auto* power = instance >= 0 ? state.getRawParameterValue(effectPrefix(instance) + "active") : nullptr;
            entries.push_back({ instance, power != nullptr && power->load(std::memory_order_relaxed) >= .5f });
        }
        chain.update(std::move(entries));

        const auto id = model.presetIdentity();
        if (id == displayed && preset.getButtonText().isNotEmpty())
            return;
        displayed = id;
        selectedFile = juce::File{};
        juce::String name = "Custom";
        if (id.origin >= generatedOriginBase)
        {
            const auto generatedTag = id.origin - generatedOriginBase;
            if (id.variation >= 0)
                name = juce::String(generatedName(id.variation));
            else
                name = "Generated / " + juce::String(tagNames[static_cast<size_t>(generatedTag)]);
            tag = generatedTag;
        }
        else if (id.origin >= 0)
            name = presets()[static_cast<size_t>(id.origin)].name;
        preset.setButtonText(name);
    }

    // Opens the MOD drawer on a source's tab; asking for the tab already open, or for -1, closes it.
    void toggleDrawer(int source)
    {
        if (source < 0 || (modWindow.isOpen() && modWindow.drawer.page() == source))
        {
            modWindow.setOpen(false);
            master.setOpenSource(-1);
            return;
        }
        modWindow.open(source);
        master.setOpenSource(source);
    }

public:
    // Extra height the surface takes below the deck while the MOD drawer is out; the editor grows to show it.
    static constexpr int drawerSpace = ModDrawer::height + 6;
    std::function<void(int extra)> onExtraHeight;
    // The Scale menu asks the window to resize itself to a multiple of the design size.
    std::function<void(float scale)> onScale;

private:
    // Grows or shrinks the surface below the deck to `extra` pixels and asks the editor to follow.
    void setDrawerSpace(int extra)
    {
        const auto height = editorDesignHeight + juce::jlimit(0, drawerSpace, extra);
        if (getHeight() == height)
            return;
        setSize(editorDesignWidth, height);
        if (onExtraHeight)
            onExtraHeight(height - editorDesignHeight);
    }

    // The patch bay covers the rack, like the full controls, and closes the same way.
public:
    // Test hooks for the two pages the options menu opens: a test cannot reach them through an async popup
    // menu, and a page nothing can open in the suite is a page nothing checks.
    static constexpr int guideCommand = 0x4d534701, managerCommand = 0x4d534702;

    void handleCommandMessage(int command) override
    {
        if (command == guideCommand)
            showGuide();
        else if (command == managerCommand)
            showModulationManager();
    }

    void showModulationManager()
    {
        if (manager != nullptr)
        {
            manager.reset();
            resized();
            return;
        }
        const auto* targets = dynamic_cast<const juce::AudioParameterChoice*>(state.getParameter("lfo_1_target_1"));
        manager = std::make_unique<ModulationManager>(state, [targets](int target)
        {
            if (targets == nullptr || target <= 0 || target >= targets->choices.size())
                return juce::String("--");
            return targets->choices[target];
        });
        manager->onChange = [this]
        {
            if (cables != nullptr)
                cables->repaint();
        };
        manager->close.onClick = [safe = juce::Component::SafePointer<CartridgeSurface>(this)]
        {
            if (safe == nullptr)
                return;
            safe->manager.reset();
            safe->resized();
        };
        addAndMakeVisible(*manager);
        manager->sendLookAndFeelChange();
        resized();
    }

    void showGuide()
    {
        if (guide != nullptr)
        {
            guide.reset();
            resized();
            return;
        }
        guide = std::make_unique<GuidePage>(state);
        guide->close.onClick = [safe = juce::Component::SafePointer<CartridgeSurface>(this)]
        {
            if (safe == nullptr)
                return;
            safe->guide.reset();
            safe->resized();
        };
        addAndMakeVisible(*guide);
        guide->sendLookAndFeelChange();
        resized();
    }

    void showPatchBay()
    {
        if (patchBay != nullptr)
        {
            patchBay.reset();
            resized();
            return;
        }
        std::vector<int> seated;
        for (const auto& slot : slots)
            if (slot->instance >= 0)
                seated.push_back(slot->instance);
        patchBay = std::make_unique<PatchBay>(state, std::move(seated));
        patchBay->onChange = [this]
        {
            // A patch changed: the rack's cables and every dock bar's patch key have to catch up.
            if (cables != nullptr)
                cables->repaint();
            for (auto& slot : slots)
                slot->refresh();
        };
        patchBay->close.onClick = [safe = juce::Component::SafePointer<CartridgeSurface>(this)]
        {
            if (safe == nullptr)
                return;
            safe->patchBay.reset();
            safe->resized();
        };
        addAndMakeVisible(*patchBay);
        patchBay->sendLookAndFeelChange();
        resized();
    }

    void inspectCartridge(int instance)
    {
        const auto type = instance % modules.size();
        const auto prefix = effectPrefix(instance);
        // The panel grows out of the card it belongs to.
        Area origin;
        for (const auto& slot : slots)
            if (slot->instance == instance)
                origin = getLocalArea(&rack, slot->getBounds());
        inspect(modules[type].name, prefix, false, prefix.endsWith("delay_") ? instance : -1, origin,
                prefix.endsWith("stretch_") ? instance : -1, prefix.endsWith("pigment_") ? instance : -1,
                prefix.endsWith("whiplash_") ? instance : -1);
        inspectedInstance = instance;
    }

    // `origin` is where the panel unfolds from, in this component's coordinates; the shared panels come out
    // of the options button.
    void inspect(const juce::String& title, const juce::String& prefix, bool global, int delayInstance = -1,
                 Area origin = {}, int stretchInstance = -1, int pigmentInstance = -1, int whiplashInstance = -1)
    {
        inspectedInstance = -1;
        inspector = std::make_unique<CartridgeInspector>(processor, state, title, prefix, global, art,
                                                          delayInstance, stretchInstance, pigmentInstance);
        if (whiplashInstance >= 0)
            inspector->setWhiplashSource([this, whiplashInstance] { return model.whiplashPreview(whiplashInstance); });
        if (pigmentInstance >= 0)
            inspector->setPigmentSources([this, pigmentInstance] { return model.pigmentPicture(pigmentInstance); },
                                         [this] { return model.pigmentDna(); },
                                         [this](const PigmentDna& dropped) { model.setPigmentDna(dropped); });
        inspector->refresh(model);
        inspector->close.onClick = [this]
        {
            if (inspector == nullptr)
                return;
            inspector->dismiss([safe = juce::Component::SafePointer<CartridgeSurface>(this)]
            {
                if (safe != nullptr)
                    safe->inspector.reset();
            });
        };
        // The window opens over the cables; they come over it only while one is carried.
        addAndMakeVisible(*inspector);
        inspector->sendLookAndFeelChange();
        resized();
        const auto from = origin.isEmpty() ? options.getBounds() : origin;
        inspector->open(from - inspector->getPosition());
    }

    static juce::File libraryDirectory() { return presetLibraryDirectory(); }

    static juce::PopupMenu libraryMenu(const juce::File& directory, juce::Array<juce::File>& files)
    {
        juce::PopupMenu menu;
        if (!directory.isDirectory() || directory.isSymbolicLink())
            return menu;
        auto entries = directory.findChildFiles(juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles, false, "*");
        entries.sort();
        for (const auto& entry : entries)
        {
            if (entry.isDirectory())
            {
                auto nested = libraryMenu(entry, files);
                if (nested.getNumItems() > 0)
                    menu.addSubMenu(entry.getFileName(), nested);
            }
            else if (entry.hasFileExtension("vstpreset"))
            {
                menu.addItem(1000 + files.size(), entry.getFileNameWithoutExtension());
                files.add(entry);
            }
        }
        return menu;
    }

    // The library's categories form the top level of the preset menu. A library kept inside a single wrapper
    // folder (as an import leaves it) is opened up so its categories still sit at the top.
    static juce::File libraryRoot()
    {
        auto root = libraryDirectory();
        const auto entries = root.findChildFiles(juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles,
                                                 false, "*");
        const auto folders = std::count_if(entries.begin(), entries.end(), [](const auto& f) { return f.isDirectory(); });
        const auto presetsHere = std::count_if(entries.begin(), entries.end(),
                                               [](const auto& f) { return f.hasFileExtension("vstpreset"); });
        if (folders == 1 && presetsHere == 0)
            for (const auto& entry : entries)
                if (entry.isDirectory())
                    return entry;
        return root;
    }

    void showPresets()
    {
        juce::PopupMenu menu, factory;
        const auto tick = [this](size_t i) { return displayed.origin == static_cast<int>(i); };
        menu.addItem(1, presets()[0].name, true, tick(0));
        menu.addSeparator();
        juce::Array<juce::File> files;
        auto library = libraryMenu(libraryRoot(), files);
        for (juce::PopupMenu::MenuItemIterator item(library); item.next();)
            menu.addItem(item.getItem());
        auto factoryChosen = false;
        for (size_t i = 1; i < presets().size(); ++i)
        {
            factory.addItem(static_cast<int>(i) + 1, presets()[i].name, true, tick(i));
            factoryChosen = factoryChosen || tick(i);
        }
        menu.addSubMenu("4. FLIPMATIK", factory, true, nullptr, factoryChosen);
        menu.addSeparator();
        menu.addItem(998, "Save preset...");
        menu.addItem(999, "Import VST3 preset...");
        menu.setLookAndFeel(&look);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(preset),
            [safe = juce::Component::SafePointer<CartridgeSurface>(this), files = std::move(files)](int id)
            {
                if (safe == nullptr || id == 0)
                    return;
                if (id == 998)
                    safe->savePreset();
                else if (id == 999)
                    safe->importPreset();
                else if (id >= 1000)
                    safe->loadFile(files[id - 1000]);
                else
                    safe->loadFactory(id - 1);
            });
    }

    void showOptions()
    {
        juce::PopupMenu menu, tags;
        menu.addItem(1, "Global controls");
        menu.addItem(6, "Patch bay");
        // All nine modulators under one item, which opens on hover. Three of them -- LFO 1, LFO 2 and MACRO --
        // used to sit in this menu as items of their own while the drawer had pages for the other six that
        // nothing in the menu could reach; the tick follows whichever page is open.
        {
            juce::PopupMenu mods;
            const auto openPage = modWindow.isOpen() ? modWindow.drawer.page() : -1;
            for (int page = 0; page < ModDrawer::pages; ++page)
                mods.addItem(400 + page, ModDrawer::names[static_cast<size_t>(page)], true, page == openPage);
            menu.addSubMenu("Mods", mods, true, nullptr, openPage >= 0);
        }
        menu.addItem(7, "Modulation manager", true, manager != nullptr);
        menu.addItem(8, "Effects guide", true, guide != nullptr);
        for (size_t i = 0; i < tagNames.size(); ++i)
            tags.addItem(100 + static_cast<int>(i), tagNames[i], true, tag == static_cast<int>(i));
        menu.addSeparator();
        menu.addSectionHeader("Generate options");
        menu.addSubMenu("Generate style", tags);
        juce::PopupMenu strengths;
        static constexpr std::array strengthNames { "Subtle", "Normal", "Wild" };
        for (int i = 0; i < 3; ++i)
            strengths.addItem(200 + i, strengthNames[static_cast<size_t>(i)], true, strength == i);
        menu.addSubMenu("Randomness", strengths);
        const auto hasHistory = !history.empty();
        menu.addItem(10, "Previous rack", hasHistory && cursor > 0 && !dealing);
        menu.addItem(11, "Next rack", hasHistory && cursor + 1 < static_cast<int>(history.size()) && !dealing);
        menu.addSeparator();
        juce::PopupMenu scales;
        const auto currentPercent = juce::roundToInt(model.editorScale() * 100.f);
        for (int i = 0; i < 8; ++i)
        {
            const auto percent = 25 * (i + 1);
            scales.addItem(300 + percent, juce::String(percent) + "%", true, percent == currentPercent);
        }
        menu.addSubMenu("Scale", scales);
        menu.addSeparator();
        menu.addItem(5, "Clear rack", !slots.empty());
        menu.setLookAndFeel(&look);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(options),
            [safe = juce::Component::SafePointer<CartridgeSurface>(this)](int id)
            {
                if (safe == nullptr || id == 0)
                    return;
                switch (id)
                {
                    case 1: safe->inspect("Global controls", {}, true); break;
                    case 6: safe->showPatchBay(); break;
                    case 7: safe->showModulationManager(); break;
                    case 8: safe->showGuide(); break;
                    case 5: safe->model.clearCartridges(); safe->refresh(); break;
                    case 10: safe->stepHistory(-1); break;
                    case 11: safe->stepHistory(1); break;
                    default:
                        if (id >= 400 && id < 400 + ModDrawer::pages)
                            safe->toggleDrawer(id - 400);
                        else if (id >= 200 && id < 300)
                            safe->strength = id - 200;
                        else if (id >= 300 && id < 400)
                        {
                            if (safe->onScale)
                                safe->onScale(static_cast<float>(id - 300) / 100.f);
                        }
                        else
                            safe->tag = id - 100;
                        break;
                }
            });
    }

    // Asks for a name and writes the rack as a preset; new presets go to a User folder of the library.
    void savePreset()
    {
        const auto folder = selectedFile.existsAsFile() ? selectedFile.getParentDirectory()
                                                        : libraryDirectory().getChildFile("User");
        folder.createDirectory();
        const auto name = selectedFile.existsAsFile() ? selectedFile.getFileNameWithoutExtension() : juce::String("My Rack");
        chooser = std::make_unique<juce::FileChooser>("Save a FLIPMATIK preset", folder.getChildFile(name + ".vstpreset"),
                                                      "*.vstpreset");
        chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                 | juce::FileBrowserComponent::warnAboutOverwriting,
            [safe = juce::Component::SafePointer<CartridgeSurface>(this)](const juce::FileChooser& dialog)
            {
                auto file = dialog.getResult();
                if (safe == nullptr || file == juce::File{})
                    return;
                file = file.withFileExtension("vstpreset");
                if (safe->model.savePresetFile(file))
                {
                    safe->selectedFile = file;
                    safe->preset.setButtonText(file.getFileNameWithoutExtension());
                    safe->notice.show("Preset saved", file.getFileNameWithoutExtension());
                }
                else
                    safe->notice.show("Save failed", "Could not write this preset.");
            });
    }

    // The dice key on a card: its knobs get a new setting, the way a randomly chosen preset sets the effect up. The
    // power switch stays as it was.
    void randomiseCartridge(int instance)
    {
        finishTweens();
        const auto name = juce::String(modules[static_cast<size_t>(instance) % modules.size()].prefix);
        const auto prefix = effectPrefix(instance);
        // With a window on screen the knobs turn to their new places one after another; without one they jump.
        const auto animate = getPeer() != nullptr;
        double delay = 0;
        for (const auto& entry : randomCartridgeValues(name.toStdString(),
                                                        static_cast<uint32_t>(juce::Random::getSystemRandom().nextInt())))
            if (auto* parameter = state.getParameter(prefix + juce::String(entry.id).fromFirstOccurrenceOf(name + "_", false, false)))
            {
                const auto to = parameter->convertTo0to1(entry.value);
                parameter->beginChangeGesture();
                if (!animate)
                {
                    parameter->setValueNotifyingHost(to);
                    parameter->endChangeGesture();
                    continue;
                }
                tweens.push_back({ parameter, parameter->getValue(), to, delay, parameter->isDiscrete() });
                delay += 30;
            }
        tweenInstance = instance;
        tweenStart = juce::Time::getMillisecondCounterHiRes();
        refreshInstance(instance);
    }

    void refreshInstance(int instance)
    {
        for (auto& slot : slots)
            if (slot->instance == instance)
                slot->refresh();
    }

    // Brings every knob still turning to its final place and lets go of it.
    void finishTweens()
    {
        for (auto& tween : tweens)
        {
            tween.parameter->setValueNotifyingHost(tween.to);
            tween.parameter->endChangeGesture();
        }
        tweens.clear();
    }

    void tickTweens()
    {
        if (tweens.empty())
            return;
        const auto elapsed = juce::Time::getMillisecondCounterHiRes() - tweenStart;
        auto running = false;
        for (auto& tween : tweens)
        {
            const auto u = juce::jlimit(0.f, 1.f, static_cast<float>((elapsed - tween.delay) / tweenTime));
            running = running || u < 1.f;
            // Smooth start and stop; a selector or switch changes at the halfway point instead of flicking past values.
            const auto value = tween.discrete ? (u >= .5f ? tween.to : tween.from)
                                              : tween.from + (tween.to - tween.from) * (u * u * (3.f - 2.f * u));
            if (value != tween.parameter->getValue())
                tween.parameter->setValueNotifyingHost(value);
        }
        refreshInstance(tweenInstance);
        if (!running)
            finishTweens();
    }

    // Generate remembers the racks it made (and the one it replaced), so the options menu can step back and forward.
    void rememberRack(bool afterGenerate)
    {
        juce::MemoryBlock now;
        processor.getStateInformation(now);
        if (!afterGenerate)
        {
            // Edits made since the last step are kept in the rack being left.
            if (history.empty())
            {
                history.push_back(std::move(now));
                cursor = 0;
            }
            else
                history[static_cast<size_t>(cursor)] = std::move(now);
            history.resize(static_cast<size_t>(cursor) + 1);
            return;
        }
        history.push_back(std::move(now));
        if (history.size() > 50)
            history.erase(history.begin());
        cursor = static_cast<int>(history.size()) - 1;
    }

    void stepHistory(int direction)
    {
        const auto target = cursor + direction;
        if (dealing || target < 0 || target >= static_cast<int>(history.size()))
            return;
        finishTweens();
        processor.getStateInformation(history[static_cast<size_t>(cursor)]);
        cursor = target;
        const auto& snapshot = history[static_cast<size_t>(cursor)];
        const auto scale = model.editorScale();
        inspector.reset();
        processor.setStateInformation(snapshot.getData(), static_cast<int>(snapshot.getSize()));
        model.setEditorScale(scale);
        selectedFile = juce::File{};
        preset.setButtonText({});
        refresh();
    }

    void importPreset()
    {
        auto directory = selectedFile.existsAsFile() ? selectedFile.getParentDirectory() : libraryDirectory();
        chooser = std::make_unique<juce::FileChooser>("Import a FLIPMATIK preset", directory, "*.vstpreset");
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe = juce::Component::SafePointer<CartridgeSurface>(this)](const juce::FileChooser& dialog)
            {
                if (safe != nullptr && dialog.getResult().existsAsFile())
                    safe->loadFile(dialog.getResult());
            });
    }

    // A preset replaces the whole rack, so exits still playing out in the old one must not run against it afterwards.
    // The fade they started on the effects is undone, as a preset that keeps an effect must not find it silenced.
    void cancelPendingExits()
    {
        for (const auto& slot : slots)
        {
            if (!slot->isLeaving())
                continue;
            slot->abandonExit();
            if (slot->instance >= 0)
                model.fadeOutCartridge(slot->instance, false);
            // The half-gone slot would stay hidden if the new rack kept its cartridge, so force a rebuild.
            order.fill(noCartridge);
        }
    }

    void loadFile(const juce::File& file)
    {
        if (dealing)
            return;
        if (model.loadPresetFile(file))
        {
            inspector.reset();
            refresh();
            selectedFile = file;
            preset.setButtonText(file.getFileNameWithoutExtension());
        }
        else
            notice.show("Import failed", "Could not load this FLIPMATIK preset.");
    }

    void loadFactory(int index)
    {
        if (dealing)
            return;
        selectedFile = juce::File{};
        preset.setButtonText({});
        inspector.reset();
        model.loadPreset(index);
        refresh();
    }

    void stepPreset(int direction)
    {
        if (selectedFile.existsAsFile())
        {
            auto files = selectedFile.getParentDirectory().findChildFiles(juce::File::findFiles, false, "*.vstpreset");
            files.sort();
            if (!files.isEmpty())
            {
                loadFile(files[(files.indexOf(selectedFile) + direction + files.size()) % files.size()]);
                return;
            }
        }
        const auto count = static_cast<int>(presets().size());
        const int index = displayed.origin >= 0 && displayed.origin < count ? displayed.origin
                                                                           : (direction > 0 ? count - 1 : 0);
        loadFactory((index + direction + count) % count);
    }

    juce::AudioProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    EditorModel& model;
    CartridgeImages art;
    CartridgeLook look;
    juce::TooltipWindow tooltips { this, 3000 };
    juce::TextButton previous { juce::String::charToString(0x2039) };
    juce::TextButton next { juce::String::charToString(0x203a) };
    juce::TextButton preset, generate { "Generate" }, options { juce::String::fromUTF8("•••") };
    TransportKey stopKey;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> stopAttachment;
    BypassKey bypassKey;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassAttachment;
    HeaderBadge badge;
    MakerLink maker;
    RackTray rack;
    juce::Viewport viewport;
    RackEdgeShade edgeShade { viewport };
    ShelfStrip shelfStrip;
    juce::Viewport shelfView;
    std::array<ArtworkButton, editorModuleCount> shelf;
    juce::TextButton shelfSearchKey;
    juce::TextEditor shelfSearch;
    std::vector<std::unique_ptr<juce::TextButton>> shelfTags;
    ArtworkButton added;
    DragGhost ghost { art };
    std::vector<std::unique_ptr<FlyingCartridge>> flights;
    int landed = 0;
    bool dealing = false, dealPending = false;
    NoticePlate notice;
    int laidOutSlots = -1, laidOutWidth = -1;
    bool addMoving = false;
    juce::Rectangle<float> addFrom, addTo;
    double addStarted = 0;
    juce::VBlankAttachment addFrames { this, [this] { tickAdd(); } };
    // The knobs a card's dice is turning: where each starts and ends, as 0 to 1 parameter values.
    struct Tween
    {
        juce::RangedAudioParameter* parameter;
        float from, to;
        double delay;
        bool discrete;
    };
    static constexpr double tweenTime = 600;
    std::vector<Tween> tweens;
    double tweenStart = 0;
    int tweenInstance = -1;
    juce::VBlankAttachment tweenFrames { this, [this] { tickTweens(); } };
    SignalChain chain;
    PaintCache background;
    bool scrolling = false;
    int scrollFrom = 0, scrollTo = 0;
    double scrollStart = 0;
    juce::VBlankAttachment scrollFrames { this, [this] { tickScroll(); } };
    std::vector<std::unique_ptr<CartridgeSlot>> slots;
    std::unique_ptr<CartridgeInspector> inspector;
    std::unique_ptr<PatchBay> patchBay;
    std::unique_ptr<ModulationManager> manager;
    std::unique_ptr<GuidePage> guide;
    int inspectedInstance = -1; // The card whose controls are open, or -1 for the shared panels.
    CartridgeOrder order;
    std::array<float, 2> peaks {};
    double lastSound = -10;
    Area tray, presetHousing, masterHousing;
    // The search row's furniture, empty while the row is shut: the rail it is mounted on and the field's window.
    Area shelfRail, shelfWell;
    MasterStrip master { state };
    ModDrawerWindow modWindow { state };
    LoginOverlay login;
    std::unique_ptr<PatchCables> cables;
    PresetIdentity displayed;
    uint64_t displayedRevision = 0;
    juce::File selectedFile;
    std::unique_ptr<juce::FileChooser> chooser;
    int target = -1, tag = 0, strength = 1, animatePosition = -1;
    bool dragging = false;
    std::vector<juce::MemoryBlock> history;
    int cursor = -1;
};

class CartridgeEditor final : public juce::AudioProcessorEditor
{
public:
    CartridgeEditor(juce::AudioProcessor& processor, juce::AudioProcessorValueTreeState& parameters, EditorModel& model)
        : juce::AudioProcessorEditor(processor), surface(processor, parameters, model), sizeModel(model)
    {
        setOpaque(true);
        addAndMakeVisible(surface);
        setResizable(true, true);
        // The window grows downwards while the MOD drawer is out, keeping the plugin's scale.
        surface.onExtraHeight = [this](int extra) { useDesignHeight(editorDesignHeight + extra); };
        surface.onScale = [this](float scale)
        {
            setSize(juce::roundToInt(editorDesignWidth * scale), juce::roundToInt(static_cast<float>(designHeight) * scale));
        };
        useDesignHeight(editorDesignHeight);
        // Reopen at the size the user left it at.
        const auto scale = juce::jlimit(.25f, 2.f, sizeModel.editorScale());
        setSize(juce::roundToInt(editorDesignWidth * scale), juce::roundToInt(editorDesignHeight * scale));
        constructed = true;
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(charcoal);
    }

    void resized() override
    {
        if (getWidth() == 0 || getHeight() == 0)
            return;

        if (constructed)
            sizeModel.setEditorScale(static_cast<float>(getWidth()) / editorDesignWidth);
        const auto scale = juce::jmin(static_cast<float>(getWidth()) / editorDesignWidth,
                                     static_cast<float>(getHeight()) / static_cast<float>(designHeight));
        const auto x = (static_cast<float>(getWidth()) - editorDesignWidth * scale) * .5f;
        const auto y = (static_cast<float>(getHeight()) - static_cast<float>(designHeight) * scale) * .5f;
        // JUCE applies the host DPI scale to the outer AudioProcessorEditor.
        surface.setTransform(juce::AffineTransform::scale(scale).translated(x, y));
    }

private:
    CartridgeSurface surface;
    EditorModel& sizeModel;
    bool constructed = false;
    int designHeight = editorDesignHeight;

    void useDesignHeight(int height)
    {
        const auto scale = getWidth() > 0 ? static_cast<float>(getWidth()) / editorDesignWidth : 1.f;
        designHeight = height;
        // Free the proportions while the height changes, so the width stays where it is.
        getConstrainer()->setFixedAspectRatio(0.0);
        setResizeLimits(editorDesignWidth / 4, height / 4, editorDesignWidth * 2, height * 2);
        if (getWidth() > 0)
            setSize(getWidth(), juce::roundToInt(static_cast<float>(height) * scale));
        getConstrainer()->setFixedAspectRatio(static_cast<double>(editorDesignWidth) / height);
    }

    void parentHierarchyChanged() override
    {
        if (getAudioProcessor()->wrapperType == juce::AudioProcessor::wrapperType_Standalone)
            if (auto* window = findParentComponentOfClass<juce::DocumentWindow>())
                window->setName("FLIPMATIK");
    }
};
}

juce::AudioProcessorEditor* makeCartridgeEditor(juce::AudioProcessor& processor,
                                                juce::AudioProcessorValueTreeState& state, EditorModel& model)
{
    return new CartridgeEditor(processor, state, model);
}
}
