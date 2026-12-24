#include "Controls.h"
#include <KkFontData.h>

using namespace KkStyle;

// ------------------------------------------------------------------------------------------------ fonts

namespace
{
    juce::Typeface::Ptr load (const char* data, int size)
    {
        return juce::Typeface::createSystemTypefaceFor (data, (size_t) size);
    }
    struct Faces
    {
        juce::Typeface::Ptr regular = load (KkFontData::SpaceGroteskRegular_ttf, KkFontData::SpaceGroteskRegular_ttfSize);
        juce::Typeface::Ptr medium  = load (KkFontData::SpaceGroteskMedium_ttf, KkFontData::SpaceGroteskMedium_ttfSize);
        juce::Typeface::Ptr title   = load (KkFontData::MarcellusRegular_ttf, KkFontData::MarcellusRegular_ttfSize);
    };
    Faces& faces() { static Faces f; return f; }

    juce::Font make (juce::Typeface::Ptr face, float size, float spacing)
    {
        // If a font could not be read for any reason, fall back to the system font rather than draw nothing.
        juce::FontOptions o = face != nullptr ? juce::FontOptions (face) : juce::FontOptions();
        juce::Font f (o.withPointHeight (size));
        if (spacing > 0.0f)
            f = f.withExtraKerningFactor (spacing / f.getHeight());
        return f;
    }

    constexpr float kPillPad = 24.4f;      // what a segment needs beside its label (the lamp left of it, and room)
}

juce::Font KkStyle::font (float size, bool medium, float spacing)
{
    return make (medium ? faces().medium : faces().regular, size, spacing);
}

juce::Font KkStyle::titleFont()
{
    return make (faces().title, titleSize, titleSpacing);
}

// ------------------------------------------------------------------------------------------------ look

KkLookAndFeel::KkLookAndFeel()
{
    setColour (juce::PopupMenu::backgroundColourId, menu());
    setColour (juce::PopupMenu::textColourId, text());
    setColour (juce::PopupMenu::highlightedBackgroundColourId, lampFill());
    setColour (juce::PopupMenu::highlightedTextColourId, text());
    setColour (juce::ComboBox::textColourId, text());
    setColour (juce::ComboBox::backgroundColourId, panel());
    setColour (juce::ComboBox::outlineColourId, gold());
    setColour (juce::ComboBox::arrowColourId, gold());
    setColour (juce::BubbleComponent::backgroundColourId, menu());
    setColour (juce::BubbleComponent::outlineColourId, gold());
    setColour (juce::TooltipWindow::textColourId, text());
    setColour (juce::Label::textColourId, text());
}

void KkLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end,
                                      juce::Slider& slider)
{
    const float dimA = dimOf (slider);
    const auto r = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h);
    const float ring = juce::jmin (r.getWidth(), r.getHeight()) * 0.5f - 2.0f;   // the gold range arc (2 units of margin)
    const float u = 2.0f * ring / 62.0f;                                   // one panel unit of the 62-unit knob
    const auto c = r.getCentre();

    // The gold range arc (7:30 round to 4:30) with a dot at each end is drawn here, not in the fixed artwork,
    // so a dimmed knob dims with its arc.
    {
        juce::Path arcPath;
        arcPath.addCentredArc (c.x, c.y, ring, ring, 0.0f, juce::degreesToRadians (-135.0f), juce::degreesToRadians (135.0f), true);
        g.setColour (gold().withMultipliedAlpha (dimA));
        g.strokePath (arcPath, juce::PathStrokeType (0.9f));
        const float d = ring * 0.70710678f;
        g.fillEllipse (c.x - d - 1.8f, c.y + d - 1.8f, 3.6f, 3.6f);
        g.fillEllipse (c.x + d - 1.8f, c.y + d - 1.8f, 3.6f, 3.6f);
    }
    auto disc = [&] (float radius, juce::Colour fill, juce::Colour line, float lw)
    {
        g.setColour (fill.withMultipliedAlpha (dimA));
        g.fillEllipse (c.x - radius, c.y - radius, radius * 2.0f, radius * 2.0f);
        g.setColour (line.withMultipliedAlpha (dimA));
        g.drawEllipse (c.x - radius, c.y - radius, radius * 2.0f, radius * 2.0f, lw);
    };
    disc (22.0f * u, skirt(), skirtLine(), 1.2f * u);
    disc (16.0f * u, cap(), capLine(), 0.8f * u);

    const float a = start + pos * (end - start);
    const float sx = std::sin (a), sy = -std::cos (a);
    juce::Path p;
    p.startNewSubPath (c.x + 5.0f * u * sx, c.y + 5.0f * u * sy);
    p.lineTo (c.x + 15.0f * u * sx, c.y + 15.0f * u * sy);
    g.setColour (pointer().withMultipliedAlpha (dimA));
    g.strokePath (p, juce::PathStrokeType (juce::jmax (2.0f * u, 1.2f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void KkLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) w, (float) h).reduced (0.5f);
    g.setColour (gold().withMultipliedAlpha (dimOf (box)));
    g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 0.8f);
    juce::Path chevron;
    const float cx = (float) w - 13.0f, cy = (float) h * 0.5f;
    chevron.startNewSubPath (cx - 4.0f, cy - 2.5f);
    chevron.lineTo (cx, cy + 2.5f);
    chevron.lineTo (cx + 4.0f, cy - 2.5f);
    g.strokePath (chevron, juce::PathStrokeType (0.9f));
}

void KkLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBorderSize (juce::BorderSize<int> (0));
    label.setBounds (0, 0, box.getWidth() - 14, box.getHeight());
    label.setJustificationType (juce::Justification::centred);
    label.setFont (menuFont());
}

void KkLookAndFeel::drawComboBoxTextWhenNothingSelected (juce::Graphics& g, juce::ComboBox& box, juce::Label& label)
{
    g.setColour (box.findColour (juce::ComboBox::textColourId));
    g.setFont (menuFont());
    g.drawText (box.getTextWhenNothingSelected(), label.getBounds(), juce::Justification::centred, false);
}

// ------------------------------------------------------------------------------------------------ knob

KkKnob::KkKnob (juce::AudioProcessorValueTreeState& state, const char* paramId)
    : juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox)
{
    setRotaryParameters (juce::degreesToRadians (-135.0f), juce::degreesToRadians (135.0f), true);
    setPopupDisplayEnabled (true, true, nullptr);
    setVelocityModeParameters (0.6, 1, 0.0, true, juce::ModifierKeys::shiftModifier);   // hold Shift for fine moves
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, paramId, *this);
    if (auto* p = state.getParameter (paramId))
        setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));   // double-click: back to default
}

// ------------------------------------------------------------------------------------------------ fader

void KkLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float,
                                      juce::Slider::SliderStyle, juce::Slider& slider)
{
    const float a = dimOf (slider);
    const float cy = (float) y + (float) h * 0.5f;
    const float left = (float) x - 10.0f, right = (float) (x + w) + 10.0f;       // x .. x+w is where the cap's centre goes
    const juce::Rectangle<float> slot (left + 0.5f, cy - 7.0f, right - left - 1.0f, 14.0f);
    g.setColour (skirt().withMultipliedAlpha (a));
    g.fillRoundedRectangle (slot, 7.0f);
    g.setColour (gold().withMultipliedAlpha (a));
    g.drawRoundedRectangle (slot, 7.0f, 0.9f);
    g.setColour (muted().withMultipliedAlpha (a));
    g.fillRect ((float) x - 2.0f, cy - 0.6f, (float) w + 4.0f, 1.2f);
    const juce::Rectangle<float> cap_ (pos - 6.0f, cy - 9.5f, 12.0f, 19.0f);
    g.setColour (cap().withMultipliedAlpha (a));
    g.fillRoundedRectangle (cap_, 3.0f);
    g.setColour (capLine().withMultipliedAlpha (a));
    g.drawRoundedRectangle (cap_, 3.0f, 0.8f);
    g.setColour (pointer().withMultipliedAlpha (a));
    g.fillRect (pos - 0.8f, cy - 7.0f, 1.6f, 14.0f);
}

