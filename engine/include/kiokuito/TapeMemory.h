// The tape memory. Plain C++17, no JUCE.
//
// A loop is a list of small pieces ("chunks", a third of a second each at 48 kHz) instead of one long strip. That gives:
//   - memory is claimed only as sound is recorded; an empty deck holds nothing;
//   - Undo keeps the old list. A chunk is copied only when a new recording is about to change it, so Undo costs only what
//     was really changed, and undoing is just swapping two lists;
//   - saving takes the list as it is at one instant (a "Shot") while recording and playing go on undisturbed.
//
// The audio thread never asks the system for memory in normal use: a helper thread keeps a small stock of cleared chunks
// ready and takes back the ones no longer needed. Should the stock ever run out (a bounce runs much faster than real time),
// the chunk is made on the spot, so nothing recorded is lost.
//
// "Audio role": the code that runs in Engine::process, or in Engine::idle while no audio runs. Only one at a time (the
// engine's lock sees to that).

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace kiokuito
{
    struct Chunk
    {
        static constexpr int kShift = 14;
        static constexpr int kFrames = 1 << kShift;       // 16384
        static constexpr int kMask = kFrames - 1;
        static constexpr int kSliceShift = 9;             // the waveform picture: one value per 512 frames
        static constexpr int kSlices = kFrames >> kSliceShift;

        std::atomic<int> refs { 0 };
        float ch[2][kFrames];
        std::atomic<float> peak[kSlices];

        void wipe();
        void measure (int slice);                         // works out one value of the waveform picture
    };

    // A queue between two threads that never waits (one writer, one reader).
    template <int Size>
    class ChunkQueue
    {
    public:
        bool push (Chunk* c)
        {
            const auto w = head.load (std::memory_order_relaxed);
            if (w - tail.load (std::memory_order_acquire) >= (uint32_t) Size) return false;
            slot[w % Size] = c;
            head.store (w + 1, std::memory_order_release);
            return true;
        }
        Chunk* pop()
        {
            const auto r = tail.load (std::memory_order_relaxed);
            if (r == head.load (std::memory_order_acquire)) return nullptr;
            Chunk* c = slot[r % Size];
            tail.store (r + 1, std::memory_order_release);
            return c;
        }
        int count() const { return (int) (head.load (std::memory_order_acquire) - tail.load (std::memory_order_acquire)); }
    private:
        Chunk* slot[Size] {};
        std::atomic<uint32_t> head { 0 }, tail { 0 };
    };

    class ChunkPool
    {
    public:
        static constexpr int kStock = 24;                 // chunks kept ready (about 3 MB)
        ChunkPool();
        ~ChunkPool();

        // Audio role.
        Chunk* take();                                    // a cleared chunk with one reference; nullptr if memory ran out
        void release (Chunk* c);
        // Any other thread.
        static Chunk* make();
        static void releaseElsewhere (Chunk* c);

        int madeOnTheSpot() const { return onTheSpot.load(); }
        static long long chunksAlive() { return alive.load(); }   // over all engines (for the tests)
        void waitUntilTidy();                             // for the tests: until the helper has nothing left to do

    private:
        void run();
        bool tidy();
        ChunkQueue<64> ready;
        ChunkQueue<16384> returned;
        std::atomic<int> onTheSpot { 0 };
        static std::atomic<long long> alive;
        std::mutex m;
        std::condition_variable wake;
        bool quit = false;
        std::atomic<bool> tidying { false };
        std::thread helper;
        friend struct Shot;
    };

    // A loop at one instant: holds on to its chunks until it is thrown away (never by the audio role).
    struct Shot
    {
        Shot();
        ~Shot();
        Shot (const Shot&) = delete;
        Shot& operator= (const Shot&) = delete;
        std::vector<Chunk*> chunks;
        int64_t length = 0;          // frames in the loop
        int tail = 0;                // frames recorded after its end, for the crossfade at the join
        double rate = 0.0;
        uint64_t stamp = 0;          // which version of the deck's contents this is
        void append (const float* l, const float* r, int n);     // for loading: adds frames at the end
        float get (int c, int64_t frame) const;
        int64_t frames = 0;          // appended so far (length + tail once complete)
    };

    // The loop on a deck (audio role only).
    class Tape
    {
    public:
        static constexpr int kMaxChunks = 3600;           // 5 minutes and a tail at 192 kHz
        Tape() { chunks.assign ((size_t) kMaxChunks, nullptr); }

        int64_t length = 0;
        int tail = 0;
        double rate = 0.0;
        uint64_t stamp = 0;          // 0 = empty
        int used = 0;                // chunks in the list

        bool empty() const { return length <= 0; }
        int64_t frames() const { return length + tail; }

        void clear (ChunkPool&);
        void copyFrom (const Tape& other, ChunkPool&);    // shares the chunks
        void take (const Shot& shot, ChunkPool&);
        void give (Shot& shot) const;                     // shot.chunks must have room reserved
        void swapWith (Tape& other);

        // A chunk that may be written to: made if missing, copied first if somebody else holds it too.
        Chunk* writable (int index, ChunkPool& pool)
        {
            if (index >= 0 && index < used)
                if (auto* c = chunks[(size_t) index]; c != nullptr && c->refs.load (std::memory_order_acquire) == 1) return c;
            return prepareToWrite (index, pool);
        }
        const Chunk* chunk (int index) const { return index >= 0 && index < used ? chunks[(size_t) index] : nullptr; }

    private:
        Chunk* prepareToWrite (int index, ChunkPool&);
        std::vector<Chunk*> chunks;
    };
}
