# KIOKUITO

An original AU effect (also built as VST3) for Logic Pro: a two-deck tape looper. Record, overdub, replace and erase loops
of up to five minutes on two decks, play them at any speed forwards and backwards, bounce them from deck to deck. Inspired
by the Instruō Lúbadh with firmware V2. It is not a copy, contains no Instruō code, firmware, presets or artwork, and is
not affiliated with Instruō. The module's manual was used only to understand what the controls do.

In Logic: **Audio FX > Audio Units > particledots > KIOKUITO** (mono, stereo or mono-to-stereo).

Status: **milestone 2 of 3 (version 0.2.0) finished: tested in Logic on both Macs on 23 December 2026.** Milestone 3 is next.

## First loop

1. Put KIOKUITO on an audio track with something to play and press Play in Logic (Logic only runs effects while it plays).
2. Press **REC** on deck A, play, press **REC** again: that is the loop, and it plays at once.
3. **REC** again lays a new layer over it. **UNDO** takes the layer away, **UNDO** again brings it back.
4. Turn **SPEED** left of the middle to play backwards, **START** and **LENGTH** to play only a part.
5. Press **SAVE** to keep the loop as a WAV file. Saving the Logic project keeps the loops with it too.

## The controls

Both decks have the same controls. Those marked M3 on the panel come with milestone 3; they already exist for Logic, so
projects and automation never break, but do nothing yet.

| Control | What it does |
|---|---|
| **REC** | Switch. On an empty deck the first recording makes the loop (it also closes by itself at the maximum length). On a deck with a loop it records over it, round and round, until switched off. |
| **OVERDUB / REPLACE** | Overdub adds to what is there; Replace (punch-in) takes its place, and the old sound is silent meanwhile. |
| **ERASE** | Empties the deck. |
| **RETRIG** | Back to Start. |
| **UNDO** | Undoes the deck's last recording, erase or load. Pressed again it redoes it. One level, for each deck. |
| **SPEED** | -4x to +4x, stopped in the middle; the dots mark 0.5x, 1x, 2x and 4x each way. The recording head moves with the tape, so Speed changes what is recorded too. |
| **SNAP** | Off / Octaves / Steps (octaves and fifths) / Semitones. |
| **START, LENGTH** | Where the playing part begins, and how long it is: from 1 ms to all of it. It may run on past the end of the loop into its beginning. |
| **FADE** | The crossfade at the join, 1 to 250 ms. |
| **INPUT** | What the deck records and passes on: silent to +12 dB, 0 dB in the middle. |
| **DUB LEVEL** | How much of the old sound an overdub keeps. 90% at first; 100% loses nothing. |
| **OUTPUT** | The loop's level, also for what the other deck is fed. |
| **SLEW** | How long a change of Speed takes: off, 10 ms to 5 s. Also through zero, and when a reel is let go. |
| **The reel** | The ring is the whole loop with its sound; the gold arc is the part that plays; the blue line is the play head (thinner lines: older playheads). Hold or drag the reel with the mouse to stop, push and pull the tape. |

| Modes | What it does |
|---|---|
| **MONITOR** | **On**: the track is heard through the deck. **When armed**: the first REC press arms the deck and lets the track through, the second records, the third stops and plays; ERASE disarms without erasing. REC's lamp blinks while armed. **Off**: only the loop is heard. The track still comes through the other deck, unless its Monitor is closed too or the INPUT fader is all the way over. |
| **RECORD** | **One-shot**: the first loop is recorded as usual; after that REC starts at the current place and stops by itself after one pass of the playing part. REC again stops it sooner. |
| **PLAY** | **One-shot**: RETRIG plays the part once, then the deck is silent. A new recording plays once. Logic's Play alone starts nothing. |
| **HEADS** | **Four**: each RETRIG adds a playhead from Start; with four running the oldest gives way. All follow Speed, Start and Length. **4 free** (Four, own speeds): each keeps the Speed it was started with (Slew does nothing here). The newest playhead is the one that records. Together they are held below full scale. **–** removes the oldest, never the last. |
| **QUANTISE** | Start and Length move in equal slices of the whole loop, never less than one slice. |
| **REC SYNC** | REC waits for Logic's next line to start, and again to stop; pressed again while waiting it is called off. With Logic stopped it waits for Play. One-shot recording starts on the line but ends after its one pass. |
| **RETRIG EVERY** | Retriggers on Logic's lines while Logic plays. With four heads each line adds one; one-shot plays once a line. |
| **CLOCK, CLOCK TO** | That many clocks, evenly, in each pass of the playing part (it follows Speed and the newest playhead). They retrigger the other deck, or this one: then the first slice repeats, and with four heads it makes echoes. |

