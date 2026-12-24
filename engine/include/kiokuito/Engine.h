// The KIOKUITO engine: two decks, the crossfaders between them and the track, the feeds from deck to deck, and Link.
// Plain C++17, no JUCE, no plugin code.
//
// What is heard: the track itself (once, never doubled, whichever decks it goes to) plus both loops through the Output
// crossfader. What a deck records: its share of the track, plus the other deck's LOOP turned up by Feed. The feed takes
// the loop off the other tape, never the live signal, so there is no path that can howl; layers that pile up between the
// decks are held below full scale on the tape. Monitor can close the track's way through a deck.
//
// The tape sound (TapeSound.h) is laid over each deck's loop here, so it is in what is heard and in what is fed.
//
// Logic's grid (Rec sync, Retrig every) and the decks' clocks are worked out here, to the sample.

#pragma once

#include "Deck.h"
#include "Grid.h"
#include "TapeSound.h"

#include <chrono>
#include <memory>

namespace kiokuito
{
    class Engine
    {
    public:
        Engine();
        ~Engine();

        void prepare (double sampleRate);                 // keeps the loops, also when the rate changes
        void setParams (const Params& p) { next = p; }    // before each process call
        // In and out may be the same memory. inR may be null (mono).
        void process (const float* inL, const float* inR, float* outL, float* outR, int n, Transport t = {},
                      const NoteEvent* notes = nullptr, int noteCount = 0);     // notes in the order of their samples

        // ---- from any other thread ----
        void press (int deck, int buttons) { buttons_[deck].fetch_or (buttons); }
        void drag (int deck, bool on, float speed) { dragRate[deck].store (speed); dragHeld[deck].store (on); }
        const DeckView& view (int deck) const { return decks[deck].view; }
        bool takeRecordStopped (int deck) { return decks[deck].recordStopped.exchange (false); }
        bool takeOutOfMemory() { const bool a = decks[0].outOfMemory.exchange (false), b = decks[1].outOfMemory.exchange (false); return a || b; }
        // A project is being opened: its Rec switches are set, not pressed. Hold before the controls change, let go after.
        void holdSwitches (bool on) { settle.store (on ? 2 : 1); }
        void settleSwitches() { holdSwitches (false); }
        uint64_t newStamp() { return stamps.fetch_add (1); }

        // The loop on a deck at this instant (null when it is empty). Works whether audio is running or not.
        std::shared_ptr<Shot> snapshot (int deck);
        // Puts a loop on a deck; what was there can be brought back with Undo. shot->stamp must come from newStamp().
        void load (int deck, std::shared_ptr<Shot> shot);

        // Call regularly (a few times a second or more). While no audio runs, the buttons and loads are done here.
        void idle (const Params& p);
        int  maxMinutes() const { return maxNow.load(); }
        bool audioRunning() const;
        ChunkPool& chunkPool() { return pool; }

    private:
        struct Lock
        {
            explicit Lock (std::atomic<bool>& f) : flag (f) { while (flag.exchange (true, std::memory_order_acquire)) std::this_thread::yield(); }
            ~Lock() { flag.store (false, std::memory_order_release); }
            std::atomic<bool>& flag;
        };
        void serve();                                     // snapshots and loads asked for by other threads (audio role)
        void passOn (const Params&);
        float dryTarget() const;
        static int64_t nowMs() { return std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::steady_clock::now().time_since_epoch()).count(); }

        std::atomic<uint64_t> stamps { 1 };
        ChunkPool pool;
        Deck decks[2];
        TapeSound tapes[2];

        std::atomic<bool> busy { false };
        std::atomic<int64_t> lastAudio { -100000 };
        int64_t expected = -1;                            // the song position the next block should have
        Params next, prm;
        bool linked = false, aligning = false, first = true, wasPlaying = false, transportSeen = false, freshStart = true;
        std::atomic<int> maxNow { 5 };
        std::atomic<int> buttons_[2] { { 0 }, { 0 } };
        std::atomic<float> dragRate[2] { { 0.0f }, { 0.0f } };
        std::atomic<bool> dragHeld[2] { { false }, { false } };

        std::mutex askLock;                               // one asking thread at a time
        std::atomic<Shot*> wanted[2] { { nullptr }, { nullptr } };
        std::atomic<Shot*> incoming[2] { { nullptr }, { nullptr } };
        std::shared_ptr<Shot> held[2], heldBefore[2];     // loads, kept alive until the deck has taken them

        GridWatch recGrid[2], retrigGrid[2];
        std::atomic<int> settle { 0 };                   // 2: at every block, 1: once more
        bool letThrough[2] { true, true };

        double rate = 48000.0;
        double glide = 0.01;
        struct Smooth { double v = 0.0; float t = 0.0f; float next (double g) { v += g * ((double) t - v); if (std::fabs ((double) t - v) < 1.0e-6) v = t; return (float) v; } };
        Smooth in_[2], out_[2], cross_[2], dry, feed[2];
        float loop[2][2] {};
    };
}
