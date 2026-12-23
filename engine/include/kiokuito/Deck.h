// One deck: a tape loop with a head that plays and records. Plain C++17, no JUCE.
//
//   - The first recording makes the loop. Recording again adds a layer (Overdub: the old sound is kept at Dub level) or
//     takes its place (Replace). The recording head moves with the tape, so Speed changes what is recorded too.
//   - After the first recording 250 ms more are recorded past the end (the "tail"). At the join the tail fades out while
//     the start fades in, so the loop keeps its exact length and does not click. The fade belongs to the place on the
//     tape, not to a moment in time, so it works the same forwards, backwards and at every speed.
//   - Every jump of the head (Retrigger, a moved Start or Length) is a 3 ms crossfade between the old and new place.
//   - Erase, Undo and Load fade the deck out for 5 ms, swap the tape, and fade in again.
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

    // What the panel shows of a deck. Safe to read at any time.
    struct DeckView
    {
        enum State { Empty = 0, RecordingFirst, Playing, Overdubbing, Replacing, Paused };
        std::atomic<int> state { Empty };
        std::atomic<double> loopSeconds { 0.0 }, headSeconds { 0.0 }, startSeconds { 0.0 }, lengthSeconds { 0.0 };
        std::atomic<float> speed { 0.0f };
        std::atomic<double> turned { 0.0 };                 // seconds of tape that have passed the head, signed (the reel's angle)
        std::atomic<int> undo { 0 };                        // 0 nothing, 1 Undo, 2 Redo
        std::atomic<uint64_t> stamp { 0 };                  // which version of the contents is on the deck (0 = empty)
        std::atomic<float> bars[kPictureBars];
        DeckView() { for (auto& b : bars) b.store (0.0f); }
    };

    class Deck
    {
    public:
        Deck (ChunkPool& p, std::atomic<uint64_t>& stampSource) : pool (p), stamps (stampSource) {}
        ~Deck() { tape.clear (pool); undoTape.clear (pool); }

        void prepare (double hostRate);
        void setParams (const DeckParams&, int maxMinutes);
        void press (int buttons)             { pressed |= buttons; }
        void load (const Shot* s)            { loading = s; }       // kept by the engine until loadDone()
        bool loadDone() const                { return loading == nullptr; }
        void setDrag (bool on, float speed) { dragged = on; dragRate = speed; }
        void restart();                      // Logic started playing: back to Start, at once
        void pause();                        // Logic stopped: end a recording and stop the tape
        void resume();
        bool alignTo (const Deck& other);    // Link was switched on: go to the same place in the loop; false = ask again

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
        struct Pending { int64_t frame; float l, r, w, keep; double odo; };

        Region wantedRegion() const;
        double wantedFade (const Region&) const;
        void placeHead (Head&, double p) const;
        void jump (double p);
        void readHead (const Head&, double stride, float& l, float& r);
        void readLoop (double u, double stride, double fade, float& l, float& r);
        void writeHead (Head&, float gain);
        void writeAt (const Region&, int64_t k, bool join, double fade, float l, float r, float w);
        void layLoop (int64_t u, float l, float r, float w);
        void queue (int64_t frame, float l, float r, float w, float keep);
        void commit (const Pending&);
        void flush (double lag);
        void moveHead (Head&, double delta, bool main);
        template <typename F> void crossed (double a, double b, F&&) const;
        void beginEdit();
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
        bool recSeen = false, recCancel = false;
        float recGain = 0.0f, keep = 0.9f;           // how far the recording is faded in; how much old sound stays
        float heard = 1.0f;                          // the old sound during Replace
        float gate = 1.0f, playGate = 1.0f;
        bool paused = false;
        double rate = 1.0;                           // (double: a float would settle a hair beside the exact speed)
        float rateTarget = 1.0f;
        bool dragged = false;
        float dragRate = 0.0f;

        Head head, old;
        float cross = 1.0f;                          // the jump crossfade: 0 = old place, 1 = new
        bool jumpWaiting = false;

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
