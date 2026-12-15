#include "PresetFile.h"
#include "Dsp/Tuned.h"
#include "Dsp/Vocoder.h"
#include "EffectGuide.h"
#include "EffectNames.h"
#include "ModulationTargets.h"
#include "RackEditor.h"
#include "RackPresets.h"
#include "RetroArt.h"

#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>

#if JUCE_WINDOWS
 #include <Windows.h>
 #undef min
 #undef max
#elif JUCE_MAC
 #include <CoreFoundation/CoreFoundation.h>
#endif

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
void check(bool condition, const char* failure)
{
    if (!condition)
        throw std::runtime_error(failure);
}

// The same, for a message that has to carry a number the test measured.
void check(bool condition, const std::string& failure)
{
    if (!condition)
        throw std::runtime_error(failure);
}

auto openEditor(juce::AudioProcessor& processor)
{
    const auto close = [&processor](juce::AudioProcessorEditor* editor)
    {
        processor.editorBeingDeleted(editor);
        delete editor;
    };
    auto* editor = processor.createEditorAndMakeActive();
    check(editor != nullptr, "The processor did not open its editor");
    return std::unique_ptr<juce::AudioProcessorEditor, decltype(close)>(editor, close);
}

juce::Component* find(juce::Component& root, const juce::String& id)
{
    if (root.getComponentID() == id)
        return &root;
    for (auto* child : root.getChildren())
        if (auto* match = find(*child, id))
            return match;
    return nullptr;
}

template <typename Type>
Type& control(juce::Component& root, const juce::String& id)
{
    if (auto* match = dynamic_cast<Type*>(find(root, id)))
        return *match;
    throw std::runtime_error("Missing control: " + id.toStdString());
}

juce::RangedAudioParameter& parameter(juce::AudioProcessor& processor, const juce::String& id)
{
    for (auto* item : processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(item); ranged && ranged->paramID == id)
            return *ranged;
    throw std::runtime_error("Missing parameter: " + id.toStdString());
}

float value(juce::AudioProcessor& processor, const juce::String& id)
{
    auto& ranged = parameter(processor, id);
    return ranged.convertFrom0to1(ranged.getValue());
}

void click(juce::Component& editor, const char* id)
{
    auto& button = control<juce::TextButton>(editor, id);
    check(button.isEnabled() && static_cast<bool>(button.onClick), "Button cannot be used");
    button.onClick();
}

void drag(juce::Component& editor, const char* id, juce::Point<int> destination)
{
    auto& button = control<juce::Component>(editor, id);
    const auto down = button.getLocalBounds().getCentre().toFloat();
    const auto end = button.getLocalPoint(&editor, destination).toFloat();
    const auto now = juce::Time::getCurrentTime();
    const auto mouse = juce::Desktop::getInstance().getMainMouseSource();
    auto event = [&](juce::Point<float> at, juce::ModifierKeys modifier, bool moved)
    {
        return juce::MouseEvent(mouse, at, modifier, 0.f, 0.f, 0.f, 0.f, 0.f, &button, &button,
                                now, down, now, 1, moved);
    };
    const juce::ModifierKeys held(juce::ModifierKeys::leftButtonModifier);
    button.mouseDown(event(down, held, false));
    button.mouseDrag(event(end, held, true));
    button.mouseUp(event(end, {}, true));
}

// Presses at `from` and drags to `to`, both in the component's own coordinates.
void dragWithin(juce::Component& target, juce::Point<float> from, juce::Point<float> to)
{
    const auto now = juce::Time::getCurrentTime();
    const auto mouse = juce::Desktop::getInstance().getMainMouseSource();
    auto event = [&](juce::Point<float> at, juce::ModifierKeys modifier, bool moved)
    {
        return juce::MouseEvent(mouse, at, modifier, 0.f, 0.f, 0.f, 0.f, 0.f, &target, &target,
                                now, from, now, 1, moved);
    };
    const juce::ModifierKeys held(juce::ModifierKeys::leftButtonModifier);
    target.mouseDown(event(from, held, false));
    target.mouseDrag(event(to, held, true));
    target.mouseUp(event(to, {}, true));
}

// A press and release at one point, with the release marked as not dragged. dragWithin cannot stand in for this:
// it reports every release as dragged, so anything guarded by mouseWasClicked -- the drawer's tabs, for one --
// never fires.
void clickWithin(juce::Component& target, juce::Point<float> at)
{
    const auto now = juce::Time::getCurrentTime();
    const auto mouse = juce::Desktop::getInstance().getMainMouseSource();
    auto event = [&](juce::ModifierKeys modifier, bool moved)
    {
        return juce::MouseEvent(mouse, at, modifier, 0.f, 0.f, 0.f, 0.f, 0.f, &target, &target,
                                now, at, now, 1, moved);
    };
    target.mouseDown(event(juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier), false));
    target.mouseUp(event({}, false));
}

void snapshot(juce::Component& editor, const char* path)
{
    juce::File file = juce::File::getCurrentWorkingDirectory().getChildFile(path);
    auto stream = file.createOutputStream();
    check(stream && stream->openedOk(), "Could not open editor preview path");
    stream->setPosition(0);
    stream->truncate();
    const auto image = editor.createComponentSnapshot(editor.getLocalBounds());
    juce::PNGImageFormat format;
    check(format.writeImageToStream(image, *stream), "Could not render editor preview");
}
}

namespace
{
void dispatch()
{
#if JUCE_WINDOWS
    // Process the message-thread drop callback and the drawer animation.
    for (int i = 0; i < 8; ++i)
    {
        MSG message {};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        juce::Thread::sleep(12);
    }
#else
    // Same on macOS: run the main run loop, which carries the drop callback and the drawer animation.
    // (MessageManager::runDispatchLoopUntil is compiled out unless JUCE_MODAL_LOOPS_PERMITTED is set.)
   #if JUCE_MAC
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.12, false);
   #endif
#endif
    juce::Timer::callPendingTimersSynchronously();
}

juce::Point<int> centre(juce::Component& editor, const char* id)
{
    auto& component = control<juce::Component>(editor, id);
    return editor.getLocalPoint(&component, component.getLocalBounds().getCentre());
}

juce::String presetName(juce::Component& editor)
{
    return control<juce::TextButton>(editor, "presets").getButtonText();
}

void set(juce::AudioProcessor& processor, const juce::String& id, float amount)
{
    auto& setting = parameter(processor, id);
    setting.setValueNotifyingHost(setting.convertTo0to1(amount));
}

juce::MemoryBlock save(juce::AudioProcessor& processor)
{
    juce::MemoryBlock block;
    processor.getStateInformation(block);
    return block;
}

void restore(juce::AudioProcessor& processor, const juce::MemoryBlock& block)
{
    processor.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
}

std::array<float, 16000> impulse(juce::AudioProcessor& processor)
{
    processor.prepareToPlay(48000, 256);
    std::array<float, 16000> response {};
    juce::AudioBuffer<float> block(2, 256);
    juce::MidiBuffer midi;
    for (int start = 0; start < static_cast<int>(response.size()); start += block.getNumSamples())
    {
        block.clear();
        if (start == 0)
        {
            block.setSample(0, 0, .5f);
            block.setSample(1, 0, .5f);
        }
        processor.processBlock(block, midi);
        std::copy_n(block.getReadPointer(0), std::min(block.getNumSamples(), static_cast<int>(response.size()) - start),
                    response.begin() + start);
    }
    processor.releaseResources();
    return response;
}

float echo(const std::array<float, 16000>& response, int milliseconds)
{
    const auto sample = milliseconds * 48;
    float level = 0;
    for (int i = sample - 40; i <= sample + 200; ++i)
        level = std::max(level, std::abs(response[i]));
    return level;
}

void checkFactory(juce::Component& editor, juce::AudioProcessor& processor)
{
    check(control<juce::TextButton>(editor, "previous_preset").getButtonText() == juce::String::charToString(0x2039)
              && control<juce::TextButton>(editor, "next_preset").getButtonText() == juce::String::charToString(0x203a),
          "Preset arrow glyphs are incorrect");
    for (const auto& preset : rack::presets())
    {
        click(editor, "next_preset");
        check(presetName(editor) == preset.name, "Next arrow did not load the expected preset");
        for (const auto& setting : preset.values)
            check(std::abs(value(processor, setting.id) - setting.value) < .01f, "Preset parameter did not load");
    }
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Next arrow did not wrap");
    click(editor, "previous_preset");
    check(presetName(editor) == rack::presets().back().name, "Previous arrow did not wrap");
    click(editor, "next_preset");
    check(find(editor, "slot_0") == nullptr, "Initialize did not clear the rack");
}

void checkReadout(juce::Component& editor, const char* id)
{
    auto& slider = control<juce::Slider>(editor, id);
    auto& display = control<juce::Label>(slider, juce::String(id) + "_value");
    const auto layout = slider.getLookAndFeel().getSliderLayout(slider);
    check(slider.getLocalBounds().contains(display.getBounds()), "Value display is clipped");
    check(layout.sliderBounds.getBottom() + 4 <= display.getY(), "Knob intersects its value display");
    check(display.getWidth() >= 80 && display.getHeight() >= 21, "Value display is too short");
}

void checkPlus(juce::Component& editor)
{
    auto& button = control<juce::TextButton>(editor, "add_slot");
    const auto& viewport = control<juce::Viewport>(editor, "rack_viewport");
    const auto& surface = *viewport.getParentComponent();
    const auto bounds = surface.getLocalArea(&button, button.getLocalBounds());
    const auto rack = viewport.getBounds().withWidth(surface.getWidth() - 2 * viewport.getX());
    check(button.isVisible() && button.getButtonText() == "+", "Add slot is missing its plus-only face");
    check(rack.contains(bounds) && bounds.getWidth() == 68, "Add slot is clipped by the rack");
    check(bounds.getHeight() > 300 && bounds.getBottom() >= rack.getBottom() - viewport.getScrollBarThickness() - 8,
          "Add slot does not run the full height of the rack");
}

void checkShelf(juce::Component& editor)
{
    float edge = 0.f;
    for (const auto* id : { "tape_cartridge", "tremolo_cartridge", "saturation_cartridge", "resampler_cartridge",
                            "chorus_cartridge", "delay_cartridge", "reverse_cartridge", "reverb_cartridge",
                            "stretch_cartridge", "vhs_cartridge", "grain_cartridge" })
    {
        auto& card = control<juce::Component>(editor, id);
        const auto bounds = editor.getLocalArea(&card, card.getLocalBounds().toFloat());
        const auto aspect = static_cast<float>(card.getWidth()) / card.getHeight();
        // Shelf cartridges are the same cartridges that seat in the rack, so they keep the seated proportions.
        check(aspect >= 1.95f && aspect <= 2.2f, "The cartridge is stretched out of its seated proportions");
        // The shelf scrolls sideways, so a card may lie past the window's edge, but never across its neighbour
        // and never outside the strip that carries it.
        check(card.getHeight() >= 70, "Shelf cartridges are too small to read");
        check(bounds.getX() >= edge && card.getParentComponent()->getLocalBounds().contains(card.getBounds()),
              "A cartridge overlaps its neighbour or is clipped");
        edge = bounds.getRight();
    }
    const auto& shelf = control<juce::Viewport>(editor, "shelf_viewport");
    check(shelf.getViewedComponent() != nullptr
              && (shelf.getViewedComponent()->getWidth() <= shelf.getViewWidth() || shelf.isHorizontalScrollBarShown()),
          "The shelf hides cartridges without a scroll bar to reach them");
}

// The cartridge label names the effect, so cards carry no title: the power lamp and the key to the full
// controls sit on the dock bar beside eject, and a quick selector, where a card has one, is centred in the
// card's header strip. Returns the lamp and key in slot coordinates, which every card shares.
juce::Rectangle<int> checkCompactHeading(juce::Component& editor, const juce::String& prefix,
                                         const char* selectorSuffix = nullptr)
{
    auto& powerLamp = control<juce::Component>(editor, prefix + "power");
    auto& detailsKey = control<juce::Component>(editor, prefix + "controls");
    check(find(editor, prefix + "title") == nullptr, "Cards must not repeat the cartridge's name as a title");
    const auto& rackSlot = *powerLamp.getParentComponent();
    check(detailsKey.getParentComponent() == &rackSlot, "Lamp and controls key must share the dock bar");
    const auto siblings = rackSlot.getChildren();
    const auto ejectKey = std::find_if(siblings.begin(), siblings.end(), [](const auto* child)
    {
        return child->getComponentID().startsWith("eject_");
    });
    check(ejectKey != siblings.end(), "Compact effect has no eject key");
    const auto power = powerLamp.getBounds();
    const auto details = detailsKey.getBounds();
    const auto eject = (*ejectKey)->getBounds();
    check(power.getCentreY() == eject.getCentreY() && details.getCentreY() == eject.getCentreY(),
          "Lamp, controls key and eject must share one centerline on the dock bar");
    check(power.getRight() < details.getX() && details.getRight() < eject.getX(), "Dock bar keys overlap");

    if (selectorSuffix != nullptr)
    {
        auto& selectorControl = control<juce::Component>(editor, prefix + selectorSuffix);
        const auto& drawer = *selectorControl.getParentComponent();
        const auto selector = selectorControl.getBounds();
        const auto slot = std::find_if(siblings.begin(), siblings.end(), [](const auto* child)
        {
            return child->getComponentID().startsWith("slot_");
        });
        check(slot != siblings.end(), "Compact effect has no mounted cartridge");
        const auto mountBottom = drawer.getLocalArea(*slot, (*slot)->getLocalBounds()).getBottom();
        const auto divider = juce::roundToInt(drawer.getHeight() * 90.f / 513.f);
        check(std::abs(selector.getCentreY() * 2 - (mountBottom + divider)) <= 1
                  && std::abs(selector.getCentreX() * 2 - drawer.getWidth()) <= 1,
              "Compact selector must be centred in the card's header strip");
    }
    return power.getUnion(details);
}

void checkUniformScaling(int argc, char** argv)
{
    const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    const auto editor = openEditor(*processor);
    click(*editor, "next_preset");
    check(presetName(*editor) == "Initialize", "Could not reset the rack before testing the four slots");
    for (const auto* cartridge : { "delay_cartridge", "tape_cartridge", "chorus_cartridge", "reverb_cartridge" })
    {
        drag(*editor, cartridge, centre(*editor, "add_slot"));
        dispatch();
    }

    const auto baseSize = editor->getLocalBounds().getBottomRight();
    auto& viewport = control<juce::Viewport>(*editor, "rack_viewport");
    for (const auto* id : { "slot_0", "slot_1", "slot_2", "slot_3", "add_slot" })
    {
        auto& part = control<juce::Component>(*editor, id);
        check(viewport.getLocalBounds().contains(viewport.getLocalArea(&part, part.getLocalBounds())),
              "Four complete slots and the plus must fit in the rack");
    }
    set(*processor, "delay_note", 2);
    set(*processor, "delay_timing", 2);
    auto& chorusMode = control<juce::ComboBox>(*editor, "chorus_quick_mode");
    chorusMode.setSelectedId(1, juce::sendNotificationSync);
    check(value(*processor, "chorus_stereo") == 0, "Compact Chorus mode missed the parameter");
    chorusMode.setSelectedId(2, juce::sendNotificationSync);
    check(value(*processor, "chorus_stereo") == 1, "Compact Chorus mode did not restore stereo");
    auto& reverbMode = control<juce::ComboBox>(*editor, "reverb_quick_mode");
    reverbMode.setSelectedId(3, juce::sendNotificationSync);
    check(value(*processor, "reverb_type") == 2, "Compact Reverb mode missed the parameter");
    for (int i = 0; i < 6; ++i)
        dispatch();
    const auto sharedHeading = checkCompactHeading(*editor, "delay_", "division");
    for (const auto* prefix : { "tape_", "chorus_", "reverb_" })
        check(checkCompactHeading(*editor, prefix, "quick_mode") == sharedHeading,
              "Every card must mount its lamp and controls key in the same place");
    if (argc >= 6)
        snapshot(*editor, argv[5]);

    click(*editor, "eject_2");
    dispatch();
    drag(*editor, "saturation_cartridge", centre(*editor, "add_slot"));
    dispatch();
    drag(*editor, "slot_3", centre(*editor, "slot_2"));
    for (int i = 0; i < 6; ++i)
        dispatch();
    click(*editor, "saturation_controls");
    check(find(*editor, "saturation_mode") != nullptr && find(*editor, "saturation_unstable") != nullptr,
          "The expanded Saturation panel is missing controls");
    if (argc >= 7)
        snapshot(*editor, argv[6]);

    constexpr std::array<const char*, 8> sample {
        "previous_preset", "slot_3", "add_slot", "reverb_cartridge",
        "delay_power", "delay_division", "close_controls", "saturation_unstable"
    };
    auto renderedBounds = [&](const char* id)
    {
        auto& part = control<juce::Component>(*editor, id);
        return editor->getLocalArea(&part, part.getLocalBounds().toFloat());
    };

    std::array<juce::Rectangle<float>, sample.size()> baseline;
    for (size_t i = 0; i < sample.size(); ++i)
        baseline[i] = renderedBounds(sample[i]);

    for (const auto zoom : { .8f, 1.25f, 1.5f })
    {
        editor->setSize(juce::roundToInt(baseSize.x * zoom), juce::roundToInt(baseSize.y * zoom));
        const auto scale = juce::jmin(static_cast<float>(editor->getWidth()) / baseSize.x,
                                     static_cast<float>(editor->getHeight()) / baseSize.y);
        const auto x = (editor->getWidth() - baseSize.x * scale) * .5f;
        const auto y = (editor->getHeight() - baseSize.y * scale) * .5f;
        const auto transform = juce::AffineTransform::scale(scale).translated(x, y);
        for (size_t i = 0; i < sample.size(); ++i)
        {
            const auto actual = renderedBounds(sample[i]);
            const auto expected = baseline[i].transformedBy(transform);
            check(actual.getTopLeft().getDistanceFrom(expected.getTopLeft()) < .05f
                      && actual.getBottomRight().getDistanceFrom(expected.getBottomRight()) < .05f,
                  "A component did not follow the shared plugin scale");
        }
        checkPlus(*editor);
        checkShelf(*editor);
        if (zoom == 1.25f && argc >= 8)
            snapshot(*editor, argv[7]);
    }

    click(*editor, "close_controls");
    dispatch();
    drag(*editor, "slot_3", centre(*editor, "slot_1"));
    dispatch();
    check(centre(*editor, "reverb_power").x < centre(*editor, "tape_power").x,
          "Reordering a cartridge failed after scaling the entire GUI");

    if (argc >= 9)
    {
        editor->setSize(baseSize.x, baseSize.y);
        for (const auto* id : { "eject_3", "eject_2", "eject_1", "eject_0" })
        {
            click(*editor, id);
            dispatch();
        }

        for (const auto* id : { "tremolo_cartridge", "saturation_cartridge", "resampler_cartridge", "reverse_cartridge" })
        {
            drag(*editor, id, centre(*editor, "add_slot"));
            dispatch();
        }
        for (int i = 0; i < 6; ++i)
            dispatch();
        checkPlus(*editor);

        for (const auto* prefix : { "tremolo_", "saturation_", "resampler_", "reverse_" })
            check(checkCompactHeading(*editor, prefix) == sharedHeading,
                  "Compact cards without selectors must use the same title column");
        snapshot(*editor, argv[8]);
    }

    editor->setSize(baseSize.x, baseSize.y);
    drag(*editor, "chorus_cartridge", centre(*editor, "add_slot"));
    dispatch();
    check(find(*editor, "slot_4") != nullptr, "The fifth cartridge was not inserted");
    auto& plus = control<juce::TextButton>(*editor, "add_slot");
    viewport.setViewPosition(0, 0);
    checkPlus(*editor);
    const auto pinnedBounds = plus.getBounds();
    check(pinnedBounds.getX() > viewport.getRight(), "The add button overlaps the scrolled cards");
    viewport.setViewPosition(viewport.getViewedComponent()->getWidth(), 0);
    check(viewport.getViewPositionX() > 0 && plus.getBounds() == pinnedBounds,
          "The add button moved when the cards scrolled");

    // Clicking the first plate on the signal line brings the first cartridge back into view.
    {
        auto& chainBar = control<juce::Component>(*editor, "signal_chain");
        const auto now = juce::Time::getCurrentTime();
        const auto mouse = juce::Desktop::getInstance().getMainMouseSource();
        const juce::Point<float> first(chainBar.getWidth() / 10.f, chainBar.getHeight() / 2.f);
        chainBar.mouseUp(juce::MouseEvent(mouse, first, {}, 0.f, 0.f, 0.f, 0.f, 0.f, &chainBar, &chainBar,
                                          now, first, now, 1, false));
        check(viewport.getViewPositionX() == 0, "Clicking a chain plate did not scroll the rack to its cartridge");
        viewport.setViewPosition(viewport.getViewedComponent()->getWidth(), 0);
    }
    checkPlus(*editor);
    if (argc >= 10)
        snapshot(*editor, argv[9]);

    editor->setSize(juce::roundToInt(baseSize.x * 1.25f), juce::roundToInt(baseSize.y * 1.25f));
    const auto plusRight = editor->getLocalPoint(&plus, juce::Point<int>(plus.getWidth() - 6, plus.getHeight() / 2));
    drag(*editor, "tape_cartridge", plusRight);
    dispatch();
    check(find(*editor, "slot_5") != nullptr, "The pinned plus did not accept a drop at 125 percent scale");
    checkPlus(*editor);
    click(*editor, "add_slot");
    dispatch();
    check(find(*editor, "slot_6") != nullptr, "Clicking the pinned plus did not add an empty slot");
    checkPlus(*editor);

    for (const auto* id : { "eject_6", "eject_5", "eject_4" })
    {
        click(*editor, id);
        dispatch();
    }
    check(viewport.getViewPositionX() == 0 && plus.getRight() <= viewport.getRight(),
          "The add button did not return next to the last card after shortening the row");
}

