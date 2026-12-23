#include "Parameters.h"
#include <kiokuito/Params.h>
#include <kiokuito/Curves.h>

namespace KkParams
{

int milestoneOf (DeckControl c)
{
    if (c == dTape || c == dNotes) return 3;
    return c <= dOutLevel ? 1 : 2;
}

juce::String percentText (float v) { return juce::String (juce::roundToInt (v * 100.0f)) + "%"; }
juce::String speedText (float rate) { return std::fabs (rate) < 0.0005f ? juce::String ("stopped") : juce::String (rate, 2) + "x"; }
juce::String fadeText (float ms) { return juce::String (ms, ms < 9.95f ? 1 : 0) + " ms"; }
juce::String feedText (float v) { return v < 0.005f ? juce::String ("off") : percentText (v); }

static juce::String decibels (float gain) { return gain < 0.0001f ? juce::String ("silent") : juce::String (20.0f * std::log10 (gain) + 0.0f, 1).replace ("-0.0", "0.0") + " dB"; }
juce::String inLevelText (float knob)  { return decibels (kiokuito::inputGain (knob)); }
juce::String outLevelText (float knob) { return decibels (kiokuito::outputGain (knob)); }

juce::String crossText (float v)
{
    if (std::fabs (v) < 0.005f) return "both";
    if (std::fabs (v) > 0.995f) return v < 0.0f ? "A only" : "B only";
    return (v < 0.0f ? "to A " : "to B ") + percentText (std::fabs (v));
}

juce::String slewText (float knob)
{
    if (knob <= 0.0f) return "off";
    const float s = 0.01f * std::pow (500.0f, knob);              // 10 ms .. 5 s
    return s < 1.0f ? juce::String (juce::roundToInt (s * 1000.0f)) + " ms" : juce::String (s, 2) + " s";
}

namespace
{
    using Layout = juce::AudioProcessorValueTreeState::ParameterLayout;

    void addRange (Layout& l, const juce::String& id, const juce::String& name, juce::NormalisableRange<float> range, float def,
                   juce::String (*text) (float))
    {
        l.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, 1 }, name, std::move (range), def,
            juce::AudioParameterFloatAttributes().withStringFromValueFunction ([text] (float v, int) { return text (v); })));
    }
    void addFloat (Layout& l, const juce::String& id, const juce::String& name, float lo, float hi, float def, juce::String (*text) (float))
    {
        addRange (l, id, name, juce::NormalisableRange<float> (lo, hi, 0.0f), def, text);
    }
    void addChoice (Layout& l, const juce::String& id, const juce::String& name, const juce::StringArray& items, int def, bool automatable = true)
    {
        l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, 1 }, name, items, def,
                                                             juce::AudioParameterChoiceAttributes().withAutomatable (automatable)));
    }
    void addBool (Layout& l, const juce::String& id, const juce::String& name, bool def)
    {
        l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, 1 }, name, def));
    }

    juce::String knobSpeedText (float v) { return speedText (kiokuito::speedFromKnob (v, kiokuito::SnapOff)); }
    juce::String lengthText (float v) { return v >= 0.9995f ? juce::String ("full") : juce::String (v * v * v * 100.0f, 1) + "%"; }
    juce::String noteText (int n, int) { return juce::MidiMessage::getMidiNoteName (n, true, true, 3); }     // 60 = C3, as in Logic
}

juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    Layout l;
    const kiokuito::Params P;                 // the engine's defaults are the first-load settings
    const kiokuito::DeckParams& d = P.deck[0];
    const juce::StringArray grid { "Off", "1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars", "4 bars", "8 bars" };
    juce::StringArray clocks;
    for (int n : { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 16, 24, 32, 64 }) clocks.add (juce::String (n) + " per loop");

    juce::NormalisableRange<float> fade (1.0f, 250.0f, 0.0f);
    fade.setSkewForCentre (25.0f);

    for (int k = 0; k < 2; ++k)
    {
        const juce::String n = k == 0 ? "A " : "B ";
        auto id = [k] (DeckControl c) { return deckId (k, c); };
        addBool   (l, id (dRec), n + "Record", d.rec);
        addBool   (l, id (dErase), n + "Erase", false);
        addBool   (l, id (dRetrig), n + "Retrigger", false);
        addBool   (l, id (dUndo), n + "Undo", false);
        addChoice (l, id (dRecStyle), n + "Record style", { "Overdub", "Replace" }, d.recStyle);
        addFloat  (l, id (dSpeed), n + "Speed", -1.0f, 1.0f, d.speed, knobSpeedText);
        addChoice (l, id (dSnap), n + "Speed snap", { "Off", "Octaves", "Steps", "Semitones" }, d.snap);
        addFloat  (l, id (dStart), n + "Start", 0.0f, 1.0f, d.start, percentText);
        addFloat  (l, id (dLength), n + "Length", 0.0f, 1.0f, d.length, lengthText);
        addRange  (l, id (dFade), n + "Loop fade", fade, d.fadeMs, fadeText);
        addFloat  (l, id (dInLevel), n + "Input level", 0.0f, 1.0f, d.inLevel, inLevelText);
        addFloat  (l, id (dDub), n + "Dub level", 0.0f, 1.0f, d.dub, percentText);
        addFloat  (l, id (dOutLevel), n + "Output level", 0.0f, 1.0f, d.outLevel, outLevelText);
        addFloat  (l, id (dSlew), n + "Speed slew", 0.0f, 1.0f, 0.0f, slewText);
        addFloat  (l, id (dTape), n + "Tape", 0.0f, 1.0f, 0.0f, percentText);
        addChoice (l, id (dMonitor), n + "Monitor", { "On", "When armed", "Off" }, 0);
        addChoice (l, id (dRecMode), n + "Record mode", { "Looping", "One-shot" }, 0);
        addChoice (l, id (dPlayMode), n + "Play mode", { "Looping", "One-shot" }, 0);
        addChoice (l, id (dHeads), n + "Playheads", { "One", "Four", "Four, own speeds" }, 0);
        addBool   (l, id (dHeadOff), n + "Remove playhead", false);
        addChoice (l, id (dQuant), n + "Quantise", { "Off", "1/2", "1/3", "1/4", "1/6", "1/8", "1/12", "1/16", "1/24", "1/32", "1/64" }, 0);
        addChoice (l, id (dRecSync), n + "Record sync", grid, 0);
        addChoice (l, id (dRetrigEvery), n + "Retrigger every", grid, 0);
        addChoice (l, id (dClockDiv), n + "Clocks per loop", clocks, 3);
        addChoice (l, id (dClockTo), n + "Clock goes to", { "Off", "This deck", "Other deck" }, 0);
        addChoice (l, id (dNotes), n + "Notes", { "Off", "Pitch", "Pitch + retrigger", "Held notes" }, 0);
    }
    addFloat  (l, auxIn, "Input crossfade", -1.0f, 1.0f, P.auxIn, crossText);
    addFloat  (l, auxOut, "Output crossfade", -1.0f, 1.0f, P.auxOut, crossText);
    addFloat  (l, feedAB, "Feed A to B", 0.0f, 1.0f, P.feedAB, feedText);
    addFloat  (l, feedBA, "Feed B to A", 0.0f, 1.0f, P.feedBA, feedText);
    addBool   (l, link, "Link", P.link);
    addChoice (l, maxLoop, "Max loop length", { "3 minutes", "5 minutes" }, 1, false);
    addChoice (l, onPlay, "When Logic starts", { "Restart loops", "Keep going" }, P.onPlay);
    addChoice (l, tapeType, "Tape type", { "Warm", "Wobble", "Worn", "Broken" }, 0);
    l.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { rootNote, 1 }, "Root note", 24, 96, 60,
                                                      juce::AudioParameterIntAttributes().withStringFromValueFunction (noteText)));
    return l;
}

} // namespace KkParams
