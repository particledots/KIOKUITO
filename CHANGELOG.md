# Changelog

## 0.3.1 — a stronger Warm (tested in Logic on the Intel Mac, 23 December 2026: works)

- Tape type Warm was hardly to be heard, even at 100%. It now has more saturation, softer highs and fuller lows: at 100%
  8 kHz is 9 dB down (was 2.7) and 80 Hz 2.8 dB up (was 1). Still no hiss and next to no wobble, and loud sounds keep their level.
- Projects saved with 0.3.0 that use Warm sound warmer, and so do the presets Tape Looper (Warm at 40%) and Four Heads (25%).
- Nothing else changed: Wobble, Worn, Broken, the notes, the settings of the presets and the controls are as in 0.3.0.

## 0.3.0 — milestone 3 (tested in Logic on the Intel Mac, 23 December 2026: works, but Warm was too weak, see 0.3.1)

- The tape sound: Tape on each deck, 0 to 100%, and four types (Warm, Wobble, Worn, Broken). On what a loop plays and what the
  other deck is fed; recordings and files stay clean.
- Notes from MIDI: Pitch, Pitch + retrigger, Held notes (chords of up to four), with a Root note. They reach KIOKUITO in the
  instrument slot, not in an Audio FX slot; the panel says so while none has come.
- The PRESET menu: Init and eight presets. They never touch the loops.
- No control was added, renamed or moved. Projects of 0.2.0 sound the same to the last bit, those of 0.1.0 within
  rounding (below 1 in a million). Tape and Notes did nothing before, so in projects of 0.1.0 and 0.2.0 they open at 0% and Off.

## 0.2.0 — milestone 2 (tested in Logic on both Macs, 23 December 2026: works, no issues)

- Monitor (On, When armed, Off), One-shot recording and playing, up to four playheads (all at one speed, or each at its own)
  with the minus button, Quantise, Rec sync and Retrig every on Logic's grid, a clock from the loop to either deck, Slew.
- The Old loops list: loop files no open KIOKUITO uses; the ones chosen there are moved to the Trash. A project now
  remembers which of its copies it has replaced.
- A loop whose project copy was thrown away in the Finder is written again when the project is saved.
- REC's lamp blinks while a deck is armed or waits for its line; the older playheads are drawn on the reels.
- With the new controls at their defaults the sound is the same as in 0.1.0: every build is compared with the engine of 0.1.0
  itself, and nothing may differ by more than 1 part in 10,000 (measured: rounding, below 1 in a million). No control was
  added, renamed or moved.

## 0.1.0 — milestone 1 (tested in Logic on both Macs, 23 December 2026: works, no issues)

- Two stereo decks: first recording, Overdub, Replace (punch-in), Erase, Retrigger, one level of Undo / Redo for each deck.
- Speed from -4x to +4x through zero, with Snap (Octaves, Steps, Semitones); the recording head moves with the tape. Start,
  Length down to 1 ms, Fade at the join. Reels that can be held and dragged.
- Input and Output crossfaders, Feed from deck to deck, Link, Max loop 3 or 5 minutes, Restart loops / Keep going.
- Loops as 24-bit WAV files: Save and Load on the panel, loops kept with the Logic project, a loop folder to choose, missing
  files and failed saves handled. No file is ever written over.
- The panel in the gold sections look, 1040 x 790 units, Zoom 75 to 200% (saved with the project). Controls of milestones 2
  and 3 are shown dimmed.
- The complete control list (61 controls) is fixed from this version: `check/golden/layout-0.1.0.txt`. A project saved by
  0.1.0 is stored in `check/golden/state-0.1.0.xml` and restored by every later version's check.
- Engine, file and plugin-layer tests, memory- and thread-error checkers, auval and pluginval (all can fail the build).