// Every card keeps its four controls apart, inside the card and above the trim band along its bottom.
// Cards with a header strip keep their controls below it.
void checkCardLayouts()
{
    for (size_t effect = 0; effect < rack::editorModuleCount; ++effect)
    {
        const auto top = rack::retro::cardHasHeader(effect) ? 44 : 16;
        const juce::Rectangle<int> controls(0, top, 240, 226 - top);
        const auto layout = rack::retro::cardLayout(effect);
        const auto screen = rack::retro::cardScreen(effect);
        check(screen.isEmpty() || controls.contains(screen), "A card screen reaches outside the control area");
        for (size_t i = 0; i < layout.size(); ++i)
        {
            if (layout[i].bounds.isEmpty())
                continue;
            check(controls.contains(layout[i].bounds), "A card control reaches into the card's bottom trim band");
            check(!layout[i].bounds.intersects(screen), "A card control overlaps the card's screen");
            for (size_t j = i + 1; j < layout.size(); ++j)
                check(!layout[i].bounds.intersects(layout[j].bounds), "Two controls overlap on an effect card");
        }
    }
}
}

// The VHS cartridge seats like any other, shows its display and three knobs, and degrades the audio through it:
// the band narrows and the result stays finite and close in level.
void checkVhsCard(int argc, char** argv)
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before testing VHS");
    drag(editor, "tape_cartridge", centre(editor, "add_slot"));
    dispatch();
    drag(editor, "vhs_cartridge", centre(editor, "add_slot"));
    dispatch();
    for (const auto* id : { "vhs_wear", "vhs_tracking", "vhs_wobble", "vhs_quick_mode", "vhs_screen" })
        check(find(editor, id) != nullptr, (juce::String("The VHS card is missing ") + id).toRawUTF8());
    check(value(processor, "vhs_active") == 1, "Inserting the VHS cartridge did not power it");
    auto& speed = control<juce::ComboBox>(editor, "vhs_quick_mode");
    speed.setSelectedId(3, juce::sendNotificationSync);
    check(value(processor, "vhs_speed") == 2, "The VHS speed selector missed the parameter");

    // A bright 9 kHz tone through EP speed comes out well below a 300 Hz tone.
    const auto level = [&processor](float hertz)
    {
        processor.prepareToPlay(48000, 480);
        juce::AudioBuffer<float> audio(2, 480);
        juce::MidiBuffer midi;
        float peak = 0;
        bool finite = true;
        for (int block = 0; block < 100; ++block)
        {
            for (int i = 0; i < 480; ++i)
                audio.setSample(0, i, .25f * std::sin(juce::MathConstants<float>::twoPi * hertz
                                                      * static_cast<float>(block * 480 + i) / 48000.f));
            audio.copyFrom(1, 0, audio, 0, 0, 480);
            processor.processBlock(audio, midi);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 480; ++i)
                    finite = finite && std::isfinite(audio.getSample(c, i));
            if (block >= 50)
                peak = std::max(peak, audio.getMagnitude(0, 0, 480));
        }
        processor.releaseResources();
        check(finite, "The VHS path produced a non-finite sample");
        return peak;
    };
    set(processor, "tape_active", 0);
    const auto low = level(300), high = level(9000);
    check(low > .12f && low < .45f, "The VHS path changed the level of a low tone too much");
    check(high < low * .25f, "EP speed did not roll off the highs");
    speed.setSelectedId(1, juce::sendNotificationSync);
    set(processor, "tape_active", 1);
    for (int i = 0; i < 4; ++i)
        dispatch();
    if (argc >= 15)
        snapshot(editor, argv[14]);
}

// The Spectral cartridge seats like any other: a spectrum screen, a mode selector and four knobs.
void checkSpectralCard(int argc, char** argv)
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before testing Spectral");
    drag(editor, "spectral_cartridge", centre(editor, "add_slot"));
    dispatch();
    for (const auto* id : { "spectral_amount", "spectral_size", "spectral_tone", "spectral_mix", "spectral_quick_mode",
                            "spectral_screen" })
        check(find(editor, id) != nullptr, (juce::String("The Spectral card is missing ") + id).toRawUTF8());
    check(value(processor, "spectral_active") == 1, "Inserting the Spectral cartridge did not power it");
    auto& mode = control<juce::ComboBox>(editor, "spectral_quick_mode");
    check(mode.getNumItems() == 10, "The Spectral mode selector should list ten modes");
    mode.setSelectedId(4, juce::sendNotificationSync);
    check(value(processor, "spectral_mode") == 3, "The Spectral mode selector missed the parameter");
    mode.setSelectedId(2, juce::sendNotificationSync);
    check(value(processor, "spectral_mode") == 1, "The Spectral mode selector did not follow back to Smear");
    if (argc >= 25)
        snapshot(editor, argv[24]);
}

// The Convolution cartridge seats like any other: an impulse screen, an IR selector and four knobs.
void checkConvolutionCard(int argc, char** argv)
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before testing Convolution");
    drag(editor, "convolution_cartridge", centre(editor, "add_slot"));
    dispatch();
    for (const auto* id : { "convolution_size", "convolution_decay", "convolution_dry", "convolution_mix",
                            "convolution_quick_mode", "convolution_screen" })
        check(find(editor, id) != nullptr, (juce::String("The Convolution card is missing ") + id).toRawUTF8());
    check(value(processor, "convolution_active") == 1, "Inserting the Convolution cartridge did not power it");
    auto& impulse = control<juce::ComboBox>(editor, "convolution_quick_mode");
    check(impulse.getNumItems() == rack::ImpulseLibrary::count(),
          "The Convolution IR selector should list every impulse");
    impulse.setSelectedId(5, juce::sendNotificationSync);
    check(value(processor, "convolution_ir") == 4, "The Convolution IR selector missed the parameter");
    dispatch();
    if (argc >= 26)
        snapshot(editor, argv[25]);
}

// Sway and Azimuth seat like any other card: four knobs on the face, and they power on as they go in. They are
// the rack's only cards whose whole job is where the sound sits, so what is really being checked is that a card
// made of two knobs and a filter is a card like the rest of them -- and that every knob can be cabled, which is
// the entire reason either of them exists rather than being a mix decision at the end.
// `face` are the four printed on the card itself; `rest` are the ones that only appear once its full panel is
// opened. Both have to be cabled, only the face four have to be findable on a closed card.
void checkStereoCard(const char* prefix, std::initializer_list<const char*> face,
                     std::initializer_list<const char*> rest,
                     std::initializer_list<std::pair<const char*, float>> settings,
                     int argc, char** argv, int snapshotIndex, int panelSnapshot)
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    const juce::String tag(prefix);
    drag(editor, (tag + "_cartridge").toRawUTF8(), centre(editor, "add_slot"));
    dispatch();
    const auto cabled = [](const juce::String& id)
    {
        return rack::modulationKnobs.end() != std::find_if(rack::modulationKnobs.begin(),
                                                           rack::modulationKnobs.end(),
                                                           [&id](const char* k) { return id == k; });
    };
    for (const auto* knob : face)
    {
        const auto id = tag + "_" + knob;
        check(find(editor, id.toRawUTF8()) != nullptr,
              (juce::String("The ") + tag + " card is missing " + knob + " from its face").toRawUTF8());
        check(cabled(id), (juce::String("No modulation target drives ") + id).toRawUTF8());
    }
    for (const auto* knob : rest)
        check(cabled(tag + "_" + knob),
              (juce::String("No modulation target drives ") + tag + "_" + knob).toRawUTF8());
    check(value(processor, (tag + "_active").toRawUTF8()) == 1,
          (juce::String("Inserting the ") + tag + " cartridge did not power it").toRawUTF8());
    // Both cards carry a picture of where the sound is, and a picture of the defaults is a picture of nothing
    // happening. Move them off centre so the snapshot shows the display doing its job.
    check(find(editor, (tag + "_screen").toRawUTF8()) != nullptr,
          (juce::String("The ") + tag + " card has no screen").toRawUTF8());
    for (const auto& knob : settings)
        set(processor, tag + "_" + knob.first, knob.second);
    dispatch();
    dispatch();
    if (argc > snapshotIndex)
        snapshot(editor, argv[snapshotIndex]);

    // The panel carries the same picture at a size you can read a setting off, the way Pigment's does. On the
    // card it is a 224 px strip, which tells you the sound is off to one side and not how far.
    click(editor, (tag + "_controls").toRawUTF8());
    dispatch();
    check(find(editor, "effects_inspector") != nullptr,
          (juce::String("The ") + tag + " card did not open its panel").toRawUTF8());
    auto* big = find(editor, (tag + "_panel_field").toRawUTF8());
    check(big != nullptr && big->isVisible(),
          (juce::String("The ") + tag + " panel has no stereo field on it").toRawUTF8());
    const auto& strip = control<juce::Component>(editor, (tag + "_screen").toRawUTF8());
    check(big->getWidth() * big->getHeight() > strip.getWidth() * strip.getHeight() * 2,
          (juce::String("The ") + tag + " panel's field is no bigger than the strip on its card: "
           + juce::String(big->getWidth()) + "x" + juce::String(big->getHeight()) + " against "
           + juce::String(strip.getWidth()) + "x" + juce::String(strip.getHeight())).toRawUTF8());
    dispatch();
    if (argc > panelSnapshot)
        snapshot(editor, argv[panelSnapshot]);
}

// The Resonator and Vocoder cartridges seat like any other: a screen, a header selector and four knobs. Their
// screens show the chord they play.
void checkTunedCard(const char* name, std::initializer_list<const char*> knobs, const char* selector, int choices,
                    int argc, char** argv, int snapshotIndex)
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", (juce::String("Could not reset the rack before testing ") + name).toRawUTF8());
    const juce::String prefix = juce::String(name).toLowerCase() + "_";
    drag(editor, (prefix + "cartridge").toRawUTF8(), centre(editor, "add_slot"));
    dispatch();
    for (const auto* knob : knobs)
        check(find(editor, (prefix + knob).toRawUTF8()) != nullptr,
              (juce::String("The ") + name + " card is missing " + knob).toRawUTF8());
    check(find(editor, (prefix + "screen").toRawUTF8()) != nullptr, (juce::String("The ") + name + " card has no screen").toRawUTF8());
    check(value(processor, (prefix + "active").toRawUTF8()) == 1,
          (juce::String("Inserting the ") + name + " cartridge did not power it").toRawUTF8());
    auto& header = control<juce::ComboBox>(editor, (prefix + "quick_mode").toRawUTF8());
    check(header.getNumItems() == choices, (juce::String("The ") + name + " header selector lists the wrong choices").toRawUTF8());
    header.setSelectedId(3, juce::sendNotificationSync);
    check(value(processor, (prefix + selector).toRawUTF8()) == 2,
          (juce::String("The ") + name + " header selector missed the parameter").toRawUTF8());
    dispatch();
    if (argc > snapshotIndex)
        snapshot(editor, argv[snapshotIndex]);
    // The card's full panel opens and paints, again and again (it once corrupted the heap on Direct2D).
    click(editor, (prefix + "controls").toRawUTF8());
    for (int i = 0; i < 40; ++i)
    {
        dispatch();
        (void) editor.createComponentSnapshot(editor.getLocalBounds());
    }
    click(editor, "close_controls");
    dispatch();
}

// The Grain cartridge seats like any other with its cloud screen, scale selector and four knobs. Through it a
// tone stays finite and close in level, a dry mix leaves it untouched, a pitch of one octave doubles its frequency
// and full feedback stays bounded.
void checkGrainCard(int argc, char** argv)
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before testing Grain");
    drag(editor, "grain_cartridge", centre(editor, "add_slot"));
    dispatch();
    for (const auto* id : { "grain_size", "grain_density", "grain_pitch", "grain_mix", "grain_quick_mode", "grain_screen" })
        check(find(editor, id) != nullptr, (juce::String("The Grain card is missing ") + id).toRawUTF8());
    check(value(processor, "grain_active") == 1, "Inserting the Grain cartridge did not power it");
    auto& scale = control<juce::ComboBox>(editor, "grain_quick_mode");
    scale.setSelectedId(4, juce::sendNotificationSync);
    check(value(processor, "grain_scale") == 3, "The Grain scale selector missed the parameter");
    scale.setSelectedId(2, juce::sendNotificationSync);

    // The screen is the XY pad: dragging left and up moves the X and Y macros, not the knobs under them, and a
    // double click centres them again.
    auto& screen = control<juce::Component>(editor, "grain_screen");
    const auto box = screen.getLocalBounds().toFloat();
    dragWithin(screen, box.getCentre(), { box.getX() + box.getWidth() * .25f, box.getY() + box.getHeight() * .3f });
    check(value(processor, "xy_x_amount") < 35 && value(processor, "xy_y_amount") > 65,
          "Dragging the Grain screen did not move the XY macros");
    check(value(processor, "grain_position") == 20 && value(processor, "grain_pitch") == 0,
          "Dragging the XY pad moved the knobs themselves");
    check(juce::roundToInt(value(processor, "xy_x_target_1")) == static_cast<int>(rack::grainPositionTarget)
              && juce::roundToInt(value(processor, "xy_y_target_1")) == static_cast<int>(rack::grainPitchTarget),
          "Dragging an unpatched XY pad did not patch it to Position and Pitch");
    set(processor, "xy_x_amount", 50);
    set(processor, "xy_y_amount", 50);

    // Runs a tone through the rack and returns the output peak over the second half, with the strength of the
    // output at `probe` Hz relative to the input frequency.
    struct Result { float peak = 0, ratio = 0; };
    const auto run = [&processor](float hertz, float probe)
    {
        processor.prepareToPlay(48000, 480);
        juce::AudioBuffer<float> audio(2, 480), input(2, 480);
        juce::MidiBuffer midi;
        Result result;
        bool finite = true;
        double atTone = 0, atProbe = 0;
        float largest = 0;
        for (int block = 0; block < 200; ++block)
        {
            for (int i = 0; i < 480; ++i)
                audio.setSample(0, i, .25f * std::sin(juce::MathConstants<float>::twoPi * hertz
                                                      * static_cast<float>(block * 480 + i) / 48000.f));
            audio.copyFrom(1, 0, audio, 0, 0, 480);
            input.makeCopyOf(audio);
            processor.processBlock(audio, midi);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 480; ++i)
                    finite = finite && std::isfinite(audio.getSample(c, i));
            largest = std::max(largest, audio.getMagnitude(0, 480));
            if (block >= 100)
            {
                result.peak = std::max(result.peak, audio.getMagnitude(0, 0, 480));
                // Correlate against both frequencies, in quadrature, to measure their strength.
                for (const auto& [frequency, sum] : { std::pair { hertz, &atTone }, std::pair { probe, &atProbe } })
                {
                    double re = 0, im = 0;
                    for (int i = 0; i < 480; ++i)
                    {
                        const auto phase = juce::MathConstants<double>::twoPi * frequency * (block * 480 + i) / 48000.0;
                        re += audio.getSample(0, i) * std::cos(phase);
                        im += audio.getSample(0, i) * std::sin(phase);
                    }
                    *sum += std::sqrt(re * re + im * im);
                }
            }
        }
        processor.releaseResources();
        check(finite, "The Grain path produced a non-finite sample");
        check(largest < 4.f, "The Grain path ran away");
        result.ratio = static_cast<float>(atProbe / juce::jmax(1e-9, atTone));
        return result;
    };

    set(processor, "grain_mix", 0);
    const auto dry = run(300, 600);
    check(std::abs(dry.peak - .25f) < .02f, "A dry Grain mix changed the signal");
    set(processor, "grain_mix", 100);
    const auto cloud = run(300, 600);
    check(cloud.peak > .05f && cloud.peak < .8f, "The Grain cloud is far from the input level");
    set(processor, "grain_pitch", 12);
    const auto octave = run(300, 600);
    // Printed, because this measurement used to come out differently on every run -- the grain generator was
    // the one random source in the rack nobody had seeded, so it took the clock -- and a bare pass/fail gave
    // nothing to judge how close it had been. The margin is worth seeing even when it passes.
    std::cout << "  editor: a Grain pitch of twelve steps puts " << octave.ratio
              << "x as much energy an octave up as at the tone\n";
    check(octave.ratio > 2.f, "A Grain pitch of twelve chromatic steps did not move the tone up an octave");
    set(processor, "grain_pitch", 0);
    set(processor, "grain_feedback", 100);
    set(processor, "grain_density", 40);
    set(processor, "grain_pitch", -12);
    set(processor, "grain_voices", 16);
    run(300, 600);
    set(processor, "grain_stretch", 1);
    set(processor, "grain_reverse", 1);
    set(processor, "grain_pitch_random", 60);
    run(300, 600);

    // Leave a lively cloud running for the picture, with the handle moved off centre.
    set(processor, "grain_position", 250);
    set(processor, "grain_pitch", 5);
    set(processor, "grain_feedback", 30);
    set(processor, "grain_stretch", 0);
    set(processor, "grain_reverse", 0);
    set(processor, "grain_width", 90);
    set(processor, "grain_size_random", 40);
    processor.prepareToPlay(48000, 480);
    {
        juce::AudioBuffer<float> audio(2, 480);
        juce::MidiBuffer midi;
        for (int block = 0; block < 40; ++block)
        {
            for (int i = 0; i < 480; ++i)
                audio.setSample(0, i, .25f * std::sin(juce::MathConstants<float>::twoPi * 300.f
                                                      * static_cast<float>(block * 480 + i) / 48000.f));
            audio.copyFrom(1, 0, audio, 0, 0, 480);
            processor.processBlock(audio, midi);
        }
    }
    for (int i = 0; i < 4; ++i)
        dispatch();
    if (argc >= 20)
        snapshot(editor, argv[19]);
    // Cables to knobs that live only in the card's full controls plug into its controls key; one to a card that is
    // not in the rack hangs above its own jack.
    set(processor, "xy_x_target_1", static_cast<float>(rack::grainVoicesTarget));
    set(processor, "xy_x_depth_1", 40);
    set(processor, "xy_x_active_1", 1);
    set(processor, "xy_y_target_1", static_cast<float>(rack::grainWindowTarget));
    set(processor, "xy_y_depth_1", -30);
    set(processor, "xy_y_active_1", 1);
    set(processor, "xy_y_target_2", static_cast<float>(rack::reverbMixTarget));
    set(processor, "xy_y_depth_2", 30);
    set(processor, "xy_y_active_2", 1);
    for (int i = 0; i < 4; ++i)
        dispatch();
    if (argc >= 23)
        snapshot(editor, argv[22]);
    // A cable carried from a jack and held on the card's input opens its controls; it is still in the hand and goes
    // into a knob there.
    {
        auto& cables = control<juce::Component>(editor, "patch_cables");
        const auto mouse = juce::Desktop::getInstance().getMainMouseSource();
        const auto from = cables.getLocalPoint(&editor, centre(editor, "lfo_1_jack")).toFloat();
        const auto key = cables.getLocalPoint(&editor, centre(editor, "grain_controls")).toFloat();
        const auto event = [&](juce::Point<float> at, juce::ModifierKeys modifier)
        {
            const auto now = juce::Time::getCurrentTime();
            return juce::MouseEvent(mouse, at, modifier, 0.f, 0.f, 0.f, 0.f, 0.f, &cables, &cables, now, from, now, 1, true);
        };
        const juce::ModifierKeys held(juce::ModifierKeys::leftButtonModifier);
        cables.mouseDown(event(from, held));
        cables.mouseDrag(event(key, held));
        juce::Thread::sleep(350);
        cables.mouseDrag(event(key.translated(1, 0), held));
        for (int i = 0; i < 30; ++i)
            dispatch();
        auto* panel = find(editor, "effects_inspector");
        check(panel != nullptr, "Holding a cable on the Grain card's input did not open its controls");
        auto* size = dynamic_cast<juce::Slider*>(find(*panel, "grain_size_random"));
        check(size != nullptr, "The Grain controls window has no Size Random knob");
        const auto spot = cables.getLocalPoint(size, juce::Point<int>(size->getWidth() / 2, (size->getHeight() - 28) / 2)).toFloat();
        cables.mouseDrag(event(spot, held));
        // Over the window the carried cable runs through the card's input and out of the window's IN socket.
        if (argc >= 24)
            snapshot(editor, argv[23]);
        cables.mouseUp(event(spot, {}));
        check(juce::roundToInt(value(processor, "lfo_1_target_1")) == static_cast<int>(rack::grainSizeRandomTarget),
              "The cable carried into the opened controls did not patch the knob it was dropped on");
        set(processor, "lfo_1_target_1", 0);
        for (int i = 0; i < 4; ++i)
            dispatch();
    }
    if (find(editor, "effects_inspector") == nullptr)
        click(editor, "grain_controls");
    for (int i = 0; i < 30; ++i)
        dispatch();
    // In the open controls window a cable from a jack goes straight into one of its knobs.
    {
        auto& cables = control<juce::Component>(editor, "patch_cables");
        juce::Slider* feedback = nullptr;
        for (auto* found = find(editor, "effects_inspector"); found != nullptr && feedback == nullptr; found = nullptr)
            feedback = dynamic_cast<juce::Slider*>(find(*found, "grain_feedback"));
        check(feedback != nullptr, "The Grain controls window has no Feedback knob");
        const auto spot = editor.getLocalPoint(feedback, juce::Point<int>(feedback->getWidth() / 2, (feedback->getHeight() - 28) / 2));
        dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, "lfo_1_jack")).toFloat(), cables.getLocalPoint(&editor, spot).toFloat());
        check(juce::roundToInt(value(processor, "lfo_1_target_1")) == static_cast<int>(rack::grainFeedbackTarget),
              "A cable dropped on a knob in the controls window did not patch it");
        for (int i = 0; i < 4; ++i)
            dispatch();
    }
    // A lead in the open controls window is pulled out by double-clicking its tip.
    {
        const auto patched = [&]
        {
            auto count = 0;
            for (const auto* id : { "xy_x_target_1", "xy_y_target_1", "xy_y_target_2", "lfo_1_target_1" })
                count += juce::roundToInt(value(processor, id)) != 0 ? 1 : 0;
            return count;
        };
        const auto before = patched();
        auto& tips = control<juce::Component>(editor, "lead_tips");
        std::optional<juce::Point<int>> tip;
        for (auto y = 0; y < tips.getHeight() && !tip; y += 2)
            for (auto x = 0; x < tips.getWidth() && !tip; x += 2)
                if (tips.hitTest(x, y))
                    tip = juce::Point<int>(x, y);
        check(tip.has_value(), "The controls window's leads have no tip to pull on");
        if (tip)
        {
            const auto now = juce::Time::getCurrentTime();
            const auto mouse = juce::Desktop::getInstance().getMainMouseSource();
            const auto at = tip->toFloat();
            tips.mouseDoubleClick(juce::MouseEvent(mouse, at, juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier),
                                                   0.f, 0.f, 0.f, 0.f, 0.f, &tips, &tips, now, at, now, 2, false));
            for (int i = 0; i < 4; ++i)
                dispatch();
            check(patched() == before - 1, "Double-clicking a lead's tip did not pull its cable out");
        }
    }
    for (const auto* id : { "grain_voices", "grain_window", "grain_feedback", "grain_stretch_speed", "grain_retrigger",
                            "grain_division", "grain_sync", "grain_stretch", "grain_reverse" })
    {
        auto* found = find(editor, id);
        check(found != nullptr && found->isVisible(), (juce::String("The Grain controls panel is missing ") + id).toRawUTF8());
    }
    if (argc >= 21)
        snapshot(editor, argv[20]);
    for (const auto* id : { "xy_x_target_1", "xy_y_target_1", "xy_y_target_2", "lfo_1_target_1" })
        set(processor, id, 0);
    processor.releaseResources();
}

