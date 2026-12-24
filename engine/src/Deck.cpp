#include <kiokuito/Deck.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace kiokuito
{

namespace
{
    constexpr double kLetGoSeconds = 0.025;          // a key let go: its playhead fades out
    constexpr double kJumpSeconds = 0.003, kRecSeconds = 0.005, kGateSeconds = 0.005, kTailSeconds = 0.25;
    constexpr int64_t kShortestLoop = 64;            // frames: anything shorter is not a loop
    constexpr int kEditLoad = 8;
    constexpr double kPi = 3.14159265358979323846;

    float glideFor (double seconds, double rate) { return (float) (1.0 - std::exp (-1.0 / (seconds * rate))); }

    // A smooth curve through four neighbouring samples; exactly b at t = 0 and c at t = 1.
    float curve (const float* y, float t)
    {
        if (t >= 1.0f) return y[2];
        const float a = y[0], b = y[1], c = y[2], d = y[3];
        return b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a)));
    }
}

void Deck::prepare (double hostRate)
{
    host = hostRate;
    ratio = tape.empty() ? 1.0 : tape.rate / host;
    stepJump = (float) (1.0 / (kJumpSeconds * host));
    stepRec  = (float) (1.0 / (kRecSeconds * host));
    stepGate = (float) (1.0 / (kGateSeconds * host));
    glideRate = glideFor (0.008, host);
    glideDrag = glideFor (0.02, host);
    glideKeep = glideFor (0.005, host);
}

void Deck::setParams (const DeckParams& p, int minutes, int rootNote)
{
    if (p.notes == NotesHeld && prm.notes != NotesHeld) own.note = -1;            // from now on only keys play it
    prm = p;
    maxMinutes = minutes;
    root = rootNote;
    knobSpeed = speedFromKnob (p.speed, p.snap);
    if (p.notes == NotesOff) lastNote = -1;
    retune();
}

// The speed that is wanted now. A first recording takes no notice of notes: the root note then always plays it as it was.
void Deck::retune()
{
    rateTarget = state == First ? knobSpeed : speedWithNote (knobSpeed, byKeys() ? own.note : lastNote, root);
}

// ------------------------------------------------------------------------------------------------ where the loop is

Deck::Region Deck::wantedRegion() const
{
    Region r;
    const auto L = tape.length;
    if (L <= 0) return r;
    if (const int n = quantiseParts (prm.quant); n > 0)
    {
        // Equal slices of the loop: Start on a border, Length a whole number of slices
        auto border = [L, n] (int64_t k) { return (int64_t) std::floor ((double) k * (double) L / n + 0.5); };
        const auto from = (int64_t) std::min (n - 1.0, std::floor ((double) std::min (1.0f, std::max (0.0f, prm.start)) * n + 0.5));
        const auto many = (int64_t) std::min ((double) n, std::max (1.0, std::floor (lengthSeconds (prm.length, (double) L / tape.rate) * tape.rate / (double) L * n + 0.5)));
        r.start = std::min (L - 1, border (from));
        r.length = many == n ? L : (from + many <= n ? border (from + many) : L + border (from + many - n)) - border (from);
        r.length = std::min (L, std::max (std::min<int64_t> (L, 32), r.length));
        return r;
    }
    r.length = std::min (L, std::max<int64_t> (std::min<int64_t> (L, 32),
                                               (int64_t) std::llround (lengthSeconds (prm.length, (double) L / tape.rate) * tape.rate)));
    r.start = std::min (L - 1, (int64_t) std::floor ((double) std::min (1.0f, std::max (0.0f, prm.start)) * (double) L));
    return r;
}

// The join's crossfade can be no longer than half the loop, nor than the sound there is past the end.
double Deck::wantedFade (const Region& r) const
{
    double f = (double) prm.fadeMs * 0.001 * tape.rate;
    f = std::min (f, 0.5 * (double) r.length);
    if (r.length == tape.length || r.start + r.length + (int64_t) f > tape.length)
        f = std::min (f, (double) std::max (0, tape.tail - 200));
    return std::max (1.0, std::floor (f));
}

void Deck::placeHead (Head& h, double p, double speed) const
{
    h.region = wantedRegion();
    h.fade = wantedFade (h.region);
    const auto len = (double) h.region.length;
    if (len > 0.0) { p = std::fmod (p, len); if (p < 0.0) p += len; }
    h.p = len > 0.0 ? p : 0.0;
    h.join = h.p >= h.fade || speed < 0.0;           // (backwards the join is ahead, not behind)
    h.moves = 0;
}

// Moves a playhead with a short crossfade from where it was.
void Deck::jump (Player& pl, double p, double speed)
{
    if (&pl == &own) oldRate = rate;
    pl.old = pl.head;
    placeHead (pl.head, p, speed);
    pl.cross = 0.0f;
}

// ------------------------------------------------------------------------------------------------ playing

// The whole loop as an endless one: u runs on past the end; the join of the recording is crossfaded with the tail.
void Deck::readLoop (TapeReader& rd, double u, double stride, double fade, float& l, float& r)
{
    const auto L = (double) tape.length;
    if (u < L) { rd.read (tape, u, stride, l, r); return; }
    double v = u - L;
    while (v >= L) v -= L;
    if (v >= fade || tape.tail < 210) { rd.read (tape, v, stride, l, r); return; }
    const float g = 0.5f - 0.5f * std::cos ((float) (kPi * v / fade));
    float al, ar, bl, br;
    rd.read (tape, L + v, stride, al, ar);
    rd.read (tape, v, stride, bl, br);
    l = al + g * (bl - al);
    r = ar + g * (br - ar);
}

void Deck::readHead (TapeReader& rd, const Head& h, double stride, float& l, float& r, bool bare)
{
    const double s = (double) h.region.start + h.p;
    if (h.p >= (double) h.region.length && h.region.start + h.region.length == tape.length)
    {
        rd.read (tape, s, stride, l, r);             // a one-shot pass fading out past the end: the tail alone
        return;
    }
    if (! h.join || h.p >= h.fade || bare) { readLoop (rd, s, stride, h.fade, l, r); return; }
    const float g = 0.5f - 0.5f * std::cos ((float) (kPi * h.p / h.fade));
    float al, ar, bl, br;
    readLoop (rd, s + (double) h.region.length, stride, h.fade, al, ar);
    readLoop (rd, s, stride, h.fade, bl, br);
    l = al + g * (bl - al);
    r = ar + g * (br - ar);
}

