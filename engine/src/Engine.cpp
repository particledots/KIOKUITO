#include <kiokuito/Engine.h>

#include <cstdlib>

namespace kiokuito
{

Engine::Engine() : decks { Deck (pool, stamps), Deck (pool, stamps) } { prepare (48000.0); }
Engine::~Engine() = default;

bool Engine::audioRunning() const { return nowMs() - lastAudio.load() < 250; }

void Engine::prepare (double sampleRate)
{
    const Lock lock (busy);
    rate = sampleRate;
    glide = 1.0 - std::exp (-1.0 / (0.008 * rate));
    for (auto& d : decks) d.prepare (rate);
    for (auto& t : tapes) t.prepare (rate);
    for (auto& d : decks) d.allNotesOff();
    for (int d = 0; d < 2; ++d) { recGrid[d].reset(); retrigGrid[d].reset(); }
    first = true;
    freshStart = true;
}

// How loud the track itself is heard. Once, however many decks it goes through; not at all through a deck whose Monitor
// is closed.
float Engine::dryTarget() const
{
    float sum = 0.0f, t = 0.0f;
    for (int d = 0; d < 2; ++d)
    {
        const auto& k = prm.deck[linked ? 0 : d];
        const float share = crossGain (prm.auxIn, d) * crossGain (prm.auxOut, d) * (letThrough[d] ? 1.0f : 0.0f);
        sum += share;
        t += share * inputGain (k.inLevel) * outputGain (k.outLevel);
    }
    return t / std::max (1.0f, sum);
}

// Takes the control values for this block: Link, the levels, the feeds.
void Engine::passOn (const Params& p)
{
    prm = p;
    if (decks[0].empty() && decks[1].empty()) maxNow = p.maxMinutes <= 3 ? 3 : 5;
    const bool joined = p.link && ! linked, parted = ! p.link && linked;
    linked = p.link;
    const DeckParams* use[2] = { &p.deck[0], p.link ? &p.deck[0] : &p.deck[1] };
    for (int d = 0; d < 2; ++d)
    {
        decks[d].setParams (*use[d], maxNow.load(), p.rootNote);
        tapes[d].set (p.tapeType, use[d]->tape);
        const int src = linked ? 0 : d;
        decks[d].setDrag (dragHeld[src].load(), dragRate[src].load());
    }
    aligning = joined || (aligning && linked);
    if (joined) decks[1].copySwitch (decks[0]);
    if (parted) decks[1].settleSwitch();
    int once = 1;
    if (settle.compare_exchange_strong (once, 0) || once == 2) for (auto& d : decks) d.settleSwitch();

    for (int d = 0; d < 2; ++d)
    {
        in_[d].t = crossGain (p.auxIn, d) * inputGain (use[d]->inLevel);
        out_[d].t = outputGain (use[d]->outLevel);
        cross_[d].t = crossGain (p.auxOut, d);
        letThrough[d] = decks[d].lets();
    }
    dry.t = dryTarget();
    feed[0].t = p.feedBA;                             // into deck A
    feed[1].t = p.feedAB;
    if (first)
    {
        for (auto* s : { &in_[0], &in_[1], &out_[0], &out_[1], &cross_[0], &cross_[1], &dry, &feed[0], &feed[1] }) s->v = s->t;
        first = false;
    }
}

void Engine::serve()
{
    int b[2] = { buttons_[0].exchange (0), buttons_[1].exchange (0) };
    if (linked) b[1] = b[0];
    for (int d = 0; d < 2; ++d)
    {
        if (b[d] != 0) decks[d].press (b[d]);
        if (auto* s = wanted[d].load (std::memory_order_acquire))
        {
            decks[d].contents().give (*s);
            wanted[d].store (nullptr, std::memory_order_release);
        }
        if (decks[d].loadDone())
            if (auto* s = incoming[d].exchange (nullptr)) decks[d].load (s);
    }
}

void Engine::process (const float* inL, const float* inR, float* outL, float* outR, int n, Transport t, const NoteEvent* notes, int noteCount)
{
    if (n <= 0) return;
    const Lock lock (busy);
    const auto now = nowMs();
    // Logic may stop calling when it is stopped, without a word: playing now is then a new start. But a mere hiccup while
    // playing (the song goes on exactly where it was) is not.
    if (now - lastAudio.load() > 250 && (t.position < 0 || expected < 0 || std::llabs (t.position - expected) > 4096)) freshStart = true;
    expected = t.known && t.playing && t.position >= 0 ? t.position + n : -1;
    lastAudio.store (now);
    passOn (next);
    serve();

    // Logic starts: the loops start from Start. Logic stops: the tape stops too (Rec or Retrig then sets it off by itself).
    if (prm.onPlay == KeepGoing || ! t.known) for (auto& d : decks) d.resume();
    else
    {
        if (t.playing && transportSeen && wasPlaying && freshStart) for (auto& d : decks) d.pause();      // (it was stopped in between)
        if (t.playing && (! transportSeen || ! wasPlaying || freshStart))
            for (int d = 0; d < 2; ++d) { tapes[d].restart (freshStart || decks[d].hushed()); decks[d].restart(); }
        if (! t.playing && (! transportSeen || wasPlaying)) for (auto& d : decks) d.pause();
    }
    if (t.known) { wasPlaying = t.playing; transportSeen = true; }
    freshStart = false;

    const bool rolls = t.known && t.playing && t.musical;
    for (int d = 0; d < 2; ++d)
    {
        const auto& k = prm.deck[linked ? 0 : d];
        decks[d].setSong (rolls, t.known && ! t.playing);
        recGrid[d].begin (k.recSync, t, rate, n);
        retrigGrid[d].begin (k.retrigEvery, t, rate, n);
    }

    int note = 0;
    for (int i = 0; i < n; ++i)
    {
        for (; note < noteCount && (notes[note].at <= i || i == n - 1); ++note)
            for (auto& d : decks)
            {
                if (notes[note].note < 0) d.allNotesOff();
                else if (notes[note].on) d.noteOn (notes[note].note);
                else d.noteOff (notes[note].note);
            }
        for (int d = 0; d < 2; ++d)
        {
            if (retrigGrid[d].hit (i)) decks[d].trigger (0.0);
            if (recGrid[d].hit (i)) decks[d].line();
        }
        float l = inL[i], r = inR != nullptr ? inR[i] : l;
        if (! std::isfinite (l)) l = 0.0f;
        if (! std::isfinite (r)) r = 0.0f;
        const float o[2] = { out_[0].next (glide), out_[1].next (glide) };
        const float before[2][2] = { { loop[0][0] * o[0], loop[0][1] * o[0] }, { loop[1][0] * o[1], loop[1][1] * o[1] } };
        if (aligning) aligning = ! decks[1].alignTo (decks[0]);
        const float d = dry.next (glide);
        float sl = d * l, sr = d * r;
        for (int k = 0; k < 2; ++k)
        {
            const float g = in_[k].next (glide), f = feed[k].next (glide), y = cross_[k].next (glide);
            decks[k].tick (g * l + f * before[1 - k][0], g * r + f * before[1 - k][1], loop[k][0], loop[k][1]);
            tapes[k].process (loop[k][0], loop[k][1], decks[k].moving(), k == 1 ? &tapes[0] : nullptr, linked);
            sl += y * o[k] * loop[k][0];
            sr += y * o[k] * loop[k][1];
        }
        // The clocks, and Monitor opening or closing: from the next sample on
        double late = 0.0;
        for (int d = 0; d < 2; ++d)
            if (decks[d].takeClock (late)) decks[prm.deck[linked ? 0 : d].clockTo == ClockOther ? 1 - d : d].trigger (late);
        if (decks[0].lets() != letThrough[0] || decks[1].lets() != letThrough[1])
        {
            for (int d = 0; d < 2; ++d) letThrough[d] = decks[d].lets();
            dry.t = dryTarget();
        }
        outL[i] = sl;
        if (outR != nullptr) outR[i] = sr;
    }
    for (auto& k : decks) k.endBlock();
}

void Engine::idle (const Params& p)
{
    if (! audioRunning())
    {
        const Lock lock (busy);
        if (! audioRunning())
        {
            passOn (p);
            serve();
            for (auto& d : decks) d.idle();
        }
    }
    // Loads the decks have taken are let go here (the deck holds the sound itself by now).
    std::shared_ptr<Shot> done[4];
    const std::lock_guard<std::mutex> g (askLock);
    const Lock lock (busy);
    for (int d = 0; d < 2; ++d)
        if (incoming[d].load() == nullptr && decks[d].loadDone()) { done[2 * d].swap (held[d]); done[2 * d + 1].swap (heldBefore[d]); }
}

std::shared_ptr<Shot> Engine::snapshot (int d)
{
    const std::lock_guard<std::mutex> g (askLock);
    auto s = std::make_shared<Shot>();
    wanted[d].store (s.get(), std::memory_order_release);
    for (int i = 0; i < 100 && audioRunning(); ++i)
    {
        if (wanted[d].load (std::memory_order_acquire) == nullptr) break;
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    }
    if (wanted[d].load (std::memory_order_acquire) != nullptr)
    {
        const Lock lock (busy);
        serve();
    }
    return s->length > 0 ? s : nullptr;
}

void Engine::load (int d, std::shared_ptr<Shot> shot)
{
    if (shot == nullptr) return;
    const std::lock_guard<std::mutex> g (askLock);
    // Two loads close together: the later one counts. The one before stays alive a little longer, in case the deck has it.
    if (incoming[d].load() != nullptr)
    {
        const Lock lock (busy);
        incoming[d].store (nullptr);
    }
    {
        const Lock lock (busy);
        if (! decks[d].loadDone()) decks[d].load (nullptr);
        incoming[d].store (shot.get());
        heldBefore[d] = std::move (held[d]);
        held[d] = std::move (shot);
    }
}

} // namespace kiokuito