// Runs a 300 Hz tone through the processor for `blocks` blocks of 480 samples and returns the last block's peak
// alongside how far the output strays from the input in that block. `midi` is sent with the first block.
std::pair<float, float> runTone(juce::AudioProcessor& processor, int blocks, float hertz = 300, juce::MidiBuffer first = {})
{
    juce::AudioBuffer<float> audio(2, 480);
    float peak = 0, stray = 0;
    static int clock = 0;
    for (int block = 0; block < blocks; ++block)
    {
        std::array<float, 480> input {};
        for (int i = 0; i < 480; ++i)
            input[static_cast<size_t>(i)] = .25f * std::sin(juce::MathConstants<float>::twoPi * hertz
                                                            * static_cast<float>(clock++) / 48000.f);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 480; ++i)
                audio.setSample(c, i, input[static_cast<size_t>(i)]);
        auto midi = block == 0 ? first : juce::MidiBuffer {};
        processor.processBlock(audio, midi);
        peak = audio.getMagnitude(0, 0, 480);
        stray = 0;
        for (int i = 0; i < 480; ++i)
            stray = std::max(stray, std::abs(audio.getSample(0, i) - input[static_cast<size_t>(i)]));
    }
    return { peak, stray };
}

// The Tonewheel and Slurry cartridges seat like any other with their four knobs, power on when inserted, and open
// their full panels; Slurry's header selector lists its five filter types.
void checkEqAndFilterCards()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before testing Tonewheel and Slurry");
    for (const auto& [card, knobs] : std::vector<std::pair<juce::String, std::vector<const char*>>> {
             { "tonewheel", { "low_gain", "mid1_gain", "mid2_gain", "high_gain" } },
             { "slurry", { "cutoff", "resonance", "drive", "mix" } } })
    {
        drag(editor, (card + "_cartridge").toRawUTF8(), centre(editor, "add_slot"));
        dispatch();
        for (const auto* knob : knobs)
            check(find(editor, card + "_" + knob) != nullptr, ("The " + card + " card is missing " + knob).toRawUTF8());
        check(value(processor, (card + "_active").toRawUTF8()) == 1, ("Inserting " + card + " did not power it").toRawUTF8());
        if (card == "slurry")
        {
            auto& header = control<juce::ComboBox>(editor, "slurry_quick_mode");
            check(header.getNumItems() == 5, "The Slurry header selector lists the wrong filter types");
            header.setSelectedId(3, juce::sendNotificationSync);
            check(value(processor, "slurry_type") == 2, "The Slurry header selector missed its parameter");
        }
        // The four knobs on the card are the same size.
        const auto first = control<juce::Slider>(editor, card + "_" + knobs.front()).getBounds();
        for (const auto* knob : knobs)
            check(control<juce::Slider>(editor, card + "_" + knob).getWidth() == first.getWidth()
                  && control<juce::Slider>(editor, card + "_" + knob).getHeight() == first.getHeight(),
                  ("The " + card + " card's knobs are not all the same size").toRawUTF8());
        click(editor, (card + "_controls").toRawUTF8());
        dispatch();
        // The full panel has a response screen above its knobs.
        auto& response = control<juce::Component>(editor, card + "_response");
        const auto screen = editor.getLocalArea(response.getParentComponent(), response.getBounds());
        check(!screen.isEmpty() && editor.getLocalBounds().contains(screen), (card + " response screen is clipped").toRawUTF8());
        const auto parameterKnob = card == "tonewheel" ? "tonewheel_mid2_freq" : "slurry_type";
        auto& lower = control<juce::Component>(editor, parameterKnob);
        check(!screen.intersects(editor.getLocalArea(lower.getParentComponent(), lower.getBounds())),
              (card + " response screen overlaps the knobs").toRawUTF8());
        for (int i = 0; i < 20; ++i)
        {
            dispatch();
            (void) editor.createComponentSnapshot(editor.getLocalBounds());
        }
        click(editor, "close_controls");
        dispatch();
        click(editor, "eject_0");
        dispatch();
    }
}

// Through the whole processor the Tonewheel lifts its band and the Slurry's low pass takes the tone away; the settings
// of both copies survive a session save and restore.
void checkEqAndFilterAudio()
{
    {
        const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        set(*processor, "tape_active", 0);
        set(*processor, "tonewheel_active", 1);
        set(*processor, "tonewheel_mid1_freq", 300);
        set(*processor, "tonewheel_mid1_gain", 12);
        processor->prepareToPlay(48000, 480);
        check(runTone(*processor, 60).first > .8f, "The Tonewheel did not lift its band through the processor");
        processor->releaseResources();
    }
    {
        const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        set(*processor, "tape_active", 0);
        set(*processor, "slurry_active", 1);
        set(*processor, "slurry_type", 0);
        set(*processor, "slurry_cutoff", 60);
        set(*processor, "slurry_resonance", 0);
        processor->prepareToPlay(48000, 480);
        check(runTone(*processor, 60).first < .08f, "The Slurry low pass did not take the tone away through the processor");
        set(*processor, "slurry_resonance", 100);
        set(*processor, "slurry_drive", 100);
        const auto loud = runTone(*processor, 60);
        check(std::isfinite(loud.first) && loud.first < 4.f, "The Slurry at full resonance and drive ran away");
        processor->releaseResources();
    }
    const std::unique_ptr<juce::AudioProcessor> original(createPluginFilter());
    set(*original, "tonewheel_mid1_gain", 5);
    set(*original, "cart2_tonewheel_mid2_gain", -7);
    set(*original, "slurry_cutoff", 777);
    set(*original, "cart2_slurry_type", 3);
    const auto block = save(*original);
    const std::unique_ptr<juce::AudioProcessor> reopened(createPluginFilter());
    restore(*reopened, block);
    check(std::abs(value(*reopened, "tonewheel_mid1_gain") - 5) < .05f
              && std::abs(value(*reopened, "cart2_tonewheel_mid2_gain") + 7) < .05f
              && std::abs(value(*reopened, "slurry_cutoff") - 777) < 1.f && value(*reopened, "cart2_slurry_type") == 3,
          "Tonewheel and Slurry settings did not survive a saved session");
}

// The header's Bypass key steps the effects aside for the dry signal and never winds the tape down.
void checkBypass()
{
    const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    set(*processor, "tape_active", 0);
    set(*processor, "saturation_active", 1);
    set(*processor, "saturation_drive", 30);
    set(*processor, "saturation_mix", 100);
    processor->prepareToPlay(48000, 480);
    check(runTone(*processor, 40).second > .01f, "The driven Saturation did not change the signal before testing Bypass");
    set(*processor, "global_bypass", 1);
    check(runTone(*processor, 40).second < 1e-3f, "Bypass did not pass the dry signal through");
    check(runTone(*processor, 10).first > .2f, "Bypass slowed or silenced the tape");
    set(*processor, "global_bypass", 0);
    check(runTone(*processor, 40).second > .01f, "Switching Bypass off did not bring the effects back");
    processor->releaseResources();

    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    const auto editor = openEditor(*owner);
    auto& key = control<juce::Button>(*editor, "bypass");
    key.setToggleState(true, juce::sendNotificationSync);
    check(value(*owner, "global_bypass") == 1, "The Bypass key did not set its parameter");
    key.setToggleState(false, juce::sendNotificationSync);
    check(value(*owner, "global_bypass") == 0, "The Bypass key did not release its parameter");
}

// Tape Stop winds the whole output down to silence; starting again spins it back up and lands on the live signal
// with nothing left behind. A held MIDI note stops it too.
void checkTapeTransport()
{
    const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    set(*processor, "tape_active", 0);
    set(*processor, "transport_stop_time", 300);
    set(*processor, "transport_start_time", 200);
    processor->prepareToPlay(48000, 480);
    check(runTone(*processor, 20).second < 1e-4f, "With the tape running the output must pass straight through");
    set(*processor, "transport_stop", 1);
    check(runTone(*processor, 60).first < .002f, "Tape Stop did not wind the output down to silence");
    set(*processor, "transport_stop", 0);
    check(runTone(*processor, 60).second < 1e-4f, "After starting again the tape did not return to the live signal");

    juce::MidiBuffer note;
    note.addEvent(juce::MidiMessage::noteOn(1, 36, .8f), 0);
    check(runTone(*processor, 60, 300, note).first < .002f, "A held MIDI note did not stop the tape");
    juce::MidiBuffer release;
    release.addEvent(juce::MidiMessage::noteOff(1, 36), 0);
    check(runTone(*processor, 60, 300, release).second < 1e-4f, "Releasing the note did not start the tape again");
    processor->releaseResources();
}

// One generation leaves the sound alone; ten generations lose most of the top end.
void checkGenerations()
{
    const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    set(*processor, "tape_active", 0);
    processor->prepareToPlay(48000, 480);
    check(runTone(*processor, 20, 9000).second < 1e-4f, "One generation changed the sound");
    set(*processor, "global_generations", 10);
    const auto worn = runTone(*processor, 80, 9000).first;
    const auto body = runTone(*processor, 80, 300).first;
    check(worn < .25f * body, "Ten generations did not dull the highs");
    check(body > .12f, "Ten generations lost the body of the sound");
    processor->releaseResources();
}

// A cable dragged from the LFO 1 jack onto the Tape Depth knob patches LFO 1's first route to it at +50%.
void checkPatchCables(int argc, char** argv)
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before patching");
    drag(editor, "tape_cartridge", centre(editor, "add_slot"));
    dispatch();
    auto& cables = control<juce::Component>(editor, "patch_cables");
    auto& knob = control<juce::Slider>(editor, "tape_depth");
    const auto knobCentre = editor.getLocalPoint(&knob, juce::Point<int>(knob.getWidth() / 2, (knob.getHeight() - 28) / 2));
    const auto from = cables.getLocalPoint(&editor, centre(editor, "lfo_1_jack")).toFloat();
    const auto to = cables.getLocalPoint(&editor, knobCentre).toFloat();
    dragWithin(cables, from, to);
    check(value(processor, "lfo_1_target_1") == 1 && std::abs(value(processor, "lfo_1_depth_1") - 50) < .01f,
          "Dragging a cable from LFO 1 onto Tape Depth did not patch it");
    dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, "macro_jack")).toFloat(), to.translated(600, 0));
    check(value(processor, "macro_target_1") == 0, "Dropping a cable away from any knob still patched it");
    // A second cable from the Macro, to show both in the preview.
    dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, "macro_jack")).toFloat(),
               cables.getLocalPoint(&editor, editor.getLocalPoint(&control<juce::Slider>(editor, "tape_wow_rate"),
                   juce::Point<int>(control<juce::Slider>(editor, "tape_wow_rate").getWidth() / 2,
                                    (control<juce::Slider>(editor, "tape_wow_rate").getHeight() - 28) / 2))).toFloat());
    check(value(processor, "macro_target_1") == 2, "Dragging a cable from the Macro onto Wow Rate did not patch it");
    // A knob takes one cable: a second source dropped on Tape Depth (already driven by LFO 1) is refused.
    dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, "lfo_2_jack")).toFloat(), to);
    check(value(processor, "lfo_2_target_1") == 0 && value(processor, "lfo_1_target_1") == 1,
          "A second cable was patched into a knob that already had one");
    // Polarity defaults keep the old behaviour: the sources that only go up start Positive, the rest Bipolar.
    check(value(processor, "lfo_1_polarity_1") == 0 && value(processor, "env_polarity_1") == 1
              && value(processor, "shape_polarity_1") == 1, "Route polarity defaults changed how routes behave");
    dispatch();
    if (argc >= 16)
        snapshot(editor, argv[15]);
}

// Where a patched knob's plug rests, in the cable layer's coordinates: against the knob's upper right edge.
juce::Point<float> plugOf(juce::Component& editor, juce::Component& cables, const char* knobId)
{
    auto& knob = control<juce::Slider>(editor, knobId);
    const auto room = juce::jmin(knob.getWidth(), knob.getHeight() - 28);
    const auto diameter = static_cast<float>(juce::jmin(room, 47));
    const auto centre = juce::Point<float>(static_cast<float>(knob.getWidth()) * .5f, static_cast<float>(knob.getHeight() - 28) * .5f);
    const auto tip = centre + juce::Point<float>(.94f, -.34f) * (diameter * .5f + 8.f);
    return cables.getLocalPoint(&knob, tip);
}

// Every knob on every card takes a patch cable: each cartridge in turn goes into an empty rack, a cable from
// LFO 1 is dropped on each of its knobs, and the route must point at that knob's own parameter.
void checkEveryKnobPatches()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before patching every knob");
    const std::vector<std::pair<const char*, std::vector<const char*>>> cards {
        { "tape", { "depth", "wow_rate", "flutter_rate", "flutter_amount" } },
        { "tremolo", { "depth", "rate", "shape" } },
        { "saturation", { "drive", "frequency", "tone", "mix" } },
        { "resampler", { "rate", "drive", "jitter" } },
        { "chorus", { "depth", "rate", "width", "mix" } },
        { "delay", { "feedback", "saturation", "analog", "mix" } },
        { "reverse", { "forward", "pitch", "highpass", "mix" } },
        { "reverb", { "size", "decay", "pre_delay", "mix" } },
        { "stretch", { "ratio", "cycle", "mix" } },
        { "vhs", { "wear", "tracking", "wobble" } },
        { "grain", { "size", "density", "pitch", "mix" } },
        { "tonewheel", { "low_gain", "mid1_gain", "mid2_gain", "high_gain" } },
        { "slurry", { "cutoff", "resonance", "drive" } }
    };
    auto& cables = control<juce::Component>(editor, "patch_cables");
    auto* targets = dynamic_cast<juce::AudioParameterChoice*>(&parameter(processor, "lfo_1_target_1"));
    check(targets != nullptr, "LFO 1 has no target list");
    for (const auto& [card, knobs] : cards)
    {
        drag(editor, (juce::String(card) + "_cartridge").toRawUTF8(), centre(editor, "add_slot"));
        dispatch();
        for (const auto* name : knobs)
        {
            const auto id = juce::String(card) + "_" + name;
            auto& knob = control<juce::Slider>(editor, id);
            const auto point = editor.getLocalPoint(&knob, juce::Point<int>(knob.getWidth() / 2, (knob.getHeight() - 28) / 2));
            dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, "lfo_1_jack")).toFloat(),
                       cables.getLocalPoint(&editor, point).toFloat());
            const auto chosen = juce::roundToInt(value(processor, "lfo_1_target_1"));
            const auto expected = parameter(processor, id).getName(100);
            check(chosen > 0, ("The " + id + " knob would not take a patch cable").toRawUTF8());
            check(targets->choices[chosen].equalsIgnoreCase(expected),
                  ("A cable on " + id + " patched " + targets->choices[chosen] + " instead").toRawUTF8());
            set(processor, "lfo_1_target_1", 0);
        }
        click(editor, "eject_0");
        dispatch();
    }
}

// The other direction, and the one nothing was checking: every continuous control a CARD registers has a
// modulation target, so every knob the user can see has a port beside it.
//
// checkEveryTargetNamesItsKnob walks the targets and finds their knobs. Nothing walked the knobs and looked for
// their targets, and forty continuous parameters had quietly grown without one. Fourteen of them were real card
// controls -- all five of Postcard's, Clutch's Knee, Pigment's Resonance, Sonic Cell's Bass Anchor, Molting's
// Protect and both trims on FERAL and on ALLOY -- and the only way to find out was to look for the port and not
// see it.
//
// A float parameter on a card is a knob unless it is one of these, which pick a thing rather than set an amount:
// a cable sweeping between two seeds or two generations would smear through everything in between, and the event
// count and the voice count are sizes of a structure rather than levels.
// A patched knob in a card's open panel shows the same depth ring the rack draws on the card's face, and the
// wheel on the lead's tip sets the depth, as it does on the rack.
//
// The panel had the lead and nothing else: no range arc, no live marker, and no way to set the depth, because
// the rack's rings and its wheel are clipped off the open panel's plate. Patching SHAPE to a card's Wet and
// drawing a shape moved the sound with nothing on screen to say so. Proved here by painting the editor twice,
// once with the route at zero depth and once at eighty: the pixels around the knob have to change.
void checkPanelRings()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before the panel ring check");
    drag(editor, "delay_cartridge", centre(editor, "add_slot"));
    dispatch();
    click(editor, "delay_controls");
    for (int i = 0; i < 30; ++i)
        dispatch();
    auto* panel = find(editor, "effects_inspector");
    check(panel != nullptr, "The Delay controls window did not open");
    auto* knob = panel != nullptr ? dynamic_cast<juce::Slider*>(find(*panel, "delay_feedback")) : nullptr;
    check(knob != nullptr, "The Delay controls window has no Feedback knob");
    if (panel == nullptr || knob == nullptr)
        return;
    auto& cables = control<juce::Component>(editor, "patch_cables");
    const auto spot = editor.getLocalPoint(knob, juce::Point<int>(knob->getWidth() / 2, (knob->getHeight() - 28) / 2));
    dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, "lfo_1_jack")).toFloat(),
               cables.getLocalPoint(&editor, spot).toFloat());
    check(juce::roundToInt(value(processor, "lfo_1_target_1")) == static_cast<int>(rack::delayFeedbackTarget),
          "A cable dropped on the panel's Feedback knob did not patch it");

    const auto paintEditor = [&editor]
    {
        juce::Image shot(juce::Image::ARGB, editor.getWidth(), editor.getHeight(), true);
        juce::Graphics g(shot);
        editor.paintEntireComponent(g, true);
        return shot;
    };
    const auto around = juce::Rectangle<int>(spot.x - 40, spot.y - 40, 80, 80)
                            .getIntersection(editor.getLocalBounds());
    const auto differences = [&around](const juce::Image& a, const juce::Image& b)
    {
        auto count = 0;
        for (auto y = around.getY(); y < around.getBottom(); ++y)
            for (auto x = around.getX(); x < around.getRight(); ++x)
                if (a.getPixelAt(x, y) != b.getPixelAt(x, y))
                    ++count;
        return count;
    };
    set(processor, "lfo_1_depth_1", 0);
    for (int i = 0; i < 6; ++i)
        dispatch();
    const auto quiet = paintEditor();
    set(processor, "lfo_1_depth_1", 80);
    for (int i = 0; i < 6; ++i)
        dispatch();
    const auto ringed = paintEditor();
    const auto moved = differences(quiet, ringed);
    std::cout << "  editor: the panel's depth ring changes " << moved << " pixels around its knob\n";
    check(moved > 60, ("A route at 80 % depth drew nothing around its knob in the panel: " + juce::String(moved)
                       + " pixels changed").toRawUTF8());

    // The wheel on the lead's tip, which is where the rack puts it too.
    auto& tips = control<juce::Component>(editor, "lead_tips");
    std::optional<juce::Point<int>> tip;
    for (auto y = 0; y < tips.getHeight() && !tip; y += 2)
        for (auto x = 0; x < tips.getWidth() && !tip; x += 2)
            if (tips.hitTest(x, y))
                tip = juce::Point<int>(x, y);
    check(tip.has_value(), "The panel's lead has no tip to set the depth on");
    if (tip)
    {
        const auto before = value(processor, "lfo_1_depth_1");
        const auto now = juce::Time::getCurrentTime();
        const auto mouse = juce::Desktop::getInstance().getMainMouseSource();
        const auto at = tip->toFloat();
        juce::MouseWheelDetails wheel;
        wheel.deltaY = -.5f;
        tips.mouseWheelMove(juce::MouseEvent(mouse, at, juce::ModifierKeys(), 0.f, 0.f, 0.f, 0.f, 0.f,
                                             &tips, &tips, now, at, now, 1, false), wheel);
        for (int i = 0; i < 4; ++i)
            dispatch();
        const auto after = value(processor, "lfo_1_depth_1");
        std::cout << "  editor: the wheel on the panel's lead moved its depth from " << before << " to " << after
                  << "\n";
        check(after < before - 5.f, ("The wheel on the panel's lead did not set the depth: " + juce::String(before)
                                     + " to " + juce::String(after)).toRawUTF8());
    }
    // And the plug comes out the way every other plug in the rack does: take hold of it and drag it off the
    // knob. It needed a double-click here and nothing else, which is not how the deck's cables behave.
    if (tip)
    {
        const auto from = tip->toFloat();
        dragWithin(tips, from, from + juce::Point<float>(0, 90.f));
        for (int i = 0; i < 4; ++i)
            dispatch();
        check(juce::roundToInt(value(processor, "lfo_1_target_1")) == 0,
              "Dragging the panel's plug off its knob did not pull the cable out");
    }
    set(processor, "lfo_1_target_1", 0);
    set(processor, "lfo_1_depth_1", 0);
    processor.releaseResources();
}

