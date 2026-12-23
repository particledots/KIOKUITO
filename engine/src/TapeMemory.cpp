#include <kiokuito/TapeMemory.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <new>

namespace kiokuito
{

std::atomic<long long> ChunkPool::alive { 0 };

void Chunk::wipe()
{
    std::memset (ch, 0, sizeof (ch));
    for (auto& p : peak) p.store (0.0f, std::memory_order_relaxed);
}

void Chunk::measure (int slice)
{
    float top = 0.0f;
    const int from = slice << kSliceShift, to = from + (1 << kSliceShift);
    for (int c = 0; c < 2; ++c)
        for (int i = from; i < to; ++i)
            top = std::max (top, std::fabs (ch[c][i]));
    peak[slice].store (top, std::memory_order_relaxed);
}

// ------------------------------------------------------------------------------------------------ pool

ChunkPool::ChunkPool() { helper = std::thread ([this] { run(); }); }

ChunkPool::~ChunkPool()
{
    {
        std::lock_guard<std::mutex> g (m);
        quit = true;
    }
    wake.notify_all();
    helper.join();
    while (auto* c = ready.pop())    { delete c; --alive; }
    while (auto* c = returned.pop()) { delete c; --alive; }
}

Chunk* ChunkPool::make()
{
    auto* c = new (std::nothrow) Chunk;
    if (c == nullptr) return nullptr;
    ++alive;
    c->wipe();                       // also makes the system really provide the memory now, not later
    c->refs.store (1);
    return c;
}

void ChunkPool::releaseElsewhere (Chunk* c)
{
    if (c != nullptr && c->refs.fetch_sub (1, std::memory_order_acq_rel) == 1) { delete c; --alive; }
}

Chunk* ChunkPool::take()
{
    if (auto* c = ready.pop()) { c->refs.store (1, std::memory_order_relaxed); return c; }
    onTheSpot.fetch_add (1, std::memory_order_relaxed);
    return make();
}

void ChunkPool::release (Chunk* c)
{
    if (c == nullptr || c->refs.fetch_sub (1, std::memory_order_acq_rel) != 1) return;
    if (! returned.push (c)) { delete c; --alive; }       // (the queue holds more than two decks and their undo copies)
}

bool ChunkPool::tidy()
{
    bool did = false;
    while (auto* c = returned.pop())
    {
        did = true;
        if (ready.count() < kStock) { c->wipe(); ready.push (c); }
        else                        { delete c; --alive; }
    }
    while (ready.count() < kStock)
    {
        auto* c = make();
        if (c == nullptr) break;
        ready.push (c);
        did = true;
    }
    return did;
}

void ChunkPool::run()
{
    std::unique_lock<std::mutex> g (m);
    while (! quit)
    {
        g.unlock();
        tidying = true;
        tidy();
        tidying = false;
        g.lock();
        wake.wait_for (g, std::chrono::milliseconds (40), [this] { return quit; });
    }
}

void ChunkPool::waitUntilTidy()
{
    for (int i = 0; i < 400; ++i)
    {
        if (returned.count() == 0 && ready.count() >= kStock && ! tidying) return;
        std::this_thread::sleep_for (std::chrono::milliseconds (5));
    }
}

// ------------------------------------------------------------------------------------------------ shot

Shot::Shot() { chunks.reserve ((size_t) Tape::kMaxChunks); }
Shot::~Shot() { for (auto* c : chunks) ChunkPool::releaseElsewhere (c); }

void Shot::append (const float* l, const float* r, int n)
{
    int done = 0;
    while (done < n)
    {
        const int at = (int) (frames & Chunk::kMask), room = std::min (n - done, Chunk::kFrames - at);
        if (at == 0)
        {
            if ((int) chunks.size() >= Tape::kMaxChunks) return;
            auto* c = ChunkPool::make();
            if (c == nullptr) throw std::bad_alloc();
            chunks.push_back (c);
        }
        auto* c = chunks.back();
        std::memcpy (c->ch[0] + at, l + done, sizeof (float) * (size_t) room);
        std::memcpy (c->ch[1] + at, r + done, sizeof (float) * (size_t) room);
        for (int s = at >> Chunk::kSliceShift; s <= (at + room - 1) >> Chunk::kSliceShift; ++s) c->measure (s);
        frames += room;
        done += room;
    }
}

float Shot::get (int c, int64_t f) const
{
    const auto i = (size_t) (f >> Chunk::kShift);
    return f < 0 || i >= chunks.size() || chunks[i] == nullptr ? 0.0f : chunks[i]->ch[c][f & Chunk::kMask];
}

// ------------------------------------------------------------------------------------------------ tape

void Tape::clear (ChunkPool& pool)
{
    for (int i = 0; i < used; ++i) { pool.release (chunks[(size_t) i]); chunks[(size_t) i] = nullptr; }
    used = 0; length = 0; tail = 0; stamp = 0;
}

void Tape::copyFrom (const Tape& o, ChunkPool& pool)
{
    clear (pool);
    for (int i = 0; i < o.used; ++i)
    {
        auto* c = o.chunks[(size_t) i];
        if (c != nullptr) c->refs.fetch_add (1, std::memory_order_relaxed);
        chunks[(size_t) i] = c;
    }
    used = o.used; length = o.length; tail = o.tail; rate = o.rate; stamp = o.stamp;
}

void Tape::take (const Shot& s, ChunkPool& pool)
{
    clear (pool);
    used = std::min ((int) s.chunks.size(), kMaxChunks);
    for (int i = 0; i < used; ++i)
    {
        auto* c = s.chunks[(size_t) i];
        if (c != nullptr) c->refs.fetch_add (1, std::memory_order_relaxed);
        chunks[(size_t) i] = c;
    }
    length = s.length; tail = s.tail; rate = s.rate; stamp = s.stamp;
}

void Tape::give (Shot& s) const
{
    for (int i = 0; i < used; ++i)
    {
        auto* c = chunks[(size_t) i];
        if (c != nullptr) c->refs.fetch_add (1, std::memory_order_relaxed);
        s.chunks.push_back (c);
    }
    s.length = length; s.tail = tail; s.rate = rate; s.stamp = stamp; s.frames = length + tail;
}

void Tape::swapWith (Tape& o)
{
    chunks.swap (o.chunks);
    std::swap (length, o.length); std::swap (tail, o.tail); std::swap (rate, o.rate);
    std::swap (stamp, o.stamp);   std::swap (used, o.used);
}

Chunk* Tape::prepareToWrite (int i, ChunkPool& pool)
{
    if (i < 0 || i >= kMaxChunks) return nullptr;
    auto& c = chunks[(size_t) i];
    if (c == nullptr)
    {
        c = pool.take();
        if (c != nullptr) used = std::max (used, i + 1);
        return c;
    }
    if (c->refs.load (std::memory_order_acquire) == 1) return c;
    auto* fresh = pool.take();
    if (fresh == nullptr) return nullptr;
    std::memcpy (fresh->ch, c->ch, sizeof (c->ch));
    for (int s = 0; s < Chunk::kSlices; ++s) fresh->peak[s].store (c->peak[s].load (std::memory_order_relaxed), std::memory_order_relaxed);
    pool.release (c);
    c = fresh;
    return c;
}

} // namespace kiokuito