void Deck::moveHead (Player& pl, Head& h, double delta, bool main)
{
    const auto len = (double) h.region.length;
    if (len <= 0.0) return;
    h.was2 = h.was1;
    h.was1 = h.p;
    ++h.moves;
    h.p += delta;
    if (h.p >= len)
    {
        while (h.p >= len) { h.p -= len; h.was1 -= len; h.was2 -= len; }
        h.join = true;
        h.fade = wantedFade (h.region);
    }
    else if (h.p < 0.0 && ! h.join && ! main)         // fading out: on over the tape before Start, if there is any
        h.p = std::max (h.p, -(double) h.region.start);
    else if (h.p < 0.0)
    {
        if (! h.join && main && pl.cross < 1.0f) { h.p = 0.0; return; }       // wait for the jump under way to finish
        if (! h.join && main)        // backwards out of a fresh start: no crossfade was under way, so jump
        {
            jump (pl, h.p, delta);
            pl.old.p = std::max (pl.old.p, -(double) pl.old.region.start);
            return;
        }
        while (h.p < 0.0) { h.p += len; h.was1 += len; h.was2 += len; }
        h.join = true;
        h.fade = wantedFade (h.region);
    }
    else if (h.p >= h.fade)
    {
        h.join = true;
        const double f = wantedFade (h.region);
        if (f != h.fade && h.p >= f) h.fade = f;
    }
}

// One-shot playing: past the end of the part the head runs on over the tape while it fades out. Returns how far it is past
// the end when it has just got there, else -1.
double Deck::moveOnce (Player& pl, double delta)
{
    auto& h = pl.head;
    const auto len = (double) h.region.length;
    if (len <= 0.0) return -1.0;
    double passed = -1.0;
    h.was2 = h.was1;
    h.was1 = h.p;
    ++h.moves;
    h.p += delta;
    if (! pl.ending)
    {
        if (delta > 0.0 ? h.p >= len : delta < 0.0 && h.p < h.fade)
        {
            pl.ending = true;
            pl.left = 1.0f;
            pl.bare = delta < 0.0 && h.was1 >= h.fade;
            if (delta > 0.0) h.fade = wantedFade (h.region);
        }
        else if (h.p >= h.fade)
        {
            h.join = true;
            const double f = wantedFade (h.region);
            if (f != h.fade && h.p >= f) h.fade = f;
        }
    }
    if (delta > 0.0 && h.was1 < len && h.p >= len) passed = h.p - len;
    if (delta < 0.0 && h.was1 >= 0.0 && h.p < 0.0) passed = -h.p;
    const bool before = h.p < 0.0;
    if (before) h.p = std::max (h.p, -(double) h.region.start);
    if (pl.ending)
    {
        double step = std::max (std::fabs (delta) / h.fade, 4.0 / host);          // (a stopped tape fades out in a quarter of a second)
        if (before) step = std::max (step, (double) stepJump);
        pl.left = std::max (0.0f, pl.left - (float) std::min (step, 1000.0 / host));
    }
    return passed;
}

float Deck::endingGain (const Player& pl) const
{
    return pl.ending ? 0.5f - 0.5f * std::cos ((float) kPi * pl.left) : 1.0f;
}

// The place in a changed playing part that is the same place on the tape.
double Deck::follow (const Player& pl, const Region& rg) const
{
    double at = (double) pl.head.region.start + pl.head.p - (double) rg.start;
    if (at < 0.0) at += (double) tape.length;
    if (at >= (double) tape.length) at -= (double) tape.length;
    return at;
}

// ------------------------------------------------------------------------------------------------ passes and playheads

Deck::Extra* Deck::freeExtra()
{
    // (without notes as many as in 0.2.0, so that everything stays exactly as it was)
    for (int i = 0; i < (prm.notes == NotesOff ? 8 : kExtras); ++i)
        if (! extra[i].live) { extra[i].live = true; ++extras; return &extra[i]; }
    return nullptr;
}

// Makes an older playhead of the deck's own. 'asItIs' = it goes on at once as it sounds now (the deck's own then starts from
// silence); otherwise it fades in while the deck's own jump fades out, which together is the sound going on unchanged.
Deck::Extra* Deck::stash (bool asItIs)
{
    if (! asItIs)
    {
        int many = 0;
        Extra* oldest = nullptr;
        for (auto& x : extra)
            if (x.live && ! x.leaving && ! x.ending) { ++many; if (oldest == nullptr || x.born < oldest->born) oldest = &x; }
        if (many >= kMostHeads - 1) letGo (*oldest);
    }
    auto* x = freeExtra();
    if (x == nullptr && asItIs && prm.notes != NotesOff)                   // (a storm of notes: the one that has faded out furthest makes room)
        for (auto& e : extra)
            if (e.leaving && (x == nullptr || e.vol < x->vol)) x = &e;
    if (x == nullptr) return nullptr;
    static_cast<Player&> (*x) = own;
    x->fall = 0.0f;
    if (! asItIs) { x->old = x->head; x->cross = 1.0f; x->vol = 0.0f; }
    x->leaving = false;
    x->inStep = ! jumpsInSpeed();
    x->rate = rate;
    x->held = freeSpeeds() ? held : rate;
    x->duck = 1.0f;
    x->born = births++;
    return x;
}

void Deck::letGo (Extra& x)
{
    if (! x.leaving) x.fall = 0.0f;
    x.leaving = true;
}

// The older playheads go: at once (nothing is heard), or fading out.
void Deck::endHeads (bool atOnce)
{
    for (auto& x : extra)
        if (atOnce) x.live = x.leaving = false;
        else if (x.live) letGo (x);
    if (atOnce) extras = 0;
}

void Deck::removeOldest()
{
    Extra* oldest = nullptr;
    int many = 0;
    for (auto& x : extra)
        if (x.live && ! x.leaving && ! x.ending) { ++many; if (oldest == nullptr || x.born < oldest->born) oldest = &x; }
    if (oldest != nullptr && many + (resting ? 0 : 1) > 1) letGo (*oldest);
}

// The deck's own playhead starts from Start (backwards: from the end of the part), out of silence.
void Deck::startPass (double late_)
{
    if (own.ending && ! resting) stash (true);
    resting = false;
    if (freeSpeeds() || byKeys() || (prm.notes == NotesRetrig && prm.slew <= 0.0f)) { held = rateTarget; if (! dragged) leapTo (held); }
    const double gone = late_ * std::fabs (rate * ratio);
    placeHead (head, gone, rate);
    if (rate < 0.0 && head.region.length > 0) { head.p = std::max (0.0, (double) head.region.length - 1.0 - gone); head.join = true; }
    old = head;
    cross = 1.0f;
    own.vol = 0.0f;
    own.ending = own.bare = false;
    own.left = 1.0f;
    passTold = false;
}

// Where a one-shot deck waits for Retrigger.
void Deck::park()
{
    placeHead (head, 0.0, 1.0);
    if (rate < 0.0) head.p = (double) head.region.length - 1.0;
    old = head;
    cross = 1.0f;
}

void Deck::trigger (double samplesAgo)
{
    if (state == First || tape.empty() || byKeys()) return;
    if (paused && playGate <= 0.0f) { adoptTape (true); gate = 0.0f; paused = false; return; }
    paused = false;
    if (jumpWaiting) return;
    jumpWaiting = timed = true;
    late = samplesAgo;
}