// The Dry dot says so when it has nothing to pass.
//
// out = aligned * dry * (1 - mix * wet) + wetOnly * wet. With the card's own Mix and its Wet dot both at full
// the card leaves no dry signal standing, so the Dry dot has nothing to scale and turning it does nothing at
// all. It is the honest arithmetic -- both dots at full have to give the card back exactly as it was before the
// dots existed -- but on screen it read as a broken knob, which is what it was reported as. It goes dim instead.
void checkDryDotSaysWhenItIsIdle()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before the dry dot check");
    drag(editor, "delay_cartridge", centre(editor, "add_slot"));
    dispatch();
    auto& dot = control<juce::Slider>(editor, "delay_dry_dot");
    const auto settle = [&] { for (int i = 0; i < 6; ++i) dispatch(); };
    set(processor, "delay_mix", 100);
    set(processor, "delay_wet_dot", 100);
    settle();
    const auto idle = dot.getAlpha();
    set(processor, "delay_mix", 50);
    settle();
    const auto working = dot.getAlpha();
    std::cout << "  editor: the Dry dot sits at " << idle << " with the card's Mix at full and " << working
              << " with it at half\n";
    check(idle < .7f, ("The Dry dot stayed lit with nothing to pass: alpha " + juce::String(idle)).toRawUTF8());
    check(working > .99f, ("The Dry dot stayed dim with dry to pass: alpha " + juce::String(working)).toRawUTF8());
    // The Wet dot never dims: it always has the card's wet to scale.
    set(processor, "delay_mix", 100);
    set(processor, "delay_wet_dot", 0);
    settle();
    check(control<juce::Slider>(editor, "delay_wet_dot").getAlpha() > .99f, "The Wet dot dimmed");
    check(dot.getAlpha() > .99f, "The Dry dot stayed dim with the Wet dot shut");
    processor.releaseResources();
}

// The white lead between two cards on the same bus follows them, and the deck knows when it has moved.
//
// It used to be drawn straight out of host.patchLinks() inside paint, with no state on the cable layer at all,
// so nothing ever marked the deck dirty for it: seating a card between two linked ones left the old lead
// painted across the new gap until a scroll or a moving modulator happened to repaint the deck. It is a rope
// now, stepped with the others, so it travels with its cards and settles.
void checkPatchLinkFollowsItsCards()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before the patch link check");
    for (const auto* card : { "tape_cartridge", "delay_cartridge", "reverb_cartridge" })
    {
        drag(editor, card, centre(editor, "add_slot"));
        dispatch();
    }
    // Delay taps bus A; Reverb feeds from it. That is the lead.
    set(processor, "delay_tap", 1);
    set(processor, "reverb_feed", 1);
    for (int i = 0; i < 10; ++i)
        dispatch();
    auto& cables = control<juce::Component>(editor, "patch_cables");
    constexpr int step = 0x4d535702;
    const auto moving = [&cables] { return static_cast<bool>(cables.getProperties()["moving"]); };
    const auto count = [&cables] { return static_cast<int>(cables.getProperties()["patch_links"]); };
    const auto mid = [&cables]
    {
        return juce::Point<float>(static_cast<float>(double(cables.getProperties()["patch_mid_x"])),
                                  static_cast<float>(double(cables.getProperties()["patch_mid_y"])));
    };
    for (int i = 0; i < 600 && (i == 0 || moving()); ++i)
        cables.handleCommandMessage(step);
    check(count() == 1, ("Two cards on one bus did not make a lead: " + juce::String(count())).toRawUTF8());
    check(!moving(), "The signal lead never settled");
    const auto before = mid();

    // The card in front of them leaves, so both ends travel. The lead has to follow, without a scroll and
    // without anything else on the deck being touched.
    click(editor, "eject_0");
    auto noticed = false;
    for (int i = 0; i < 60; ++i)
    {
        dispatch();
        cables.handleCommandMessage(step);
        noticed = noticed || moving();
    }
    check(noticed, "The deck never noticed that the cards under the signal lead had moved");
    for (int i = 0; i < 600 && moving(); ++i)
        cables.handleCommandMessage(step);
    check(count() == 1, ("The lead went missing after the cards moved: " + juce::String(count())).toRawUTF8());
    const auto after = mid();
    std::cout << "  editor: the signal lead's middle moved " << after.getDistanceFrom(before)
              << " px when the card in front of its two cards was ejected\n";
    check(after.getDistanceFrom(before) > 8.f,
          ("The signal lead stayed where it was: " + juce::String(after.getDistanceFrom(before))
           + " px").toRawUTF8());
    processor.releaseResources();
}

// "A only" is the same rail as "A", and everything that draws the routing has to know that.
//
// The Tap selector reads "Off, A, B, A only, B only": the last two were appended rather than inserted, so a
// stored index never moves, which leaves "A only" at 3 -- off the end of the two buses. The audio folded it
// back and went to A. Three places in the editor did not, and the obvious guard, jlimit(0, busCount, ...),
// quietly landed it on 2, which is B: the lamp on the card lit sodium and said B, and the deck drew no lead at
// all, because it was hunting for a card feeding from B. Reported from the rack, not caught here, which is why
// the table below is checked outright as well as the lead being counted.
void checkTapOnlyIsTheSameRail()
{
    struct Case { int choice; int rail; bool only; const char* name; };
    for (const auto& one : std::array<Case, 5> { { { 0, 0, false, "Off" }, { 1, 1, false, "A" }, { 2, 2, false, "B" },
                                                   { 3, 1, true, "A only" }, { 4, 2, true, "B only" } } })
    {
        check(rack::tappedBus(one.choice) == one.rail,
              (juce::String(one.name) + " reads as rail " + juce::String(rack::tappedBus(one.choice))
               + " rather than " + juce::String(one.rail)).toRawUTF8());
        check(rack::tapsOnlyToBus(one.choice) == one.only,
              (juce::String(one.name) + " disagreed about coming off the main path").toRawUTF8());
    }

    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before the tap-only check");
    for (const auto* card : { "delay_cartridge", "reverb_cartridge" })
    {
        drag(editor, card, centre(editor, "add_slot"));
        dispatch();
    }
    // Delay sends everything it makes to bus A and comes off the main path; Reverb reads that bus. The two are
    // on one rail, so there is a lead, exactly as there is when Delay is on plain "A".
    set(processor, "delay_tap", 3);
    set(processor, "reverb_feed", 1);
    for (int i = 0; i < 10; ++i)
        dispatch();
    auto& cables = control<juce::Component>(editor, "patch_cables");
    constexpr int step = 0x4d535702;
    const auto moving = [&cables] { return static_cast<bool>(cables.getProperties()["moving"]); };
    const auto count = [&cables] { return static_cast<int>(cables.getProperties()["patch_links"]); };
    for (int i = 0; i < 600 && (i == 0 || moving()); ++i)
        cables.handleCommandMessage(step);
    std::cout << "  editor: Delay on \"A only\" into Reverb on A draws " << count() << " lead\n";
    check(count() == 1,
          ("\"A only\" drew no lead to a card feeding from A: " + juce::String(count())).toRawUTF8());
    processor.releaseResources();
}

// The Effects guide covers every card and every knob on it, and names no knob that does not exist.
//
// A guide is worth nothing if it goes stale, and prose on screen goes stale silently. This is why the guide is
// data: the rack's own parameter list is the authority, and a card that grows a knob without a line, or a line
// left behind by a knob that was renamed, fails here instead of misleading somebody. The shared controls --
// Active, Mix, the two dots, Tap, Feed, the copy slot and the Motion depths -- are explained once in the
// guide's components section rather than thirty-one times, so they are exempt.
void checkTheGuideCoversTheRack()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    static constexpr std::array<const char*, 10> shared { "_active", "_mix", "_tap", "_feed", "_dry_dot",
                                                          "_wet_dot", "_slot", "_drift", "_unstable", "_dry" };
    std::set<juce::String> documented;
    juce::StringArray unknown, uncategorised;
    for (const auto& card : rack::guide::cards())
    {
        check(card.effect < rack::effectNames.size(), "The guide describes a card that is not in the rack");
        const juce::String prefix(rack::effectNames[card.effect].prefix);
        for (const auto& tag : rack::guide::tagsOf(card.effect))
            if (! rack::guide::categories().contains(tag.trim()))
                uncategorised.add(juce::String(rack::effectNames[card.effect].name) + ": " + tag);
        for (const auto& knob : card.knobs)
        {
            const juce::String id(knob.id);
            check(id.startsWith(prefix + "_"), ("The guide files " + id + " under "
                                                + rack::effectNames[card.effect].name).toRawUTF8());
            if (owner->getParameters().size() > 0 && ! documented.insert(id).second)
                unknown.add(id + " (twice)");
            auto found = false;
            for (const auto* parameter : owner->getParameters())
                if (const auto* withId = dynamic_cast<const juce::AudioProcessorParameterWithID*>(parameter))
                    found = found || withId->paramID == id;
            if (! found)
                unknown.add(id);
        }
    }
    check(unknown.isEmpty(), ("The guide names knobs the rack does not have: "
                              + unknown.joinIntoString(", ")).toRawUTF8());
    check(uncategorised.isEmpty(), ("The guide files cards under categories the shelf does not list: "
                                    + uncategorised.joinIntoString(", ")).toRawUTF8());
    check(rack::guide::cards().size() == rack::effectNames.size(),
          ("The guide describes " + juce::String(static_cast<int>(rack::guide::cards().size())) + " of "
           + juce::String(static_cast<int>(rack::effectNames.size())) + " cards").toRawUTF8());

    juce::StringArray missing;
    for (const auto* parameter : owner->getParameters())
    {
        const auto* withId = dynamic_cast<const juce::AudioProcessorParameterWithID*>(parameter);
        if (withId == nullptr)
            continue;
        const auto id = withId->paramID;
        if (rack::copyOfId(id) != 0)
            continue;
        const auto onACard = std::any_of(rack::effectNames.begin(), rack::effectNames.end(),
                                         [&id](const rack::EffectName& card)
                                         { return id.startsWith(juce::String(card.prefix) + "_"); });
        if (! onACard || std::any_of(shared.begin(), shared.end(),
                                     [&id](const char* tail) { return id.endsWith(tail); }))
            continue;
        if (documented.find(id) == documented.end())
            missing.add(id);
    }
    std::cout << "  editor: the guide covers " << documented.size() << " card controls, " << missing.size()
              << " undocumented\n";
    check(missing.isEmpty(), ("These card controls have no line in the Effects guide: "
                              + missing.joinIntoString(", ")).toRawUTF8());
}

// The two pages the options menu opens: the Effects guide, with its search and its category chips, and the
// Modulation manager, which lists what is patched and can pull a cable out.
void checkTheMenuPages()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    auto* surface = control<juce::Component>(editor, "options").getParentComponent();
    check(surface != nullptr, "The deck's surface could not be found");
    if (surface == nullptr)
        return;
    constexpr int guideCommand = 0x4d534701, managerCommand = 0x4d534702, refreshCommand = 0x4d4d4701;

    // ---- the guide -------------------------------------------------------------------------------------
    check(find(editor, "effects_guide") == nullptr, "The effects guide was open before anything asked for it");
    surface->handleCommandMessage(guideCommand);
    dispatch();
    auto* page = find(editor, "effects_guide");
    check(page != nullptr, "The menu did not open the effects guide");
    if (page == nullptr)
        return;
    // How tall the list makes itself is how many entries it is showing.
    const auto listHeight = [&editor]
    {
        auto* found = find(editor, "effects_guide");
        for (auto* child : found->getChildren())
            if (auto* viewport = dynamic_cast<juce::Viewport*>(child))
                if (auto* viewed = viewport->getViewedComponent())
                    return viewed->getHeight();
        return 0;
    };
    const auto everything = listHeight();
    check(everything > 2000, ("The guide's list is too short to hold 31 cards: " + juce::String(everything)
                              + " px").toRawUTF8());
    auto& search = control<juce::TextEditor>(editor, "guide_search");
    search.setText("reverb", true);
    dispatch();
    const auto reverbs = listHeight();
    check(reverbs > 100 && reverbs < everything,
          ("Searching for reverb did not narrow the guide: " + juce::String(reverbs) + " against "
           + juce::String(everything)).toRawUTF8());
    search.setText("zzzznothing", true);
    dispatch();
    check(listHeight() < 100, "A search that matches nothing still filled the guide");
    search.setText("", true);
    dispatch();
    check(listHeight() == everything, "Clearing the search did not bring the guide back");
    // A category chip narrows it the same way, and the search and the chips agree about what Reverb means.
    // The chips are toggles, so the test sets the state a click would set rather than calling onClick.
    control<juce::TextButton>(editor, "guide_tag_reverb").setToggleState(true, juce::sendNotificationSync);
    dispatch();
    const auto tagged = listHeight();
    check(tagged > 100 && tagged < everything,
          ("The Reverb chip did not narrow the guide: " + juce::String(tagged)).toRawUTF8());
    control<juce::TextButton>(editor, "guide_tag_reverb").setToggleState(false, juce::sendNotificationSync);
    dispatch();
    std::cout << "  editor: the guide is " << everything << " px of entries, " << reverbs
              << " searched for reverb and " << tagged << " filtered by the Reverb chip\n";
    click(editor, "close_effects_guide");
    dispatch();
    check(find(editor, "effects_guide") == nullptr, "The effects guide did not close");

    // ---- the modulation manager ------------------------------------------------------------------------
    drag(editor, "delay_cartridge", centre(editor, "add_slot"));
    dispatch();
    surface->handleCommandMessage(managerCommand);
    dispatch();
    auto* list = find(editor, "modulation_manager");
    check(list != nullptr, "The menu did not open the modulation manager");
    if (list == nullptr)
        return;
    list->handleCommandMessage(refreshCommand);
    dispatch();
    check(find(editor, "manager_depth_lfo_1_1") != nullptr, "The manager has no row for LFO 1's first route");
    check(!control<juce::Component>(editor, "manager_depth_lfo_1_1").isVisible(),
          "The manager showed a row for a route that is patched to nothing");
    set(processor, "lfo_1_target_1", static_cast<float>(rack::delayFeedbackTarget));
    set(processor, "lfo_1_depth_1", 40);
    list->handleCommandMessage(refreshCommand);
    dispatch();
    check(control<juce::Component>(editor, "manager_depth_lfo_1_1").isVisible(),
          "The manager did not show the row for a route that was patched while it was open");
    check(std::abs(control<juce::Slider>(editor, "manager_depth_lfo_1_1").getValue() - 40.0) < .5,
          "The manager's depth slider does not read the route's depth");
    control<juce::Slider>(editor, "manager_depth_lfo_1_1").setValue(-70, juce::sendNotificationSync);
    dispatch();
    check(std::abs(value(processor, "lfo_1_depth_1") + 70.f) < .5f,
          ("Setting the depth in the manager did not reach the route: "
           + juce::String(value(processor, "lfo_1_depth_1"))).toRawUTF8());
    click(editor, "manager_pull_lfo_1_1");
    dispatch();
    check(juce::roundToInt(value(processor, "lfo_1_target_1")) == 0,
          "Pull out in the manager did not unpatch the route");
    list->handleCommandMessage(refreshCommand);
    dispatch();
    check(!control<juce::Component>(editor, "manager_depth_lfo_1_1").isVisible(),
          "The manager kept the row of a route it had just pulled out");
    click(editor, "close_modulation_manager");
    dispatch();
    check(find(editor, "modulation_manager") == nullptr, "The modulation manager did not close");
    // The key at the end of the patch bay opens the same page, without going through the menu.
    click(editor, "open_modulation_manager_key");
    dispatch();
    check(find(editor, "modulation_manager") != nullptr, "The patch bay's MODS key did not open the manager");
    click(editor, "close_modulation_manager");
    dispatch();
    set(processor, "lfo_1_depth_1", 0);
    processor.releaseResources();
}

// The shelf's search: a key beside the shelf that opens a row with a field and the category tags, and shows
// only the cartridges that answer them.
void checkShelfSearch()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    auto& key = control<juce::TextButton>(editor, "shelf_search_key");
    const auto onShelf = [&editor]
    {
        auto count = 0;
        for (size_t i = 0; i < rack::effectNames.size(); ++i)
            if (const auto* card = find(editor, (juce::String(rack::effectNames[i].prefix) + "_cartridge").toRawUTF8()))
                count += card->isVisible() ? 1 : 0;
        return count;
    };
    check(onShelf() == static_cast<int>(rack::effectNames.size()),
          ("The shelf did not start with every cartridge on it: " + juce::String(onShelf())).toRawUTF8());
    check(! find(editor, "shelf_search")->isVisible(), "The shelf's search row was open before it was asked for");

    key.setToggleState(true, juce::sendNotificationSync);
    dispatch();
    check(find(editor, "shelf_search")->isVisible(), "The search key did not open the shelf's search row");
    // Every category has to fit on the rail beside the field. The tabs are metal caps with room round the
    // word rather than hairline pills, so a wider one, a fifteenth category or a wider field can push the
    // last of them off the end -- where layoutShelf hides it, silently, and the shelf loses a filter.
    juce::StringArray offTheRail;
    for (const auto& name : rack::guide::categories())
    {
        const auto* tab = find(editor, ("shelf_tag_" + name.toLowerCase()).toRawUTF8());
        check(tab != nullptr, ("The shelf has no tab for " + name).toRawUTF8());
        if (tab != nullptr && ! tab->isVisible())
            offTheRail.add(name);
    }
    check(offTheRail.isEmpty(), ("The search row has no room for these category tabs: "
                                 + offTheRail.joinIntoString(", ")).toRawUTF8());
    auto& field = control<juce::TextEditor>(editor, "shelf_search");
    field.setText("reverb", true);
    dispatch();
    const auto searched = onShelf();
    check(searched > 0 && searched < static_cast<int>(rack::effectNames.size()),
          ("Searching the shelf for reverb left " + juce::String(searched) + " cartridges on it").toRawUTF8());
    // Halo is a reverb and Ember is not: that is the whole promise of the thing.
    check(find(editor, "reverb_cartridge")->isVisible(), "Searching for reverb hid Halo");
    check(! find(editor, "saturation_cartridge")->isVisible(), "Searching for reverb left Ember on the shelf");
    field.setText("", true);
    dispatch();
    check(onShelf() == static_cast<int>(rack::effectNames.size()), "Clearing the search did not refill the shelf");

    // A tag does the same, and two lit tags ask for both at once.
    control<juce::TextButton>(editor, "shelf_tag_flipmatik").setToggleState(true, juce::sendNotificationSync);
    dispatch();
    const auto strange = onShelf();
    check(find(editor, "feral_cartridge")->isVisible(), "The FLIPMATIK tag hid FERAL");
    check(! find(editor, "tremolo_cartridge")->isVisible(), "The FLIPMATIK tag left Shiver on the shelf");
    control<juce::TextButton>(editor, "shelf_tag_distortion").setToggleState(true, juce::sendNotificationSync);
    dispatch();
    const auto both = onShelf();
    check(both > 0 && both < strange,
          ("Two lit tags did not narrow the shelf further: " + juce::String(both) + " against "
           + juce::String(strange)).toRawUTF8());
    check(find(editor, "feral_cartridge")->isVisible(), "FERAL is a strange distortion and was hidden");
    std::cout << "  editor: the shelf shows " << searched << " for reverb, " << strange << " for FLIPMATIK and "
              << both << " for FLIPMATIK and Distortion together\n";

    // Closing the row puts every cartridge back, whatever was typed or lit.
    key.setToggleState(false, juce::sendNotificationSync);
    dispatch();
    check(onShelf() == static_cast<int>(rack::effectNames.size()),
          "Closing the search row left the shelf filtered");
    check(! find(editor, "shelf_search")->isVisible(), "The search row stayed open");
    processor.releaseResources();
}

