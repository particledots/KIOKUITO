// Colours, fonts and text helpers of the KIOKUITO panel.
// Copied from TZULATOR, which has them from Anamnesis 0.3.1 plugin/Source/Style.h (the "gold sections" look, approved
// 2026-11-26): black panel, gold hairline frames and flow lines, cream knob caps on black skirts, blue lamps as the
// only colour. Colours, fonts and drawing helpers are unchanged. Panel size and title text are KIOKUITO's.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>

namespace KkStyle
{
    inline juce::Colour panel()       { return juce::Colour (0xFF0B0B0C); }
    inline juce::Colour window()      { return juce::Colour (0xFF0B0B0C); }   // behind the rounded panel corners
    inline juce::Colour gold()        { return juce::Colour (0xFFB08D57); }   // frames, lines, outlines
    inline juce::Colour goldText()    { return juce::Colour (0xFFD4B27A); }   // the title, section and row titles
    inline juce::Colour text()        { return juce::Colour (0xFFE8E1D0); }   // labels, chosen settings
    inline juce::Colour soft()        { return juce::Colour (0xFFB5AC98); }   // labels of switches that are off
    inline juce::Colour muted()       { return juce::Colour (0xFFA39886); }   // values, choices not chosen
    inline juce::Colour faint()       { return juce::Colour (0xFF5E574B); }
    inline juce::Colour wave()        { return juce::Colour (0xFFE8E1D0).withAlpha (0.30f); }
    inline juce::Colour lamp()        { return juce::Colour (0xFF4C9BFF); }   // lit lamps
    inline juce::Colour lampText()    { return juce::Colour (0xFF7DB6FF); }
    inline juce::Colour lampFill()    { return juce::Colour (0xFF1B3A66); }   // highlighted menu entry
    inline juce::Colour skirt()       { return juce::Colour (0xFF121212); }   // knob skirts
    inline juce::Colour skirtLine()   { return juce::Colour (0xFF2E2A22); }
    inline juce::Colour cap()         { return juce::Colour (0xFFE9E2D2); }   // knob caps
    inline juce::Colour capLine()     { return juce::Colour (0xFFBFB6A2); }
    inline juce::Colour pointer()     { return juce::Colour (0xFF161514); }
    inline juce::Colour menu()        { return juce::Colour (0xFF16161A); }   // pop-up menus

    inline constexpr float dimAlpha = 0.38f;        // a control that does nothing at the moment, or comes later

    // The panel is designed at 1040 x 790 units and scaled to the window (the Zoom menu).
    inline constexpr int panelW = 1040;
    inline constexpr int panelH = 790;

    // The title "KIOKUITO" is centred at x = 520 and must stay between these two x positions at every zoom
    // (inside the two gold ornament lines; checked by KiokuitoCheck, also in the drawn pixels).
    inline constexpr float titleLeft = 430.0f, titleRight = 610.0f, titleSize = 24.0f, titleSpacing = 4.0f, titleBaseline = 34.0f;
    inline constexpr float ornamentLeftEnd = 416.0f, ornamentRightStart = 624.0f;

    // Space Grotesk (built in, so every Mac and the check measure the same). size = the draft's font size.
    // spacing = extra letter spacing in units (the draft's letter-spacing).
    juce::Font font (float size, bool medium = false, float spacing = 0.0f);
    // Marcellus (built in): the title.
    juce::Font titleFont();

    // The fonts of the panel's recurring texts (as COMPLICATOR 0.3.1).
    inline juce::Font capsFont()  { return font (11.0f, false, 2.0f); }    // section titles
    inline juce::Font rowFont()   { return font (11.0f, false, 1.5f); }    // row titles
    inline juce::Font labelFont() { return font (10.0f, false, 1.2f); }    // knob labels
    inline juce::Font menuFont()  { return font (10.5f, false, 0.2f); }    // what a closed menu shows
    inline juce::Font pillFont()  { return font (11.0f, false, 0.8f); }    // switch labels

    // Every text the fixed artwork draws can be recorded (for the check program: no text collides or leaves the panel).
    inline std::vector<juce::Rectangle<float>>*& textLog() { static std::vector<juce::Rectangle<float>>* p = nullptr; return p; }

    inline float widthOf (const juce::String& s, const juce::Font& f)
    {
        juce::GlyphArrangement ga;
        ga.addLineOfText (f, s, 0.0f, 0.0f);
        return ga.getBoundingBox (0, -1, true).getWidth();
    }
    inline float textWidth (const juce::String& s, float size, bool medium = false, float spacing = 0.0f)
    {
        return widthOf (s, font (size, medium, spacing));
    }
    inline float titleWidth() { return widthOf ("KIOKUITO", titleFont()); }

    inline void textIn (juce::Graphics& g, const juce::String& s, const juce::Font& f, float x, float y, juce::Colour c,
                        juce::Justification just)
    {
        g.setColour (c);
        g.setFont (f);
        const float asc = f.getAscent(), h = f.getHeight();
        const float w = 600.0f;
        juce::Rectangle<float> r;
        if (just == juce::Justification::centredLeft)       r = { x, y - asc, w, h };
        else if (just == juce::Justification::centredRight) r = { x - w, y - asc, w, h };
        else                                                 r = { x - w * 0.5f, y - asc, w, h };
        g.drawText (s, r, just, false);
        if (auto* log = textLog())
        {
            const float tw = widthOf (s, f);
            const float left = just == juce::Justification::centredLeft ? x : just == juce::Justification::centredRight ? x - tw : x - tw * 0.5f;
            log->push_back ({ left, y - f.getAscent() * 0.8f, tw, f.getAscent() * 0.8f + 2.0f });
        }
    }

    // Text centred on x (or starting / ending at x), with y as its baseline, like the draft's SVG text.
    inline void textAt (juce::Graphics& g, const juce::String& s, float x, float y, juce::Colour c, float size = 11.0f,
                        juce::Justification just = juce::Justification::centred, bool medium = false, float spacing = 0.0f)
    {
        textIn (g, s, font (size, medium, spacing), x, y, c, just);
    }

    // A lamp: lit = blue with a soft halo; off = a thin ring. 'a' = the control's dimming (1 or dimAlpha).
    inline void drawLamp (juce::Graphics& g, float cx, float cy, bool lit, float r = 3.2f, float a = 1.0f)
    {
        if (lit)
        {
            g.setColour (lamp().withAlpha (0.22f * a));
            g.fillEllipse (cx - r * 2.2f, cy - r * 2.2f, r * 4.4f, r * 4.4f);
            g.setColour (lamp().withMultipliedAlpha (a));
            g.fillEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f);
        }
        else
        {
            g.setColour (muted().withMultipliedAlpha (a));
            g.drawEllipse (cx - r + 0.3f, cy - r + 0.3f, r * 2.0f - 0.6f, r * 2.0f - 0.6f, 0.9f);
        }
    }

    // Dimming (from Triune): a dimmed control draws itself at dimAlpha. This is done in each control's own drawing rather
    // than with Component::setAlpha, which makes JUCE draw the control through an extra picture every time (measured:
    // about 20 times slower for the whole panel).
    inline float dimOf (const juce::Component& c) { return (bool) c.getProperties()["dim"] ? dimAlpha : 1.0f; }
    inline void setDim (juce::Component& c, bool dim)
    {
        if ((bool) c.getProperties()["dim"] == dim) return;
        c.getProperties().set ("dim", dim);
        if (auto* cb = dynamic_cast<juce::ComboBox*> (&c))
            cb->setColour (juce::ComboBox::textColourId, text().withAlpha (dim ? dimAlpha : 1.0f));
        c.repaint();
    }
}