// Retrigger. False: no playhead is free this instant, ask again.
bool Deck::retrigger()
{
    const double due = timed ? late : 0.0;
    if (alone) endHeads (false);
    if (resting || own.ending) { startPass (due); return true; }
    if (timed)
    {
        // A loop that comes round just as the grid or a clock retriggers it is there already: its own join is better than a jump
        const auto rg = wantedRegion();
        const auto len = (double) rg.length;
        const double gone = std::fmod (due * std::fabs (rate * ratio), std::max (1.0, len)), there = rate < 0.0 ? len - 1.0 - gone : gone;
        double off = std::fabs (head.p - there);
        off = std::min (off, len - off);
        if (rg == head.region && off < std::min (0.0005 * tape.rate, 0.05 * len)) return true;
    }
    if (prm.heads != OneHead && ! alone && stash (false) == nullptr) return false;
    if (freeSpeeds())
    {
        const double was = rate;
        held = rateTarget;
        if (! dragged) rate = held;
        jump (own, 0.0, rate);
        oldRate = was;
    }
    else jump (own, 0.0, rate);
    if (rate < 0.0) { head.p = (double) head.region.length - 1.0; head.join = true; }
    if (due > 0.0)
    {
        const double gone = std::min (due * std::fabs (rate * ratio), (double) head.region.length - 1.0);
        if (rate < 0.0) head.p = std::max (0.0, head.p - gone);
        else { head.p = gone; head.join = head.p >= head.fade; }
    }
    passTold = false;
    return true;
}

// ------------------------------------------------------------------------------------------------ notes

void Deck::noteOn (int note)
{
    if (note < 0 || note > 127) return;
    down[note] = true;
    if (prm.notes == NotesOff) return;
    lastNote = note;
    retune();
    if (prm.notes == NotesPitch || state == First || tape.empty()) return;
    if (paused)
    {
        if (playGate <= 0.0f) { adoptTape (true); gate = 0.0f; resting = true; }
        paused = false;
    }
    if (state != Over) { startNote (note); return; }
    // While recording the head must not be in two places: one note after the other, 3 ms apart
    if (queuedNotes == kMostHeads) { for (int i = 1; i < kMostHeads; ++i) queued[i - 1] = queued[i]; --queuedNotes; }
    queued[queuedNotes++] = note;
}

void Deck::noteOff (int note)
{
    if (note >= 0 && note < 128) down[note] = false;               // (tick() and playExtras() let its playheads go)
}

void Deck::allNotesOff() { for (auto& k : down) k = false; }

// The deck's own playhead takes up a speed at once; the older ones that follow it glide there.
void Deck::leapTo (double speed)
{
    if (speed != rate)
        for (auto& x : extra)
            if (x.live && x.inStep) { x.inStep = false; x.rate = rate; }
    rate = speed;
}

// The playing part starts with this note, at once. What was playing goes on as an older playhead, or fades out.
void Deck::startNote (int note)
{
    if (! resting)
        if (auto* x = stash (true); x != nullptr && prm.heads == OneHead) letGo (*x);
    trimHeads();
    resting = true;                                  // (its sound is with the older ones now)
    jumpWaiting = timed = alone = false;
    own.note = note;
    retune();
    startPass();
}

// The same while recording: the head jumps, as for Retrigger.
void Deck::jumpToNote (int note)
{
    if (prm.heads != OneHead && stash (false) == nullptr) return;
    const double was = rate;
    own.note = note;
    retune();
    held = speedWithNote (knobSpeed, note, root);
    if (! dragged && (freeSpeeds() || byKeys() || prm.slew <= 0.0f)) leapTo (freeSpeeds() ? held : (double) rateTarget);
    jump (own, 0.0, rate);
    oldRate = was;
    if (rate < 0.0) { head.p = (double) head.region.length - 1.0; head.join = true; }
    passTold = false;
}

// No more than four playheads with the one that is about to start.
void Deck::trimHeads()
{
    for (;;)
    {
        Extra* oldest = nullptr;
        int many = 0;
        for (auto& x : extra)
            if (x.live && ! x.leaving && ! x.ending) { ++many; if (oldest == nullptr || x.born < oldest->born) oldest = &x; }
        if (many < kMostHeads) return;
        letGo (*oldest);
    }
}

// Held notes: the newest playhead's key was let go.
void Deck::letGoOwn()
{
    if (auto* x = stash (true)) { x->leaving = true; x->fall = (float) (1.0 / (kLetGoSeconds * host)); }
    resting = true;
    own.note = -1;
    retune();
    if (! dragged) rate = held = rateTarget;
    park();
}

float Deck::moving() const
{
    if (tape.empty() || state == First || (resting && extras == 0)) return 0.0f;
    return gate * playGate * std::min (1.0f, (float) std::fabs (rate));
}

// The older playheads, added to what the deck's own plays.
void Deck::playExtras (float& l, float& r)
{
    const auto rg = wantedRegion();
    for (auto& x : extra)
    {
        if (! x.live) continue;
        if (x.inStep) x.rate = rate;
        else
        {
            const bool tuned = byKeys() && ! freeSpeeds();                       // each key its own pitch, and all follow Speed
            const double goal = dragged ? (double) dragRate : freeSpeeds() ? x.held : tuned ? speedWithNote (knobSpeed, x.note, root) : rate;
            x.rate += (dragged ? glideDrag : glideRate) * (goal - x.rate);
            if (std::fabs (goal - x.rate) < 1.0e-6) { x.rate = goal; if (! freeSpeeds() && ! tuned) x.inStep = true; }
        }
        const double delta = x.rate * ratio, stride = std::fabs (delta);
        if (byKeys() && ! x.leaving && (x.note < 0 || ! down[x.note])) { x.leaving = true; x.fall = (float) (1.0 / (kLetGoSeconds * host)); }
        if (x.cross >= 1.0f && ! x.ending && ! (rg == x.head.region)) jump (x, follow (x, rg), x.rate);
        float a, b;
        readHead (x.reader, x.head, stride, a, b, x.bare);
        if (x.cross < 1.0f)
        {
            float c, d;
            readHead (x.reader, x.old, stride, c, d);
            a = c + x.cross * (a - c);
            b = d + x.cross * (b - d);
        }
        // Where the recording head is, new sound meets old. A playhead that passes there at another speed would click.
        float clear = 1.0f;
        if (state == Over && ! x.inStep && x.rate != rate)
        {
            const auto L = (double) tape.length;
            double off = std::fabs (std::fmod ((double) (x.head.region.start - head.region.start) + x.head.p - head.p, L));
            off = std::min (off, L - off);
            const double width = std::fabs (x.rate - rate) * ratio * 0.004 * host;
            const double room = 2.0 * (double) TapeReader::reach (std::max (stride, std::fabs (rate * ratio)));
            clear = (float) std::min (1.0, std::max (0.0, (off - room) / std::max (1.0, width)));
        }
        x.duck += std::min (stepJump, std::max (-stepJump, clear - x.duck));
        const float g = x.vol * endingGain (x) * x.duck;
        l += g * a;
        r += g * b;

        if (once() || x.ending) moveOnce (x, delta);
        else moveHead (x, x.head, delta, true);
        if (x.cross < 1.0f)
        {
            moveHead (x, x.old, delta, false);
            x.cross = std::min (1.0f, x.cross + stepJump);
        }
        x.vol = x.leaving ? std::max (0.0f, x.vol - (x.fall > 0.0f ? x.fall : stepJump)) : std::min (1.0f, x.vol + stepJump);
        if ((x.leaving && x.vol <= 0.0f) || (x.ending && x.left <= 0.0f)) { x.live = false; --extras; }
    }
}

