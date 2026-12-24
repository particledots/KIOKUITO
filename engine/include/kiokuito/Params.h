// Everything the controls can say to the engine, as plain numbers. Plain C++17, no JUCE.
//
// The plugin has 61 controls from version 0.1.0 on.

#pragma once

namespace kiokuito
{
    inline constexpr int kDecks = 2;

    enum SnapMode   { SnapOff = 0, SnapOctaves, SnapSteps, SnapSemitones };
    enum RecStyle   { Overdub = 0, Replace };
    enum OnPlay     { RestartLoops = 0, KeepGoing };
    enum MonitorMode { MonitorOn = 0, MonitorArmed, MonitorOff };
    enum PassMode   { Looping = 0, OneShot };              // for recording and for playing
    enum HeadsMode  { OneHead = 0, FourHeads, FourFree };  // FourFree: each playhead keeps the speed it was started with
    enum ClockTo    { ClockOff = 0, ClockThis, ClockOther };
    enum NotesMode  { NotesOff = 0, NotesPitch, NotesRetrig, NotesHeld };
    enum TapeType   { TapeWarm = 0, TapeWobble, TapeWorn, TapeBroken };

    struct DeckParams
    {
        bool  rec = false;           // a switch: recording while it is on
        int   recStyle = Overdub;
        float speed = 0.5f;          // knob -1..+1: see Curves.h (0.5 = original speed, 0 = stopped)
        int   snap = SnapOff;
        float start = 0.0f;          // 0..1 of the loop
        float length = 1.0f;         // knob 0..1: see Curves.h (1 = the whole loop)
        float fadeMs = 10.0f;        // the crossfade at the loop's join
        float inLevel = 0.5f;        // knob 0..1: 0.5 = 0 dB, 1 = +12 dB
        float dub = 0.9f;            // how much of the old sound an overdub keeps
        float outLevel = 1.0f;       // knob 0..1: 1 = 0 dB
        // milestone 2; at these defaults a deck does exactly what it did in 0.1.0
        float slew = 0.0f;           // knob 0..1: see slewSeconds in Curves.h
        int   monitor = MonitorOn;
        int   recMode = Looping, playMode = Looping;
        int   heads = OneHead;
        int   quant = 0;             // menu entry: see quantiseParts
        int   recSync = 0, retrigEvery = 0;     // menu entries: see Grid.h
        int   clocks = 4;            // clocks for each pass of the playing part
        int   clockTo = ClockOff;
        // milestone 3; the same again
        float tape = 0.0f;           // how much tape sound: see TapeSound.h
        int   notes = NotesOff;
    };

    struct Params
    {
        DeckParams deck[kDecks];
        float auxIn = 0.0f;          // -1 = deck A only, 0 = both, +1 = deck B only
        float auxOut = 0.0f;
        float feedAB = 0.0f;         // how much of deck A's loop is recorded by deck B
        float feedBA = 0.0f;
        bool  link = false;
        int   maxMinutes = 5;        // 3 or 5; taken up only while both decks are empty
        int   onPlay = RestartLoops;
        int   tapeType = TapeWarm;
        int   rootNote = 60;         // the note that plays at Speed's own speed (60 = C3 in Logic)
    };

    // A note from Logic, on its exact sample of the block. note < 0: let go of all of them.
    struct NoteEvent { int at = 0, note = -1; bool on = false; };

    // The buttons that are pressed rather than switched.
    enum Button { BtnErase = 1, BtnRetrig = 2, BtnUndo = 4, BtnHeadOff = 16 };      // (8: a load, inside the deck)
}
