# Changelog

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