// The clock: the newest playhead passing the borders of equal slices of the playing part, the last being its end.
void Deck::watchClock (double before, double delta, double passed)
{
    const auto len = (double) head.region.length;
    const double step = std::fabs (delta);
    if (step <= 0.0 || len <= 0.0) return;
    if (passed < 0.0 && ! own.ending && (delta > 0.0 ? head.p < before : head.p > before))
        passed = delta > 0.0 ? head.p : len - head.p;                             // it went round
    if (passed >= 0.0)
    {
        if (! passTold) tellClock (passed / step);
        passTold = once() && own.ending;
        return;
    }
    const double a = delta > 0.0 ? before : len - before, b = delta > 0.0 ? head.p : len - head.p;
    const double k = std::floor ((b + 0.5) * prm.clocks / len);
    if (k < 1.0 || k >= prm.clocks) return;
    const double border = std::floor (k * len / prm.clocks + 0.5);
    if (a < border && b >= border) tellClock ((b - border) / step);
}

// ------------------------------------------------------------------------------------------------ the Rec switch

// Without Monitor's "When armed" the switch says it all: on = record, off = stop. With it every change of the switch counts
// as one press: arm, record, stop. Rec sync makes a start or a stop wait for Logic's next line.
void Deck::recSwitch()
{
    const bool arming = prm.monitor == MonitorArmed;
    if (! arming && armed)
    {
        const bool only = state == Idle && ! waitStart;
        armed = false;
        if (only && prm.rec) recordStopped = true;
    }
    if (edit == 0 && prm.rec != recSeen)
    {
        recSeen = prm.rec;
        const bool ours = ignoreNext && ! recSeen;                               // the plugin put the switch back
        ignoreNext = false;
        if (ours && arming) {}
        else if (! arming) { if (recSeen) askStart(); else askStop(); }
        else if (state != Idle) { if (waitStop) waitStop = false; else askStop(); }
        else if (waitStart) waitStart = false;                                   // back to armed
        else if (armed) askStart();
        else armed = true;
    }
    if (edit == 0)
    {
        if (waitStart && (onLine || prm.recSync == 0 || ! (songRolls || songStopped))) { waitStart = false; begin(); }
        else if (waitStop && (onLine || prm.recSync == 0 || ! songRolls))
        {
            waitStop = false;
            if (state == First) stopRecording (true);
            ended();
        }
    }
    onLine = false;
}

void Deck::askStart()
{
    if (state == Idle) waitStart = true;
    else { waitStop = false; if (state == Over) wantRec = true; }
}

void Deck::askStop()
{
    if (waitStart) waitStart = false;
    else if (state == First || (state == Over && wantRec)) waitStop = true;
}

void Deck::begin()
{
    if (state != Idle) return;
    if (! tape.empty() && (resting || own.ending)) startPass();
    passLeft = prm.recMode == OneShot && ! tape.empty() ? (double) wantedRegion().length : 0.0;
    startRecording();
    wantRec = true;
}

// Recording is over (or fading out). With "When armed" the switch is put back, so the next press arms again.
void Deck::ended()
{
    wantRec = waitStop = false;
    if (prm.monitor == MonitorArmed && prm.rec) { recordStopped = true; ignoreNext = true; }
    armed = false;
}

void Deck::settleSwitch()
{
    if (prm.monitor != MonitorArmed && ! armed) return;
    recSeen = prm.rec;
    ignoreNext = false;
    if (state != Idle) waitStop = true;
    else armed = waitStart = false;
}

void Deck::copySwitch (const Deck& other)
{
    if ((prm.monitor != MonitorArmed && ! armed) || state != Idle || other.state != Idle) return;
    recSeen = prm.rec;
    ignoreNext = other.ignoreNext;
    armed = other.armed;
    waitStart = other.waitStart;
}

bool Deck::lets() const
{
    return prm.monitor == MonitorOn || (prm.monitor == MonitorArmed && (armed || waitStart || state != Idle));
}

// ------------------------------------------------------------------------------------------------ recording

// Calls f (frame, t) for every whole frame the head passed going from a to b; t = how far along (0..1).
template <typename F>
void Deck::crossed (double a, double b, F&& f) const
{
    const double d = b - a;
    if (std::fabs (d) < 1.0e-12) return;
    if (d > 0.0)
        for (auto k = (int64_t) std::floor (a) + 1; (double) k <= b; ++k) f (k, (float) (((double) k - a) / d));
    else
        for (auto k = (int64_t) std::ceil (a) - 1; (double) k >= b; --k) f (k, (float) (((double) k - a) / d));
}

void Deck::queue (int64_t frame, float l, float r, float w, float k)
{
    if (qHead - qTail >= (unsigned) kQueue) { commit (waiting[qTail % kQueue]); ++qTail; }
    waiting[qHead % kQueue] = { frame, l, r, w, k, odo };
    ++qHead;
}

void Deck::measureLast()
{
    for (auto s : lastSlice) measureSlice (s);
}

void Deck::measureSlice (int64_t s)
{
    if (s < 0) return;
    if (auto* c = tape.chunk ((int) (s >> (Chunk::kShift - Chunk::kSliceShift)))) const_cast<Chunk*> (c)->measure ((int) (s & (Chunk::kSlices - 1)));
}

void Deck::commit (const Pending& q)
{
    if (q.frame < 0) return;
    auto* c = tape.writable ((int) (q.frame >> Chunk::kShift), pool);
    if (c == nullptr) { outOfMemory = true; return; }
    const auto slice = q.frame >> Chunk::kSliceShift;
    auto& last = lastSlice[state != First && q.frame >= tape.length ? 1 : 0];     // (the loop and its tail are written in turns)
    if (slice != last) { measureSlice (last); last = slice; }
    const int at = (int) (q.frame & Chunk::kMask);
    const float stay = 1.0f - q.w * (1.0f - q.keep);
    float &vl = c->ch[0][at], &vr = c->ch[1][at];
    const float bl = vl * stay, br = vr * stay, sl = bl + q.w * q.l, sr = br + q.w * q.r;
    vl = std::fabs (sl) <= 0.9f ? sl : tapeLimit (bl, sl);
    vr = std::fabs (sr) <= 0.9f ? sr : tapeLimit (br, sr);
}