Lines of 2, 4 and 8 bars are counted from bar 1 as if the time signature never changed. With **When armed** every change of
the REC switch counts as one press, also in automation. LINK takes in all of these.

| Shared | What it does |
|---|---|
| **INPUT** fader | Which deck records the track: A, both, B. |
| **OUTPUT** fader | Which deck is heard: A, both, B. |
| **FEED A > B, B > A** | How much of one deck's loop the other deck records. Off at first. |
| **LINK** | Deck B follows deck A's controls and stays in step with it to the sample. Its own settings come back when Link goes off. |
| **MAX LOOP** | 3 or 5 minutes for each deck. Can be changed only while both decks are empty; it never cuts a loop. |
| **ON PLAY** | **Restart loops**: the loops stop with Logic and start from Start when Logic plays (REC or RETRIG starts a deck while Logic is stopped). **Keep going**: the loops take no notice of Logic's Play and Stop. |
| **FOLDER** | Where the loop files are kept. Asked once, remembered on this computer. |

Double-click a knob to return it to its default; hold Shift while dragging for finer moves. **Zoom** (top right) is 75 to
200% and is saved with the project.

## Loops and files

- Loops are stereo. **24-bit WAV** at the sample rate they were recorded at, exactly as long as the loop. About 17 MB a
  minute at 48 kHz: 86 MB for five minutes.
- **SAVE** writes a new file in `Saved loops` inside the loop folder (first `Music/KIOKUITO`). The panel shows **NOT
  SAVED** in a cream tag until then, and again as soon as the loop changes.
- **Saving the Logic project** writes loops that are in no file yet to `Project loops`. The project itself holds only links.
  When the project is opened again, the loops come back.
- **No file is ever written over, and KIOKUITO never deletes one.** A changed loop gets a new file. The older copy stays,
  because Logic does not tell a plugin whether a project was really saved, and another version of the project may need it.
- **OLD LOOPS** lists the files in `Project loops` that no open KIOKUITO uses, with their sizes: first those replaced by a
  newer copy, then those that may belong to other projects (or were replaced under 0.1.0, which did not note it). Click the
  ones you want gone, then **Move to Trash** twice. Nothing else is ever touched, loops saved with SAVE are not listed, and
  if a drive has no Trash nothing is deleted. Save the Logic project first. A file put back from the Trash is found again.
- Files are recognised by a number inside them, so they are found again when they were renamed or moved within the loop
  folder. If a file is missing the deck shows **LOOP MISSING**, stays empty, and the project keeps its link; when the drive
  is connected again the loop comes back by itself.
- If a save fails (disk full, drive gone) the message line says so and the loop stays on the deck.
- **LOAD** takes any WAV file (8 to 32 bit, mono or stereo, any sample rate). Longer than five minutes: the first five.
  The project then gets a copy of its own.
- Nothing is converted: a loop keeps its own sample rate and is read at a matching speed.
- A **first recording still running** when the project is saved is not a loop yet and is not kept.

## Memory and CPU

Memory is claimed only as sound is recorded: an empty KIOKUITO's engine holds about 4 MB, two full five-minute loops about 240 MB,
and with complete Undo copies of both 470 to 480 MB (at 48 kHz; twice that at 96 kHz). The build fails above 30 MB empty or 500 MB full.