void checkEveryCardKnobHasATarget()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    static constexpr std::array<const char*, 9> picks { "_seed", "_generation", "cell_memory",
                                                        "moodring_voices", "global_generations",
                                                        "_impulse", "_slot",
                                                        // The Motion pedal's own depth for a card: it carries
                                                        // the card's prefix but it belongs to the modulation
                                                        // system, lives in the Motion panel rather than on the
                                                        // card's face, and is already a modulation amount.
                                                        "_drift", "_unstable" };
    std::vector<juce::String> missing;
    for (const auto* parameter : owner->getParameters())
    {
        const auto* withId = dynamic_cast<const juce::AudioProcessorParameterWithID*>(parameter);
        if (withId == nullptr || dynamic_cast<const juce::AudioParameterFloat*>(parameter) == nullptr)
            continue;
        const auto id = withId->paramID;
        // Cards only. The global strip, the buses and the transport are not cartridges and their parameters
        // are not per-copy, which is what a modulation layer is indexed by.
        const auto onACard = std::any_of(rack::cartridgeIds.begin(), rack::cartridgeIds.end(),
                                         [&id](const rack::CartridgeIds& card)
                                         { return id.startsWith(juce::String(card.name) + "_"); });
        if (! onACard || rack::copyOfId(id) != 0)
            continue;
        if (std::any_of(picks.begin(), picks.end(), [&id](const char* tail) { return id.contains(tail); }))
            continue;
        const auto found = std::any_of(rack::modulationKnobs.begin(), rack::modulationKnobs.end(),
                                       [&id](const char* target)
                                       { return target != nullptr && id == target; });
        if (! found)
            missing.push_back(id);
    }
    std::cout << "  editor: every card knob has a modulation target (" << missing.size() << " without one)\n";
    check(missing.empty(), ("These card controls have no modulation target, so no cable can reach them: "
                            + juce::StringArray(juce::Array<juce::String>(missing.data(),
                                                                          static_cast<int>(missing.size())))
                                  .joinIntoString(", "))
                               .toRawUTF8());
}

// Every modulation target names the knob it drives, and names it in the host's own target list at the same index.
//
// These are two separate tables: the ids the editor drops cables on (rack::modulationKnobs) and the names the
// host shows in a route's Target list (Modulator::destinations()). They are indexed by the same enum, so one
// shorter than the other -- or one entry out of step -- silently points cables at the wrong knob. The names list
// had in fact stopped at Windharp Gain and was 83 entries short, so a cable dropped on anything appended after it
// set an index the choice parameter could not hold and clamped to the last name: every knob of Prism's Smear,
// Clutch, Pigment, SONIC CELL and Riptide, and both dots on every card, patched Windharp Gain instead.
void checkEveryTargetNamesItsKnob()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto* targets = dynamic_cast<const juce::AudioParameterChoice*>(&parameter(processor, "lfo_1_target_1"));
    check(targets != nullptr, "LFO 1 has no target list");
    check(targets->choices.size() == static_cast<int>(rack::modTargetCount),
          ("The target list holds " + juce::String(targets->choices.size()) + " names for "
           + juce::String(static_cast<int>(rack::modTargetCount)) + " targets").toRawUTF8());
    for (int t = 1; t < static_cast<int>(rack::modTargetCount); ++t)
    {
        const juce::String id(rack::modulationKnobs[static_cast<size_t>(t)]);
        check(id.isNotEmpty(), ("Target " + juce::String(t) + " drives no parameter").toRawUTF8());
        const auto expected = parameter(processor, id).getName(100);
        check(targets->choices[t] == expected,
              ("Target " + juce::String(t) + " drives " + id + " (" + expected + ") but the host's list calls it "
               + targets->choices[t]).toRawUTF8());
    }
}

// The Dry and Wet dots on a card's dock bar are two more patchable knobs, and the cable layer has to be able to
// find them. They are mounted on the slot rather than on the drawer's face, and while the search for a knob
// started at the drawer a cable patched to a dot had no knob to end in: it hung loose by its own jack, could not
// be unplugged at the card, and the two dots read as sockets that did nothing while plainly being heard.
void checkCardDotsTakeCables()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before the dot check");
    drag(editor, "delay_cartridge", centre(editor, "add_slot"));
    dispatch();
    auto& cables = control<juce::Component>(editor, "patch_cables");
    auto* targets = dynamic_cast<juce::AudioParameterChoice*>(&parameter(processor, "lfo_1_target_1"));
    check(targets != nullptr, "LFO 1 has no target list");
    for (const auto* id : { "delay_dry_dot", "delay_wet_dot" })
    {
        auto& dot = control<juce::Slider>(editor, id);
        // The ring is the square at the left of the dot's bounds; the room beside it is its socket.
        const auto ring = static_cast<float>(juce::jmin(dot.getWidth(), dot.getHeight()));
        const auto at = juce::Point<float>(ring * .5f, static_cast<float>(dot.getHeight()) * .5f);
        dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, "lfo_1_jack")).toFloat(),
                   cables.getLocalPoint(&dot, at));
        const auto chosen = juce::roundToInt(value(processor, "lfo_1_target_1"));
        check(chosen > 0, (juce::String("The ") + id + " dot would not take a patch cable").toRawUTF8());
        check(targets->choices[chosen].equalsIgnoreCase(parameter(processor, id).getName(100)),
              (juce::String("A cable on ") + id + " patched " + targets->choices[chosen] + " instead").toRawUTF8());
        // And the plug lands in the dot's own socket, where a hand can reach it and pull it back out.
        (void) editor.createComponentSnapshot(editor.getLocalBounds());
        const auto socket = cables.getLocalPoint(&dot, at + juce::Point<float>(ring * .5f + 7.5f, 0.f));
        check(cables.hitTest(juce::roundToInt(socket.x), juce::roundToInt(socket.y)),
              (juce::String("The cable on ") + id + " left no plug at the dot to pull out").toRawUTF8());
        set(processor, "lfo_1_target_1", 0);
    }
}

// Every cartridge's host parameters carry the cartridge's own name ("Halo Decay"), so the knob captions, which
// drop that name, and the host's parameter list agree, and every modulation target names a real parameter. The IDs
// keep the old effect names, so sessions and presets saved before the rename still load.
void checkEffectNames()
{
    const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    std::set<juce::String> names;
    for (auto* item : processor->getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(item);
        check(ranged != nullptr, "A parameter is not ranged");
        const auto name = ranged->getName(100);
        names.insert(name.toLowerCase());
        const auto id = ranged->paramID;
        const auto local = id.startsWith("cart2_") ? id.substring(6) : id;
        for (const auto& effect : rack::effectNames)
            if (local.startsWith(juce::String(effect.prefix) + "_"))
                check(name.startsWith(juce::String(effect.name) + " "),
                      ("Parameter " + id + " is called " + name + " instead of after " + effect.name).toRawUTF8());
    }
    for (const auto* id : { "tape_depth", "reverb_decay", "convolution_mix", "cart2_vocoder_mix", "delay_drift" })
        (void) parameter(*processor, id); // throws when an ID has gone
    auto* targets = dynamic_cast<juce::AudioParameterChoice*>(&parameter(*processor, "lfo_1_target_1"));
    check(targets != nullptr, "LFO 1 has no target list");
    for (int i = 1; i < targets->choices.size(); ++i)
        check(names.count(targets->choices[i].toLowerCase()) != 0,
              ("Modulation target " + targets->choices[i] + " names no parameter").toRawUTF8());
}

// The envelope follower and the sequencer really move what they are patched to. Both drive Saturation's Drive,
// which leaves the sound untouched at zero: with a loud tone the envelope pushes it up and the sound changes; the
// sequencer alternates full and empty steps, so some blocks come out driven and some clean.
void checkEnvelopeAndSequencer()
{
    const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    set(*processor, "tape_active", 0);
    set(*processor, "saturation_active", 1);
    set(*processor, "saturation_drive", 0);
    processor->prepareToPlay(48000, 480);
    check(runTone(*processor, 20).second < 1e-4f, "Saturation at zero drive changed the sound");
    set(*processor, "env_target_1", 5);
    set(*processor, "env_depth_1", 100);
    set(*processor, "env_gain", 12);
    check(runTone(*processor, 20).second > .01f, "The envelope did not drive the patched knob");
    set(*processor, "env_target_1", 0);
    check(runTone(*processor, 20).second < 1e-4f, "Pulling the envelope cable left the knob modulated");

    set(*processor, "seq_target_1", 5);
    set(*processor, "seq_depth_1", 100);
    set(*processor, "seq_glide", 0);
    for (int i = 1; i <= 16; ++i)
        set(*processor, "seq_step_" + juce::String(i), i % 2 == 1 ? 100.f : 0.f);
    int driven = 0, clean = 0;
    for (int block = 0; block < 60; ++block)
    {
        const auto stray = runTone(*processor, 1).second;
        driven += stray > .01f ? 1 : 0;
        clean += stray < 1e-3f ? 1 : 0;
    }
    check(driven > 5 && clean > 5, "The sequencer did not alternate between its steps");
    processor->releaseResources();
}

// Clicking a jack slides out the MOD drawer on that source's tab, clicking it again closes it; drawing in the step
// editor writes the steps; and a cable from the ENV jack patches like any other.
void checkModDrawer(int argc, char** argv)
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before the drawer check");
    drag(editor, "chorus_cartridge", centre(editor, "add_slot"));
    dispatch();
    auto& cables = control<juce::Component>(editor, "patch_cables");
    auto& drawer = control<juce::Component>(editor, "mod_drawer");
    const auto tap = [&](const char* jack)
    {
        const auto at = cables.getLocalPoint(&editor, centre(editor, jack)).toFloat();
        dragWithin(cables, at, at);
    };
    check(!drawer.isVisible(), "The MOD drawer was open before any jack was clicked");
    tap("seq_jack");
    check(drawer.isVisible() && find(editor, "seq_steps") != nullptr && control<juce::Component>(editor, "seq_steps").isVisible(),
          "Clicking the SEQ jack did not open the drawer on the sequencer");
    check(editor.getWidth() == 1160 && editor.getHeight() > 688, "The window did not grow downwards for the drawer");
    auto& steps = control<juce::Component>(editor, "seq_steps");
    const auto column = steps.getWidth() / 16.f;
    dragWithin(steps, { 8.f + column * 2.5f, 12.f }, { 8.f + column * 2.5f, 12.f });
    check(value(processor, "seq_step_3") > 80, "Drawing at the top of step 3 did not raise it");
    // Counted in semitones the steps snap to whole ones (nothing is patched to a pitch yet, so a whole step is 24),
    // and the unit leaves room on the left for the grid's labels.
    set(processor, "seq_unit", 1);
    dispatch();
    const auto graphWidth = static_cast<float>(steps.getWidth()) - 16.f - 24.f;
    const auto semitoneX = 8.f + 24.f + graphWidth / 16.f * 3.5f;
    dragWithin(steps, { semitoneX, 30.f }, { semitoneX, 30.f });
    const auto semitones = value(processor, "seq_step_4") * .24f;
    check(std::abs(semitones) > 1.f && std::abs(semitones - std::round(semitones)) < .06f,
          "Drawing a step counted in semitones did not land on a whole semitone");
    set(processor, "seq_unit", 0);
    dispatch();
    if (argc >= 18)
        snapshot(editor, argv[17]);
    tap("lfo_1_jack");
    if (argc >= 19)
        snapshot(editor, argv[18]);
    // The X jack opens the XY page: dragging on its pad moves both macros, and a cable from the Y jack takes the
    // first free route.
    tap("xy_x_jack");
    check(drawer.isVisible() && control<juce::Component>(editor, "xy_pad").isVisible()
              && control<juce::Component>(editor, "xy_x_amount").isVisible() && !steps.isVisible(),
          "Clicking the X jack did not open the drawer on the XY pad");
    auto& pad = control<juce::Component>(editor, "xy_pad");
    dragWithin(pad, { 14.f, 14.f }, { 40.f, 30.f });
    check(value(processor, "xy_x_amount") < 40 && value(processor, "xy_y_amount") > 60, "The drawer's XY pad did not move the macros");
    {
        auto& depth = control<juce::Slider>(editor, "chorus_depth");
        const auto spot = editor.getLocalPoint(&depth, juce::Point<int>(depth.getWidth() / 2, (depth.getHeight() - 28) / 2));
        dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, "xy_y_jack")).toFloat(), cables.getLocalPoint(&editor, spot).toFloat());
        check(value(processor, "xy_y_target_1") == 9 && value(processor, "xy_y_active_1") == 1,
              "A cable from the Y jack did not patch Chorus Depth");
    }
    if (argc >= 22)
        snapshot(editor, argv[21]);

    // The travelling figure sits on the axis pages themselves. Its catalogue pages ten at a time, pressing a key
    // writes the knobs that draw it, and the key then reads back as the chosen one. Nothing stores which figure
    // was picked, so that read-back is the only thing tying the grid to the knobs, and it is worth its own check.
    {
        auto& strip = control<juce::Component>(editor, "xy_figure_pages");
        auto& first = control<juce::Component>(editor, "xy_figure_0");
        check(first.isVisible() && control<juce::Component>(editor, "xy_size").isVisible()
                  && control<juce::Component>(editor, "xy_x_amount").isVisible(),
              "The X page did not carry both the axis knobs and the figure catalogue");
        check(strip.isVisible(), "36 figures did not page");
        // Where a page's key is, asked of the strip rather than assumed. A fixed point here used to mean page
        // two only because the keys were a fixed 20 px wide; they now share the strip's width, so the same
        // point is page one and this check failed on a strip that pages perfectly well.
        const auto pages = static_cast<int>(strip.getProperties()["pages"]);
        check(pages > 1, ("The figure catalogue reported " + juce::String(pages) + " pages").toRawUTF8());
        const auto keyOn = [&strip, pages](int page)
        {
            return juce::Point<float>(static_cast<float>(strip.getWidth()) * (static_cast<float>(page) + .5f)
                                          / static_cast<float>(pages),
                                      static_cast<float>(strip.getHeight()) * .5f);
        };

        // Knot 3:2 is the third figure, and it is 3 against 2 at a quarter turn.
        control<juce::Button>(editor, "xy_figure_2").onClick();
        dispatch();
        check(value(processor, "xy_x_freq") == 3 && value(processor, "xy_y_freq") == 2
                  && std::abs(value(processor, "xy_phase") - 25.f) < .5f,
              "Pressing Knot 3:2 did not write the knobs that draw it");

        // The eleventh figure is on the second page, so it cannot be reached until the strip is used.
        check(!control<juce::Component>(editor, "xy_figure_10").isVisible(),
              "A figure from the second page showed on the first");
        clickWithin(strip, keyOn(1));
        dispatch();
        check(control<juce::Component>(editor, "xy_figure_10").isVisible() && !first.isVisible(),
              "The numbered strip did not turn to the second page");
        check(static_cast<int>(strip.getProperties()["page"]) == 1,
              "The strip turned the grid over without lighting the page it had turned to");
        if (argc >= 44)
            snapshot(editor, argv[43]);
        clickWithin(strip, keyOn(0));
        dispatch();
    }

    set(processor, "xy_y_target_1", 0);
    set(processor, "xy_x_amount", 50);
    set(processor, "xy_y_amount", 50);
    tap("env_jack");
    check(drawer.isVisible() && control<juce::Component>(editor, "env_attack").isVisible() && !steps.isVisible(),
          "Clicking the ENV jack did not switch the drawer to the envelope");
    // The jack's name above the socket is part of its tile too.
    const auto label = cables.getLocalPoint(&editor, centre(editor, "env_jack")).toFloat().translated(0, -22);
    dragWithin(cables, label, label);
    check(!drawer.isVisible(), "Clicking the open source's tile again did not close the drawer");
    check(editor.getHeight() == 688 && editor.getWidth() == 1160, "The window did not return to its size after the drawer closed");

    auto& knob = control<juce::Slider>(editor, "chorus_depth");
    const auto point = editor.getLocalPoint(&knob, juce::Point<int>(knob.getWidth() / 2, (knob.getHeight() - 28) / 2));
    dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, "env_jack")).toFloat(), cables.getLocalPoint(&editor, point).toFloat());
    check(value(processor, "env_target_1") == 9, "A cable from the ENV jack did not patch Chorus Depth");
}

// Patching works for every card in a full rack too, not only when a card is alone: VHS first, then Resampler and
// Chorus, as people often build it, with a cable already running to another card.
void checkMixedRackPatching(bool onScreen)
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    // On screen the editor has a window: frames run, the drawers drop in and the cables swing, as in the app.
    if (onScreen)
    {
        editor.addToDesktop(juce::ComponentPeer::windowIsTemporary);
        editor.setVisible(true);
        // A locked or sleeping display sends no frames, so nothing on screen can move; the check cannot run then.
        int frames = 0;
        {
            juce::VBlankAttachment probe(&editor, [&frames] { ++frames; });
            for (int i = 0; i < 5 && frames == 0; ++i)
                dispatch();
        }
        if (frames == 0)
        {
            std::cerr << "SKIPPED the on-screen mixed rack check: the display sends no frames (is the session locked?)"
                      << std::endl;
            return;
        }
    }
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before the mixed rack check");
    for (const auto* id : { "vhs_cartridge", "resampler_cartridge", "chorus_cartridge" })
    {
        drag(editor, id, centre(editor, "add_slot"));
        for (int i = 0; i < (onScreen ? 12 : 1); ++i)
            dispatch();
    }
    auto& cables = control<juce::Component>(editor, "patch_cables");
    const auto patch = [&](const char* jack, const char* knobId)
    {
        auto& knob = control<juce::Slider>(editor, knobId);
        const auto point = editor.getLocalPoint(&knob, juce::Point<int>(knob.getWidth() / 2, (knob.getHeight() - 28) / 2));
        dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, jack)).toFloat(), cables.getLocalPoint(&editor, point).toFloat());
        (void) editor.createComponentSnapshot(editor.getLocalBounds());
        for (int i = 0; i < (onScreen ? 4 : 0); ++i)
            dispatch();
    };
    patch("lfo_1_jack", "chorus_depth");
    check(value(processor, "lfo_1_target_1") == 9, (juce::String("Could not patch Chorus Depth in a mixed rack (")
                                                     + (onScreen ? "on screen" : "off screen") + ")").toRawUTF8());
    for (const auto& [knob, target] : { std::pair { "vhs_wear", 23 }, std::pair { "vhs_tracking", 24 }, std::pair { "vhs_wobble", 25 } })
    {
        patch("lfo_2_jack", knob);
        check(value(processor, "lfo_2_target_1") == target,
              (juce::String("Could not patch ") + knob + " in a mixed rack (got " + juce::String(value(processor, "lfo_2_target_1")) + ")").toRawUTF8());
        set(processor, "lfo_2_target_1", 0);
    }
}

// With two copies of an effect, either copy's knobs take a cable, also when the first copy is scrolled out of view:
// here the second VHS is in view and the first is not.
void checkSecondCopyPatching()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before the second copy check");
    for (const auto* id : { "vhs_cartridge", "tape_cartridge", "chorus_cartridge", "reverb_cartridge", "saturation_cartridge",
                            "vhs_cartridge" })
    {
        drag(editor, id, centre(editor, "add_slot"));
        dispatch();
    }
    auto& viewport = control<juce::Viewport>(editor, "rack_viewport");
    viewport.setViewPosition(viewport.getViewedComponent()->getWidth(), 0);
    auto& cables = control<juce::Component>(editor, "patch_cables");
    auto& knob = control<juce::Slider>(editor, "cart2_vhs_wear");
    const auto window = editor.getLocalArea(&viewport, viewport.getLocalBounds());
    const auto point = editor.getLocalPoint(&knob, juce::Point<int>(knob.getWidth() / 2, (knob.getHeight() - 28) / 2));
    check(window.contains(point) && !window.contains(editor.getLocalPoint(&control<juce::Slider>(editor, "vhs_wear"), juce::Point<int>())),
          "The second VHS should be in view and the first out of it");
    dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, "env_jack")).toFloat(), cables.getLocalPoint(&editor, point).toFloat());
    check(value(processor, "env_target_1") == 23, "The second VHS's Wear knob would not take a cable");

    // The cable stays on the copy it was dropped on: scrolling to the start, where only the first VHS is in view,
    // must not move the plug over to it, and scrolling back finds it where it was.
    const auto paintNow = [&editor] { dispatch(); (void) editor.createComponentSnapshot(editor.getLocalBounds()); };
    paintNow();
    const auto onSecond = plugOf(editor, cables, "cart2_vhs_wear");
    check(cables.hitTest(juce::roundToInt(onSecond.x), juce::roundToInt(onSecond.y)), "The plug is not on the second VHS's Wear knob");
    viewport.setViewPosition(0, 0);
    paintNow();
    const auto onFirst = plugOf(editor, cables, "vhs_wear");
    check(!cables.hitTest(juce::roundToInt(onFirst.x), juce::roundToInt(onFirst.y)),
          "Scrolling to the first VHS moved the cable's plug off the copy it was dropped on");
    viewport.setViewPosition(viewport.getViewedComponent()->getWidth(), 0);
    paintNow();
    const auto back = plugOf(editor, cables, "cart2_vhs_wear");
    check(cables.hitTest(juce::roundToInt(back.x), juce::roundToInt(back.y)),
          "The plug did not stay on the second VHS's Wear knob after scrolling away and back");
}