void Deck::flush (double lag)
{
    while (qTail != qHead && odo - waiting[qTail % kQueue].odo >= lag) { commit (waiting[qTail % kQueue]); ++qTail; }
}

// Records at place u of the endless loop. Past the join both the start and the tail get it, because both are heard there.
void Deck::layLoop (int64_t u, float l, float r, float w)
{
    const auto L = tape.length;
    if (u < L) { queue (u, l, r, w, keep); return; }
    auto v = u - L;
    while (v >= L) v -= L;
    queue (v, l, r, w, keep);
    if (v < tape.tail) queue (L + v, l, r, w, keep);
}

void Deck::writeAt (const Region& rg, int64_t k, bool join, double fade, float l, float r, float w)
{
    if (k < 0) k += rg.length;
    if (k >= rg.length) k -= rg.length;
    if (k < 0 || k >= rg.length) return;
    if (rg.length == tape.length) { layLoop (rg.start + k + (rg.start + k < tape.length && join ? tape.length : 0), l, r, w); return; }
    layLoop (rg.start + k, l, r, w);
    if (join && (double) k < fade)                   // just past a shortened loop's end, where it is still fading out
        layLoop (rg.start + rg.length + k, l, r, w * (0.5f + 0.5f * std::cos ((float) (kPi * (double) k / fade))));
}

void Deck::writeHead (Head& h, float gain)
{
    // One sample late, so the curve through the input has a sample on either side.
    if (h.moves < 1 || gain <= 0.0f) return;
    const double b = h.was1;
    const double a = h.moves >= 2 ? h.was2 : b - (rate < 0.0 ? -1.0e-7 : 1.0e-7);
    crossed (a, b, [&] (int64_t k, float t)
    {
        writeAt (h.region, k, h.join, h.fade, curve (hist[0], t), curve (hist[1], t), gain);
    });
}

void Deck::beginEdit()
{
    undoTape.copyFrom (tape, pool);
    undoValid = true;
    undoIsRedo = false;
}

void Deck::startRecording()
{
    finishTail();
    beginEdit();
    qHead = qTail = 0;
    lastSlice[0] = lastSlice[1] = -1;
    for (auto& c : lp) for (auto& s : c) s = {};
    std::memset (hist, 0, sizeof (hist));
    if (tape.empty())
    {
        tape.clear (pool);
        tape.rate = host;
        ratio = 1.0;
        state = First;
        if (prm.notes != NotesOff) { retune(); if (! dragged) rate = rateTarget; }
        firstPos = 0.0;
        firstMoves = 0;
        paused = false;
        playGate = 1.0f;
        std::fill (std::begin (view.bars), std::end (view.bars), 0.0f);
    }
    else
    {
        if (paused) { paused = false; }
        state = Over;
        recGain = 0.0f;
        keep = prm.recStyle == Replace ? 0.0f : prm.dub;
        head.moves = 0;
        old.moves = 0;
        tape.stamp = stamps.fetch_add (1);
    }
}

void Deck::stopRecording (bool withTail)
{
    if (state == First)
    {
        auto L = (int64_t) std::llround (firstPos);
        L = std::min (L, (int64_t) (maxMinutes * 60.0 * host));
        state = Idle;
        if (L < kShortestLoop)                       // nothing worth keeping (the tape was stopped, or a slip of the finger)
        {
            qHead = qTail = 0;
            tape.clear (pool);
            undoTape.clear (pool);
            undoValid = false;
            return;
        }
        tape.length = L;
        tape.tail = 0;
        tape.stamp = stamps.fetch_add (1);
        tailLeft = withTail ? (int) (kTailSeconds * host) + 2 : 0;
        tailStep = std::fabs (rate);
        if (prm.notes != NotesOff) { own.note = -1; retune(); if (! dragged) rate = rateTarget; }        // (it is silent here)
        if (! withTail) { flush (-1.0); sealTail(); }
        adoptTape (true);
        gate = 0.0f;                                 // the loop comes in with a short fade
    }
    else if (state == Over && ! withTail)
    {
        wantRec = false;
        flush (-1.0);
        measureLast();
        recGain = 0.0f;
        state = Idle;
        tape.stamp = stamps.fetch_add (1);
    }
}

// A recording that ended without its full tail: the missing part is made by running back over the last bit of tape, so the
// join still has something to fade out.
void Deck::sealTail()
{
    const int need = (int) (0.02 * tape.rate) + 200;
    auto sample = [this] (int64_t f, int c)
    {
        const auto* k = tape.chunk ((int) (f >> Chunk::kShift));
        return f < 0 || k == nullptr ? 0.0f : k->ch[c][f & Chunk::kMask];
    };
    auto put = [this] (int64_t f, float l, float r)
    {
        if (auto* k = tape.writable ((int) (f >> Chunk::kShift), pool)) { k->ch[0][f & Chunk::kMask] = l; k->ch[1][f & Chunk::kMask] = r; }
    };
    if (tape.tail == 0 && tape.length > 8)             // the last frames may not have arrived: hold the one before
        for (int64_t f = tape.length - 2; f < tape.length; ++f) put (f, sample (tape.length - 3, 0), sample (tape.length - 3, 1));
    if (tape.tail >= need) return;
    const int64_t end = tape.length + tape.tail;
    for (int64_t i = 0; end + i < tape.length + need; ++i) put (end + i, sample (end - 1 - i, 0), sample (end - 1 - i, 1));
    tape.tail = need;
}

void Deck::finishTail()
{
    if (tailLeft <= 0) return;
    tailLeft = 0;
    flush (-1.0);
    if (tape.tail < (int) (0.02 * tape.rate) + 200) sealTail();
    measureLast();
    lastSlice[0] = lastSlice[1] = -1;
    tape.stamp = stamps.fetch_add (1);               // (the tail belongs to the loop: this is what gets saved)
}

// ------------------------------------------------------------------------------------------------ erase, undo, load

void Deck::adoptTape (bool fromStart)
{
    ratio = tape.empty() ? 1.0 : tape.rate / host;
    if (fromStart || tape.empty()) { own.note = -1; queuedNotes = 0; retune(); }
    if (fromStart && freeSpeeds()) { held = rateTarget; if (! dragged) rate = held; }
    placeHead (head, fromStart ? 0.0 : head.p, rate);
    if (fromStart && rate < 0.0 && head.region.length > 0) { head.p = (double) head.region.length - 1.0; head.join = true; }
    old = head;
    cross = 1.0f;
    jumpWaiting = timed = alone = false;
    lastSlice[0] = lastSlice[1] = -1;
    // (it is silent here)
    if (fromStart || tape.empty()) resting = byKeys() && ! tape.empty();
    else if (own.ending) resting = true;
    own.vol = own.left = 1.0f;
    own.ending = own.bare = false;
    passTold = false;
    if (fromStart || tape.empty()) endHeads (true);
    else
        for (auto& x : extra)
            if (x.live) { placeHead (x.head, x.head.p, x.rate); x.old = x.head; x.cross = 1.0f; }
}