KkFader::KkFader (juce::AudioProcessorValueTreeState& state, const char* paramId)
    : juce::Slider (juce::Slider::LinearHorizontal, juce::Slider::NoTextBox)
{
    setPopupDisplayEnabled (true, true, nullptr);
    setSliderSnapsToMousePosition (false);
    setVelocityModeParameters (0.6, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, paramId, *this);
    if (auto* p = state.getParameter (paramId))
        setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
}

// ------------------------------------------------------------------------------------------------ button

KkButton::KkButton (juce::RangedAudioParameter& p, bool latching)
    : param (p), latch (latching), attachment (p, [this] (float v) { on = v > 0.5f; repaint(); }, nullptr)
{
    attachment.sendInitialUpdate();
}

void KkButton::paint (juce::Graphics& g)
{
    const auto c = getLocalBounds().toFloat().getCentre();
    const float a = dimOf (*this);
    auto disc = [&] (float r, juce::Colour fill, juce::Colour line, float lw)
    {
        g.setColour (fill.withMultipliedAlpha (a));
        g.fillEllipse (c.x - r, c.y - r, 2.0f * r, 2.0f * r);
        g.setColour (line.withMultipliedAlpha (a));
        g.drawEllipse (c.x - r, c.y - r, 2.0f * r, 2.0f * r, lw);
    };
    disc (15.0f, skirt(), gold(), 0.9f);
    disc (held ? 8.2f : 9.0f, cap(), capLine(), 0.9f);
    if (lampLit()) drawLamp (g, c.x, c.y, true, 3.6f, a);
}

void KkButton::press()
{
    if (! isEnabled() || held) return;
    held = true;
    if (latch) { attachment.setValueAsCompleteGesture (on ? 0.0f : 1.0f); repaint(); return; }
    attachment.beginGesture();
    attachment.setValueAsPartOfGesture (1.0f);
}

void KkButton::release()
{
    if (! held) return;
    held = false;
    repaint();
    if (latch) return;
    attachment.setValueAsPartOfGesture (0.0f);
    attachment.endGesture();
}

// ------------------------------------------------------------------------------------------------ push button

namespace { juce::Font pushFont() { return font (10.5f, false, 1.2f); } }

bool KkPush::labelFits() const { return widthOf (words, pushFont()) <= (float) getWidth() - 14.0f; }

void KkPush::paint (juce::Graphics& g)
{
    const float a = dimOf (*this);
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour ((down ? lampFill() : skirt()).withMultipliedAlpha (a));
    g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    g.setColour (gold().withMultipliedAlpha (a));
    g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 0.8f);
    textIn (g, words, pushFont(), r.getCentreX(), r.getCentreY() + 3.8f, text().withMultipliedAlpha (a), juce::Justification::centred);
}

// ------------------------------------------------------------------------------------------------ segments

KkSegments::KkSegments (juce::RangedAudioParameter& p, juce::StringArray l, Kind k, float rowHeight)
    : param (p), labels (std::move (l)), kind (k), rowH (rowHeight),
      attachment (p, [this] (float v) { selected = juce::roundToInt (v); repaint(); }, nullptr)
{
    attachment.sendInitialUpdate();
}

float KkSegments::pillMinWidth (const juce::StringArray& l)
{
    float t = 0.0f;
    for (const auto& s : l) t += widthOf (s, pillFont()) + kPillPad;
    return t;
}

float KkSegments::optionWidth (const juce::String& label)
{
    return std::ceil (17.0f + widthOf (label, font (11.0f, false, 1.3f)) + 4.0f);     // lamp, gap, label
}

