// The controls Logic sees: 61, fixed for good from version 0.1.0 (ids, order, ranges, menus). New ones only at the end.
//
// Every deck has the same 26; deck A's ids end in A, deck B's in B. Controls that belong to milestones 2 and 3 exist and
// are saved, but do nothing yet (the panel shows them dimmed, with their milestone).

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace KkParams
{
    enum DeckControl
    {
        dRec, dErase, dRetrig, dUndo, dRecStyle, dSpeed, dSnap, dStart, dLength, dFade, dInLevel, dDub, dOutLevel,
        dSlew, dTape, dMonitor, dRecMode, dPlayMode, dHeads, dHeadOff, dQuant, dRecSync, dRetrigEvery, dClockDiv, dClockTo, dNotes,
        kDeckControls
    };
    inline constexpr const char* const deckIds[kDeckControls] = {
        "rec", "erase", "retrig", "undo", "recStyle", "speed", "snap", "start", "length", "fade", "inLevel", "dub", "outLevel",
        "slew", "tape", "monitor", "recMode", "playMode", "heads", "headOff", "quant", "recSync", "retrigEvery", "clockDiv", "clockTo", "notes" };
    inline constexpr int kSharedControls = 9, kNumControls = 2 * kDeckControls + kSharedControls;

    // The id of a deck's control: deckId (0, dSpeed) = "speedA".
    inline juce::String deckId (int deck, DeckControl c) { return juce::String (deckIds[c]) + (deck == 0 ? "A" : "B"); }

    inline constexpr const char* auxIn = "auxIn";
    inline constexpr const char* auxOut = "auxOut";
    inline constexpr const char* feedAB = "feedAB";
    inline constexpr const char* feedBA = "feedBA";
    inline constexpr const char* link = "link";
    inline constexpr const char* maxLoop = "maxLoop";
    inline constexpr const char* onPlay = "onPlay";
    inline constexpr const char* tapeType = "tapeType";
    inline constexpr const char* rootNote = "rootNote";

    // Which milestone a control comes to life in (1, 2 or 3).
    int milestoneOf (DeckControl);

    juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    // Read-outs, shared by Logic and the panel.
    juce::String speedText (float rate);
    juce::String percentText (float v);
    juce::String fadeText (float ms);
    juce::String inLevelText (float knob);
    juce::String outLevelText (float knob);
    juce::String feedText (float v);
    juce::String crossText (float v);
    juce::String slewText (float knob);
}