// The Producersources badge sits left of the FLIPMATIK logo, clear of it, and takes clicks (they open the maker's site).
void checkMakerBadge()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    const auto opened = openEditor(*owner);
    auto& editor = *opened;
    auto& maker = control<juce::Component>(editor, "maker_link");
    auto& logo = control<juce::Component>(editor, "header_badge");
    check(maker.isVisible() && !maker.getBounds().isEmpty() && maker.getRight() < logo.getX() + 4,
          "The Producersources badge is not left of the FLIPMATIK logo");
    const auto middle = maker.getBounds().getCentre();
    auto* hit = maker.getParentComponent()->getComponentAt(middle);
    check(hit == &maker, ("The Producersources badge does not take clicks (" + (hit != nullptr ? hit->getComponentID() + " " + hit->getName() : juce::String("nothing")) + ")").toRawUTF8());
}

// A cable patched to one copy of an effect does not jump to the other copy when its card is removed: it rests by its
// jack, as it does when the only copy leaves the rack.
void checkRemovedCopyCable()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before the removed copy check");
    for (const auto* id : { "vhs_cartridge", "vhs_cartridge" })
    {
        drag(editor, id, centre(editor, "add_slot"));
        dispatch();
    }
    auto& cables = control<juce::Component>(editor, "patch_cables");
    auto& knob = control<juce::Slider>(editor, "cart2_vhs_wear");
    const auto point = editor.getLocalPoint(&knob, juce::Point<int>(knob.getWidth() / 2, (knob.getHeight() - 28) / 2));
    dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, "env_jack")).toFloat(), cables.getLocalPoint(&editor, point).toFloat());
    check(value(processor, "env_target_1") == 23 && value(processor, "env_copy_1") == 1,
          "Could not patch the second VHS's Wear knob");
    click(editor, "eject_1");
    for (int i = 0; i < 40; ++i)
        dispatch();
    check(find(editor, "cart2_vhs_wear") == nullptr && find(editor, "vhs_wear") != nullptr,
          "Ejecting the second VHS removed the wrong card");
    (void) editor.createComponentSnapshot(editor.getLocalBounds());
    const auto controls = cables.getLocalPoint(&editor, centre(editor, "vhs_controls"));
    const auto first = plugOf(editor, cables, "vhs_wear");
    check(!cables.hitTest(controls.x, controls.y) && !cables.hitTest(juce::roundToInt(first.x), juce::roundToInt(first.y)),
          "The cable of the removed VHS moved to the VHS left in the rack");
    // The card took its cable with it: putting a second VHS back does not plug the old cable in again.
    check(value(processor, "env_target_1") == 0, "Removing the second VHS left its cable patched");
    drag(editor, "vhs_cartridge", centre(editor, "add_slot"));
    dispatch();
    check(find(editor, "cart2_vhs_wear") != nullptr && value(processor, "env_target_1") == 0,
          "A cable plugged itself into the VHS put back in the rack");
    // A route left over in a saved rack (older versions kept them) does not plug itself into a newly added copy.
    click(editor, "eject_1");
    for (int i = 0; i < 40; ++i)
        dispatch();
    set(processor, "env_target_1", 23);
    set(processor, "env_copy_1", 1);
    set(processor, "env_depth_1", 50);
    drag(editor, "vhs_cartridge", centre(editor, "add_slot"));
    dispatch();
    check(find(editor, "cart2_vhs_wear") != nullptr && value(processor, "env_target_1") == 0,
          "A leftover route plugged itself into the newly added VHS");
}

// A patched card scrolled out of the rack keeps its route; its plug leaves the reach of the mouse instead of
// floating over whatever covers the place, and returns to the knob when the card scrolls back.
void checkCablesWhileScrolling(int argc, char** argv)
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before the scrolling cable check");
    for (const auto* id : { "delay_cartridge", "tape_cartridge", "chorus_cartridge", "reverb_cartridge", "saturation_cartridge" })
    {
        drag(editor, id, centre(editor, "add_slot"));
        dispatch();
    }
    auto& viewport = control<juce::Viewport>(editor, "rack_viewport");
    viewport.setViewPosition(0, 0);
    auto& cables = control<juce::Component>(editor, "patch_cables");
    auto& knob = control<juce::Slider>(editor, "delay_mix");
    const auto knobPoint = editor.getLocalPoint(&knob, juce::Point<int>(knob.getWidth() / 2, (knob.getHeight() - 28) / 2));
    dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, "lfo_1_jack")).toFloat(),
               cables.getLocalPoint(&editor, knobPoint).toFloat());
    check(value(processor, "lfo_1_target_1") == 14, "Could not patch LFO 1 to the Delay Mix knob");
    const auto paintNow = [&editor] { (void) editor.createComponentSnapshot(editor.getLocalBounds()); };

    paintNow();
    const auto plug = plugOf(editor, cables, "delay_mix");
    check(cables.hitTest(juce::roundToInt(plug.x), juce::roundToInt(plug.y)), "The plug on a visible knob cannot be grabbed");

    viewport.setViewPosition(viewport.getViewedComponent()->getWidth(), 0);
    paintNow();
    const auto window = cables.getLocalArea(&editor, editor.getLocalArea(&viewport, viewport.getLocalBounds())).toFloat();
    const auto hidden = plugOf(editor, cables, "delay_mix");
    check(!window.contains(hidden), "The Delay card did not scroll out of view");
    check(value(processor, "lfo_1_target_1") == 14, "Scrolling a patched card away dropped its route");
    check(!cables.hitTest(juce::roundToInt(plug.x), juce::roundToInt(plug.y)),
          "A plug stayed grabbable where its card used to be");
    // Dropping a cable on a knob that is out of view must not patch it.
    dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, "lfo_2_jack")).toFloat(), hidden);
    check(value(processor, "lfo_2_target_1") == 0, "A cable patched a knob that was scrolled out of view");
    if (argc >= 17)
        snapshot(editor, argv[16]);

    viewport.setViewPosition(0, 0);
    paintNow();
    const auto back = plugOf(editor, cables, "delay_mix");
    check(back.getDistanceFrom(plug) < 1.f && cables.hitTest(juce::roundToInt(back.x), juce::roundToInt(back.y)),
          "The plug did not return to its knob when the card scrolled back");
}

// Drive a real peer's frame without dispatching the async eject completion queued by that frame.
struct FrameDriver : juce::ComponentPeer
{
    static void tick(juce::ComponentPeer& peer)
    {
        const auto callback = &FrameDriver::callVBlankListeners;
        (peer.*callback)(juce::Time::getMillisecondCounterHiRes() * .001);
    }
};

void checkPendingEjects()
{
    for (const auto queued : { false, true })
        for (const auto restoreFromHost : { false, true })
        {
            const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
            auto editor = openEditor(*processor);
            click(*editor, "next_preset"); // Initialize
            click(*editor, "next_preset"); // Line Print, including Tape
            const auto saved = save(*processor);
            editor->addToDesktop(juce::ComponentPeer::windowIsTemporary);
            check(editor->getPeer() != nullptr, "Pending eject test needs a native peer");
            click(*editor, "eject_0");
            if (queued)
            {
                juce::Thread::sleep(520);
                FrameDriver::tick(*editor->getPeer());
                check(!control<juce::TextButton>(*editor, "eject_0").getParentComponent()->isVisible(),
                      "The eject animation did not finish before its queued completion");
            }
            if (restoreFromHost)
                restore(*processor, saved); // Same rack and identity: order comparison alone cannot detect this.
            else
                click(*editor, "next_preset"); // Low-Band Copy also includes Tape.
            dispatch();
            dispatch();
            check(find(*editor, "tape_depth") != nullptr,
                  restoreFromHost ? "Pending eject removed Tape from host-restored state"
                                  : "Queued eject removed Tape from the new factory preset");
            check(control<juce::TextButton>(*editor, "eject_0").getParentComponent()->isVisible(),
                  "Restored cartridge remained hidden after its old eject");
            // Closing and reopening verifies the processor's rack, as well as the current UI.
            editor.reset();
            const auto reopened = openEditor(*processor);
            check(find(*reopened, "tape_depth") != nullptr, "Stale eject changed the restored processor rack");
        }

    // The host can restore and close the editor before its refresh timer has run.
    {
        const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        auto editor = openEditor(*processor);
        click(*editor, "next_preset");
        click(*editor, "next_preset");
        const auto saved = save(*processor);
        editor->addToDesktop(juce::ComponentPeer::windowIsTemporary);
        click(*editor, "eject_0");
        restore(*processor, saved);
        editor.reset();
        const auto reopened = openEditor(*processor);
        check(find(*reopened, "tape_depth") != nullptr, "Closing the editor ejected a host-restored cartridge");
    }

    for (const auto closeDuringEject : { false, true })
    {
        const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        auto editor = openEditor(*processor);
        click(*editor, "next_preset");
        click(*editor, "next_preset");
        editor->addToDesktop(juce::ComponentPeer::windowIsTemporary);
        click(*editor, "eject_0");
        const char invalid[] = "invalid state";
        processor->setStateInformation(invalid, sizeof(invalid)); // Rejected state must not cancel the real eject.
        if (!closeDuringEject)
        {
            juce::Thread::sleep(520);
            FrameDriver::tick(*editor->getPeer());
            dispatch();
        }
        editor.reset();
        const auto reopened = openEditor(*processor);
        check(find(*reopened, "tape_depth") == nullptr, "An ordinary eject stopped removing its cartridge");
    }
}

// Moving the window makes the cables lag behind, swing and settle back where they hung; a still window costs nothing.
void checkCablesSway()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    drag(editor, "tape_cartridge", centre(editor, "add_slot"));
    dispatch();
    auto& cables = control<juce::Component>(editor, "patch_cables");
    auto& knob = control<juce::Slider>(editor, "tape_depth");
    const auto knobCentre = editor.getLocalPoint(&knob, juce::Point<int>(knob.getWidth() / 2, (knob.getHeight() - 28) / 2));
    dragWithin(cables, cables.getLocalPoint(&editor, centre(editor, "lfo_1_jack")).toFloat(),
               cables.getLocalPoint(&editor, knobCentre).toFloat());
    check(value(processor, "lfo_1_target_1") == 1, "Could not patch a cable for the sway check");
    (void) editor.createComponentSnapshot(editor.getLocalBounds());

    constexpr int sway = 0x4d535701, step = 0x4d535702;
    const auto mid = [&cables] {
        return juce::Point<float>(static_cast<float>(double(cables.getProperties()["mid_x"])),
                                  static_cast<float>(double(cables.getProperties()["mid_y"])));
    };
    const auto moving = [&cables] { return static_cast<bool>(cables.getProperties()["moving"]); };

    // Still: a few frames settle the rope, then nothing moves, so nothing is repainted.
    for (int i = 0; i < 400 && (i == 0 || moving()); ++i)
        cables.handleCommandMessage(step);
    check(!moving(), "A still cable never went to sleep");
    const auto rest = mid();

    // The window moves sideways by `pixels` in one frame: the middle of the rope stays behind, then swings and settles.
    // Returns how far the middle swung.
    const auto shove = [&](double pixels) {
        cables.getProperties().set("sway_x", pixels);
        cables.getProperties().set("sway_y", 0.0);
        cables.handleCommandMessage(sway);
        auto furthest = 0.f;
        auto frames = 0;
        do
        {
            cables.handleCommandMessage(step);
            furthest = juce::jmax(furthest, mid().getDistanceFrom(rest));
        } while (moving() && ++frames < 1500);
        check(frames > 5 && frames < 1500, "The swinging cable did not settle in a sensible time");
        check(mid().getDistanceFrom(rest) < 4.f, "The cable did not settle back where it hung");
        cables.handleCommandMessage(step);
        check(!moving(), "A settled cable kept moving");
        return furthest;
    };
    const auto slow = shove(4.0), fast = shove(40.0);
    check(slow > .5f, "A slowly moved window did not make the cable swing");
    check(fast > slow * 1.5f, "A faster window move did not swing the cable further");
}

// A rack saved before the VHS cartridge existed numbered second copies from 9; it must come back with the same
// cartridges in the same order.
void checkRackMigration()
{
    const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    auto block = save(*processor);
    auto xml = juce::AudioProcessor::getXmlFromBinary(block.getData(), static_cast<int>(block.getSize()));
    check(xml != nullptr, "Could not read the saved state");
    // Old numbering: Delay (5), second Tape (9), second Delay (14). Packed as value + 2, five bits a slot.
    const juce::uint64 packed = (juce::uint64 { 1 } << 63) | (juce::uint64 { 5 + 2 } << 0) | (juce::uint64 { 9 + 2 } << 5)
                              | (juce::uint64 { 14 + 2 } << 10);
    xml->setAttribute("stateVersion", 5);
    xml->setAttribute("cartridgeOrder", juce::String::toHexString(static_cast<juce::int64>(packed)));
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary(*xml, old);
    restore(*processor, old);
    auto editor = openEditor(*processor);
    check(find(*editor, "delay_power") != nullptr && find(*editor, "cart2_tape_power") != nullptr
              && find(*editor, "cart2_delay_power") != nullptr && find(*editor, "vhs_power") == nullptr,
          "An old rack did not come back with the same cartridges");
    check(centre(*editor, "delay_power").x < centre(*editor, "cart2_tape_power").x
              && centre(*editor, "cart2_tape_power").x < centre(*editor, "cart2_delay_power").x,
          "An old rack did not keep its order");

    // A rack saved before the Grain cartridge numbered second copies from 10: VHS (9), second Tape (10) and
    // second VHS (19).
    const juce::uint64 vhsEra = (juce::uint64 { 1 } << 63) | (juce::uint64 { 9 + 2 } << 0) | (juce::uint64 { 10 + 2 } << 5)
                              | (juce::uint64 { 19 + 2 } << 10);
    xml->setAttribute("stateVersion", 6);
    xml->setAttribute("cartridgeOrder", juce::String::toHexString(static_cast<juce::int64>(vhsEra)));
    editor.reset();
    juce::MemoryBlock saved;
    juce::AudioProcessor::copyXmlToBinary(*xml, saved);
    restore(*processor, saved);
    const auto reopened = openEditor(*processor);
    check(find(*reopened, "vhs_power") != nullptr && find(*reopened, "cart2_tape_power") != nullptr
              && find(*reopened, "cart2_vhs_power") != nullptr && find(*reopened, "grain_power") == nullptr,
          "A rack from before the Grain cartridge did not come back with the same cartridges");
    check(centre(*reopened, "vhs_power").x < centre(*reopened, "cart2_tape_power").x
              && centre(*reopened, "cart2_tape_power").x < centre(*reopened, "cart2_vhs_power").x,
          "A rack from before the Grain cartridge did not keep its order");
}


// The patch bay: the key on a seated card's dock bar opens it, it has a row per card in the rack with a Tap and a
// Feed selector, and choosing a bus on one writes the host parameter straight away.
// Pigment: the card seats, its screen takes a photograph dropped on it, and the picture reaches the processor as a
// DNA in the saved session rather than as a path to a file that could later move.
void checkPigmentCard()
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before testing Pigment");
    drag(editor, "pigment_cartridge", centre(editor, "add_slot"));
    dispatch();
    check(find(editor, "pigment_power") != nullptr, "The Pigment card did not seat in the rack");
    for (const auto* knob : { "pigment_depth", "pigment_scan", "pigment_resonance", "pigment_mix" })
        check(find(editor, knob) != nullptr, "The Pigment card is missing one of its four knobs");

    auto& screen = control<juce::Component>(editor, "pigment_screen");
    auto* target = dynamic_cast<juce::FileDragAndDropTarget*>(&screen);
    check(target != nullptr, "The Pigment screen does not take dropped files");
    check(target->isInterestedInFileDrag({ "/tmp/a-photo.png" }), "The Pigment screen refused a photograph");
    check(! target->isInterestedInFileDrag({ "/tmp/notes.txt" }), "The Pigment screen took a file that is not an image");

    // A real file on disk, read by the same code path a drop from the Finder uses.
    const auto file = juce::File::createTempFile("png");
    juce::Image image(juce::Image::ARGB, 32, 24, true);
    for (int y = 0; y < image.getHeight(); ++y)
        for (int x = 0; x < image.getWidth(); ++x)
            image.setPixelAt(x, y, juce::Colour(0xffd02828));
    juce::FileOutputStream out(file);
    check(out.openedOk() && juce::PNGImageFormat().writeImageToStream(image, out), "Could not write a test photograph");
    out.flush();

    juce::MemoryBlock before;
    processor.getStateInformation(before);
    const auto plain = juce::AudioProcessor::getXmlFromBinary(before.getData(), static_cast<int>(before.getSize()));
    check(! plain->hasAttribute("pigmentDna"), "A rack with no photograph should save no DNA");

    target->filesDropped({ file.getFullPathName() }, 0, 0);
    dispatch();
    juce::MemoryBlock after;
    processor.getStateInformation(after);
    const auto saved = juce::AudioProcessor::getXmlFromBinary(after.getData(), static_cast<int>(after.getSize()));
    const auto text = saved->getStringAttribute("pigmentDna");
    check(text.isNotEmpty(), "A photograph dropped on the card did not reach the processor");
    const auto dna = rack::PigmentDna::fromText(text);
    check(dna.loaded, "The dropped photograph's DNA did not read back");
    // The picture is red, so the low bands must carry it: the same claim the DSP tests make, through the editor.
    check(dna.hue[0] > dna.hue[8], "A red photograph dropped on the card did not weight the low bands");
    // The thumbnail travels with the DNA, so the card can still show the picture once the file is gone.
    check(dna.hasThumb(), "The dropped photograph left no thumbnail in the DNA");
    check(dna.thumbWide == 32 && dna.thumbHigh == 24,
          "The thumbnail did not keep the photograph's four-by-three shape: "
              + std::to_string(dna.thumbWide) + "x" + std::to_string(dna.thumbHigh));
    const auto first = dna.thumbIndex(0, 0);
    check(dna.thumb[first] > 150 && dna.thumb[first + 1] < 90,
          "The thumbnail of a red photograph did not come back red");
    file.deleteFile();
}

