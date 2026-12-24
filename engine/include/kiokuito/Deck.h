// One deck: a tape loop with a head that plays and records. Plain C++17, no JUCE.
//
//   - The first recording makes the loop. Recording again adds a layer (Overdub: the old sound is kept at Dub level) or
//     takes its place (Replace). The recording head moves with the tape, so Speed changes what is recorded too.
//   - After the first recording 250 ms more are recorded past the end (the "tail"). At the join the tail fades out while
//     the start fades in, so the loop keeps its exact length and does not click. The fade belongs to the place on the
//     tape, not to a moment in time, so it works the same forwards, backwards and at every speed.
//   - Every jump of the head (Retrigger, a moved Start or Length) is a 3 ms crossfade between the old and new place.
//   - Erase, Undo and Load fade the deck out for 5 ms, swap the tape, and fade in again.
//   - With several playheads the newest one is the head described above: it follows Start on Retrigger, and it is the one
//     that records. The older ones only play. Each fades in while the head's jump fades out, so nothing is heard twice.
//   - Notes move the speed (Pitch), start the playing part as well (Pitch + retrigger), or are the only thing that plays it
//     (Held notes: one playhead for each key held down). A first recording takes no notice of them.
//   - A loop keeps its own sample rate. In a project at another rate it is read at a matching speed, so nothing is ever
//     converted and nothing is lost.

#pragma once

#include "Curves.h"
#include "Params.h"
#include "TapeMemory.h"
#include "TapeReader.h"

#include <atomic>

namespace kiokuito
{
    inline constexpr int kPictureBars = 150;
    inline constexpr int kMostHeads = 4;

    // What the panel shows of a deck. Safe to read at any time.
    struct DeckView
    {
        enum State { Empty = 0, RecordingFirst, Playing, Overdubbing, Replacing, Paused, Resting };     // Resting: one-shot, waiting for Retrigger
        enum Waiting { Nothing = 0, Armed, ForLine, ForPlay, ForLineToStop };
        std::atomic<int> state { Empty };
        std::atomic<double> loopSeconds { 0.0 }, headSeconds { 0.0 }, startSeconds { 0.0 }, lengthSeconds { 0.0 };
        std::atomic<float> speed { 0.0f };
        std::atomic<double> turned { 0.0 };                 // seconds of tape that have passed the head, signed (the reel's angle)
        std::atomic<int> undo { 0 };                        // 0 nothing, 1 Undo, 2 Redo
        std::atomic<uint64_t> stamp { 0 };                  // which version of the contents is on the deck (0 = empty)
        std::atomic<int> waiting { Nothing };
        std::atomic<int> heads { 1 };                       // playheads running; [0] is the newest, the one that records
        std::atomic<double> headAt[kMostHeads];             // where they are, in seconds
        std::atomic<float> bars[kPictureBars];
        DeckView() { for (auto& b : bars) b.store (0.0f); for (auto& h : headAt) h.store (0.0); }
    };

    class Deck
    {
    public:
        Deck (ChunkPool& p, std::atomic<uint64_t>& stampSource) : pool (p), stamps (stampSource) {}
        ~Deck() { tape.clear (pool); undoTape.clear (pool); }

        void prepare (double hostRate);
        void setParams (const DeckParams&, int maxMinutes, int rootNote);
        void press (int buttons)             { pressed |= buttons; }
        void load (const Shot* s)            { loading = s; }       // kept by the engine until loadDone()
        bool loadDone() const                { return loading == nullptr; }
        void setDrag (bool on, float speed) { dragged = on; dragRate = speed; }
        void restart();                      // Logic started playing: back to Start, at once
        void pause();                        // Logic stopped: end a recording and stop the tape
        void resume();
        bool alignTo (const Deck& other);    // Link was switched on: go to the same place in the loop; false = ask again

        // ---- milestone 2 ----
        void setSong (bool rolling, bool stopped) { songRolls = rolling; songStopped = stopped; }    // Rec sync has lines to wait for; Logic stands still
        void line()                          { onLine = true; }     // the sample to come is on Rec sync's grid
        void trigger (double samplesAgo);          // retrigger by the grid or a clock, which was due that long ago
        bool takeClock (double& ago)         { const bool c = clocked; clocked = false; ago = clockLate; return c; }
        bool lets() const;                   // the input is let through (Monitor)
        void settleSwitch();                 // the Rec switch was set by a project or by Link, not pressed
        void copySwitch (const Deck& other);