CPU, measured on GitHub's machine, in % of one core: 0.2% with both decks playing, 0.3% with both overdubbing, 1% at the most
extreme setting (both decks overdubbing backwards at 3.5x). Four playheads on both decks: 1% to 1.3%, at the
most extreme setting 2.2% to 3.1%. The build fails above 2%, and above 4% with four playheads on both decks. GitHub's machines differ: a slow one takes about twice as long as these figures. The measured numbers are on each Actions run (ENGINE-LIMITS).

## How the module maps to the plugin

| Lúbadh | KIOKUITO |
|---|---|
| Input, Input Level, Output Level | the track; Input, Output |
| Aux input and output crossfades | the Input and Output faders |
| Output of one deck normalled to the other's input | Feed A > B, B > A (off at first) |
| Record, Erase, Retrigger | the same |
| Erase held + Record (punch-in) | Replace |
| Speed, Start, Length, Link | the same |
| Touch plates | dragging the reels |
| Time knob: dub level | Dub level |
| Time knob: crossfade, tape, slew | Fade; Tape (M3), Slew |
| Time knob: clock divisions; Clock output | Clock and Clock to |
| Shift + Time (quantise), monitoring, one-shot modes, multi-tap | Modes |
| Erase held + Retrigger (remove a tap) | the – button |
| CV inputs | Logic's automation; 1V/Oct: Notes (M3) |
| Presets on USB | the Preset menu (M3) |

Decided differently from the module: five minutes instead of ten; the feed takes the other deck's **loop**, never its live
input, so nothing can howl; the track is heard once however many decks it goes to.
Best guesses, where the manual is silent: the first recording always runs forwards, whatever way Speed points; Retrigger
while playing backwards starts from the end of the playing part; the shapes of the Speed and Length knobs; with several
playheads only the newest records; a one-shot loop stays silent when Logic starts.

## How it is built and checked

Every push runs the **Build KIOKUITO** workflow (GitHub Actions). Nothing is compiled on a Mac at home.

1. **Engine self-test** (Linux and macOS, Apple Silicon and Intel): the track passes bit for bit; a loop is exactly what was
   recorded; no clicks at the join at every speed and direction, nor when anything is swept, jumped, retriggered, undone or
   linked; overdubs land on the sample; layers piling up and decks feeding each other stay bounded; Undo and Redo exact;
   bounces identical; loops in projects at other sample rates; random use of everything; memory and CPU limits. For milestone
   2: every mode by itself and together, recording and retriggering on the lines to the sample at any block size and tempo,
   no clicks in 17 more kinds of automation.
   **Projects of 0.1.0 sound the same**: today's engine beside the engine of 0.1.0, compared sample by sample (measured
   difference: rounding, below one part in a million).
2. **Loop file test** (same machines): WAV formats and damaged files, disk full, folder gone, moved and renamed files, the
   project's links, several copies of the plugin, saving while recording, the Old loops list and the Trash; also under
   memory- and thread-error checkers.
3. **Plugin-layer check** (`KiokuitoCheck`): the control list against `check/golden/layout-0.1.0.txt`, saved projects of
   every version, loops coming back with a project, bounces much faster than real time, the side chain, and the panel (every
   text fits and touches nothing at any setting, later milestones dimmed, what the buttons and status words do, drawing
   cost). It uploads **panel-pictures**.
4. **macOS build**: AU and VST3, universal, ad-hoc signed, Apple's **auval** and **pluginval** (strictness 5). Any failure
   makes the build red. Then the package with the shared installer and INSTALL.txt.

## Reused code (all from particledots repos, none of them changed)

- **TZULATOR**: repo layout, workflow, check program, the panel's controls and drawing method, installer. `Style.h` (first
  from **Anamnesis**) is unchanged except for its name, the panel size and the title.