std::vector<float> KkSegments::pillEdges() const
{
    // Segments share the width in proportion to what their labels need.
    const int n = labels.size();
    std::vector<float> need ((size_t) n), edges ((size_t) n + 1);
    float total = 0.0f;
    for (int i = 0; i < n; ++i) total += (need[(size_t) i] = widthOf (labels[i], pillFont()) + kPillPad);
    float x = 0.0f;
    edges[0] = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        x += need[(size_t) i] * (float) getWidth() / total;
        edges[(size_t) i + 1] = x;
    }
    return edges;
}

bool KkSegments::labelsFit() const
{
    const int n = labels.size();
    if (kind == Kind::Pill)
        return pillMinWidth (labels) <= (float) getWidth() + 0.01f;
    if (kind == Kind::Option)
        return optionWidth (labels[0]) <= (float) getWidth() + 0.01f;
    for (int i = 0; i < n; ++i)
        if (16.0f + widthOf (labels[i], font (10.0f, false, 0.8f)) > (float) getWidth()) return false;
    return (float) n * rowH <= (float) getHeight() + 0.01f;
}

void KkSegments::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const int n = labels.size();
    const float a = dimOf (*this);

    switch (kind)
    {
        case Kind::Option:
        {
            const bool on = selected == 1;
            drawLamp (g, b.getX() + 8.0f, b.getCentreY(), on, on ? 3.2f : 3.0f, a);
            textIn (g, labels[0], font (11.0f, false, 1.3f), b.getX() + 17.0f, b.getCentreY() + 4.0f,
                    (on ? text() : soft()).withMultipliedAlpha (a), juce::Justification::centredLeft);
            return;
        }

        case Kind::List:
        {
            for (int i = 0; i < n; ++i)
            {
                const float cy = b.getY() + rowH * ((float) i + 0.5f);
                const bool on = selected == i;
                drawLamp (g, b.getX() + 7.0f, cy, on, on ? 3.2f : 3.0f, a);
                textIn (g, labels[i], font (10.0f, false, 0.8f), b.getX() + 16.0f, cy + 3.6f, (on ? text() : muted()).withMultipliedAlpha (a),
                        juce::Justification::centredLeft);
            }
            return;
        }

        case Kind::Pill:
        {
            const auto r = b.reduced (0.5f);
            g.setColour (gold().withMultipliedAlpha (a));
            g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 0.7f);
            const auto e = pillEdges();
            for (int i = 1; i < n; ++i)
                g.fillRect (e[(size_t) i] - 0.35f, r.getY() + 0.5f, 0.7f, r.getHeight() - 1.0f);
            for (int i = 0; i < n; ++i)
            {
                const bool on = selected == i;
                const float cx = (e[(size_t) i] + e[(size_t) i + 1]) * 0.5f, cy = r.getCentreY();
                textIn (g, labels[i], pillFont(), cx, cy + 4.0f, (on ? text() : muted()).withMultipliedAlpha (a), juce::Justification::centred);
                if (on)
                    drawLamp (g, cx - widthOf (labels[i], pillFont()) * 0.5f - 7.0f, cy, true, 2.2f, a);
            }
            return;
        }
    }
}

void KkSegments::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled()) return;
    const int n = labels.size();
    if (kind == Kind::Option)
    {
        attachment.setValueAsCompleteGesture (selected == 1 ? 0.0f : 1.0f);
        return;
    }
    int i = 0;
    if (kind == Kind::List)
        i = juce::jlimit (0, n - 1, (int) ((float) e.y / rowH));
    else
    {
        const auto edges = pillEdges();
        while (i < n - 1 && (float) e.x >= edges[(size_t) i + 1]) ++i;
    }
    attachment.setValueAsCompleteGesture ((float) i);
}

// ------------------------------------------------------------------------------------------------ menu

KkMenu::KkMenu (juce::AudioProcessorValueTreeState& state, const char* paramId, const juce::String& name, const juce::StringArray& shorter)
{
    setName (name);
    if (auto* p = dynamic_cast<juce::AudioParameterChoice*> (state.getParameter (paramId)))
        for (int i = 0; i < p->choices.size(); ++i)
            addItem (i < shorter.size() ? shorter[i] : p->choices[i].toUpperCase(), i + 1);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, paramId, *this);
}