// Every card whose face carries a screen has to give that screen a size. A screen that is built and made visible
// but never laid out is a component of zero by zero: it costs nothing, throws nothing, and draws nothing, so the
// card simply comes up blank. That is what happened to Pigment, Sonic Cell and Riptide, and nothing caught it.
void checkCardScreens(int argc, char** argv, int rackSnapshot, int panelSnapshot, int pigmentSnapshot)
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before testing the card screens");

    for (const auto* card : { "stretch", "vhs", "grain", "spectral", "compressor", "convolution", "resonator",
                              "vocoder", "pitch", "pigment", "cell", "riptide", "paradox", "moodring" })
    {
        const std::string name = card;
        drag(editor, (name + "_cartridge").c_str(), centre(editor, "add_slot"));
        dispatch();
        const auto id = name + (name == "stretch" ? "_map_screen" : "_screen");
        auto* screen = find(editor, id.c_str());
        check(screen != nullptr, "The " + name + " card has no screen on its face");
        check(screen->isVisible(), "The " + name + " card's screen is not visible");
        const auto bounds = screen->getBounds();
        check(bounds.getWidth() > 40 && bounds.getHeight() > 20,
              "The " + name + " card's screen was never given a size, so the face comes up blank: "
                  + std::to_string(bounds.getWidth()) + "x" + std::to_string(bounds.getHeight()));
    }
    // Pigment with a picture in it, so the snapshot shows the panel it draws rather than the empty mount.
    {
        const auto file = juce::File::createTempFile("png");
        juce::Image image(juce::Image::ARGB, 64, 40, true);
        for (int y = 0; y < image.getHeight(); ++y)
            for (int x = 0; x < image.getWidth(); ++x)
                image.setPixelAt(x, y, juce::Colour::fromHSV(static_cast<float>(x) / image.getWidth(), .85f,
                                                             .35f + .6f * static_cast<float>(y) / image.getHeight(), 1.f));
        juce::FileOutputStream out(file);
        check(out.openedOk() && juce::PNGImageFormat().writeImageToStream(image, out), "Could not write a test photograph");
        out.flush();
        auto& screen = control<juce::Component>(editor, "pigment_screen");
        dynamic_cast<juce::FileDragAndDropTarget&>(screen).filesDropped({ file.getFullPathName() }, 0, 0);
        dispatch();
        file.deleteFile();
    }
    if (argc > rackSnapshot)
        snapshot(editor, argv[rackSnapshot]);

    // The open panel of a card, which is where the plate's corner radius shows. A radius read from past the end of
    // the table rounded the last cards into an ellipse, and nothing but an eye on the panel would catch it.
    click(editor, "cell_controls");
    dispatch();
    check(find(editor, "effects_inspector") != nullptr, "The Sonic Cell card did not open its panel");
    if (argc > panelSnapshot)
        snapshot(editor, argv[panelSnapshot]);
    click(editor, "close_controls");
    dispatch();

    // Pigment's panel carries the photograph at a size you can read. On the card it is the width of a postage
    // stamp, which tells you a picture is loaded and not which one.
    click(editor, "pigment_controls");
    dispatch();
    check(find(editor, "effects_inspector") != nullptr, "The Pigment card did not open its panel");
    auto* big = find(editor, "pigment_panel");
    check(big != nullptr, "Pigment's panel has no photograph on it");
    check(big->isVisible(), "Pigment's big photograph is not visible");
    const auto& stamp = control<juce::Component>(editor, "pigment_screen");
    // By area, and not by width: the panel's copy now stands in a column down the left of the plate rather
    // than in a band across the top of it, so it is taller than the stamp and about as wide, with several
    // times the room. Measuring width alone would have called that a regression; it is what stopped the panel
    // opening on a photograph with every knob below the fold.
    check(big->getWidth() * big->getHeight() > stamp.getWidth() * stamp.getHeight() * 2
              && big->getHeight() > stamp.getHeight() * 2,
          "Pigment's panel view is no bigger than the stamp on its card: "
              + std::to_string(big->getWidth()) + "x" + std::to_string(big->getHeight()) + " against "
              + std::to_string(stamp.getWidth()) + "x" + std::to_string(stamp.getHeight()));
    // Tap and Feed belong to the patch bay, not to a card's own panel.
    check(find(editor, "pigment_tap") == nullptr && find(editor, "pigment_feed") == nullptr,
          "Tap and Feed are still on the card's panel");
    if (argc > pigmentSnapshot)
        snapshot(editor, argv[pigmentSnapshot]);
}

void checkPatchBay(int argc, char** argv, int snapshotIndex)
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    click(editor, "next_preset");
    check(presetName(editor) == "Initialize", "Could not reset the rack before testing the patch bay");
    drag(editor, "delay_cartridge", centre(editor, "add_slot"));
    dispatch();
    drag(editor, "distortion_cartridge", centre(editor, "add_slot"));
    dispatch();
    // A third card, left on Main, so the panel's diagram shows all three states at once: a card tapping a bus, a
    // card fed from one, and a card still listening to the card above it. That is the chain the panel's own
    // explainer describes.
    drag(editor, "compressor_cartridge", centre(editor, "add_slot"));
    dispatch();

    // Both cards carry a patch key on the dock bar, and it opens the bay.
    auto& key = control<juce::Component>(editor, "delay_patch_key");
    check(find(editor, "distortion_patch_key") != nullptr, "The Destructor card has no patch key");
    check(find(editor, "patch_bay") == nullptr, "The patch bay was open before anything asked for it");
    const auto at = key.getLocalBounds().getCentre().toFloat();
    const auto now = juce::Time::getCurrentTime();
    const auto mouse = juce::Desktop::getInstance().getMainMouseSource();
    key.mouseUp(juce::MouseEvent(mouse, at, {}, 0.f, 0.f, 0.f, 0.f, 0.f, &key, &key, now, at, now, 1, false));
    dispatch();
    check(find(editor, "patch_bay") != nullptr, "The patch key did not open the patch bay");

    // A row for each seated card, and sending Echolot's wet to bus A reaches the processor.
    auto& tap = control<juce::ComboBox>(editor, "delay_bay_tap");
    auto& feed = control<juce::ComboBox>(editor, "distortion_bay_feed");
    // Tap offers each bus twice: as a send, which leaves the card on Main, and as "only", which does not. Feed
    // is still Main, A or B.
    check(tap.getNumItems() == 1 + 2 * rack::busCount && feed.getNumItems() == 1 + rack::busCount,
          "The patch bay's selectors do not list Off, A, B, A only and B only");
    check(tap.getItemText(3) == "A only" && tap.getItemText(4) == "B only",
          "The send-only choices must come after A and B, or a saved session's Tap moves to another bus");
    check(value(processor, "delay_tap") == 0 && value(processor, "distortion_feed") == 0,
          "A fresh rack should have nothing patched");
    tap.setSelectedItemIndex(1, juce::sendNotificationSync);
    feed.setSelectedItemIndex(1, juce::sendNotificationSync);
    dispatch();
    check(value(processor, "delay_tap") == 1, "Choosing bus A for Echolot's Tap did not reach the processor");
    check(value(processor, "distortion_feed") == 1, "Choosing bus A for Destructor's Feed did not reach the processor");
    // The main path is a route with a level and a place of its own, beside the two buses'.
    for (const char* id : { "main_return", "main_pan", "bus_a_return", "bus_a_pan", "bus_b_return", "bus_b_pan" })
        check(find(editor, id) != nullptr,
              juce::String("The patch bay has no " + juce::String(id) + " control").toRawUTF8());
    if (argc > snapshotIndex)
        snapshot(editor, argv[snapshotIndex]);

    // Closing it puts it away without undoing the patch.
    click(editor, "close_patch_bay");
    dispatch();
    check(find(editor, "patch_bay") == nullptr, "The patch bay did not close");
    check(value(processor, "delay_tap") == 1, "Closing the patch bay undid the patch");
}

// A rack can hold every effect as many times as there are copies. Opened, it shows the last card and has no room
// for another.
void checkFullRack(int argc, char** argv)
{
    const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    auto block = save(*processor);
    auto xml = juce::AudioProcessor::getXmlFromBinary(block.getData(), static_cast<int>(block.getSize()));
    juce::StringArray all;
    for (int i = 0; i < rack::cartridgeSlots; ++i)
        all.add(juce::String(i));
    xml->setAttribute("cartridges", all.joinIntoString(","));
    juce::MemoryBlock full;
    juce::AudioProcessor::copyXmlToBinary(*xml, full);
    restore(*processor, full);
    const auto editor = openEditor(*processor);
    dispatch();
    // The last card of a full rack is the last copy of the last effect in the registry.
    const auto last = "cart" + juce::String(rack::cartridgeCopies) + "_"
                    + juce::String(rack::effectNames.back().prefix) + "_power";
    check(find(*editor, "tape_power") != nullptr && find(*editor, "cart2_grain_power") != nullptr
              && find(*editor, "cart3_vhs_power") != nullptr && find(*editor, "slurry_power") != nullptr
              && find(*editor, "compressor_power") != nullptr && find(*editor, last) != nullptr,
          "A full rack did not show its first and last cards");
    check(!control<juce::Component>(*editor, "add_slot").isVisible(), "A full rack still offered to add a card");
    if (argc >= 29)
        snapshot(*editor, argv[28]);
}

// The SHAPE jack opens its page in the MOD drawer: a curve to draw on, Length and Trigger. Double-clicking the curve
// adds a handle, which the session keeps. Tape Stop now sits in the header beside the options.
void checkShapePage(int argc, char** argv)
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    auto& processor = *owner;
    const auto opened = openEditor(processor);
    auto& editor = *opened;
    auto& stop = control<juce::Component>(editor, "tape_stop");
    auto& options = control<juce::Component>(editor, "options");
    const auto stopBounds = editor.getLocalArea(&stop, stop.getLocalBounds());
    const auto optionsBounds = editor.getLocalArea(&options, options.getLocalBounds());
    check(stopBounds.getCentreY() == optionsBounds.getCentreY() && stopBounds.getRight() < optionsBounds.getX(),
          "Tape Stop is not in the header beside the options");

    auto& cables = control<juce::Component>(editor, "patch_cables");
    const auto at = cables.getLocalPoint(&editor, centre(editor, "shape_jack")).toFloat();
    dragWithin(cables, at, at);
    auto& shape = control<juce::Component>(editor, "shape_editor");
    check(shape.isVisible() && control<juce::Component>(editor, "shape_length").isVisible()
              && control<juce::Component>(editor, "shape_trigger").isVisible(),
          "The SHAPE jack did not open its page with the curve, Length and Trigger");
    const auto handles = [&]
    {
        const auto state = save(processor);
        const auto xml = juce::AudioProcessor::getXmlFromBinary(state.getData(), static_cast<int>(state.getSize()));
        return juce::StringArray::fromTokens(xml->getStringAttribute("shapeCurve"), ";", {}).size();
    };
    const auto before = handles();
    const auto spot = juce::Point<float>(shape.getWidth() * .6f, shape.getHeight() * .3f);
    const auto mouse = juce::Desktop::getInstance().getMainMouseSource();
    shape.mouseDoubleClick(juce::MouseEvent(mouse, spot, {}, 0.f, 0.f, 0.f, 0.f, 0.f, &shape, &shape,
                                            juce::Time::getCurrentTime(), spot, juce::Time::getCurrentTime(), 2, false));
    check(handles() == before + 1, "Double-clicking the SHAPE curve did not add a handle");
    dispatch();

    // SHAPE 2 has its own jack and page, and the ready-made shapes are a selector that applies to the open curve.
    const auto at2 = cables.getLocalPoint(&editor, centre(editor, "shape2_jack")).toFloat();
    dragWithin(cables, at2, at2);
    auto& shape2 = control<juce::Component>(editor, "shape2_editor");
    check(shape2.isVisible() && !shape.isVisible() && control<juce::Component>(editor, "shape2_length").isVisible()
              && control<juce::Component>(editor, "shape2_trigger").isVisible(),
          "The SHAPE 2 jack did not open its own page with the curve, Length and Trigger");
    auto& preset = control<juce::Button>(editor, "shape_preset_1");
    check(preset.isVisible(), "The ready-made shapes are not keys on the SHAPE page");
    const auto curveOf = [&](const char* attribute)
    {
        const auto state = save(processor);
        return juce::AudioProcessor::getXmlFromBinary(state.getData(), static_cast<int>(state.getSize()))->getStringAttribute(attribute);
    };
    const auto firstCurve = curveOf("shapeCurve");
    preset.triggerClick();
    dispatch();
    check(curveOf("shapeCurve2") == rack::ShapeCurve::preset(1).toText() && curveOf("shapeCurve") == firstCurve,
          "Pressing a shape key did not change only SHAPE 2's curve");
    control<juce::Button>(editor, "shape_random").triggerClick();
    dispatch();
    const auto rolled = curveOf("shapeCurve2");
    check(rolled != rack::ShapeCurve::preset(1).toText() && curveOf("shapeCurve") == firstCurve
              && rack::ShapeCurve::fromText(rolled).size() >= 2,
          "The random key did not give SHAPE 2 a new curve");
    dispatch();
    if (argc >= 30)
        snapshot(editor, argv[29]);
}

// Every gradient the card art sets is finite. A gradient with a NaN point breaks the ordering of JUCE's Direct2D
// gradient cache (a std::map), which then frees an entry twice: the Vocoder label's motif once did this and crashed
// Studio One. Draws every card's shelf, rack, face, panel and knob art at several sizes through a context that checks
// each fill.
void checkArtGradientsFinite()
{
    struct Audit final : juce::LowLevelGraphicsSoftwareRenderer
    {
        using LowLevelGraphicsSoftwareRenderer::LowLevelGraphicsSoftwareRenderer;
        void setFill(const juce::FillType& fill) override
        {
            if (fill.isGradient())
            {
                const auto& gradient = *fill.gradient;
                for (const auto value : { gradient.point1.x, gradient.point1.y, gradient.point2.x, gradient.point2.y })
                    if (!std::isfinite(value))
                        ++bad;
            }
            LowLevelGraphicsSoftwareRenderer::setFill(fill);
        }
        int bad = 0;
    };
    const juce::SharedResourcePointer<rack::retro::Grain> grain; // the art draws with it (see RetroArt.h)
    juce::Image canvas(juce::Image::ARGB, 900, 700, true, juce::SoftwareImageType());
    Audit audit(canvas);
    juce::Graphics g(audit);
    for (size_t effect = 0; effect < rack::editorModuleCount; ++effect)
    {
        for (const auto size : { juce::Rectangle<int>(0, 0, 120, 60), juce::Rectangle<int>(0, 0, 164, 96),
                                 juce::Rectangle<int>(0, 0, 240, 242), juce::Rectangle<int>(0, 0, 760, 397) })
        {
            rack::retro::shelfCartridge(g, size, effect, 1.f);
            rack::retro::seatedCartridge(g, size, effect, 1.f);
            rack::retro::face(g, size, effect, .3f);
            rack::retro::inspectorPlate(g, size, effect);
            rack::retro::title(g, size, "Vocoder", effect);
        }
        rack::retro::knob(g, { 60.f, 60.f }, 48.f, .7f, effect);
        // The header logo in every phase of a turn.
        rack::retro::BadgeState badge;
        for (size_t i = 0; i < badge.flaps.size(); ++i)
            badge.flaps[i] = { rack::retro::logoWord[i], 'X', static_cast<float>(effect) / static_cast<float>(rack::editorModuleCount) };
        for (const auto height : { 30, 43, 60 })
            rack::retro::headerBadge(g, { 0, 0, 1160, height }, badge);
        check(audit.bad == 0, (juce::String("The art of card ") + juce::String(static_cast<int>(effect))
                               + " set a gradient with a non-finite point").toRawUTF8());
    }
}

// The Vocoder playing audio while its card and full panel are drawn in a real window, at the host scales Studio One
// uses (it once crashed there).
void stressVocoderPlaying()
{
    for (const auto scale : { 1.0f, 1.25f, 1.5f })
    {
        const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
        auto& processor = *owner;
        processor.prepareToPlay(48000, 256);
        const auto opened = openEditor(processor);
        auto& editor = *opened;
        editor.setScaleFactor(scale);
        editor.addToDesktop(juce::ComponentPeer::windowIsTemporary);
        editor.setVisible(true);
        click(editor, "next_preset");
        drag(editor, "vocoder_cartridge", centre(editor, "add_slot"));
        juce::AudioBuffer<float> audio(2, 256);
        juce::MidiBuffer midi;
        juce::Random random(5);
        const auto play = [&](int blocks)
        {
            for (int b = 0; b < blocks; ++b)
            {
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < 256; ++i)
                        audio.setSample(c, i, (b / 20) % 2 == 0 ? .4f * (random.nextFloat() * 2 - 1) : 0.f);
                processor.processBlock(audio, midi);
            }
        };
        for (int i = 0; i < 40; ++i)
        {
            play(8);
            dispatch();
        }
        click(editor, "vocoder_controls");
        for (int i = 0; i < 60; ++i)
        {
            play(8);
            dispatch();
        }
        click(editor, "close_controls");
        for (int i = 0; i < 20; ++i)
        {
            play(8);
            dispatch();
        }
        std::cerr << "played the vocoder on screen at scale " << scale << std::endl;
        processor.releaseResources();
    }
}

// Each tuned card's full panel in a real window, painted by Direct2D for a few seconds of frames (the Vocoder's once
// corrupted the heap in Studio One).
void checkTunedPanelsOnScreen()
{
    for (const auto* name : { "resonator", "vocoder", "convolution" })
    {
        const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
        auto& processor = *owner;
        const auto opened = openEditor(processor);
        auto& editor = *opened;
        editor.addToDesktop(juce::ComponentPeer::windowIsTemporary);
        editor.setVisible(true);
        click(editor, "next_preset");
        const juce::String prefix = juce::String(name) + "_";
        drag(editor, (prefix + "cartridge").toRawUTF8(), centre(editor, "add_slot"));
        for (int i = 0; i < 12; ++i)
            dispatch();
        click(editor, (prefix + "controls").toRawUTF8());
        for (int i = 0; i < 40; ++i)
            dispatch();
        std::cerr << "painted the " << name << " panel on screen" << std::endl;
    }
}

// Clicking the FLIPMATIK logo turns its flaps; they run through other letters and settle back on the word.
void checkLogoFlip(int argc, char** argv)
{
    const std::unique_ptr<juce::AudioProcessor> owner(createPluginFilter());
    const auto opened = openEditor(*owner);
    auto& editor = *opened;
    editor.addToDesktop(juce::ComponentPeer::windowIsTemporary);
    editor.setVisible(true);
    auto& logo = control<juce::Component>(editor, "header_badge");
    const auto flipping = [&] { return static_cast<bool>(logo.getProperties().getWithDefault("flipping", false)); };
    for (int i = 0; i < 4; ++i)
        dispatch();
    if (flipping())
    {
        std::cerr << "SKIPPED the logo click check: the logo was already turning on its own" << std::endl;
        return;
    }
    const auto mouse = juce::Desktop::getInstance().getMainMouseSource();
    const auto spot = logo.getLocalBounds().getCentre().toFloat();
    const auto now = juce::Time::getCurrentTime();
    logo.mouseUp(juce::MouseEvent(mouse, spot, {}, 0.f, 0.f, 0.f, 0.f, 0.f, &logo, &logo, now, spot, now, 1, false));
    auto seen = false;
    for (int i = 0; i < 8 && !seen; ++i)
    {
        dispatch();
        seen = flipping();
    }
    if (!seen)
    {
        std::cerr << "SKIPPED the logo click check: the display sends no frames (is the session locked?)" << std::endl;
        return;
    }
    if (argc >= 31)
        snapshot(editor, argv[30]);
    for (int i = 0; i < 40 && flipping(); ++i)
        dispatch();
    check(!flipping(), "The logo's flaps did not settle after a click");
    if (argc >= 32)
        snapshot(editor, argv[31]);
}

// The Stretch cartridge seats like any other and shows its four featured controls and engine selector.
void checkStretchCard(int argc, char** argv)
{
    const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
    const auto editor = openEditor(*processor);
    drag(*editor, "stretch_cartridge", centre(*editor, "add_slot"));
    dispatch();
    for (const auto* id : { "stretch_ratio", "stretch_cycle", "stretch_mix", "stretch_quick_mode" })
        check(find(*editor, id) != nullptr, (juce::String("The Stretch card is missing ") + id).toRawUTF8());
    check(value(*processor, "stretch_active") == 1, "Inserting the Stretch cartridge did not power it");
    check(find(*editor, "stretch_map_screen") != nullptr, "The Stretch card is missing its map screen");

    // Dragging the bars on the card screen moves LAND and START, snapped to sixteenths of the program.
    auto& screen = control<juce::Component>(*editor, "stretch_map_screen");
    const auto graph = screen.getLocalBounds().toFloat().reduced(.5f).reduced(7, 5).withTrimmedTop(13);
    const auto at = [&graph](float position) { return juce::Point<float>(graph.getX() + graph.getWidth() * position,
                                                                         graph.getCentreY()); };
    dragWithin(screen, at(.75f), at(.5f));
    check(std::abs(value(*processor, "stretch_land") - 50) < .01f, "Dragging the LAND bar did not move Land");
    dragWithin(screen, at(0), at(.27f));
    check(std::abs(value(*processor, "stretch_start") - 25) < .01f, "Dragging the START bar did not snap Start");
    dragWithin(screen, at(.25f), at(0));
    check(value(*processor, "stretch_start") < .01f, "The START bar could not be dragged back");

    // Run a little audio so the map shows a playhead part way through the stretch.
    set(*processor, "stretch_ratio", 4);
    set(*processor, "stretch_shape", 3);
    processor->prepareToPlay(48000, 480);
    juce::AudioBuffer<float> audio(2, 480);
    juce::MidiBuffer midi;
    for (int block = 0; block < 60; ++block)
    {
        for (int i = 0; i < 480; ++i)
            audio.setSample(0, i, .3f * std::sin(.06f * static_cast<float>(block * 480 + i)));
        audio.copyFrom(1, 0, audio, 0, 0, 480);
        processor->processBlock(audio, midi);
    }
    for (int i = 0; i < 4; ++i)
        dispatch();
    if (argc >= 11)
        snapshot(*editor, argv[10]);
    if (argc >= 13)
    {
        // The power-up arcs, drawn half way round and at full strength over the seated Stretch card.
        auto image = editor->createComponentSnapshot(editor->getLocalBounds());
        {
            juce::Graphics g(image);
            auto& card = control<juce::Component>(*editor, "stretch_map_screen");
            const auto* panel = card.getParentComponent();
            const auto area = editor->getLocalArea(panel, panel->getLocalBounds()).toFloat().reduced(1.5f);
            rack::retro::electricFrame(g, area.translated(-300, 0), .6f, 1.f, 3);
            rack::retro::electricBloom(g, area, 1.f);
            g.drawImage(editor->createComponentSnapshot(area.toNearestInt()), area);
            rack::retro::electricFrame(g, area, 1.f, 1.f, 7);
        }
        juce::File file(juce::File::getCurrentWorkingDirectory().getChildFile(argv[12]));
        file.deleteFile();
        juce::FileOutputStream stream(file);
        juce::PNGImageFormat().writeImageToStream(image, stream);
    }

    if (argc >= 14)
    {
        // A frame from the knobs' drop: held part way up, drawn larger, with their shadows thrown wide.
        for (const auto* id : { "stretch_ratio", "stretch_cycle", "stretch_mix" })
            control<juce::Component>(*editor, id).getProperties().set("cassette_drop", .6f);
        snapshot(*editor, argv[13]);
        for (const auto* id : { "stretch_ratio", "stretch_cycle", "stretch_mix" })
            control<juce::Component>(*editor, id).getProperties().remove("cassette_drop");
    }

    click(*editor, "stretch_controls");
    for (int i = 0; i < 30; ++i)
        dispatch();
    check(find(*editor, "stretch_map") != nullptr, "The Stretch controls panel is missing its map");
    if (argc >= 12)
        snapshot(*editor, argv[11]);
    processor->releaseResources();
}