void Deck::applyEdit (int what)
{
    finishTail();
    const bool was = tape.empty();
    if (what == BtnErase)
    {
        if (! tape.empty()) { beginEdit(); tape.clear (pool); }
    }
    else if (what == BtnUndo)
    {
        if (undoValid) { tape.swapWith (undoTape); undoIsRedo = ! undoIsRedo; }
    }
    else if (what == kEditLoad && loading != nullptr)
    {
        if (! tape.empty()) beginEdit();
        else { undoTape.clear (pool); undoValid = false; undoIsRedo = false; }
        tape.take (*loading, pool);
        loading = nullptr;
    }
    adoptTape (was || what == kEditLoad);
    if (once() && (was || what == kEditLoad)) resting = ! tape.empty();         // a one-shot loop waits for Retrigger
    pictureAt = 0;
}

void Deck::restart()
{
    paused = false;
    lastNote = -1;                                   // Logic starts: at Speed's own speed until the first note
    if (state == First) return;
    if (prm.notes != NotesOff) { if (! byKeys()) own.note = -1; retune(); }
    rate = held = rateTarget;
    timed = false;
    if (state == Over) { jumpWaiting = alone = true; return; }
    if (tape.empty()) { playGate = 1.0f; return; }
    const bool silent = playGate <= 0.0f;
    if (silent) { adoptTape (true); playGate = 1.0f; gate = 0.0f; }
    else if (! once() && ! byKeys()) jumpWaiting = alone = true;
    if (once() || byKeys())                          // one-shot, or keys: Logic's Play alone starts nothing
    {
        if (! silent)
        {
            if (! resting) stash (true);
            endHeads (false);
        }
        jumpWaiting = false;
        resting = true;
        own.ending = false;
        own.note = -1;
        retune();
    }
}

void Deck::pause()
{
    if (state != Idle) { recordStopped = true; if (state == First) stopRecording (false); ended(); }
    finishTail();                                    // (what comes next is not the rest of this loop)
    paused = true;
}

void Deck::resume() { paused = false; }

bool Deck::alignTo (const Deck& other)
{
    if (tape.empty() || other.tape.empty() || state == First || other.state == First || jumpWaiting) return true;
    if (cross < 1.0f || other.cross < 1.0f) return false;                // one jump at a time: try again next sample
    if (extras > 0 || other.extras > 0 || resting || other.resting || own.ending || other.own.ending || freeSpeeds() || prm.notes != NotesOff) { followHeads (other); return true; }
    rate = other.rate;
    const auto rg = wantedRegion();
    const bool equal = rg.length == other.head.region.length;
    if (equal && rg == head.region && head.p == other.head.p) return true;
    const double share = other.head.region.length > 0 ? other.head.p / (double) other.head.region.length : 0.0;
    jump (own, equal ? other.head.p : share * (double) rg.length, rate); // from here on the two run in step to the sample
    return true;
}

// The same with several playheads, or one-shot: takes over the other deck's, fading its own out.
void Deck::followHeads (const Deck& other)
{
    if (! resting) stash (true);
    endHeads (false);
    own.ending = false;
    resting = true;
    lastNote = other.lastNote;
    own.note = other.own.note;
    queuedNotes = 0;
    if (prm.notes != NotesOff) { lastNotes = prm.notes; lastHeads = prm.heads; }
    retune();
    const auto rg = wantedRegion();
    auto place = [&] (Head& h, const Head& from, double speed)
    {
        const double part = from.region.length > 0 ? from.p / (double) from.region.length : 0.0;
        placeHead (h, rg.length == from.region.length ? from.p : part * (double) rg.length, speed);
        h.join = from.join;
    };
    for (const auto& x : other.extra)
        if (x.live && ! x.leaving && ! x.ending)
            if (auto* mine = freeExtra())
            {
                static_cast<Player&> (*mine) = Player();
                place (mine->head, x.head, x.rate);
                mine->old = mine->head;
                mine->vol = 0.0f;
                mine->rate = x.rate;
                mine->held = x.held;
                mine->note = x.note;
                mine->fall = 0.0f;
                mine->inStep = x.inStep;
                mine->leaving = false;
                mine->duck = 1.0f;
                mine->born = births++;
            }
    if (! other.resting && ! other.own.ending) startPass();
    rate = other.rate;
    held = other.held;
    if (! resting) place (head, other.head, rate);
    old = head;
}

// ------------------------------------------------------------------------------------------------ one sample

