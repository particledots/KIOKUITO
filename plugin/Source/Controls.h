// The panel's own controls: knobs, faders, switches (pill rows, lamp lists), round buttons, push buttons, menus, and the
// look. Copied from TZULATOR. New here: buttons that latch (Rec, Link) and the push buttons.

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Style.h"

class KkLookAndFeel : public juce::LookAndFeel_V4
{
public:
    KkLookAndFeel();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    // A fader: a slot with a cream cap.
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    int getSliderThumbRadius (juce::Slider&) override { return 10; }
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    void drawComboBoxTextWhenNothingSelected (juce::Graphics&, juce::ComboBox&, juce::Label&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return KkStyle::menuFont(); }
    juce::Font getPopupMenuFont() override { return KkStyle::font (13.0f); }
    juce::Font getSliderPopupFont (juce::Slider&) override { return KkStyle::font (13.0f); }
    juce::Font getLabelFont (juce::Label&) override { return KkStyle::menuFont(); }

    // The room a closed menu has for its text (panel units): the text is centred left of the arrow and must not reach it.
    static float menuTextRoom (const juce::ComboBox& box) { return (float) box.getWidth() - 20.0f; }
};

// A knob bound to one parameter: a black skirt with a cream cap and a dark pointer line, inside its gold range arc.
// The bounds are the arc's square plus 2 units, so the whole ring can be grabbed.
class KkKnob : public juce::Slider
{
public:
    KkKnob (juce::AudioProcessorValueTreeState&, const char* paramId);
private:
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

// A horizontal fader bound to one parameter.
class KkFader : public juce::Slider
{
public:
    KkFader (juce::AudioProcessorValueTreeState&, const char* paramId);
private:
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

// A round button bound to an on/off parameter. Momentary: on while it is held down. Latching (Rec, Link): a click
// switches it on, the next one off. A blue lamp lights in it while it is on.
class KkButton : public juce::Component
{
public:
    KkButton (juce::RangedAudioParameter&, bool latching);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override { press(); }
    void mouseUp (const juce::MouseEvent&) override { release(); }
    void press();               // what the mouse does (also used by the check program)
    void release();
    bool isDown() const { return on; }
    // Rec shows what the deck does rather than how the switch stands: 0 dark, 1 lit, -1 as the switch.
    void showLamp (int s) { if (s != lampState) { lampState = s; repaint(); } }
    bool lampLit() const { return lampState < 0 ? on : lampState > 0; }
private:
    juce::RangedAudioParameter& param;
    const bool latch;
    bool on = false, held = false;
    int lampState = -1;
    juce::ParameterAttachment attachment;
};

// A pill-shaped button that is not a control of the plugin (Save, Load, Folder ...).
class KkPush : public juce::Component
{
public:
    explicit KkPush (juce::String label) : words (std::move (label)) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override { down = isEnabled(); repaint(); }
    void mouseUp (const juce::MouseEvent& e) override { const bool was = down; down = false; repaint(); if (was && getLocalBounds().contains (e.getPosition())) click(); }
    void click() { if (isEnabled() && onClick) onClick(); }
    void setWords (const juce::String& s) { if (s != words) { words = s; repaint(); } }
    bool labelFits() const;
    std::function<void()> onClick;
private:
    juce::String words;
    bool down = false;
};

// A switch bound to one parameter, drawn in one of three ways:
//   Pill:   a row of choices in a gold pill; the chosen one is lit by a blue lamp. Segments are as wide as their labels need.
//   List:   choices stacked with a lamp each.
//   Option: one on/off lamp with its label.
class KkSegments : public juce::Component
{
public:
    enum class Kind { Pill, List, Option };
    KkSegments (juce::RangedAudioParameter&, juce::StringArray labels, Kind kind, float rowHeight = 15.0f);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    const juce::StringArray& getLabels() const { return labels; }
    // True when every label fits its segment / row (for the check program).
    bool labelsFit() const;
    // The width a pill needs at least for its labels; the width an Option needs.
    static float pillMinWidth (const juce::StringArray&);
    static float optionWidth (const juce::String& label);

private:
    std::vector<float> pillEdges() const;      // x of every segment border, 0 .. width
    juce::RangedAudioParameter& param;
    juce::StringArray labels;
    Kind kind;
    float rowH;
    int selected = 0;
    juce::ParameterAttachment attachment;
};

// A drop-down menu bound to a choice parameter. It shows the choices in capitals, like the rest of the panel.
class KkMenu : public juce::ComboBox
{
public:
    KkMenu (juce::AudioProcessorValueTreeState&, const char* paramId, const juce::String& name, const juce::StringArray& shorter = {});
private:
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachment;
};