        // ---- milestone 3 ----
        void noteOn (int note);
        void noteOff (int note);
        void allNotesOff();
        float moving() const;                // how fast the tape runs, 0..1, and how far it is faded in (for its hiss)
        bool hushed() const                  { return tape.empty() || playGate <= 0.0f; }    // nothing of it is heard

        // One sample: what is to be recorded comes in, the loop goes out.
        void tick (float inL, float inR, float& outL, float& outR);
        void endBlock();
        void idle();                         // no audio is running: do what the buttons asked for, without fades

        bool empty() const { return tape.empty() && state != First; }
        const Tape& contents() const { return tape; }

        DeckView view;
        std::atomic<bool> recordStopped { false };   // the deck stopped recording by itself: switch the Rec button off
        std::atomic<bool> outOfMemory { false };

    private:
        enum State { Idle, First, Over };
        struct Region { int64_t start = 0, length = 0; bool operator== (const Region& o) const { return start == o.start && length == o.length; } };
        struct Head
        {
            Region region;
            double p = 0.0;              // place in the region, 0 .. length
            double fade = 0.0;           // the join's crossfade, in frames
            bool join = false;           // the join's crossfade applies (not on the way in after a jump to the start)
            double was1 = 0.0, was2 = 0.0;   // where it was one and two samples ago (for recording)
            int moves = 0;
        };
        // A playhead with its jump crossfade. The deck's own (the newest) and the older ones that only play.
        struct Player
        {
            Head head, old;
            float cross = 1.0f;              // the jump crossfade: 0 = old place, 1 = new
            float vol = 1.0f;                // fades in and out in 3 ms
            bool  ending = false;            // one-shot: past the end, fading out
            bool  bare = false;              // (backwards: read without the join's crossfade meanwhile)
            float left = 1.0f;               // how much of that fade is left
            double rate = 1.0, held = 1.0;   // FourFree: its own speed
            int note = -1;                   // the note that started it
        };
        struct Extra : Player
        {
            bool live = false, leaving = false;
            bool  inStep = true;             // runs at the deck's speed (Four); else at its own (FourFree)
            float fall = 0.0f;               // how fast it fades out when it leaves; 0 = in 3 ms
            float duck = 1.0f;               // steps aside while it crosses the recording head at another speed
            unsigned born = 0;
            TapeReader reader { true };
        };
        struct Pending { int64_t frame; float l, r, w, keep; double odo; };

        Region wantedRegion() const;
        double wantedFade (const Region&) const;
        void placeHead (Head&, double p, double speed) const;
        void jump (Player&, double p, double speed);
        void readHead (TapeReader&, const Head&, double stride, float& l, float& r, bool bare = false);
        void readLoop (TapeReader&, double u, double stride, double fade, float& l, float& r);
        void writeHead (Head&, float gain);
        void writeAt (const Region&, int64_t k, bool join, double fade, float l, float r, float w);
        void layLoop (int64_t u, float l, float r, float w);
        void queue (int64_t frame, float l, float r, float w, float keep);
        void commit (const Pending&);
        void flush (double lag);
        void moveHead (Player&, Head&, double delta, bool main);
        double moveOnce (Player&, double delta);
        double follow (const Player&, const Region&) const;
        void followHeads (const Deck& other);
        float endingGain (const Player&) const;
        template <typename F> void crossed (double a, double b, F&&) const;
        void beginEdit();
        // the Rec switch, Monitor's arming and Rec sync
        void recSwitch();
        void askStart();
        void askStop();
        void begin();
        void ended();
        // passes and playheads
        bool once() const { return prm.playMode == OneShot; }
        bool freeSpeeds() const { return prm.heads == FourFree; }
        bool byKeys() const { return prm.notes == NotesHeld; }                   // only keys start a playhead
        bool jumpsInSpeed() const { return freeSpeeds() || prm.notes == NotesRetrig || prm.notes == NotesHeld; }
        void retune();
        void leapTo (double speed);
        void startNote (int note);
        void jumpToNote (int note);
        void trimHeads();
        void letGo (Extra&);
        void letGoOwn();
        void startPass (double late = 0.0);
        void park();
        bool retrigger();
        Extra* stash (bool asItIs);
        Extra* freeExtra();
        void endHeads (bool atOnce);
        void removeOldest();
        void playExtras (float& l, float& r);
        void tellClock (double samplesAgo) { clocked = true; clockLate = std::max (0.0, samplesAgo); }
        void watchClock (double before, double delta, double passed);
        void startRecording();
        void stopRecording (bool withTail);
        void finishTail();
        void sealTail();
        void applyEdit (int what);
        void adoptTape (bool fromStart);
        void updatePicture (int bars);
        void publish();
        void measureLast();
        void measureSlice (int64_t);

