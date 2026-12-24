// The factory presets (the PRESET menu). Plain C++17, no JUCE.
//
// They are our own versions of what the Lúbadh's manual says its factory presets are for, with our own settings. Both
// decks get the same settings. A preset sets everything in LOOP, SOUND and MODES (what it does not mention goes back to
// its default) and Tape type, except the player's own levels: Input and Output. It never touches the loops, Rec, the
// faders, Feed, Link, Max loop, On play, Root note, the loop folder or Zoom.
//
// The chosen entry is saved with a project, so the order never changes: new ones only at the end.
//
// Two of the module's are left out: Classic needs a tape that records at a fixed speed (on the Later list), and
// Octave-Delay needs playheads started one by one at different speeds (the README says how, by hand).

#pragma once

#include "Params.h"

namespace kiokuito
{
namespace presets
{
    inline constexpr int kCount = 9;

    inline const char* name (int i)
    {
        static const char* const names[kCount] = { "Init", "Tape Looper", "Clean Looper", "On the Grid", "Four Heads",
                                                   "Note Line", "Note Layers", "Tape Keys", "Broken Tape" };
        return i >= 0 && i < kCount ? names[i] : "";
    }

    struct Preset { DeckParams deck; int tapeType = TapeWarm; };

    inline Preset get (int i)
    {
        Preset p;
        auto& d = p.deck;
        switch (i)
        {
            case 1:                                  // the everyday one: a little warmer, and layers fade slowly
                d.tape = 0.4f; d.fadeMs = 20.0f; d.dub = 0.9f;
                break;
            case 2:                                  // no tape sound, a long smooth join, layers never fade
                d.fadeMs = 100.0f; d.dub = 1.0f;
                break;
            case 3:                                  // loops of 1, 2 or 4 bars that stay with Logic
                d.recSync = 5; d.retrigEvery = 7; d.quant = 7; d.fadeMs = 5.0f; d.dub = 1.0f;
                break;
            case 4:                                  // the loop echoes itself at each third of its length
                d.heads = FourHeads; d.clockTo = ClockThis; d.clocks = 3; d.fadeMs = 30.0f; d.tape = 0.25f;
                break;
            case 5:                                  // one voice, played from the keys
                d.notes = NotesRetrig; d.fadeMs = 20.0f;
                break;
            case 6:                                  // notes over notes, each at its own pitch
                d.notes = NotesRetrig; d.heads = FourFree; d.fadeMs = 30.0f;
                break;
            case 7:                                  // chords from a loop, only while the keys are held
                d.notes = NotesHeld; d.heads = FourHeads; d.fadeMs = 60.0f; d.tape = 0.35f; p.tapeType = TapeWobble;
                break;
            case 8:                                  // all of it, and a tape that is slow to change its speed
                d.tape = 1.0f; p.tapeType = TapeBroken; d.fadeMs = 40.0f; d.slew = 0.55f;
                break;
            default: break;                          // Init
        }
        return p;
    }
}
}