void Deck::tick (float inL, float inR, float& outL, float& outR)
{
    outL = outR = 0.0f;

    // Buttons and loads, one at a time: fade out, do it, fade in.
    if (edit == 0 && (pressed != 0 || loading != nullptr))
    {
        if (pressed & BtnHeadOff) { pressed &= ~BtnHeadOff; removeOldest(); }
        else if (pressed & BtnRetrig)
        {
            pressed &= ~BtnRetrig;
            if (state != First && ! tape.empty() && ! byKeys())
            {
                if (paused && playGate <= 0.0f) { adoptTape (true); gate = 0.0f; }
                else { jumpWaiting = true; timed = false; }
                paused = false;
            }
        }
        else
        {
            const int what = pressed & BtnErase ? BtnErase : pressed & BtnUndo ? BtnUndo : kEditLoad;
            pressed &= ~what;
            const bool disarm = what == BtnErase && state == Idle && (armed || (waitStart && prm.monitor == MonitorArmed));
            if (state == First) { stopRecording (false); recordStopped = true; ended(); }
            else if (state == Over) { recordStopped = true; ended(); }
            if (disarm) { waitStart = false; ended(); }          // armed: Erase disarms and erases nothing
            else if (! (what == BtnUndo && ! undoValid) && ! (what == BtnErase && tape.empty())) edit = what;
        }
    }
    if (edit != 0)
    {
        gate = std::max (0.0f, gate - stepGate);
        if (state == Over) { recGain = std::max (0.0f, recGain - stepRec); if (recGain <= 0.0f) stopRecording (false); }
        if ((gate <= 0.0f || tape.empty()) && state != Over)
        {
            applyEdit (edit);
            edit = 0;
            gate = 0.0f;
        }
    }
    else
        gate = std::min (1.0f, gate + stepGate);

    recSwitch();

    // Speed
    const bool ownSpeed = freeSpeeds() && ! tape.empty() && state != First;
    if (dragged) { rate += glideDrag * ((double) dragRate - rate); slewing = false; }
    else if (prm.slew > 0.0f && ! ownSpeed && ! byKeys())
    {
        if (! slewing || slewGoal != rateTarget || slewKnob != prm.slew)         // on its way there in a straight line
        {
            slewing = true;
            slewGoal = rateTarget;
            slewKnob = prm.slew;
            slewStep = (slewGoal - rate) / (slewSeconds (prm.slew) * host);
        }
        if (rate != slewGoal)
        {
            rate += slewStep;
            if (slewStep >= 0.0 ? rate >= slewGoal : rate <= slewGoal) rate = slewGoal;
        }
    }
    else
    {
        const float goal = ownSpeed ? (float) held : rateTarget;
        rate += glideRate * (goal - rate);
        if (std::fabs (goal - rate) < 1.0e-6) rate = goal;
        slewing = false;
    }
    if ((freeSpeeds() || prm.notes != NotesOff) && state == Over) filterRate += glideRate * (rate - filterRate);
    else filterRate = rate;

    const bool taping = state != Idle || tailLeft > 0;
    if (taping)
    {
        // Recording slower than original speed skips input samples: take out first what the skipped ones would fold back.
        const float stride = (float) std::fabs ((state == Idle && prm.notes != NotesOff ? tailStep : filterRate) * ratio);
        float x[2] = { inL, inR };
        const float mix = std::min (1.0f, std::max (0.0f, (1.0f - stride) * 20.0f));
        if (mix > 0.0f)
        {
            const float g = std::tan ((float) kPi * std::max (0.002f, 0.42f * std::min (1.0f, stride)));
            for (int c = 0; c < 2; ++c)
            {
                float v = x[c];
                for (int s = 0; s < 2; ++s)          // two state-variable stages: a fourth-order Butterworth
                {
                    const float k = s == 0 ? 1.8477591f : 0.7653669f;
                    auto& z = lp[c][s];
                    const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
                    const float v3 = v - z.ic2, v1 = a1 * z.ic1 + a2 * v3, v2 = z.ic2 + a2 * z.ic1 + a3 * v3;
                    z.ic1 = 2.0f * v1 - z.ic1 + 1.0e-20f;
                    z.ic2 = 2.0f * v2 - z.ic2 + 1.0e-20f;
                    v = v2;
                }
                x[c] += mix * (v - x[c]);
            }
        }
        for (int c = 0; c < 2; ++c)
        {
            hist[c][0] = hist[c][1]; hist[c][1] = hist[c][2]; hist[c][2] = hist[c][3];
            hist[c][3] = std::isfinite (x[c]) ? x[c] : 0.0f;
        }
    }

    // The first recording, and the tail after it: the tape always runs forwards
    if (state == First || tailLeft > 0)
    {
        if (firstMoves >= 1)
        {
            const double b = firstWas1, a = firstMoves >= 2 ? firstWas2 : b - 1.0e-7;
            crossed (a, b, [&] (int64_t k, float t)
            {
                queue (k, curve (hist[0], t), curve (hist[1], t), 1.0f, 0.0f);
                if (state == Idle) tape.tail = std::max (tape.tail, (int) (k + 1 - tape.length));
            });
        }
        const double step = state == Idle && prm.notes != NotesOff ? tailStep : std::fabs (rate);
        firstWas2 = firstWas1;
        firstWas1 = firstPos;
        ++firstMoves;
        firstPos += step;
        odo += step;
        flush (0.0);
        if (state == First)
        {
            turned += step / host;
            if (firstPos >= maxMinutes * 60.0 * host || outOfMemory.load (std::memory_order_relaxed))
            {
                recordStopped = true;                // the tape is full: the loop closes and plays
                stopRecording (true);
                ended();
            }
            return;
        }
        if (--tailLeft <= 0) { tailLeft = 1; finishTail(); }
    }

    if (tape.empty()) return;

    playGate = paused && state != Over ? std::max (0.0f, playGate - stepGate) : std::min (1.0f, playGate + stepGate);
    if (paused && playGate <= 0.0f) return;

    // Play mode or Heads were changed
    if (prm.playMode != lastMode) { lastMode = prm.playMode; if (! once() && (resting || own.ending)) startPass(); }
    if (prm.heads != lastHeads)
    {
        if (prm.heads == OneHead) endHeads (false);
        if (prm.heads == FourFree) { held = rateTarget; for (auto& x : extra) { x.inStep = false; x.held = held; } }
        lastHeads = prm.heads;
    }

    if (prm.notes != lastNotes)
    {
        const bool keys = lastNotes == NotesHeld;
        lastNotes = prm.notes;
        queuedNotes = 0;
        if (keys && ! byKeys() && state != Over)     // it plays by itself again
        {
            endHeads (false);
            own.note = -1;
            retune();
            if (resting && ! once()) startPass();
        }
    }
    if (byKeys() && state != Over && ! resting && ! own.ending && (own.note < 0 || ! down[own.note])) letGoOwn();

    // Retrigger, or a moved Start or Length: a crossfade to the new place, one at a time
    if (resting || (cross >= 1.0f && own.vol >= 1.0f))
    {
        if (jumpWaiting) { if (retrigger()) jumpWaiting = timed = alone = false; }
        else if (queuedNotes > 0)
        {
            const int note = queued[0];
            --queuedNotes;
            for (int i = 0; i < queuedNotes; ++i) queued[i] = queued[i + 1];
            jumpToNote (note);
        }
        else if (! own.ending)
        {
            const auto rg = wantedRegion();
            if (! (rg == head.region)) { if (resting) park(); else jump (own, follow (own, rg), rate); }     // (the same place on the tape)
        }
    }
    if (jumpWaiting) late += 1.0;

    const double delta = rate * ratio, stride = std::fabs (delta);
    const double oldDelta = jumpsInSpeed() ? oldRate * ratio : delta;
    const bool silentHead = resting;

    if (! silentHead)
    {
        auto& mine = extras > 0 && prm.heads != OneHead ? among : reader;
        readHead (mine, head, stride, outL, outR, own.bare);
        if (cross < 1.0f)
        {
            float l, r;
            readHead (jumpsInSpeed() ? second : mine, old, std::fabs (oldDelta), l, r);
            outL = l + cross * (outL - l);
            outR = r + cross * (outR - r);
        }
        if (own.vol < 1.0f || own.ending)
        {
            const float v = own.vol * endingGain (own);
            outL *= v;
            outR *= v;
        }
    }

    if (state == Over)
    {
        const float target = prm.recStyle == Replace ? 0.0f : prm.dub;
        keep = std::fabs (target - keep) < 1.0e-4f ? target : keep + glideKeep * (target - keep);
        const bool ending = ! wantRec || edit != 0;
        if (edit == 0) recGain = ending ? std::max (0.0f, recGain - stepRec) : std::min (1.0f, recGain + stepRec);
        writeHead (head, recGain * cross);
        if (cross < 1.0f) writeHead (old, recGain * (1.0f - cross));
        flush ((double) TapeReader::reach (stride) + 1.0);
        if (ending && recGain <= 0.0f && edit == 0) stopRecording (false);
        if (outOfMemory.load (std::memory_order_relaxed)) { recordStopped = true; stopRecording (false); ended(); }
    }
    // While Replace is taking the old sound's place it is not heard
    const float wantHeard = state == Over && prm.recStyle == Replace ? 1.0f - recGain : 1.0f;
    heard += std::min (stepRec, std::max (-stepRec, wantHeard - heard));

    if (extras > 0 || limiting > 0.0f)
    {
        outL *= heard;                               // (the others go on while Replace silences the recording head)
        outR *= heard;
        const bool several = extras > 0 && prm.heads != OneHead;
        playExtras (outL, outR);
        limiting = several ? std::min (1.0f, limiting + stepJump) : std::max (0.0f, limiting - stepJump);
        outL += limiting * (tapeLimit (0.0f, outL) - outL);
        outR += limiting * (tapeLimit (0.0f, outR) - outR);
        outL *= gate * playGate;
        outR *= gate * playGate;
    }
    else
    {
        const float g = gate * playGate * heard;
        outL *= g;
        outR *= g;
    }

    if (! silentHead)
    {
        const double before = head.p;
        double passed = -1.0;
        if ((once() && state != Over) || own.ending) passed = moveOnce (own, delta);
        else moveHead (own, head, delta, true);
        if (cross < 1.0f)
        {
            moveHead (own, old, oldDelta, false);
            cross = std::min (1.0f, cross + stepJump);
        }
        if (own.vol < 1.0f) own.vol = std::min (1.0f, own.vol + stepJump);
        if (prm.clockTo != ClockOff) watchClock (before, delta, passed);
        if (state == Over && passLeft > 0.0 && wantRec)
        {
            passLeft -= stride;
            if (passLeft <= 1.0e-6) { recordStopped = true; ended(); }           // one-shot recording: once round is enough
        }
        if (own.ending && own.left <= 0.0f)
        {
            if (prm.clockTo != ClockOff && ! passTold) tellClock (0.0);
            passTold = true;
            own.ending = own.bare = false;
            resting = true;
            park();
        }
    }
    odo += stride;
    if (! silentHead || extras > 0) turned += rate / host;
}