        ChunkPool& pool;
        TapeReader reader;
        std::atomic<uint64_t>& stamps;

        double host = 48000.0, ratio = 1.0;
        DeckParams prm;
        int maxMinutes = 5;

        Tape tape, undoTape;
        bool undoValid = false, undoIsRedo = false;
        const Shot* loading = nullptr;
        int pressed = 0, edit = 0;                   // edit: the one being faded for (a Button, or 8 = load)

        State state = Idle;
        bool recSeen = false;
        float recGain = 0.0f, keep = 0.9f;           // how far the recording is faded in; how much old sound stays
        float heard = 1.0f;                          // the old sound during Replace
        float gate = 1.0f, playGate = 1.0f;
        bool paused = false;
        double rate = 1.0;                           // (double: a float would settle a hair beside the exact speed)
        float rateTarget = 1.0f;
        bool dragged = false;
        float dragRate = 0.0f;

        Player own;                                  // the newest playhead
        Head& head = own.head;
        Head& old = own.old;
        float& cross = own.cross;
        bool jumpWaiting = false;

        // milestone 2
        static constexpr int kExtras = 12;           // three older playheads, and some on their way out
        Extra extra[kExtras];
        TapeReader second;                           // for the old place while it runs at another speed
        TapeReader among { true };                   // for the deck's own playhead while it is one of several
        int extras = 0;                              // how many are live
        unsigned births = 0;
        float limiting = 0.0f;                       // several playheads together are held below full scale
        bool resting = false;                        // one-shot: silent until Retrigger
        bool alone = false;                          // the jump that is waiting starts afresh with one playhead
        bool timed = false;                          // it comes from the grid or a clock ...
        double late = 0.0;                           // ... and was due this many samples ago
        double oldRate = 1.0;                        // the speed at the old place
        double held = 1.0;                           // FourFree: the newest playhead's speed
        double filterRate = 1.0;
        double slewGoal = 1.0, slewStep = 0.0;
        float slewKnob = 0.0f;
        bool slewing = false;
        bool wantRec = false;                        // recording is wanted (it fades in and out)
        bool armed = false, waitStart = false, waitStop = false, onLine = false, ignoreNext = false;
        bool songRolls = false, songStopped = false;
        double passLeft = 0.0;                       // one-shot recording: frames still to go; 0 = no end
        // milestone 3
        float knobSpeed = 1.0f;                      // what Speed and Snap say; rateTarget is that with the note
        int root = 60, lastNote = -1;
        bool down[128] {};                           // the keys held down
        int queued[kMostHeads] {}, queuedNotes = 0;  // notes that start one after the other while recording
        int lastNotes = NotesOff;
        double tailStep = 1.0;                       // how fast the tail after a first recording goes on

        bool clocked = false, passTold = false;
        double clockLate = 0.0;
        int lastMode = Looping, lastHeads = OneHead;

        double firstPos = 0.0, firstWas1 = 0.0, firstWas2 = 0.0;   // the first recording's head
        int firstMoves = 0;
        int tailLeft = 0;                            // samples of tail still to record

        float hist[2][4] {};                         // the last four input samples
        struct LowPass { float ic1 = 0, ic2 = 0; } lp[2][2];

        static constexpr int kQueue = 2048;
        Pending waiting[kQueue];
        unsigned qHead = 0, qTail = 0;
        double odo = 0.0;
        int64_t lastSlice[2] = { -1, -1 };
        int pictureAt = 0;
        double turned = 0.0;
        float stepJump = 0.0f, stepRec = 0.0f, stepGate = 0.0f, glideRate = 0.0f, glideDrag = 0.0f, glideKeep = 0.0f;
    };
}