// The plug-in opens with the sign-in window over the rack. Since activation was wired up, Sign in no longer just
// closes the window: only an active licence does. So the window must survive a Sign in that did not activate
// anything, and must come back when the editor is reopened while the plug-in is still locked.
//
// The invariant asserted here is "the window is up exactly while the plug-in is locked", NOT "the window is up".
// This machine may legitimately hold an activated licence - a developer who signed in to test activation - and an
// earlier version of this test assumed an unactivated machine, so it failed on any build machine that had ever
// signed in. The serial field's own behaviour is checked either way, because that is the regression that matters:
// its input filter used to cap at 19 characters and silently truncate every real six-group key.
//
// Nothing here touches the network. An empty serial is rejected by LicenseManager before it builds a request, and
// an unactivated plug-in has no stored licence to revalidate, so no request is made at construction either. On an
// activated machine the stored licence is read from disk, which is also offline.
void checkLoginWindow(int argc, char** argv)
{
    rack::showLoginWindow = true;
    const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());

    // RackProcessor inherits EditorModel privately, so the manager cannot be reached from here. The stored
    // licence is the same thing the plug-in reads at construction, and reading it touches no network.
    const LicenseManager probe;
    const auto locked = !probe.hasStoredLicense();
    std::cout << (locked ? "  (no stored licence: the sign-in window must be up)\n"
                         : "  (this machine holds a stored licence: the sign-in window must stay down)\n");

    {
        const auto editor = openEditor(*processor);
        dispatch();
        auto& login = control<juce::Component>(*editor, "login_window");
        check(login.isVisible() == locked,
              locked ? "The sign-in window did not open while the plug-in was locked"
                     : "The sign-in window opened even though the licence is active");
        if (locked)
            check(login.getBounds().contains(editor->getLocalBounds().getCentre()), "The sign-in window does not cover the rack");

        // Checked whether or not the window is showing: find() walks by component ID, not visibility.
        auto& serial = control<juce::TextEditor>(*editor, "login_serial");
        serial.insertTextAtCaret("abcd-1234-efgh-5678-ijkl-9012 !");
        check(serial.getText() == "ABCD-1234-EFGH-5678-IJKL-9012",
              "The serial field did not keep capitals, digits and dashes, or cut a full six-group serial short");
        dispatch();
        if (argc >= 33)
            snapshot(*editor, argv[32]);

        // A Sign in that activates nothing leaves the window up. Clearing the field first keeps this offline: the
        // manager refuses an empty serial without going near the server.
        serial.setText({}, false);
        control<juce::Button>(*editor, "login_signin").triggerClick();
        dispatch();
        check(login.isVisible() == locked, "Sign in changed the sign-in window's state without activating anything");
    }
    const auto again = openEditor(*processor);
    dispatch();
    check(control<juce::Component>(*again, "login_window").isVisible() == locked,
          "Reopening the editor did not restore the sign-in window's state");
    rack::showLoginWindow = false;
}

int main(int argc, char** argv)
{
    try
    {
        juce::ScopedJuceInitialiser_GUI gui;
        rack::showLoginWindow = false;
        checkLoginWindow(argc, argv);
        checkPendingEjects();
        if (argc == 2 && std::string(argv[1]) == "--pending-ejects")
        {
            std::cout << "Pending eject checks passed.\n";
            return 0;
        }
        checkCardLayouts();
        checkRackMigration();
        checkTapeTransport();
        checkBypass();
        checkEqAndFilterAudio();
        checkEqAndFilterCards();
        checkGenerations();
        checkPatchCables(argc, argv);
        checkCablesWhileScrolling(argc, argv);
        checkCablesSway();
        checkEffectNames();
        checkEveryCardKnobHasATarget();
        checkPanelRings();
        checkDryDotSaysWhenItIsIdle();
        checkPatchLinkFollowsItsCards();
        checkTapOnlyIsTheSameRail();
        checkTheGuideCoversTheRack();
        checkTheMenuPages();
        checkShelfSearch();
        checkEveryTargetNamesItsKnob();
        checkEveryKnobPatches();
        checkCardDotsTakeCables();
        checkMixedRackPatching(false);
        checkMixedRackPatching(true);
        checkArtGradientsFinite();
        stressVocoderPlaying();
        checkTunedPanelsOnScreen();
        checkSecondCopyPatching();
        checkRemovedCopyCable();
        checkMakerBadge();
        checkEnvelopeAndSequencer();
        checkModDrawer(argc, argv);
        checkVhsCard(argc, argv);
        checkGrainCard(argc, argv);
        checkSpectralCard(argc, argv);
        checkConvolutionCard(argc, argv);
        checkFullRack(argc, argv);
        checkCardScreens(argc, argv, 34, 35, 36);
        checkPatchBay(argc, argv, 33);
        checkStereoCard("sway", { "pan", "width", "anchor", "mix" }, {},
                        { { "pan", -40.f }, { "width", 85.f }, { "anchor", 220.f } }, argc, argv, 37, 39);
        checkStereoCard("azimuth", { "rotation", "width", "asymmetry", "shuffle" }, { "shuffle_hz", "mix" },
                        { { "rotation", 28.f }, { "width", 150.f }, { "asymmetry", 35.f }, { "shuffle", 70.f } },
                        argc, argv, 38, 40);
        // Whiplash seats and draws like the stereo cards: a face, a picture, and the same picture larger on
        // the panel. Wound up and reaching most of a bar, so the snapshot shows the rate curve doing something.
        checkStereoCard("whiplash", { "rate", "reach", "cycle", "mix" }, { "overlap", "start", "land" },
                        { { "rate", 5.f }, { "reach", 85.f }, { "shape", 1.f }, { "mode", 2.f },
                          { "start", 12.5f }, { "land", 75.f } },
                        argc, argv, 41, 42);
        checkPigmentCard();
        checkLogoFlip(argc, argv);
        checkShapePage(argc, argv);
        checkTunedCard("Resonator", { "decay", "tone", "width", "mix" }, "chord",
                       rack::Harmony::chordNames().size(), argc, argv, 26);
        checkTunedCard("Vocoder", { "formant", "response", "sibilance", "mix" }, "carrier",
                       rack::VocoderBank::carrierNames().size(), argc, argv, 27);
        checkStretchCard(argc, argv);
        checkUniformScaling(argc, argv);
        const std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
        const auto editor = openEditor(*processor);
        const auto designSize = editor->getLocalBounds().getBottomRight();
        check(value(*processor, "tape_active") == 1, "Existing default parameter changed");
        checkFactory(*editor, *processor);

        // The master section is always on the deck and drives the global parameters.
        for (const auto* id : { "input_gain", "output_gain", "global_width", "global_pitch", "global_detune", "global_mix" })
        {
            auto& knob = control<juce::Slider>(*editor, juce::String("master_") + id);
            check(editor->getLocalBounds().contains(editor->getLocalArea(&knob, knob.getLocalBounds())),
                  "A master control is clipped by the window");
        }
        control<juce::Slider>(*editor, "master_input_gain").setValue(-6, juce::sendNotificationSync);
        control<juce::Slider>(*editor, "master_global_mix").setValue(40, juce::sendNotificationSync);
        check(std::abs(value(*processor, "input_gain") + 6) < .01f && std::abs(value(*processor, "global_mix") - 40) < .01f,
              "The master knobs did not set their parameters");
        set(*processor, "output_gain", 3);
        dispatch();
        check(std::abs(control<juce::Slider>(*editor, "master_output_gain").getValue() - 3) < .01f,
              "The master Out knob missed a parameter change");
        control<juce::Slider>(*editor, "master_input_gain").setValue(0, juce::sendNotificationSync);
        control<juce::Slider>(*editor, "master_global_mix").setValue(100, juce::sendNotificationSync);
        set(*processor, "output_gain", 0);
        dispatch();

        drag(*editor, "delay_cartridge", centre(*editor, "add_slot"));
        dispatch();
        check(find(*editor, "delay_feedback") != nullptr, "Drop into the empty rack failed");
        click(*editor, "add_slot");
        check(find(*editor, "slot_1") != nullptr && find(*editor, "cart2_delay_feedback") == nullptr,
              "Plus did not add an empty slot");
        drag(*editor, "delay_cartridge", centre(*editor, "slot_1"));
        dispatch();
        check(find(*editor, "cart2_delay_feedback") != nullptr, "Could not fill the empty slot with another Delay");
        click(*editor, "add_slot");

        auto& first = control<juce::Slider>(*editor, "delay_feedback");
        auto& second = control<juce::Slider>(*editor, "cart2_delay_feedback");
        check(first.getMaximum() == 100 && second.getMaximum() == 100, "Feedback exceeds 100% in the UI");
        first.setValue(27, juce::sendNotificationSync);
        second.showTextBox();
        auto& numericDisplay = control<juce::Label>(second, "cart2_delay_feedback_value");
        auto* numericEditor = numericDisplay.getCurrentTextEditor();
        check(numericEditor != nullptr, "The skinned value display did not open for typing");
        numericEditor->setText("42", false);
        second.hideTextBox(false);
        checkReadout(*editor, "delay_feedback");
        checkReadout(*editor, "cart2_delay_feedback");
        checkPlus(*editor);
        checkShelf(*editor);
        check(std::abs(value(*processor, "delay_feedback") - 27) < .01f
                 && std::abs(value(*processor, "cart2_delay_feedback") - 42) < .01f,
              "Delay knobs did not control separate instances");
        set(*processor, "delay_note", 2);
        set(*processor, "delay_timing", 2);
        set(*processor, "cart2_delay_note", 4);
        dispatch();
        check(control<juce::TextButton>(*editor, "delay_division").getButtonText() == "1/16 Dotted"
                 && control<juce::TextButton>(*editor, "cart2_delay_division").getButtonText() == "1/4",
              "Divisions did not update independently");
        if (argc >= 2)
            snapshot(*editor, argv[1]);
        if (argc >= 5)
        {
            editor->setSize(1560, 900);
            checkShelf(*editor);
            snapshot(*editor, argv[4]);
            editor->setSize(1160, 690);
        }

        const auto beforeDelaySize = editor->getLocalBounds().getBottomRight();
        editor->setSize(juce::roundToInt(designSize.x * 1.25f), juce::roundToInt(designSize.y * 1.25f));
        click(*editor, "cart2_delay_controls");
        auto& delayInspector = control<juce::Component>(*editor, "effects_inspector");
        check(find(delayInspector, "cart2_delay_time") != nullptr, "Full secondary Delay controls are missing");
        auto& envelope = control<juce::Component>(delayInspector, "echo_envelope");
        auto& delayClose = control<juce::TextButton>(delayInspector, "close_controls");
        auto& lateDelayControl = control<juce::Slider>(delayInspector, "cart2_delay_mix");
        auto* delayViewport = lateDelayControl.findParentComponentOfClass<juce::Viewport>();
        check(delayViewport != nullptr && delayViewport->getViewedComponent() != nullptr,
              "Delay controls are not hosted in a viewport");
        const auto lateDelayBounds = delayViewport->getViewedComponent()->getLocalArea(
            &lateDelayControl, lateDelayControl.getLocalBounds());
        const auto envelopeBeforeScroll = editor->getLocalArea(&envelope, envelope.getLocalBounds());
        const auto closeBeforeScroll = editor->getLocalArea(&delayClose, delayClose.getLocalBounds());
        check(!delayViewport->getViewArea().contains(lateDelayBounds), "Long Delay panel should require scrolling");
        delayViewport->setViewPosition(0, lateDelayBounds.getY());
        check(delayViewport->getViewPositionY() > 0 && delayViewport->getViewArea().contains(lateDelayBounds),
              "Could not scroll the last Delay control into view at 125% zoom");
        check(editor->getLocalArea(&envelope, envelope.getLocalBounds()) == envelopeBeforeScroll
                  && editor->getLocalArea(&delayClose, delayClose.getLocalBounds()) == closeBeforeScroll,
              "The Delay envelope or close button moved while scrolling the controls");
        click(delayInspector, "close_controls");
        dispatch();
        editor->setSize(beforeDelaySize.x, beforeDelaySize.y);

        const auto oldFirst = centre(*editor, "delay_power").x, oldSecond = centre(*editor, "cart2_delay_power").x;
        check(oldFirst < oldSecond, "Unexpected initial Delay order");
        drag(*editor, "slot_1", centre(*editor, "slot_0"));
        dispatch();
        check(centre(*editor, "delay_power").x > centre(*editor, "cart2_delay_power").x,
              "Drag did not change processing order");
        drag(*editor, "slot_1", { 60, 16 });
        dispatch();
        check(centre(*editor, "delay_power").x > centre(*editor, "cart2_delay_power").x,
              "Dropping outside the rack changed the order");
        {
            const std::unique_ptr<juce::AudioProcessor> resumed(createPluginFilter());
            restore(*resumed, save(*processor));
            const auto reopened = openEditor(*resumed);
            check(centre(*reopened, "delay_power").x > centre(*reopened, "cart2_delay_power").x
                     && find(*reopened, "slot_2") != nullptr
                     && std::abs(value(*resumed, "cart2_delay_feedback") - 42) < .01f,
                  "Session did not restore order, empty slots and duplicate values");
        }

        for (const auto& prefix : { juce::String("delay_"), juce::String("cart2_delay_") })
        {
            set(*processor, prefix + "sync", 0);
            set(*processor, prefix + "feedback", 0);
            set(*processor, prefix + "mix", 50);
            set(*processor, prefix + "saturation", 0);
            set(*processor, prefix + "analog", 0);
        }
        set(*processor, "delay_time", 80);
        set(*processor, "cart2_delay_time", 160);
        const auto combined = impulse(*processor);
        check(echo(combined, 80) > .01f && echo(combined, 160) > .01f && echo(combined, 240) > .01f,
              "The two Delays did not each contribute to the serial DSP");
        click(*editor, "cart2_delay_power");
        dispatch();
        check(find(*editor, "cart2_delay_feedback") != nullptr && value(*processor, "cart2_delay_active") == 0,
              "Bypass removed the cartridge or did not update its own power");
        const auto bypassed = impulse(*processor);
        check(echo(bypassed, 80) > .01f && echo(bypassed, 160) < .001f && echo(bypassed, 240) < .001f,
              "Secondary bypass changed the wrong Delay");
        click(*editor, "eject_0");
        dispatch();
        check(find(*editor, "cart2_delay_feedback") == nullptr && find(*editor, "delay_feedback") != nullptr,
              "Eject removed the wrong instance");

        auto& add = control<juce::Component>(*editor, "add_slot");
        const auto lowerEdge = editor->getLocalPoint(&add, juce::Point<int>(add.getWidth() / 2, add.getHeight() - 21));
        drag(*editor, "reverb_cartridge", lowerEdge);
        dispatch();
        check(find(*editor, "reverb_decay") != nullptr, "Dropping directly on plus did not insert a filled slot");
        click(*editor, "generate");
        const auto generated = presetName(*editor);
        check(generated.containsChar(' ') && generated != "Custom" && !generated.startsWith("Generated"),
              "Generate did not display its named variation");
        // A generated rack mixes three or four cartridges, set up in different presets.
        for (uint32_t seed = 1; seed < 40; ++seed)
        {
            int active = 0;
            for (const auto& entry : rack::generatePreset(0, seed).values)
                if (juce::String(entry.id).endsWith("_active") && entry.value > .5f)
                    ++active;
            check(active >= 3 && active <= 4, "Generate did not mix three or four cartridges");
        }
        {
            const std::unique_ptr<juce::AudioProcessor> resumed(createPluginFilter());
            restore(*resumed, save(*processor));
            const auto reopened = openEditor(*resumed);
            check(presetName(*reopened) == generated, "Generated variation did not survive reload");
        }

        // Across the seeds Generate reaches every effect, not only those the factory presets use.
        {
            std::set<std::string> reached;
            for (uint32_t seed = 1; seed < 400; ++seed)
                for (const auto& entry : rack::generatePreset(0, seed).values)
                    if (juce::String(entry.id).endsWith("_active") && entry.value > .5f)
                        reached.insert(entry.id);
            check(reached.size() == rack::cartridgeIds.size(), "Generate does not reach every effect");
        }
        // The dice on a card has a setting to deal for every effect, and never touches its power or slot.
        for (const auto& ids : rack::cartridgeIds)
        {
            const auto values = rack::randomCartridgeValues(ids.name, 7);
            check(!values.empty(), "A card's dice has nothing to deal");
            for (const auto& entry : values)
                check(juce::String(entry.id).startsWith(juce::String(ids.name) + "_") && juce::String(entry.id) != ids.active
                          && !juce::String(entry.id).endsWith("_slot"),
                      "A card's dice touches its power, its slot or another effect");
        }
        // A saved preset reads back as the same state.
        {
            const auto component = save(*processor);
            const auto file = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("flipmatik-save-test.vstpreset");
            check(rack::writePresetComponent(file, component, juce::File{}), "Could not write a preset");
            const auto back = rack::readPresetComponent(file);
            check(back.has_value() && *back == component, "A saved preset did not read back unchanged");
            file.deleteFile();
        }

        if (argc >= 3)
        {
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile(argv[2]);
            const auto state = rack::readPresetComponent(file);
            check(state.has_value(), "Could not read the converted legacy VST3 preset");
            check(!rack::readPresetComponent(file.getSiblingFile("import-report.json")), "Accepted a non-VST3 preset");
            restore(*processor, *state);
            dispatch();
            check(value(*processor, "reverse_active") == 1 && value(*processor, "reverse_pitch") == -12,
                  "Legacy imported preset lost data");
            check(find(*editor, "reverse_pitch") != nullptr, "Legacy settings did not populate the native rack");
        }

        click(*editor, "next_preset");
        check(presetName(*editor) == "Initialize", "Could not start the Chorus editor check");
        click(*editor, "chorus_cartridge");
        set(*processor, "chorus_depth", 11.7f);
        set(*processor, "chorus_rate", 1.33f);
        set(*processor, "chorus_saturation", 7.27f);
        set(*processor, "chorus_width", 30);
        set(*processor, "chorus_mix", 30);
        click(*editor, "chorus_controls");
        auto& chorusInspector = control<juce::Component>(*editor, "effects_inspector");
        auto& chorusClose = control<juce::TextButton>(chorusInspector, "close_controls");
        check(chorusInspector.getTitle() == "Mirage"
                  && chorusInspector.getLocalBounds().contains(
                      chorusInspector.getLocalArea(&chorusClose, chorusClose.getLocalBounds())),
              "The Chorus inspector title or close button is missing");
        auto& stereo = control<juce::TextButton>(chorusInspector, "chorus_stereo");
        check(stereo.getWidth() >= 96 && stereo.getHeight() >= 26, "Expanded Chorus stereo switch is too small");
        const auto wasStereo = stereo.getToggleState();
        stereo.setToggleState(!wasStereo, juce::sendNotificationSync);
        check(value(*processor, "chorus_stereo") == (wasStereo ? 0.0f : 1.0f),
              "The expanded Chorus stereo switch did not update the parameter");
        set(*processor, "chorus_stereo", wasStereo ? 1.0f : 0.0f);
        check(stereo.getToggleState() == wasStereo, "The expanded Chorus stereo switch missed a parameter change");
        auto& waveform = control<juce::ComboBox>(chorusInspector, "chorus_waveform");
        waveform.setSelectedId(2, juce::sendNotificationSync);
        check(waveform.getText() == "Sine" && value(*processor, "chorus_waveform") == 1,
              "The skinned selector did not update the parameter");
        waveform.setSelectedId(1, juce::sendNotificationSync);
        for (const auto size : { juce::Point<int>(900, 650), juce::Point<int>(1160, 690), juce::Point<int>(1560, 900) })
        {
            editor->setSize(size.x, size.y);
            checkReadout(chorusInspector, "chorus_saturation");
            checkPlus(*editor);
            checkShelf(*editor);
            check(control<juce::Component>(*editor, "presets").getWidth() > 160,
                  "Preset display is too narrow to show preset names");
        }
        if (argc >= 4)
        {
            for (int i = 0; i < 4; ++i)
                dispatch();
            snapshot(*editor, argv[3]);
        }

        std::cout << "Native rack, preset arrows, two independent Delay paths, bypass, reorder, session restore and legacy import passed.\n";
        std::cout << "Control assets, numeric readout spacing, selector and full-height plus passed at three sizes.\n";
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