// ------------------------------------------------------------------------------------------------ for the panel

void Deck::updatePicture (int count)
{
    const auto L = state == First ? (int64_t) firstPos : tape.length;
    for (int i = 0; i < count; ++i)
    {
        const int b = pictureAt;
        pictureAt = (pictureAt + 1) % kPictureBars;
        float top = 0.0f;
        if (L > 0)
        {
            const auto from = L * b / kPictureBars, to = std::max (from + 1, L * (b + 1) / kPictureBars);
            if (to - from < 2 * (1 << Chunk::kSliceShift))
            {
                for (auto f = from; f < to; ++f)
                    if (const auto* c = tape.chunk ((int) (f >> Chunk::kShift)))
                        top = std::max (top, std::max (std::fabs (c->ch[0][f & Chunk::kMask]), std::fabs (c->ch[1][f & Chunk::kMask])));
            }
            else
                for (auto s = from >> Chunk::kSliceShift; s <= (to - 1) >> Chunk::kSliceShift; ++s)
                    if (const auto* c = tape.chunk ((int) (s >> (Chunk::kShift - Chunk::kSliceShift))))
                        top = std::max (top, c->peak[s & (Chunk::kSlices - 1)].load (std::memory_order_relaxed));
        }
        view.bars[b].store (top, std::memory_order_relaxed);
    }
}

void Deck::publish()
{
    const auto relaxed = std::memory_order_relaxed;
    int s = DeckView::Empty;
    if (state == First) s = DeckView::RecordingFirst;
    else if (! tape.empty())
        s = state == Over ? (prm.recStyle == Replace ? DeckView::Replacing : DeckView::Overdubbing)
                          : paused ? DeckView::Paused : resting && extras == 0 ? DeckView::Resting : DeckView::Playing;
    view.state.store (s, relaxed);
    const double r = tape.rate > 0.0 ? tape.rate : host;
    if (state == First)
    {
        view.loopSeconds.store (firstPos / host, relaxed);
        view.headSeconds.store (firstPos / host, relaxed);
        view.startSeconds.store (0.0, relaxed);
        view.lengthSeconds.store (firstPos / host, relaxed);
    }
    else
    {
        const auto rg = wantedRegion();
        double at = (double) head.region.start + head.p;
        if (tape.length > 0 && at >= (double) tape.length) at -= (double) tape.length;
        view.loopSeconds.store ((double) tape.length / r, relaxed);
        view.headSeconds.store (tape.empty() ? 0.0 : at / r, relaxed);
        view.startSeconds.store ((double) rg.start / r, relaxed);
        view.lengthSeconds.store ((double) rg.length / r, relaxed);
    }
    view.waiting.store (waitStart ? (songStopped ? DeckView::ForPlay : DeckView::ForLine) : waitStop ? DeckView::ForLineToStop
                        : armed && state == Idle ? DeckView::Armed : DeckView::Nothing, relaxed);
    {
        // The playheads: the newest first
        int n = 0;
        auto show = [&] (const Head& h)
        {
            double at = (double) h.region.start + h.p;
            while (tape.length > 0 && at >= (double) tape.length) at -= (double) tape.length;
            if (n < kMostHeads) view.headAt[n++].store (std::max (0.0, at) / r, relaxed);
        };
        if (state != First && ! tape.empty())
        {
            if (! resting) show (head);
            for (const auto& x : extra) if (x.live && ! x.leaving && (! x.ending || prm.heads != OneHead)) show (x.head);
            if (n == 0) show (head);
        }
        view.heads.store (std::max (1, n), relaxed);
    }
    view.speed.store (paused ? 0.0f : (float) rate, relaxed);
    view.turned.store (turned, relaxed);
    view.undo.store (! undoValid ? 0 : undoIsRedo ? 2 : 1, relaxed);
    view.stamp.store (tape.empty() ? 0 : tape.stamp, relaxed);
}

void Deck::endBlock() { updatePicture (4); publish(); }

void Deck::idle()
{
    if (pressed & BtnHeadOff) { pressed &= ~BtnHeadOff; removeOldest(); }
    if ((pressed & BtnErase) != 0 && state == Idle && (armed || (waitStart && prm.monitor == MonitorArmed)))
    {
        pressed &= ~BtnErase;                        // armed: Erase disarms and erases nothing
        waitStart = false;
        ended();
    }
    if (pressed & BtnRetrig) { pressed &= ~BtnRetrig; if (state != First && ! tape.empty()) adoptTape (true); }
    while ((pressed & (BtnErase | BtnUndo)) != 0 || loading != nullptr)
    {
        if (state != Idle) { stopRecording (false); recordStopped = true; ended(); }
        const int what = pressed & BtnErase ? BtnErase : pressed & BtnUndo ? BtnUndo : kEditLoad;
        pressed &= ~what;
        applyEdit (what);
        edit = 0;
        gate = 0.0f;
    }
    if (own.ending) { own.ending = own.bare = false; resting = true; }
    if (state != First) placeHead (head, head.p, rate);
    old = head;
    cross = 1.0f;
    updatePicture (kPictureBars);
    publish();
}

} // namespace kiokuito