- **Phenome-Eon**: the idea of one Undo level that copies only what changes, the Steps list of Speed snap, how WAV files are
  read, finding moved files, the long-session test.
- **Anamnesis**: the crossfaded jump between two places on the tape, the soft limiter's idea.
- **Hashigo LPF / MODUQUAD**: being listed as an effect and as a MIDI-controlled effect; the side chain standing in for a
  silent track.
- **Spotykach**: nothing (its licence, AGPL, would have to come along, and nothing in it was clearly better).
- **New**: the tape memory in pieces, the deck (recording at any speed, the join that belongs to a place on the tape), the
  tape reader, feeds and Link, the loop library with its project copies, the reels.

## Folders

| Folder | What it is |
|---|---|
| `engine/` | The sound and the loop files. Plain C++, no plugin code. Reusable for later plugins. |
| `plugin/` | The plugin wrapper: what Logic sees, the list of controls (`Parameters`), and the panel. |
| `check/` | `KiokuitoCheck`, and its stored references (`golden/`). |
| `tools/install/` | The same installer as the other particledots plugins (unchanged). |
| `.github/workflows/` | The automatic build. |

## Getting the plugin

1. Open the **Actions** tab of this repo and click the latest **Build KIOKUITO** run.
2. At the bottom, under **Artifacts**, download **KIOKUITO-macOS** and unzip it (twice: the download is a zip containing
   `KIOKUITO-macOS.zip`).
3. In Terminal, once, clear the download block: `xattr -dr com.apple.quarantine ~/Downloads/KIOKUITO-macOS/*`
4. Double-click `Install-Unofficial-Plugin.command`. It asks for your Mac password once and installs the AU.
5. Restart Logic.

## Notes

- Universal binary (Apple Silicon and Intel), macOS 11 or newer, signed ad-hoc. Test machines: M4 Mac mini (macOS Tahoe,
  Logic Pro 11.2.2) and an Intel Mac (macOS 12.7.8, Logic Pro 10.7.8).
- Fixed identifiers (never to be changed): name KIOKUITO, bundle id `com.particledots.kiokuito`, manufacturer code `Pdot`,
  plugin code `Kiok`, AU type `aumf`. Internal name `Kiokuito`.
- The 61 controls are fixed from 0.1.0; new ones can only be added at the end.

## Plan

1. **Milestone 1 (0.1.0)**: both decks as a usable tape looper, with files, project saving and the real panel.
2. **Milestone 2 (0.2.0)**: monitoring, one-shot recording and playing, up to four playheads, quantise, sync to Logic's tempo,
   clock, slew, the Old loops list.
3. **Milestone 3**: the tape sound, notes from MIDI, presets, polish.

## Later (ideas, not built unless asked)

- Lo-fi half-rate storage mode.
- 16-bit save option.
- Fixed-speed recording (the tape always recording at 1x, as in the module's V1 firmware).
- A reverb in the tape sound.

## Test results

### 0.2.0 (milestone 2), 23 December 2026: works

Tested by Bryn in Logic on both Macs (M4 Mac mini and Intel Mac): everything works exactly as described. The build tested is
Actions run 51473018143 (commit ec2f24a).

The test list covered: a project saved by 0.1.0; Rec sync of 4 bars with Logic's cycle jumping back; When armed (arm, record,
stop); one-shot recording and playing; four playheads and the minus button; Slew from 1x to -1x; the Old loops list, moving a
replaced copy to the Trash, and reopening the project.

### 0.1.0 (milestone 1), 23 December 2026: works

Tested by Bryn in Logic on both Macs (M4 Mac mini and Intel Mac, see Notes): everything works as described, no issues.
The build tested is Actions run 51391386223 (commit 9a59281).

The test list covered: installing and the panel's look; the first recording and the join; overdub, Undo and Redo; sweeping
Speed through zero, moving Start and Length, dragging the reel; bouncing deck A to deck B with Feed; Logic's Stop and Play;
Save, and saving, closing and reopening the project with both loops; bouncing the same part twice.
