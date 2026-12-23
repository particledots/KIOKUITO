#include <kiokuito/Deck.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace kiokuito
{

namespace
{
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

void Deck::setParams (const DeckParams& p, int minutes)
{
    prm = p;
    maxMinutes = minutes;
    rateTarget = speedFromKnob (p.speed, p.snap);
}

// ------------------------------------------------------------------------------------------------ where the loop is

Deck::Region Deck::wantedRegion() const
{
    Region r;
    const auto L = tape.length;
    if (L <= 0) return r;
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

void Deck::placeHead (Head& h, double p) const
{
    h.region = wantedRegion();
    h.fade = wantedFade (h.region);
    const auto len = (double) h.region.length;
    if (len > 0.0) { p = std::fmod (p, len); if (p < 0.0) p += len; }
    h.p = len > 0.0 ? p : 0.0;
    h.join = h.p >= h.fade || rate < 0.0;            // (backwards the join is ahead, not behind)
    h.moves = 0;
}

// Moves the head with a short crossfade from where it was.
void Deck::jump (double p)
{
    old = head;
    placeHead (head, p);
    cross = 0.0f;
}

// ------------------------------------------------------------------------------------------------ playing

// The whole loop as an endless one: u runs on past the end; the join of the recording is crossfaded with the tail.
void Deck::readLoop (double u, double stride, double fade, float& l, float& r)
{
    const auto L = (double) tape.length;
    if (u < L) { reader.read (tape, u, stride, l, r); return; }
    double v = u - L;
    while (v >= L) v -= L;
    if (v >= fade || tape.tail < 210) { reader.read (tape, v, stride, l, r); return; }
    const float g = 0.5f - 0.5f * std::cos ((float) (kPi * v / fade));
    float al, ar, bl, br;
    reader.read (tape, L + v, stride, al, ar);
    reader.read (tape, v, stride, bl, br);
    l = al + g * (bl - al);
    r = ar + g * (br - ar);
}

void Deck::readHead (const Head& h, double stride, float& l, float& r)
{
    const double s = (double) h.region.start + h.p;
    if (! h.join || h.p >= h.fade) { readLoop (s, stride, h.fade, l, r); return; }
    const float g = 0.5f - 0.5f * std::cos ((float) (kPi * h.p / h.fade));
    float al, ar, bl, br;
    readLoop (s + (double) h.region.length, stride, h.fade, al, ar);
    readLoop (s, stride, h.fade, bl, br);
    l = al + g * (bl - al);
    r = ar + g * (br - ar);
}

void Deck::moveHead (Head& h, double delta, bool main)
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
        if (! h.join && main && cross < 1.0f) { h.p = 0.0; return; }       // wait for the jump under way to finish
        if (! h.join && main)        // backwards out of a fresh start: no crossfade was under way, so jump
        {
            jump (h.p);
            old.p = std::max (old.p, -(double) old.region.start);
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
        if (! withTail) { flush (-1.0); sealTail(); }
        adoptTape (true);
        gate = 0.0f;                                 // the loop comes in with a short fade
    }
    else if (state == Over && ! withTail)
    {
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
    placeHead (head, fromStart ? 0.0 : head.p);
    if (fromStart && rate < 0.0 && head.region.length > 0) { head.p = (double) head.region.length - 1.0; head.join = true; }
    old = head;
    cross = 1.0f;
    jumpWaiting = false;
    lastSlice[0] = lastSlice[1] = -1;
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
    pictureAt = 0;
}

void Deck::restart()
{
    paused = false;
    if (state == First) return;
    rate = rateTarget;
    if (state == Over) { jumpWaiting = true; return; }
    if (tape.empty()) { playGate = 1.0f; return; }
    const bool silent = playGate <= 0.0f;
    if (silent) { adoptTape (true); playGate = 1.0f; gate = 0.0f; }
    else jumpWaiting = true;
}

void Deck::pause()
{
    if (state != Idle) { recordStopped = true; if (state == First) stopRecording (false); else recCancel = true; }
    finishTail();                                    // (what comes next is not the rest of this loop)
    paused = true;
}

void Deck::resume() { paused = false; }

bool Deck::alignTo (const Deck& other)
{
    if (tape.empty() || other.tape.empty() || state == First || other.state == First || jumpWaiting) return true;
    if (cross < 1.0f || other.cross < 1.0f) return false;                // one jump at a time: try again next sample
    rate = other.rate;
    const auto rg = wantedRegion();
    const bool equal = rg.length == other.head.region.length;
    if (equal && rg == head.region && head.p == other.head.p) return true;
    const double share = other.head.region.length > 0 ? other.head.p / (double) other.head.region.length : 0.0;
    jump (equal ? other.head.p : share * (double) rg.length);            // from here on the two run in step to the sample
    return true;
}

// ------------------------------------------------------------------------------------------------ one sample

void Deck::tick (float inL, float inR, float& outL, float& outR)
{
    outL = outR = 0.0f;

    // Buttons and loads, one at a time: fade out, do it, fade in.
    if (edit == 0 && (pressed != 0 || loading != nullptr))
    {
        if (pressed & BtnRetrig)
        {
            pressed &= ~BtnRetrig;
            if (state != First && ! tape.empty())
            {
                if (paused && playGate <= 0.0f) { adoptTape (true); gate = 0.0f; }
                else jumpWaiting = true;
                paused = false;
            }
        }
        else
        {
            const int what = pressed & BtnErase ? BtnErase : pressed & BtnUndo ? BtnUndo : kEditLoad;
            pressed &= ~what;
            if (state == First) { stopRecording (false); recordStopped = true; }
            else if (state == Over) recordStopped = true;
            if (! (what == BtnUndo && ! undoValid) && ! (what == BtnErase && tape.empty())) edit = what;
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

    // The Rec switch
    if (edit == 0 && prm.rec != recSeen)
    {
        recSeen = prm.rec;
        if (recSeen) recCancel = false;
        if (recSeen && state == Idle) startRecording();
        else if (! recSeen && state == First) stopRecording (true);
    }

    // Speed
    if (dragged) rate += glideDrag * ((double) dragRate - rate);
    else
    {
        rate += glideRate * (rateTarget - rate);
        if (std::fabs (rateTarget - rate) < 1.0e-6) rate = rateTarget;
    }

    const bool taping = state != Idle || tailLeft > 0;
    if (taping)
    {
        // Recording slower than original speed skips input samples: take out first what the skipped ones would fold back.
        const float stride = (float) std::fabs (rate * ratio);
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
        const double step = std::fabs (rate);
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
            }
            return;
        }
        if (--tailLeft <= 0) { tailLeft = 1; finishTail(); }
    }

    if (tape.empty()) return;

    playGate = paused && state != Over ? std::max (0.0f, playGate - stepGate) : std::min (1.0f, playGate + stepGate);
    if (paused && playGate <= 0.0f) return;

    // A moved Start or Length, or Retrigger: a crossfade to the new place, one at a time
    if (cross >= 1.0f)
    {
        if (jumpWaiting)
        {
            jumpWaiting = false;
            jump (0.0);
            if (rate < 0.0) { head.p = (double) head.region.length - 1.0; head.join = true; }
        }
        else
        {
            const auto rg = wantedRegion();
            if (! (rg == head.region))
            {
                double at = (double) head.region.start + head.p - (double) rg.start;      // the same place on the tape
                if (at < 0.0) at += (double) tape.length;
                if (at >= (double) tape.length) at -= (double) tape.length;
                jump (at);
            }
        }
    }

    const double delta = rate * ratio, stride = std::fabs (delta);

    readHead (head, stride, outL, outR);
    if (cross < 1.0f)
    {
        float l, r;
        readHead (old, stride, l, r);
        outL = l + cross * (outL - l);
        outR = r + cross * (outR - r);
    }

    if (state == Over)
    {
        const float target = prm.recStyle == Replace ? 0.0f : prm.dub;
        keep = std::fabs (target - keep) < 1.0e-4f ? target : keep + glideKeep * (target - keep);
        const bool ending = ! prm.rec || edit != 0 || recCancel;
        if (edit == 0) recGain = ending ? std::max (0.0f, recGain - stepRec) : std::min (1.0f, recGain + stepRec);
        writeHead (head, recGain * cross);
        if (cross < 1.0f) writeHead (old, recGain * (1.0f - cross));
        flush ((double) TapeReader::reach (stride) + 1.0);
        if (ending && recGain <= 0.0f && edit == 0) stopRecording (false);
        if (outOfMemory.load (std::memory_order_relaxed)) { recordStopped = true; stopRecording (false); }
    }
    // While Replace is taking the old sound's place it is not heard
    const float wantHeard = state == Over && prm.recStyle == Replace ? 1.0f - recGain : 1.0f;
    heard += std::min (stepRec, std::max (-stepRec, wantHeard - heard));

    const float g = gate * playGate * heard;
    outL *= g;
    outR *= g;

    moveHead (head, delta, true);
    if (cross < 1.0f)
    {
        moveHead (old, delta, false);
        cross = std::min (1.0f, cross + stepJump);
    }
    odo += stride;
    turned += rate / host;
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
                          : paused ? DeckView::Paused : DeckView::Playing;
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
    view.speed.store (paused ? 0.0f : (float) rate, relaxed);
    view.turned.store (turned, relaxed);
    view.undo.store (! undoValid ? 0 : undoIsRedo ? 2 : 1, relaxed);
    view.stamp.store (tape.empty() ? 0 : tape.stamp, relaxed);
}

void Deck::endBlock() { updatePicture (4); publish(); }

void Deck::idle()
{
    if (pressed & BtnRetrig) { pressed &= ~BtnRetrig; if (state != First && ! tape.empty()) adoptTape (true); }
    while ((pressed & (BtnErase | BtnUndo)) != 0 || loading != nullptr)
    {
        if (state != Idle) { stopRecording (false); recordStopped = true; }
        const int what = pressed & BtnErase ? BtnErase : pressed & BtnUndo ? BtnUndo : kEditLoad;
        pressed &= ~what;
        applyEdit (what);
        edit = 0;
        gate = 0.0f;
    }
    if (state != First) placeHead (head, head.p);
    old = head;
    cross = 1.0f;
    updatePicture (kPictureBars);
    publish();
}

} // namespace kiokuito
