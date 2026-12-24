// Engine self-test: plain C++, no Logic, no JUCE. Runs on every push; any failure makes the build red.
// What each part proves is said beside it. The numbers it prints are copied to the Actions run page.

#include <kiokuito/Engine.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

using namespace kiokuito;

static int checks = 0, failures = 0;
#define CHECK(cond, ...)                                                                                        \
    do { ++checks; if (! (cond)) { std::printf ("FAIL line %d: %s   ", __LINE__, #cond); std::printf (__VA_ARGS__); std::printf ("\n"); ++failures; } } while (0)

static constexpr double kTau = 6.283185307179586;
using Signal = std::function<float (long)>;

struct Rig
{
    std::unique_ptr<Engine> made = std::make_unique<Engine>();     // (too large to have dozens of on the stack)
    Engine& e = *made;
    Params p;
    Transport t;
    double sr;
    int block;
    long clock = 0;
    std::vector<float> inL, inR, outL, outR;           // everything heard so far
    double tempo = 0.0, bar = 4.0;                     // with a tempo: Logic plays a song, and this is where it is
    double quarters = 0.0;
    std::vector<NoteEvent> notes;                      // to come; 'at' counts from the first sample of all
    void note (int n, bool on, long later = 0) { notes.push_back ({ (int) (clock + later), n, on }); }

    explicit Rig (double rate = 48000.0, int b = 64) : sr (rate), block (b) { e.prepare (sr); }
    void run (long samples, const Signal& left = {}, const Signal& right = {})
    {
        std::vector<float> il ((size_t) block), ir ((size_t) block), ol ((size_t) block), orr ((size_t) block);
        while (samples > 0)
        {
            const int n = (int) std::min<long> (samples, block);
            for (int i = 0; i < n; ++i)
            {
                il[(size_t) i] = left ? left (clock + i) : 0.0f;
                ir[(size_t) i] = right ? right (clock + i) : il[(size_t) i];
            }
            e.setParams (p);
            if (tempo > 0.0)
            {
                t.known = t.musical = true;
                t.quarters = quarters; t.perMinute = tempo; t.barLength = bar; t.barStart = std::floor (quarters / bar + 1.0e-9) * bar;
                if (t.playing) quarters += n * tempo / 60.0 / sr;
            }
            std::vector<NoteEvent> now, later;
            for (auto v : notes) { if (v.at < clock + n) { v.at -= (int) clock; now.push_back (v); } else later.push_back (v); }
            std::stable_sort (now.begin(), now.end(), [] (const NoteEvent& x, const NoteEvent& y) { return x.at < y.at; });
            notes = later;
            e.process (il.data(), ir.data(), ol.data(), orr.data(), n, t, now.data(), (int) now.size());
            inL.insert (inL.end(), il.begin(), il.begin() + n);
            inR.insert (inR.end(), ir.begin(), ir.begin() + n);
            outL.insert (outL.end(), ol.begin(), ol.begin() + n);
            outR.insert (outR.end(), orr.begin(), orr.begin() + n);
            clock += n;
            samples -= n;
        }
    }
    void press (int deck, int b) { e.press (deck, b); }
    // Records a loop of 'samples' on a deck and lets the tail finish.
    void record (int deck, long samples, const Signal& l, const Signal& r = {}, bool tail = true)
    {
        p.deck[deck].rec = true;
        run (samples, l, r);
        p.deck[deck].rec = false;
        if (tail) run ((long) (0.3 * sr), l, r);
    }
    long now() const { return (long) outL.size(); }
    float at (long i) const { return outL[(size_t) i]; }
};

static Signal sine (double hz, double sr, float level = 0.5f) { return [=] (long i) { return level * (float) std::sin (kTau * hz * (double) i / sr); }; }
static Signal noise (unsigned seed, float level = 0.4f)
{
    return [=] (long i) { uint32_t x = (uint32_t) i * 2654435761u + seed * 977u; x ^= x >> 15; x *= 2246822519u; x ^= x >> 13; x *= 3266489917u; x ^= x >> 16;
                          return level * ((float) (x & 0xffffff) / 8388608.0f - 1.0f); };
}
static float peak (const std::vector<float>& v, long a, long b) { float m = 0; for (long i = a; i < b && i < (long) v.size(); ++i) m = std::max (m, std::fabs (v[(size_t) i])); return m; }
static double rms (const std::vector<float>& v, long a, long b) { double s = 0; for (long i = a; i < b; ++i) s += (double) v[(size_t) i] * v[(size_t) i]; return std::sqrt (s / std::max (1L, b - a)); }

// A click = a bend in the wave much sharper than the sound itself has. Measured on the second difference.
static float sharpest (const std::vector<float>& v, long a, long b)
{
    float m = 0;
    for (long i = std::max (2L, a); i < b && i < (long) v.size(); ++i)
        m = std::max (m, std::fabs (v[(size_t) i] - 2.0f * v[(size_t) i - 1] + v[(size_t) i - 2]));
    return m;
}
static double level (const std::vector<float>& v, long a, long b, double hz, double sr)
{
    double s = 0, c = 0, wsum = 0;
    for (long i = a; i < b; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (kTau * (double) (i - a) / (double) (b - a)), ph = kTau * hz * (double) i / sr;
        s += w * v[(size_t) i] * std::sin (ph); c += w * v[(size_t) i] * std::cos (ph); wsum += w;
    }
    return 2.0 * std::sqrt (s * s + c * c) / wsum;
}

// How many samples later than what went in at 'a' the same tone comes out at 'b'.
static double lateBy (const Rig& r, long a, long b, long from, long n, double hz, double sr)
{
    double s1 = 0, c1 = 0, s2 = 0, c2 = 0;
    for (long i = from; i < from + n; ++i)
    {
        const double ph = kTau * hz * (double) i / sr, x = r.inL[(size_t) (a + i)], y = r.outL[(size_t) (b + i)];
        s1 += x * std::sin (ph); c1 += x * std::cos (ph); s2 += y * std::sin (ph); c2 += y * std::cos (ph);
    }
    double d = std::atan2 (c1, s1) - std::atan2 (c2, s2);
    while (d > kTau / 2) d -= kTau;
    while (d < -kTau / 2) d += kTau;
    return d / (kTau * hz / sr);
}

// ------------------------------------------------------------------------------------------------

static void testDry()
{
    // First load: the track passes through untouched, bit for bit, stereo and mono, at every block size.
    for (int b : { 1, 17, 64, 512, 4096 })
    {
        Rig r (48000.0, b);
        r.run (9000, noise (1), noise (2));
        long wrong = 0;
        for (long i = 0; i < r.now(); ++i) if (r.outL[(size_t) i] != r.inL[(size_t) i] || r.outR[(size_t) i] != r.inR[(size_t) i]) ++wrong;
        CHECK (wrong == 0, "block %d: %ld samples differ", b, wrong);
    }
    // The track stays at the same level wherever the Input crossfader is, as long as the Output crossfader is in the middle
    for (float x : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
    {
        Rig r;
        r.p.auxIn = x;
        r.run (4000, noise (3));
        CHECK (std::fabs (rms (r.outL, 0, 4000) / rms (r.inL, 0, 4000) - 1.0) < 0.001, "auxIn %g: %g", x, rms (r.outL, 0, 4000) / rms (r.inL, 0, 4000));
    }
}

static void testFirstLoop()
{
    // The loop is exactly as long as the recording, and plays back exactly what went in (away from the join).
    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        Rig r (sr, 128);
        const long L = (long) (0.7 * sr);
        r.record (0, L, noise (4), noise (5));
        CHECK (std::llround (r.e.view (0).loopSeconds * sr) == L, "%g Hz: loop is %g s", sr, r.e.view (0).loopSeconds.load());
        const long from = r.now();
        r.run (3 * L);
        long wrong = 0, compared = 0;
        for (long i = from; i < r.now(); ++i)
        {
            const long at = i % L;                              // the loop started playing at sample L
            if (at < (long) (0.011 * sr)) continue;
            ++compared;
            if (r.outL[(size_t) i] != r.inL[(size_t) at] || r.outR[(size_t) i] != r.inR[(size_t) at]) ++wrong;
        }
        CHECK (wrong == 0 && compared > 2 * L, "%g Hz: %ld of %ld samples differ", sr, wrong, compared);
    }
    // A slip of the finger makes no loop
    Rig r;
    r.p.deck[0].rec = true; r.run (32, noise (1)); r.p.deck[0].rec = false; r.run (4000);
    CHECK (r.e.view (0).state == DeckView::Empty, "a 32-sample press leaves the deck empty (%d)", r.e.view (0).state.load());
}

static void testJoin()
{
    // No click at the join of a tone that does not fit the loop: forwards, backwards, at every speed, every fade length.
    float worst = 0.0f;
    for (float knob : { 0.5f, -0.5f, 0.25f, -0.25f, 0.75f, -0.75f, 1.0f, -1.0f, 0.37f, -0.61f })
        for (float fade : { 1.0f, 10.0f, 80.0f, 250.0f })
            for (float len : { 1.0f, 0.8f, 0.55f })
            {
                Rig r;
                r.record (0, 33333, sine (220.0, 48000.0));
                r.p.deck[0].speed = knob; r.p.deck[0].fadeMs = fade; r.p.deck[0].length = len; r.p.deck[0].start = len < 0.9f ? 0.3f : 0.0f;
                r.run (6000);
                const long from = r.now();
                r.run (90000);
                const float speed = std::max (1.0f, std::fabs (speedFromKnob (knob, 0)));
                const double w = kTau * 220.0 * speed / 48000.0;
                const float ratio = sharpest (r.outL, from, r.now()) / (float) (0.5 * w * w);
                // a 1 ms fade bends the wave more by itself: that is the fade, not a click
                const float limit = fade < 2.0f ? 40.0f : 12.0f;
                CHECK (ratio < limit, "speed %g fade %g length %g: %g times as sharp as the tone", knob, fade, len, ratio);
                if (fade > 2.0f) worst = std::max (worst, ratio);
                CHECK (rms (r.outL, from, r.now()) > 0.2, "speed %g fade %g length %g: plays (%g)", knob, fade, len, rms (r.outL, from, r.now()));
            }
    std::printf ("join: 120 settings, sharpest point %.1f times the tone's own (a click is over 100)\n", worst);
}

static void testSpeed()
{
    // Pitch follows Speed exactly; at 2x and 4x what would fold back is gone.
    for (auto [knob, factor] : { std::pair<float, double> { 0.5f, 1.0 }, { 0.25f, 0.5 }, { 0.75f, 2.0 }, { 1.0f, 4.0 }, { -0.5f, 1.0 }, { -1.0f, 4.0 }, { -0.25f, 0.5 } })
    {
        Rig r;
        r.record (0, 48000, sine (1000.0, 48000.0));
        r.p.deck[0].speed = knob;
        r.run (9000);
        const long a = r.now();
        r.run (24000);
        const double got = level (r.outL, a, r.now(), 1000.0 * factor, 48000.0);
        CHECK (std::fabs (got - 0.5) < 0.02, "speed %g: tone at %g Hz is %g", knob, 1000.0 * factor, got);
    }
    for (auto [knob, factor] : { std::pair<float, double> { 0.75f, 2.0 }, { 1.0f, 4.0 } })
    {
        Rig r;
        const double hz = 20000.0;                           // far above what fits at this speed
        r.record (0, 48000, sine (hz, 48000.0));
        r.p.deck[0].speed = knob;
        r.run (9000);
        const long a = r.now();
        r.run (24000);
        const double db = 20.0 * std::log10 (rms (r.outL, a + 100, r.now()) / 0.3536 + 1e-9);
        CHECK (db < -60.0, "20 kHz at %gx folds back at %.1f dB", factor, db);
        std::printf ("speed %gx: a 20 kHz tone folds back at %.0f dB\n", factor, db);
    }
    // Landmarks and snapping
    CHECK (speedFromKnob (0.5f, 0) == 1.0f && speedFromKnob (-0.5f, 0) == -1.0f && speedFromKnob (0.0f, 0) == 0.0f && speedFromKnob (1.0f, 0) == 4.0f
           && speedFromKnob (0.25f, 0) == 0.5f && speedFromKnob (0.75f, 0) == 2.0f && speedFromKnob (0.504f, 0) == 1.0f, "landmarks");
    bool rising = true;
    for (float k = -1.0f; k < 1.0f; k += 0.001f) for (int s = 0; s < 4; ++s) if (speedFromKnob (k + 0.001f, s) < speedFromKnob (k, s) - 1.0e-6f) rising = false;
    CHECK (rising, "the speed never goes back while the knob turns up, in every Snap mode");
    for (float k = 0.13f; k <= 1.0f; k += 0.003f)
    {
        const double o = std::log2 (speedFromKnob (k, SnapOctaves)), st = 12.0 * std::log2 (speedFromKnob (k, SnapSemitones));
        CHECK (std::fabs (o - std::round (o)) < 1e-5 && std::fabs (st - std::round (st)) < 1e-4, "knob %g snaps (%g octaves, %g semitones)", k, o, st);
    }
    // After the knob has been moved the speed is exact again: ten minutes later the loop is where it should be
    {
        Rig x (48000.0, 512);
        x.record (0, 48000, {});
        for (float k : { -0.7f, -0.5f }) { x.p.deck[0].speed = k; x.run (24000); }
        const double h0 = x.e.view (0).headSeconds; x.run (48000L * 600);
        CHECK (std::fabs (x.e.view (0).headSeconds - h0) < 1e-7, "speed is exact after a move (off by %g s in ten minutes)", x.e.view (0).headSeconds - h0);
    }
    // Stopped: silent movement, no drone, no click
    Rig r;
    r.record (0, 20000, sine (300.0, 48000.0));
    r.p.deck[0].speed = 0.0f;
    r.run (12000);
    const double head = r.e.view (0).headSeconds;
    r.run (4800);
    CHECK (std::fabs (r.e.view (0).headSeconds - head) < 1e-4, "Speed 0 holds the tape still");
}

static void testSweeps()
{
    // Everything swept, jumped and automated while playing: never a click. (Tone 200 Hz; speeds up to 4x.)
    struct Case { const char* name; std::function<void (Rig&, long)> move; };
    const Case cases[] = {
        { "Speed swept through zero", [] (Rig& r, long i) { r.p.deck[0].speed = (float) std::sin (i * 0.002); } },
        { "Speed jumped", [] (Rig& r, long i) { r.p.deck[0].speed = (i / 60) % 2 ? 0.5f : -0.75f; } },
        { "Start swept", [] (Rig& r, long i) { r.p.deck[0].start = 0.5f + 0.5f * (float) std::sin (i * 0.004); } },
        { "Length swept", [] (Rig& r, long i) { r.p.deck[0].length = 0.5f + 0.5f * (float) std::sin (i * 0.003); } },
        { "Start and Length jumped, backwards", [] (Rig& r, long i) { r.p.deck[0].speed = -0.5f; r.p.deck[0].start = (i / 40) % 2 ? 0.1f : 0.8f; r.p.deck[0].length = (i / 70) % 2 ? 0.3f : 1.0f; } },
        { "tiny loop scanned", [] (Rig& r, long i) { r.p.deck[0].length = 0.16f; r.p.deck[0].start = (float) (i % 2000) / 2000.0f; } },
        { "Retrigger, fast", [] (Rig& r, long i) { if (i % 23 == 0) r.press (0, BtnRetrig); } },
        { "Retrigger, backwards", [] (Rig& r, long i) { r.p.deck[0].speed = -0.6f; if (i % 31 == 0) r.press (0, BtnRetrig); } },
        { "direction flipped just after Retrigger", [] (Rig& r, long i) { if (i % 90 == 0) { r.press (0, BtnRetrig); r.p.deck[0].speed = 0.5f; } if (i % 90 == 4) r.p.deck[0].speed = -0.5f; } },
        { "Fade swept", [] (Rig& r, long i) { r.p.deck[0].length = 0.4f; r.p.deck[0].fadeMs = 1.0f + 249.0f * (0.5f + 0.5f * (float) std::sin (i * 0.01)); } },
        { "Output level and crossfader swept", [] (Rig& r, long i) { r.p.deck[0].outLevel = 0.5f + 0.5f * (float) std::sin (i * 0.05); r.p.auxOut = (float) std::sin (i * 0.03); } },
        { "Erase and Undo", [] (Rig& r, long i) { if (i % 80 == 10) r.press (0, BtnErase); if (i % 80 == 50) r.press (0, BtnUndo); } },
        { "Logic stopped and started", [] (Rig& r, long i) { r.t.known = true; r.t.playing = (i / 50) % 2 == 0; } },
        { "Link switched", [] (Rig& r, long i) { r.p.link = (i / 77) % 2 == 1; r.p.deck[1].speed = 0.3f; r.p.deck[1].start = 0.4f; } },
    };
    for (const auto& c : cases)
    {
        Rig r;
        r.record (0, 40000, sine (200.0, 48000.0));
        r.p.auxIn = 1.0f;
        r.record (1, 30000, sine (200.0, 48000.0));
        r.run (640);                                          // (the test tone itself stops here)
        const long from = r.now();
        for (long i = 0; i < 3000; ++i) { c.move (r, i); r.run (64); }
        const double w = kTau * 200.0 * 4.0 / 48000.0;
        const float s = sharpest (r.outL, from, r.now());
        // 3 ms crossfades bend a full-level tone by at most about this much; a click (a step of 0.1) would be far above
        const float limit = (float) (2.0 * 0.5 * w * w) + 0.02f;
        CHECK (s < limit, "%s: sharpest %g, limit %g", c.name, s, limit);
        CHECK (peak (r.outL, from, r.now()) < 1.25f && rms (r.outL, from, r.now()) > 0.005, "%s: level (%g, %g)", c.name, peak (r.outL, from, r.now()), rms (r.outL, from, r.now()));
    }
    std::printf ("sweeps: %d kinds of automation and button mashing, no clicks\n", (int) (sizeof (cases) / sizeof (cases[0])));
}

static void testOverdub()
{
    // A layer is added at the same place, to the sample; the old sound is kept at Dub level; the join has no gap in it.
    const long L = 30000;
    Rig r;
    r.record (0, L, noise (7, 0.2f), noise (8, 0.2f), false);
    r.run (2 * L);                                            // back at place 0
    r.p.deck[0].dub = 0.75f;
    r.p.deck[0].rec = true;
    const long a = r.now();
    r.run (L, noise (9, 0.2f), noise (10, 0.2f));
    r.p.deck[0].rec = false;
    r.run (L);
    const long b = r.now();
    r.run (L);
    long wrong = 0;
    for (long i = 1500; i < L - 1500; ++i)
    {
        const float want = 0.75f * r.inL[(size_t) i] + r.inL[(size_t) (a + i)];
        if (std::fabs (r.at (b + i) - want) > 1.0e-5f) ++wrong;
    }
    CHECK (wrong == 0, "overdub: %ld samples are not 0.75 x old + new", wrong);

    // A steady tone overdubbed for many rounds with Dub at 0 (only the newest layer): no dip or bump at the join
    Rig q;
    const Signal tone = sine (480.0, 48000.0, 0.3f);          // 100 samples a cycle: fits the loop exactly
    q.record (0, L, {}, {}, false);
    q.run (6400);
    q.p.deck[0].dub = 0.0f;
    q.p.deck[0].rec = true;
    q.run (3 * L + 777, tone);
    q.p.deck[0].rec = false;
    q.run (4000, tone);
    q.run (640);
    const long c = q.now();
    q.run (L);
    double lo = 9, hi = 0;
    for (long i = c; i + 200 <= q.now(); i += 50) { const double v = rms (q.outL, i, i + 200) / 0.2121; lo = std::min (lo, v); hi = std::max (hi, v); }
    CHECK (lo > 0.93 && hi < 1.07, "a tone laid over the join stays level (%.3f to %.3f)", lo, hi);

    // Replace: the old sound is gone where it was recorded over, kept elsewhere, silent meanwhile, no clicks
    Rig s;
    s.record (0, 48000, sine (200.0, 48000.0, 0.4f));
    s.run (2 * 48000 - 14400);
    s.p.deck[0].recStyle = Replace;
    s.run (12000);
    s.p.deck[0].rec = true;
    const long d = s.now();
    s.run (12000);
    CHECK (rms (s.outL, d + 600, d + 12000) < 1e-6, "while replacing, the old sound is not heard");
    s.p.deck[0].rec = false;
    s.run (48000);
    const long e = s.now();                                   // place 24000
    s.run (48000);
    CHECK (rms (s.outL, e + 48000 - 11000, e + 48000 - 600) < 1e-6, "replaced part is silent");
    CHECK (rms (s.outL, e + 600, e + 34000) > 0.27, "the rest is untouched");
    CHECK (sharpest (s.outL, e, s.now()) < 0.003, "punch-in and punch-out do not click on the tape (%g)", sharpest (s.outL, e, s.now()));

    // Overdubbing backwards and at other speeds puts the sound where the head is: heard again right side round
    for (float knob : { -0.5f, 0.25f, 0.75f, -0.25f })
    {
        Rig v;
        v.record (0, 48000, {}, {}, false);
        v.p.deck[0].speed = knob;
        v.p.deck[0].dub = 1.0f;
        v.run (9600);
        const double sp = std::fabs (speedFromKnob (knob, 0));
        const long round = (long) std::llround (48000.0 / sp);
        v.p.deck[0].rec = true;
        const long g = v.now();
        v.run (round / 2, sine (600.0, 48000.0));
        v.p.deck[0].rec = false;
        v.run (round - round / 2);
        v.run (round / 2);
        const double tone600 = level (v.outL, g + round + 2000, g + round + round / 2 - 2000, 600.0, 48000.0);
        CHECK (std::fabs (tone600 - 0.5) < 0.02, "overdub at speed %g comes back at pitch (%g)", knob, tone600);
        const double late = lateBy (v, g, g + round, 4000, round / 2 - 8000, 600.0, 48000.0);
        CHECK (std::fabs (late) < (sp < 1.0 ? 2.5 : 0.05), "overdub at speed %g comes back in time (%g samples late)", knob, late);
    }
    // Recording at half speed: what would fold back (above a quarter of the sample rate) is taken out first
    Rig h;
    h.p.deck[0].speed = 0.25f;
    h.run (4800);
    h.record (0, 48000, sine (17000.0, 48000.0));
    const long k = h.now();
    h.run (30000);
    const double fold = 20.0 * std::log10 (rms (h.outL, k + 2000, k + 20000) / 0.3536 + 1e-9);
    CHECK (fold < -20.0, "17 kHz recorded at half speed folds back at %.1f dB", fold);
}

static void testPileUp()
{
    // Dub at 100% loses nothing on rounds where nothing is played; loud layers for minutes stay below full scale; both
    // decks feeding each other at full while both record never run away.
    Rig r;
    r.record (0, 12000, noise (11, 0.85f), {}, false);
    r.run (12000);
    r.p.deck[0].dub = 1.0f;
    r.p.deck[0].rec = true;
    r.run (12000 * 6);
    r.p.deck[0].rec = false;
    r.run (12000);
    const long a = r.now();
    r.run (12000);
    double err = 0;
    for (long i = 600; i < 11400; ++i) err = std::max (err, (double) std::fabs (r.at (a + i) - r.inL[(size_t) i]));
    CHECK (err < 1e-6, "six silent rounds at Dub 100%% change nothing (%g)", err);

    Rig q (48000.0, 256);
    q.record (0, 9000, noise (12, 0.9f), {}, false);
    q.p.deck[0].dub = 1.0f;
    q.p.deck[0].rec = true;
    q.p.deck[0].inLevel = 1.0f;
    q.run (48000 * 60, noise (13, 1.0f));
    q.p.deck[0].rec = false;
    q.run (9000);
    const long b = q.now();
    q.run (9000);
    CHECK (peak (q.outL, b, q.now()) <= 1.0f, "a minute of loud layers: peak %g", peak (q.outL, b, q.now()));

    Rig f (48000.0, 256);
    f.record (0, 24000, noise (14, 0.5f), {}, false);
    f.record (1, 17000, noise (15, 0.5f), {}, false);
    f.p.feedAB = f.p.feedBA = 1.0f;
    for (auto& d : f.p.deck) { d.dub = 1.0f; d.rec = true; }
    f.run (48000 * 120, noise (16, 0.5f));
    const long c = f.now() - 48000;
    CHECK (peak (f.outL, c, f.now()) < 2.6f, "decks feeding each other for two minutes: peak %g", peak (f.outL, c, f.now()));
    double mean = 0; for (long i = c; i < f.now(); ++i) mean += f.at (i);
    CHECK (std::fabs (mean / 48000.0) < 0.2, "and no steady offset builds up (%g)", mean / 48000.0);
    std::printf ("pile-up: two decks feeding each other at 100%% for two minutes stay at %.2f\n", peak (f.outL, c, f.now()));
}

static void testFeed()
{
    // Bouncing deck A's loop to deck B: B then holds A's loop at Feed's level; the live track is not doubled
    Rig r;
    r.record (0, 24000, sine (400.0, 48000.0, 0.4f), {}, false);
    r.run (24000);
    r.p.feedAB = 0.5f;
    r.p.deck[1].rec = true;
    const long a = r.now();
    r.run (48000);
    r.p.deck[1].rec = false;
    CHECK (std::fabs (rms (r.outL, a, a + 48000) - 0.2828) < 0.01, "during the bounce deck A is heard once (%g)", rms (r.outL, a, a + 48000));
    r.run (24000);
    r.p.auxOut = 1.0f;
    r.run (4800);
    const long b = r.now();
    r.run (40000);
    CHECK (std::fabs (level (r.outL, b, b + 40000, 400.0, 48000.0) - 0.2) < 0.01, "deck B holds deck A's loop at half level (%g)", level (r.outL, b, b + 40000, 400.0, 48000.0));
    // Input crossfader: fully to A, deck B records nothing
    Rig q;
    q.p.auxIn = -1.0f;
    q.p.deck[0].rec = q.p.deck[1].rec = true;
    q.run (20000, noise (17));
    q.p.deck[0].rec = q.p.deck[1].rec = false;
    q.run (20000);
    q.p.auxOut = 1.0f; q.run (4800);
    const long c = q.now(); q.run (20000);
    CHECK (rms (q.outL, c, q.now()) < 1e-6, "input all to A: deck B stays silent (%g)", rms (q.outL, c, q.now()));
}

static void testUndo()
{
    auto listen = [] (Rig& r, long n) { const long a = r.now(); r.run (n); return std::vector<float> (r.outL.begin() + a, r.outL.end()); };
    auto same = [] (const std::vector<float>& a, const std::vector<float>& b) { double e = 0; for (size_t i = 0; i < a.size(); ++i) e = std::max (e, (double) std::fabs (a[i] - b[i])); return e; };
    const long L = 24000;
    Rig r;
    r.record (0, L, noise (20, 0.3f), {}, false);
    r.run (2 * L);
    const auto original = listen (r, L);
    CHECK (r.e.view (0).undo == 1, "a recording can be undone");
    const auto stamp = r.e.view (0).stamp.load();
    r.p.deck[0].rec = true; r.run (L, noise (21, 0.3f)); r.p.deck[0].rec = false; r.run (L);
    const auto layered = listen (r, L);
    CHECK (same (original, layered) > 0.1 && r.e.view (0).stamp != stamp, "overdub changed the loop");
    r.press (0, BtnUndo); r.run (L);
    CHECK (same (original, listen (r, L)) == 0.0, "Undo brings the loop back exactly");
    CHECK (r.e.view (0).undo == 2 && r.e.view (0).stamp == stamp, "it is the same version as before; Undo is now Redo");
    r.press (0, BtnUndo); r.run (L);
    CHECK (same (layered, listen (r, L)) == 0.0, "Redo brings the layer back exactly");
    r.press (0, BtnErase); r.run (L);
    CHECK (r.e.view (0).state == DeckView::Empty && peak (listen (r, L), 0, L) == 0.0f, "Erase empties the deck");
    r.press (0, BtnUndo); r.run (L);
    CHECK (r.e.view (0).state == DeckView::Playing, "Undo brings an erased loop back");
    // Erase and Undo while recording: the recording is finished first, nothing is lost
    r.p.deck[0].rec = true; r.run (5000, noise (22)); r.press (0, BtnErase); r.run (5000, noise (22));
    CHECK (r.e.takeRecordStopped (0) && r.e.view (0).state == DeckView::Empty, "Erase while recording stops the recording and erases");
    r.p.deck[0].rec = false; r.run (100); r.press (0, BtnUndo); r.run (1000);
    CHECK (r.e.view (0).state == DeckView::Playing && std::llround (r.e.view (0).loopSeconds * 48000.0) == L, "and Undo brings it back");
    Rig q;
    q.p.deck[0].rec = true; q.run (9000, noise (23)); q.press (0, BtnUndo); q.run (1000);
    CHECK (q.e.view (0).state == DeckView::Empty, "Undo during a first recording takes it away");
    q.p.deck[0].rec = false; q.run (64); q.press (0, BtnUndo); q.run (1000);
    CHECK (q.e.view (0).state == DeckView::Playing && std::fabs (q.e.view (0).loopSeconds - 9000.0 / 48000.0) < 0.001, "Redo brings it back");
    // Deck B is not touched by deck A's Undo
    CHECK (r.e.view (1).undo == 0, "each deck has its own Undo");
}

static void testLink()
{
    // Linked, both decks start, stop and run in step to the sample, on deck A's controls
    Rig r;
    r.p.link = true;
    r.p.deck[1].speed = -0.3f; r.p.deck[1].start = 0.7f;      // deck B's own settings must not matter
    r.record (0, 30011, noise (24), {}, false);
    CHECK (r.e.view (0).loopSeconds == r.e.view (1).loopSeconds, "linked loops are equally long");
    r.p.deck[0].speed = 0.63f; r.p.deck[0].start = 0.2f; r.p.deck[0].length = 0.7f;
    bool together = true;
    for (int i = 0; i < 300; ++i) { if (i % 40 == 7) r.press (0, BtnRetrig); r.run (500); if (r.e.view (0).headSeconds != r.e.view (1).headSeconds) together = false; }
    CHECK (together, "linked decks stay in step to the sample");
    r.press (0, BtnErase); r.run (2000);
    CHECK (r.e.view (0).state == DeckView::Empty && r.e.view (1).state == DeckView::Empty, "Erase acts on both");
    r.press (0, BtnUndo); r.run (2000);
    CHECK (r.e.view (1).state == DeckView::Playing, "Undo acts on both");
    r.p.link = false; r.run (30000);
    CHECK (std::fabs (r.e.view (1).speed - speedFromKnob (-0.3f, 0)) < 1e-4, "unlinked, deck B is back on its own controls (%g)", r.e.view (1).speed.load());
    r.p.link = true; r.run (30000);
    CHECK (r.e.view (0).headSeconds == r.e.view (1).headSeconds, "linked again: in step again");
}

static void testTransport()
{
    Rig r;
    r.t.known = true; r.t.playing = true;
    r.record (0, 30000, noise (25), {}, false);
    r.run (12345);
    r.t.playing = false; r.run (2000);
    CHECK (r.e.view (0).state == DeckView::Paused, "Logic stopped: the loop stops");
    const long a = r.now(); r.run (4000);
    CHECK (peak (r.outL, a, r.now()) == 0.0f, "and is silent");
    r.t.playing = true;
    const long b = r.now(); r.run (30000);
    double err = 0; for (long i = 600; i < 29000; ++i) err = std::max (err, (double) std::fabs (r.at (b + i) - r.inL[(size_t) i]));
    CHECK (err < 1e-6, "Logic starts: the loop starts from Start (%g)", err);
    r.t.playing = false; r.run (2000); r.press (0, BtnRetrig); r.run (3000);
    CHECK (r.e.view (0).state == DeckView::Playing, "Retrig plays the loop while Logic is stopped");
    r.p.onPlay = KeepGoing;
    r.t.playing = true; r.run (500); r.t.playing = false; r.run (3000);
    CHECK (r.e.view (0).state == DeckView::Playing, "Keep going: Logic's Stop does nothing");
    // Logic leaves the plugin alone for a while (as when it is stopped), then says it is stopped, then plays
    {
        Rig g; g.t.known = g.t.playing = true; g.record (0, 30000, noise (25), {}, false); g.run (12345);
        std::this_thread::sleep_for (std::chrono::milliseconds (300)); g.t.playing = false; g.run (2000);
        CHECK (g.e.view (0).state == DeckView::Paused, "stopped after a gap: the loop stops");
        g.t.playing = true; g.run (64); g.run (9000);
        std::this_thread::sleep_for (std::chrono::milliseconds (300)); g.run (64);
        CHECK (g.e.view (0).headSeconds < 0.01, "playing after a gap: the loop starts from Start (%g)", g.e.view (0).headSeconds.load());
    }
    // The same with the song position known: a hiccup while playing changes nothing; stopped and started elsewhere is a new start
    {
        Rig g; g.t.known = g.t.playing = true; g.t.position = 0;
        auto go = [&g] (long n) { for (; n > 0; n -= 64) { g.run (64); g.t.position += 64; } };
        g.p.deck[0].rec = true; go (30016); g.p.deck[0].rec = false; go (12800);
        std::this_thread::sleep_for (std::chrono::milliseconds (300)); go (64);
        CHECK (std::fabs (g.e.view (0).headSeconds - 12864.0 / 48000.0) < 1e-6, "a hiccup: the loop carries on (%g)", g.e.view (0).headSeconds * 48000.0);
        g.p.deck[1].rec = true; go (20032);
        std::this_thread::sleep_for (std::chrono::milliseconds (300)); g.t.position = 480000; go (64);
        CHECK (g.e.view (0).headSeconds < 0.01, "started from another place in the song: from Start");
        CHECK (g.e.takeRecordStopped (1) && std::fabs (g.e.view (1).loopSeconds - 20032.0 / 48000.0) < 1e-3, "and a recording that was running when Logic stopped is a loop (%g s)", g.e.view (1).loopSeconds.load());
    }
    // Two bounces are identical, whatever was going on before
    auto bounce = [] (Rig& q) { q.e.prepare (48000.0); q.t.known = q.t.playing = true; const long c = q.now(); q.run (100000); return std::vector<float> (q.outL.begin() + c, q.outL.end()); };
    Rig q (48000.0, 512);
    q.t.known = true; q.t.playing = true;
    q.record (0, 33333, noise (26), {}, false); q.p.deck[0].speed = 0.41f; q.p.deck[0].start = 0.3f; q.run (5555);
    const auto one = bounce (q); q.run (7777); const auto two = bounce (q);
    // (the very first samples differ: the loop that was still sounding is faded out)
    double d = 0; for (size_t i = 1000; i < one.size(); ++i) d = std::max (d, (double) std::fabs (one[i] - two[i]));
    CHECK (d == 0.0, "two bounces are the same to the last bit (%g)", d);
    // A stop during the first recording closes the loop
    Rig s; s.t.known = s.t.playing = true; s.p.deck[0].rec = true; s.run (20000, noise (27)); s.t.playing = false; s.run (100);
    CHECK (s.e.takeRecordStopped (0) && std::fabs (s.e.view (0).loopSeconds - 20000.0 / 48000.0) < 0.001, "Logic stopped while recording: the loop is kept");
}

static void testMaxLength()
{
    // Recording stops by itself at the maximum; the selector waits until both decks are empty and never cuts a loop
    Rig r (8000.0, 512);
    r.p.maxMinutes = 3; r.run (512);
    r.p.deck[0].rec = true; r.run (8000 * 185, noise (28));
    CHECK (r.e.takeRecordStopped (0) && std::fabs (r.e.view (0).loopSeconds - 180.0) < 0.001, "3 minutes: stops at %g s", r.e.view (0).loopSeconds.load());
    r.p.deck[0].rec = false;
    r.p.maxMinutes = 5; r.run (512);
    CHECK (r.e.maxMinutes() == 3, "the selector waits while a deck holds a loop");
    r.press (0, BtnErase); r.run (1024);
    CHECK (r.e.maxMinutes() == 5, "and is taken up when both are empty");
    r.p.deck[0].rec = true; r.run (8000 * 305, noise (28)); r.p.deck[0].rec = false; r.run (512);
    CHECK (std::fabs (r.e.view (0).loopSeconds - 300.0) < 0.001, "5 minutes");
    r.p.maxMinutes = 3; r.run (8000);
    CHECK (std::fabs (r.e.view (0).loopSeconds - 300.0) < 0.001, "a recorded loop is never cut by the selector");
}

static void testOtherRate()
{
    // A loop from another sample rate: right pitch, right length, no clicks, and it can be overdubbed in time
    Rig r (44100.0);
    r.record (0, 44100, sine (441.0, 44100.0));
    r.sr = 96000.0; r.e.prepare (96000.0);
    r.run (4800);
    const long a = r.now(); r.run (96000);
    CHECK (std::fabs (level (r.outL, a, r.now(), 441.0, 96000.0) - 0.5) < 0.02, "44.1 kHz loop in a 96 kHz project keeps its pitch");
    CHECK (std::fabs (r.e.view (0).loopSeconds - 1.0) < 1e-9, "and its length");
    CHECK (sharpest (r.outL, a, r.now()) < 0.01, "no clicks (%g)", sharpest (r.outL, a, r.now()));
    r.p.deck[0].dub = 0.0f; r.p.deck[0].rec = true; const long b = r.now(); r.run (90000, sine (700.0, 96000.0, 0.4f)); r.p.deck[0].rec = false; r.run (6000);
    r.run (90000);
    const double late = lateBy (r, b, b + 96000, 3000, 80000, 700.0, 96000.0);
    CHECK (std::fabs (late) < 2.5, "an overdub comes back in time (%g samples late)", late);
}

static void testShots()
{
    // Saving while an overdub is running: the picture taken is of one instant, and recording goes on undisturbed
    Rig r;
    r.record (0, 60000, noise (30, 0.3f), {}, true);
    auto one = r.e.snapshot (0);
    CHECK (one != nullptr && one->length == 60000 && one->tail >= 12000, "snapshot: %lld + %d frames", one ? (long long) one->length : 0, one ? one->tail : 0);
    r.p.deck[0].rec = true; r.p.deck[0].dub = 0.0f; r.run (65000); r.p.deck[0].rec = false; r.run (2000);
    long wrong = 0; for (long i = 0; i < 60000; ++i) if (one->get (0, i) != r.inL[(size_t) i]) ++wrong;
    CHECK (wrong == 0, "the snapshot is not changed by recording that goes on (%ld)", wrong);
    // and loading it back is exact, and undoable
    one->stamp = r.e.newStamp();
    const auto stamp = one->stamp;
    r.e.load (0, one); r.run (2000); r.e.idle (r.p);
    CHECK (r.e.view (0).stamp == stamp && r.e.view (0).undo == 1, "loaded; the loop before can be brought back");
    auto two = r.e.snapshot (0);
    wrong = 0; for (long i = 0; i < 72000; ++i) if (one->get (0, i) != two->get (0, i)) ++wrong;
    CHECK (wrong == 0, "loaded exactly (%ld)", wrong);
    CHECK (r.e.snapshot (1) == nullptr, "an empty deck has no snapshot");
    // With no audio running at all: buttons and loads still work
    std::this_thread::sleep_for (std::chrono::milliseconds (300));
    r.press (0, BtnErase); r.e.idle (r.p);
    CHECK (r.e.view (0).state == DeckView::Empty, "Erase works while Logic is not running the plugin");
    r.press (0, BtnUndo); r.e.idle (r.p);
    CHECK (r.e.view (0).stamp == stamp, "so does Undo");
    two->stamp = r.e.newStamp(); r.e.load (1, two); r.e.idle (r.p);
    CHECK (r.e.view (1).stamp == two->stamp, "and Load");
}

static void testBadInput()
{
    Rig r;
    r.p.deck[0].rec = true;
    r.run (20000, [] (long i) { return i % 97 == 0 ? NAN : i % 89 == 0 ? INFINITY : i % 1000 == 0 ? 1.0e30f : 0.2f; });
    r.p.deck[0].rec = false;
    r.run (60000);
    bool ok = true; for (long i = 20000; i < r.now(); ++i) if (! std::isfinite (r.at (i))) ok = false;
    CHECK (ok && peak (r.outL, 21000, r.now()) <= 1.001f, "broken input never gets onto the tape (%g)", peak (r.outL, 21000, r.now()));
}

static void testMayhem (int seconds)
{
    // Every control at random, all the time, at three sample rates and odd block sizes
    std::mt19937 g (7u);
    auto u = [&g] { return std::uniform_real_distribution<float> (0.0f, 1.0f) (g); };
    float top = 0.0f;
    long samples = 0;
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        Engine e; e.prepare (sr);
        Params p; Transport t; t.known = t.playing = t.musical = true; t.perMinute = 133.0;
        std::vector<float> a (4096), b (4096), c (4096), d (4096);
        std::shared_ptr<Shot> kept;
        const long total = (long) (sr * seconds);
        for (long done = 0; done < total;)
        {
            const int n = 1 + (int) (u() * u() * 1500.0f);
            for (int i = 0; i < n; ++i) { a[(size_t) i] = 1.5f * (u() - 0.5f); b[(size_t) i] = 1.5f * (u() - 0.5f); }
            for (auto& k : p.deck)
            {
                if (u() < 0.03f) k.rec = ! k.rec;
                if (u() < 0.02f) k.recStyle = (int) (u() * 1.99f);
                if (u() < 0.10f) k.speed = 2.0f * u() - 1.0f;
                if (u() < 0.02f) k.snap = (int) (u() * 3.99f);
                if (u() < 0.10f) k.start = u();
                if (u() < 0.10f) k.length = u();
                if (u() < 0.05f) k.fadeMs = 1.0f + 249.0f * u();
                if (u() < 0.05f) k.inLevel = u();
                if (u() < 0.05f) k.dub = u();
                if (u() < 0.05f) k.outLevel = u();
                if (u() < 0.02f) k.slew = u() < 0.5f ? 0.0f : u();
                if (u() < 0.01f) k.monitor = (int) (u() * 2.99f);
                if (u() < 0.01f) k.recMode = (int) (u() * 1.99f);
                if (u() < 0.01f) k.playMode = (int) (u() * 1.99f);
                if (u() < 0.02f) k.heads = (int) (u() * 2.99f);
                if (u() < 0.02f) k.quant = (int) (u() * 10.99f);
                if (u() < 0.02f) k.recSync = (int) (u() * 8.99f);
                if (u() < 0.02f) k.retrigEvery = (int) (u() * 8.99f);
                if (u() < 0.02f) k.clocks = 1 + (int) (u() * 63.0f);
                if (u() < 0.02f) k.clockTo = (int) (u() * 2.99f);
                if (u() < 0.02f) k.tape = u() < 0.4f ? 0.0f : u();
                if (u() < 0.01f) k.notes = (int) (u() * 3.99f);
            }
            if (u() < 0.02f) p.tapeType = (int) (u() * 3.99f);
            if (u() < 0.01f) p.rootNote = 24 + (int) (u() * 72.99f);
            std::vector<NoteEvent> notes;
            for (int at = 0; at < n; at += 1 + (int) (u() * 900.0f)) if (u() < 0.4f) notes.push_back ({ at, u() < 0.02f ? -1 : (int) (u() * 127.99f), u() < 0.6f });
            if (u() < 0.05f) p.auxIn = 2.0f * u() - 1.0f;
            if (u() < 0.05f) p.auxOut = 2.0f * u() - 1.0f;
            if (u() < 0.05f) p.feedAB = u();
            if (u() < 0.05f) p.feedBA = u();
            if (u() < 0.01f) p.link = ! p.link;
            if (u() < 0.01f) p.maxMinutes = u() < 0.5f ? 3 : 5;
            if (u() < 0.01f) p.onPlay = u() < 0.5f ? 0 : 1;
            if (u() < 0.02f) t.playing = ! t.playing;
            for (int k = 0; k < 2; ++k)
            {
                if (u() < 0.05f) e.press (k, BtnRetrig);
                if (u() < 0.02f) e.press (k, BtnHeadOff);
                if (u() < 0.008f) e.press (k, BtnErase);
                if (u() < 0.02f) e.press (k, BtnUndo);
                if (u() < 0.03f) e.drag (k, u() < 0.5f, 8.0f * (u() - 0.5f));
                if (u() < 0.004f) if (auto s = e.snapshot (k)) kept = s;
                if (u() < 0.004f && kept != nullptr) { kept->stamp = e.newStamp(); e.load (k, kept); }
            }
            if (u() < 0.01f) e.prepare (u() < 0.5f ? sr : 48000.0);
            if (u() < 0.1f) e.idle (p);
            e.setParams (p);
            e.process (a.data(), b.data(), c.data(), d.data(), n, t, notes.data(), (int) notes.size());
            for (int i = 0; i < n; ++i)
            {
                if (! std::isfinite (c[(size_t) i]) || ! std::isfinite (d[(size_t) i])) { CHECK (false, "not a number after %ld samples", done + i); return; }
                top = std::max (top, std::max (std::fabs (c[(size_t) i]), std::fabs (d[(size_t) i])));
            }
            done += n; samples += n;
            if (t.playing) t.quarters += n * t.perMinute / 60.0 / sr;
            t.barStart = std::floor (t.quarters / t.barLength) * t.barLength;
            if (u() < 0.01f) t.quarters = 40.0 * u();
            if (u() < 0.005f) t.perMinute = 40.0 + 200.0 * u();
        }
    }
    CHECK (top < 8.0f, "random everything: peak %g", top);
    std::printf ("random everything: %ld million samples, peak %.2f, all finite\n", samples / 1000000, top);
}

// ------------------------------------------------------------------------------------------------ milestone 2

static double difference (const std::vector<float>& a, long from, const std::vector<float>& b, long at, long n)
{
    double e = 0;
    for (long i = 0; i < n; ++i) e = std::max (e, (double) std::fabs (a[(size_t) (from + i)] - b[(size_t) (at + i)]));
    return e;
}

static void testMonitor()
{
    // Off closes the track's way through that deck; what is recorded is not touched by it
    auto level_ = [] (int a, int b, float auxIn) { Rig r; r.p.deck[0].monitor = a; r.p.deck[1].monitor = b; r.p.auxIn = auxIn; r.run (4800, noise (40)); const long f = r.now(); r.run (9600, noise (40)); return rms (r.outL, f, r.now()) / rms (r.inL, f, r.now()); };
    CHECK (std::fabs (level_ (MonitorOff, MonitorOn, 0.0f) - 1.0) < 1e-6, "one deck's Monitor off: the track is still heard, at its own level, through the other");
    CHECK (level_ (MonitorOff, MonitorOff, 0.0f) == 0.0 && level_ (MonitorOff, MonitorOn, -1.0f) == 0.0, "both off, or the Input fader all the way to the closed deck: silent");
    CHECK (level_ (MonitorArmed, MonitorArmed, 0.0f) == 0.0, "When armed, not armed: silent");
    {
        Rig r; r.p.deck[0].monitor = r.p.deck[1].monitor = MonitorOff;
        r.record (0, 24000, noise (41), {}, false); r.run (24000); const long a = r.now(); r.run (24000);
        CHECK (difference (r.outL, a + 600, r.inL, 600, 23000) == 0.0, "recording works with Monitor off");
    }
    // When armed: first press arms, second records, third stops and plays. Every change of the switch is a press.
    Rig r;
    r.p.link = true;                                          // (so that nothing comes through deck B)
    r.p.auxOut = -1.0f;
    auto& rec = r.p.deck[0].rec;
    r.p.deck[0].monitor = MonitorArmed;
    r.run (4800, noise (42));
    auto heard = [&r] { const long a = r.now(); r.run (4800, noise (42)); return rms (r.outL, a + 2400, r.now()); };
    rec = true; r.run (4800, noise (42));
    CHECK (r.e.view (0).waiting == DeckView::Armed && r.e.view (0).state == DeckView::Empty && heard() > 0.2, "first press: armed, the input is let through, nothing is recorded");
    r.press (0, BtnErase); r.run (4800, noise (42));
    CHECK (r.e.view (0).waiting == DeckView::Nothing && heard() < 1e-6 && r.e.takeRecordStopped (0), "Erase disarms and asks for the switch to go off");
    rec = false; r.run (4800, noise (42));
    CHECK (r.e.view (0).waiting == DeckView::Nothing, "the switch going off by itself is not a press");
    rec = true; r.run (4800, noise (42)); rec = false; const long from = r.now(); r.run (24000, noise (42));
    CHECK (r.e.view (0).state == DeckView::RecordingFirst && heard() > 0.2, "second press: recording, the input still through");
    r.run (19200, noise (42)); rec = true; const long to = r.now(); r.run (64, noise (42));
    CHECK (r.e.view (0).state == DeckView::Playing && std::llround (r.e.view (0).loopSeconds * 48000.0) == to - from, "third press: the loop is as long as the recording");
    CHECK (r.e.takeRecordStopped (0), "and the switch is asked to go off"); rec = false;
    r.run (3 * (to - from) - 64, noise (43));
    CHECK (difference (r.outL, to + (to - from) + 600, r.inL, from + 600, to - from - 600) < 1e-6 && r.e.view (0).waiting == DeckView::Nothing, "the input is closed again: only the loop is heard");
    const auto stamp = r.e.view (0).stamp.load();
    rec = true; r.run (4800); r.press (0, BtnErase); r.run (4800);
    CHECK (r.e.view (0).state == DeckView::Playing && r.e.view (0).stamp == stamp && r.e.view (0).waiting == DeckView::Nothing, "armed over a loop: Erase disarms and the loop stays");
    r.e.takeRecordStopped (0); rec = false; r.run (640);
    r.press (0, BtnErase); r.run (4800);
    CHECK (r.e.view (0).state == DeckView::Empty, "not armed: Erase erases");
    // A project opened while a deck is armed does not start a recording
    rec = true; r.run (640); r.e.settleSwitches(); rec = false; r.run (4800, noise (42));
    CHECK (r.e.view (0).state == DeckView::Empty && r.e.view (0).waiting == DeckView::Nothing, "a switch set by a project is not a press");
    // Leaving the mode while armed disarms
    rec = true; r.run (640); r.p.deck[0].monitor = MonitorOn; r.run (640);
    CHECK (r.e.view (0).waiting == DeckView::Nothing && r.e.view (0).state == DeckView::Empty && r.e.takeRecordStopped (0), "Monitor turned to On while armed: disarmed");
}

static void testOneShotRecord()
{
    // The first loop as always; after that a recording starts where the head is and stops by itself after one pass
    const long L = 48000;
    for (float length : { 1.0f, 0.7f })
        for (float speed : { 0.5f, -0.5f, 0.75f })
        {
            Rig r;
            r.record (0, L, {}, {}, true);
            auto& d = r.p.deck[0];
            d.recMode = OneShot; d.dub = 1.0f; d.speed = speed; d.length = length; d.start = length < 1.0f ? 0.2f : 0.0f;
            r.run (7777);
            const double part = r.e.view (0).lengthSeconds * 48000.0, x = std::fabs (speedFromKnob (speed, 0));
            const auto place = r.e.view (0).headSeconds.load();
            d.rec = true;
            long took = 0;
            const float dc = 0.25f;
            while (! r.e.takeRecordStopped (0) && took < 200000) { r.run (64, [=] (long) { return dc; }); took += 64; }
            d.rec = false;
            r.run (4800, [=] (long) { return dc; });
            CHECK (std::fabs ((double) took - part / x) < 70.0, "one pass of %g frames at %gx takes %ld samples", part, x, took);
            CHECK (r.e.view (0).state == DeckView::Playing, "and then it plays");
            // Every place of the playing part was recorded once: not twice, not left out (its own fades overlap to exactly one)
            auto s = r.e.snapshot (0);
            const long a = std::lround (r.e.view (0).startSeconds * 48000.0);
            double lo = 9, hi = -9;
            for (long i = 40; i < (long) part - 40; ++i) { const double v = s->get (0, (a + i) % L); lo = std::min (lo, v); hi = std::max (hi, v); }
            CHECK (lo > 0.235 && hi < 0.265, "speed %g length %g from %.3f s: recorded once everywhere (%.3f to %.3f)", speed, length, place, lo, hi);
        }
    Rig r;
    r.record (0, L, {}, {}, true); r.p.deck[0].recMode = OneShot;
    r.p.deck[0].rec = true; r.run (9600, noise (44)); r.p.deck[0].rec = false; r.run (640);
    CHECK (r.e.view (0).state == DeckView::Playing && ! r.e.takeRecordStopped (0), "switched off before the end: it stops at once");
    // With "When armed" the way in closes when the pass is over
    Rig q; q.p.link = true; auto& k = q.p.deck[0];
    q.record (0, L, {}, {}, true); k.recMode = OneShot; k.monitor = MonitorArmed;
    q.run (640); k.rec = true; q.run (640); k.rec = false; q.run (L + 2000, noise (45));
    CHECK (q.e.view (0).state == DeckView::Playing && q.e.view (0).waiting == DeckView::Nothing, "armed, recorded once round, stopped by itself");
    k.rec = true; q.run (640);
    CHECK (q.e.view (0).waiting == DeckView::Armed, "the next press arms again");
}

static void testOneShotPlay()
{
    const long L = 30000;
    Rig r;
    r.p.deck[0].playMode = OneShot;
    r.record (0, L, sine (300.0, 48000.0), {}, false);
    const long a = r.now(); r.run (4 * L);
    CHECK (rms (r.outL, a + 600, a + L - 600) > 0.3 && rms (r.outL, a + L + 600, r.now()) == 0.0, "a new recording plays once, then it is silent");
    CHECK (r.e.view (0).state == DeckView::Resting, "waiting for Retrigger");
    float worst = 0.0f;
    for (float speed : { 0.5f, -0.5f, 0.75f, -0.3f, 1.0f })
        for (float length : { 1.0f, 0.75f })
            for (float fade : { 10.0f, 120.0f })
            {
                auto& d = r.p.deck[0]; d.speed = speed; d.length = length; d.start = length < 1.0f ? 0.4f : 0.0f; d.fadeMs = fade;
                r.run (4800); r.press (0, BtnRetrig);
                const long b = r.now(); r.run (200000);
                const double x = std::fabs (speedFromKnob (speed, 0)), part = r.e.view (0).lengthSeconds * 48000.0 / x;
                long last = b; for (long i = b; i < r.now(); ++i) if (std::fabs (r.at (i)) > 1e-4f) last = i;
                CHECK (std::fabs ((double) (last - b) - part) < fade * 48.0 + 200.0 && rms (r.outL, b, b + (long) part) > 0.25, "speed %g length %g fade %g: sounds for %ld samples, the part is %.0f", speed, length, fade, last - b, part);
                const double w = kTau * 300.0 * std::max (1.0, x) / 48000.0;
                const float ratio = sharpest (r.outL, b, r.now()) / (float) (0.5 * w * w + 0.0005);
                worst = std::max (worst, ratio);
                CHECK (ratio < 20.0f, "speed %g length %g fade %g: no click at either end (%g)", speed, length, fade, ratio);
            }
    std::printf ("one-shot: 20 settings, sharpest point %.1f times the tone's own\n", worst);
    // Logic's Play alone starts nothing; Looping turned on again does
    Rig q; q.t.known = q.t.playing = true; q.record (0, L, sine (300.0, 48000.0), {}, false); q.p.deck[0].playMode = OneShot; q.run (3 * L);
    q.t.playing = false; q.run (4800); q.t.playing = true; const long c = q.now(); q.run (2 * L);
    CHECK (peak (q.outL, c, q.now()) == 0.0f, "Logic's Play leaves a one-shot loop waiting");
    q.press (0, BtnRetrig); q.run (4800); q.t.playing = false; q.run (4800); q.t.playing = true; const long c2 = q.now(); q.run (L);
    CHECK (peak (q.outL, c2, q.now()) == 0.0f, "also when it was stopped half way");
    q.p.deck[0].playMode = Looping; q.run (4800);
    CHECK (q.e.view (0).state == DeckView::Playing, "Looping: it plays again");
    // Recording over a waiting loop starts it from Start, and afterwards it stops at the end again
    q.p.deck[0].playMode = OneShot; q.run (3 * L); q.p.deck[0].rec = true; const long e = q.now(); q.run (12000, noise (46, 0.2f)); q.p.deck[0].rec = false; q.run (L);
    CHECK (rms (q.outL, e + 600, e + 12000) > 0.3 && q.e.view (0).state == DeckView::Playing == false, "recording wakes it (%g), and it rests at the end", rms (q.outL, e + 600, e + 12000));
    // Loaded: waits
    auto shot = q.e.snapshot (0); shot->stamp = q.e.newStamp(); q.e.load (0, shot); const long f = q.now(); q.run (L); q.e.idle (q.p);
    CHECK (peak (q.outL, f + 1000, q.now()) == 0.0f && q.e.view (0).state == DeckView::Resting, "a loaded one-shot loop waits");
}

static void testHeads()
{
    // Four playheads: each Retrigger adds one, the others go on exactly as they were; the sum is exact
    const long L = 48000;
    Rig r;
    r.record (0, L, noise (50, 0.12f), {}, false);
    r.p.deck[0].heads = FourHeads; r.p.deck[0].fadeMs = 1.0f;
    r.run (L);                                                // place 0
    std::vector<long> begun { r.now() };
    for (int k = 0; k < 3; ++k) { r.run (6400 + 640 * k); r.press (0, BtnRetrig); begun.push_back (r.now()); }
    r.run (6400);
    CHECK (r.e.view (0).heads == 4, "three Retriggers: four playheads (%d)", r.e.view (0).heads.load());
    auto expected = [&] (long i) { double v = 0; for (long b : begun) v += r.inL[(size_t) ((i - b) % L)]; return v; };
    auto off = [&] (long a, long n) { double e = 0; for (long i = a; i < a + n; ++i) { bool join = false; for (long b : begun) if ((i - b) % L < 200) join = true; if (! join) e = std::max (e, std::fabs (r.at (i) - expected (i))); } return e; };
    long a = r.now(); r.run (2 * L);
    CHECK (off (a, 2 * L) < 1e-6, "they sound exactly as four copies would (off by %g)", off (a, 2 * L));
    r.press (0, BtnRetrig); begun.push_back (r.now()); begun.erase (begun.begin()); r.run (640);
    a = r.now(); r.run (L);
    CHECK (r.e.view (0).heads == 4 && off (a, L) < 1e-6, "a fifth: the oldest gives way (%g)", off (a, L));
    r.press (0, BtnHeadOff); begun.erase (begun.begin()); r.run (640); a = r.now(); r.run (L);
    CHECK (r.e.view (0).heads == 3 && off (a, L) < 1e-6, "the minus button takes the oldest (%g)", off (a, L));
    for (int k = 0; k < 6; ++k) { r.press (0, BtnHeadOff); r.run (640); }
    CHECK (r.e.view (0).heads == 1, "but never the last one");
    for (int k = 0; k < 3; ++k) { r.press (0, BtnRetrig); r.run (3000); }
    r.p.deck[0].heads = OneHead; r.run (640);
    CHECK (r.e.view (0).heads == 1, "One: one is left");
    // All of them follow Speed, Start and Length
    r.p.deck[0].heads = FourHeads; for (int k = 0; k < 3; ++k) { r.press (0, BtnRetrig); r.run (3000); }
    r.p.deck[0].start = 0.5f; r.p.deck[0].length = 0.6f; r.run (4800);
    bool inside = true;
    for (int k = 0; k < 4; ++k) { const double at = r.e.view (0).headAt[k], s0 = r.e.view (0).startSeconds, e0 = s0 + r.e.view (0).lengthSeconds; if (at < s0 - 1e-9 || at > e0 + 0.011) inside = false; }
    CHECK (inside, "all playheads keep within Start and Length");

    // Overdubbing: only the newest records, the others play
    Rig q;
    q.record (0, L, {}, {}, true); q.p.deck[0].heads = FourHeads; q.p.deck[0].dub = 1.0f;
    q.run (640); q.press (0, BtnRetrig); q.run (12000); q.press (0, BtnRetrig); q.run (640);
    q.p.deck[0].rec = true; q.run (4800, sine (500.0, 48000.0, 0.3f)); q.p.deck[0].rec = false; q.run (640);
    auto s = q.e.snapshot (0);
    double sum = 0; long places = 0; for (long i = 0; i < L; ++i) { const double v = std::fabs (s->get (0, i)); sum += v * v; if (v > 1e-4) ++places; }
    CHECK (places > 4600 && places < 5300 && std::fabs (std::sqrt (sum / 4800.0) - 0.212) < 0.01, "a sound recorded with several playheads is on the tape once (%ld places)", places);
    // and the older one then plays it as an echo
    const long c = q.now(); q.run (L);
    CHECK (rms (q.outL, c, q.now()) > 0.09, "and every playhead plays it in turn (%g)", rms (q.outL, c, q.now()));

    // Four, own speeds: each keeps the speed it was started with
    Rig f;
    f.record (0, L, sine (400.0, 48000.0, 0.2f)); f.p.deck[0].heads = FourFree; f.run (640);
    f.p.deck[0].speed = 0.25f; f.run (640); f.press (0, BtnRetrig); f.run (640);
    f.p.deck[0].speed = 0.75f; f.run (640); f.press (0, BtnRetrig); f.run (640);
    f.p.deck[0].speed = 1.0f; f.run (4800);                   // (turned, but nothing started with it)
    const long d = f.now(); f.run (24000);
    CHECK (std::fabs (level (f.outL, d, f.now(), 400.0, 48000.0) - 0.2) < 0.02 && std::fabs (level (f.outL, d, f.now(), 200.0, 48000.0) - 0.2) < 0.02 && std::fabs (level (f.outL, d, f.now(), 800.0, 48000.0) - 0.2) < 0.02
           && level (f.outL, d, f.now(), 1600.0, 48000.0) < 0.01, "three playheads at 1x, 0.5x and 2x (%g %g %g)", level (f.outL, d, f.now(), 400.0, 48000.0), level (f.outL, d, f.now(), 200.0, 48000.0), level (f.outL, d, f.now(), 800.0, 48000.0));

    // Loud loops: held below full scale together
    Rig h; h.record (0, L, noise (51, 0.95f)); h.p.deck[0].heads = FourHeads; for (int k = 0; k < 5; ++k) { h.press (0, BtnRetrig); h.run (500); }
    const long g = h.now(); h.run (L);
    CHECK (peak (h.outL, g, h.now()) <= 1.0f, "four loud playheads stay below full scale (%g)", peak (h.outL, g, h.now()));

    // One-shot with four: each plays once
    Rig o; o.p.deck[0].playMode = OneShot; o.p.deck[0].heads = FourHeads; o.record (0, L, noise (52, 0.2f)); o.run (2 * L);
    for (int k = 0; k < 3; ++k) { o.press (0, BtnRetrig); o.run (9600); }
    CHECK (o.e.view (0).heads == 3, "one-shot: three playheads on their way (%d)", o.e.view (0).heads.load());
    o.run (L); CHECK (o.e.view (0).state == DeckView::Resting, "and all of them end"); 
    // Undo keeps them; Erase and Logic's Play leave one
    r.press (0, BtnUndo); r.run (4800); r.press (0, BtnUndo); r.run (4800);
    r.press (0, BtnErase); r.run (4800); r.press (0, BtnUndo); r.run (4800);
    CHECK (r.e.view (0).heads == 1 && r.e.view (0).state == DeckView::Playing, "after Erase: one playhead");
}

static void testQuantise()
{
    for (int entry = 1; entry <= 10; ++entry)
    {
        const int n = quantiseParts (entry); const long L = 48011;
        Rig r; r.record (0, L, noise (53)); r.p.deck[0].quant = entry;
        double worst = 0; bool parts = true;
        for (float start : { 0.0f, 0.13f, 0.5f, 0.77f, 1.0f })
            for (float len : { 0.0f, 0.4f, 0.7f, 0.9f, 1.0f })
            {
                r.p.deck[0].start = start; r.p.deck[0].length = len; r.run (640);
                const double s = r.e.view (0).startSeconds * 48000.0 / L * n, l = r.e.view (0).lengthSeconds * 48000.0 / L * n;
                worst = std::max (worst, std::max (std::fabs (s - std::round (s)), std::fabs (l - std::round (l))) * L / n);
                if (std::round (l) < 1.0 || std::round (l) > n || std::round (s) > n - 1) parts = false;
                if (std::fabs (s - std::min<double> (n - 1, start * n)) > 0.51) parts = false;
            }
        CHECK (worst < 1.01 && parts, "1/%d: Start and Length sit on whole slices (within %g samples)", n, worst);
    }
    Rig r; r.record (0, 48000, noise (53)); r.p.deck[0].start = 0.13f; r.run (640); const double was = r.e.view (0).startSeconds;
    r.p.deck[0].quant = 3; r.run (640); r.p.deck[0].quant = 0; r.run (640);
    CHECK (r.e.view (0).startSeconds == was, "Off: exactly the knob again");
}

static void testGrid()
{
    // The lines themselves
    CHECK (nextLine (1, 0.0, 0.0, 4.0) == 0.25 && nextLine (3, 0.99, 0.0, 4.0) == 1.0 && nextLine (4, 3.0, 0.0, 3.5) == 3.5 && nextLine (5, 3.9, 0.0, 4.0) == 4.0 && nextLine (5, 4.0, 4.0, 4.0) == 8.0
           && nextLine (6, 4.0, 4.0, 4.0) == 8.0 && nextLine (7, 1.0, 0.0, 4.0) == 16.0 && nextLine (8, 33.0, 32.0, 4.0) == 64.0 && nextLine (5, -1.0, -4.0, 4.0) == 0.0 && nextLine (2, 2.9, 0.0, 3.0) == 3.0, "grid lines");
    // Rec sync: the loop starts and stops on the lines, to the sample, at any block size and tempo
    for (int block : { 1, 64, 333, 2048 })
        for (double tempo : { 120.0, 97.3, 174.0 })
            for (int entry : { 3, 5, 6 })
            {
                Rig r (48000.0, block); r.tempo = tempo; r.t.playing = true; r.p.deck[0].recSync = entry;
                const double spq = 48000.0 * 60.0 / tempo, step = gridBars (entry) > 0 ? 4.0 * gridBars (entry) : gridStep (entry);
                r.run (5000, noise (54)); r.p.deck[0].rec = true; const long pressed = r.now(); r.run (64, noise (54));
                CHECK (r.e.view (0).waiting == DeckView::ForLine || step * spq < 5200, "waits for the line");
                r.run ((long) (step * spq), noise (54));
                CHECK (r.e.view (0).state == DeckView::RecordingFirst, "recording");
                r.p.deck[0].rec = false; r.run ((long) (2.2 * step * spq), noise (54));
                const long begun = std::lround (std::ceil ((double) pressed / (step * spq)) * step * spq), L = std::lround (r.e.view (0).loopSeconds * 48000.0);
                CHECK (std::fabs ((double) L - step * spq) <= 1.0, "block %d, %g bpm, entry %d: the loop is %ld samples (a grid step is %.1f)", block, tempo, entry, L, step * spq);
                auto s = r.e.snapshot (0); long wrong = 0; for (long i = 0; i < L; ++i) if (s->get (0, i) != r.inL[(size_t) (begun + i)]) ++wrong;
                CHECK (wrong == 0, "block %d, %g bpm, entry %d: it is what was played from the line on (%ld wrong)", block, tempo, entry, wrong);
            }
    // Pressed again before the line: nothing happens. Logic stopped: it waits for Play and starts with it.
    {
        Rig r; r.tempo = 120.0; r.t.playing = true; r.p.deck[0].recSync = 5; r.run (1000);
        r.p.deck[0].rec = true; r.run (1000); r.p.deck[0].rec = false; r.run (200000);
        CHECK (r.e.view (0).state == DeckView::Empty, "a second press before the line calls it off");
        r.t.playing = false; r.run (4800); r.p.deck[0].rec = true; r.run (48000);
        CHECK (r.e.view (0).state == DeckView::Empty && r.e.view (0).waiting == DeckView::ForPlay, "Logic stopped: waits for Play");
        r.quarters = 16.0; r.t.playing = true; const long a = r.now(); r.run (90000, noise (55)); r.p.deck[0].rec = false; r.run (20000, noise (55));
        auto s = r.e.snapshot (0);
        CHECK (s != nullptr && s->length == 96000 && s->get (0, 5000) == r.inL[(size_t) (a + 5000)], "it starts with Play, on the bar, and stops a bar later (%lld)", s ? (long long) s->length : 0);
        // over the loop: starts and stops on lines; a stop called off goes on
        r.run (1000); r.p.deck[0].rec = true; r.run (96000, noise (55)); r.p.deck[0].rec = false; r.run (640); 
        CHECK (r.e.view (0).waiting == DeckView::ForLineToStop && r.e.view (0).state == DeckView::Overdubbing, "the stop waits too");
        r.p.deck[0].rec = true; r.run (120000); CHECK (r.e.view (0).state == DeckView::Overdubbing, "and can be called off");
        r.p.deck[0].rec = false; r.run (640); r.t.playing = false; r.run (4800); CHECK (r.e.view (0).state == DeckView::Paused && r.e.view (0).waiting == DeckView::Nothing, "Logic's Stop ends it at once");
        // armed + sync
        r.p.deck[0].monitor = MonitorArmed; r.t.playing = true; r.run (1000); r.p.deck[0].rec = true; r.run (640); const int one = r.e.view (0).waiting; r.p.deck[0].rec = false; r.run (640);
        CHECK (one == DeckView::Armed && r.e.view (0).waiting == DeckView::ForLine, "When armed: the first press arms, the second waits for the line");
        r.p.deck[0].rec = true; r.run (640); CHECK (r.e.view (0).waiting == DeckView::Armed, "pressed again while waiting: back to armed");
    }
    // No tempo known: at once
    { Rig r; r.p.deck[0].recSync = 5; r.p.deck[0].rec = true; r.run (640); CHECK (r.e.view (0).state == DeckView::RecordingFirst, "without a song position Rec sync does not wait for ever"); }

    // Retrig every: at each line the head is at Start, whatever the block size; the sound does not depend on the block size
    std::vector<float> first;
    for (int block : { 64, 1, 777 })
    {
        Rig r (48000.0, block); r.tempo = 125.0; r.t.playing = true;               // a quarter = 23040 samples
        r.record (0, 50000, noise (56), {}, false); r.p.deck[0].retrigEvery = 3; r.p.deck[0].start = 0.2f; r.p.deck[0].slew = 0.0f; r.run (3 * 23040 - 50000 + 40);
        const long a = r.now(); r.run (23040 * 4);
        CHECK (difference (r.outL, a + 200, r.outL, a + 23040 + 200, 23040 * 3 - 200) == 0.0, "block %d: every quarter sounds the same", block);
        CHECK (difference (r.outL, a + 200, r.inL, 10000 + 240, 22000) == 0.0, "block %d: and starts at Start", block);
        if (first.empty()) first.assign (r.outL.begin() + a, r.outL.begin() + a + 80000);
        else CHECK (difference (first, 0, r.outL, a, 80000) == 0.0, "block %d: the same as with 64", block);
    }
    // A loop exactly a bar long, retriggered every bar: nothing changes (its own join is used, not a jump)
    {
        auto play = [] (int every) { Rig r; r.tempo = 120.0; r.t.playing = true; r.p.deck[0].recSync = 5; r.p.deck[0].rec = true; r.run (50000, noise (57)); r.p.deck[0].rec = false; r.run (60000, noise (57)); r.p.deck[0].retrigEvery = every; const long a = r.now(); r.run (400000); return std::vector<float> (r.outL.begin() + a, r.outL.end()); };
        const auto x = play (0), y = play (5); CHECK (x == y, "a loop of a bar, retriggered every bar, sounds as without");
    }
    // Logic's cycle: the song jumps back in the middle of a block, or between blocks. One start at the cycle's first line each time.
    for (int cut : { 0, 20 })
    {
        Rig r; r.tempo = 120.0; r.t.playing = true; r.record (0, 60000, noise (58), {}, false);
        r.p.deck[0].retrigEvery = 5; int starts = 0; double was = 0;
        for (int k = 0; k < 6000; ++k)
        {
            if (r.quarters >= 4.0 - 1e-9 + cut * 120.0 / 60.0 / 48000.0) r.quarters -= 4.0;
            r.run (64); const double h = r.e.view (0).headSeconds; if (h < was - 1e-6 && h < 0.002) ++starts; was = h;
        }
        CHECK (starts >= 3 && starts <= 4 + 6, "a cycle of one bar (cut %d): %d starts", cut, starts);
    }
}

static void testClock()
{
    // Clocks to the other deck: that many in each pass of the playing part, evenly
    for (int n : { 1, 3, 4, 16 })
        for (float speed : { 0.5f, -0.5f, 0.75f })
        {
            Rig r (48000.0, 16);
            r.p.auxIn = -1.0f; r.record (0, 48000, noise (60), {}, false); r.p.auxIn = 1.0f; r.record (1, 96000, noise (61), {}, false);
            r.p.auxIn = 0; r.p.deck[0].speed = speed; r.p.deck[0].clocks = n; r.p.deck[0].clockTo = ClockOther; r.p.deck[1].playMode = Looping;
            r.run (9600);
            std::vector<long> at; double was = r.e.view (1).headSeconds;
            const double x = std::fabs (speedFromKnob (speed, 0)), step = 48000.0 / n / x;
            for (int k = 0; k < 9000; ++k) { r.run (16); const double h = r.e.view (1).headSeconds; if (h < was - 1e-6) at.push_back (r.now() - std::lround (h * 48000.0)); was = h; }
            double worst = 0; for (size_t i = 1; i < at.size(); ++i) worst = std::max (worst, std::fabs ((double) (at[i] - at[i - 1]) - step));
            CHECK (std::fabs ((double) at.size() - 144000.0 / step) <= 1.0 && worst <= 1.6, "%d clocks at %gx: %d in 3 s, uneven by %g samples", n, x, (int) at.size(), worst);
        }
    // To this deck: the first slice repeats, in time to the sample
    Rig r; r.record (0, 48000, noise (62), {}, false); r.p.deck[0].clocks = 4; r.p.deck[0].clockTo = ClockThis; r.run (48000 + 640);
    const long a = r.now(); r.run (48000);
    CHECK (difference (r.outL, a, r.outL, a + 12000, 36000) == 0.0 && difference (r.outL, a, r.inL, 640, 11000) == 0.0, "clocked by itself, four a loop: the first quarter over and over");
    r.p.deck[0].heads = FourHeads; r.run (48000 * 2);
    CHECK (r.e.view (0).heads == 4, "with four playheads: four echoes (%d)", r.e.view (0).heads.load());
    std::vector<double> where; for (int k = 0; k < 4; ++k) where.push_back (r.e.view (0).headAt[k]);
    std::sort (where.begin(), where.end());
    double gap = 0; for (size_t k = 1; k < 4; ++k) gap = std::max (gap, std::fabs (where[k] - where[k - 1] - 0.25));
    CHECK (gap < 1e-4, "a quarter of the loop apart (%g)", gap);
    // One a loop, one-shot: it keeps itself going
    Rig q; q.p.deck[0].playMode = OneShot; q.record (0, 24000, noise (63), {}, false); q.p.deck[0].clocks = 1; q.p.deck[0].clockTo = ClockThis; q.run (24000 * 10);
    CHECK (q.e.view (0).state == DeckView::Playing && std::fabs (q.e.view (0).headSeconds) < 0.0005, "one-shot with one clock a loop goes round in time (%g)", q.e.view (0).headSeconds.load());
    // Each clocking the other never locks up
    Rig w; w.record (0, 20000, noise (64), {}, false); w.record (1, 31000, noise (65), {}, false); for (auto& d : w.p.deck) { d.clocks = 64; d.clockTo = ClockOther; d.heads = FourHeads; }
    w.run (200000); CHECK (rms (w.outL, 100000, w.now()) > 0.02, "decks clocking each other keep sounding");
}

static void testSlew()
{
    for (float knob : { 0.3f, 0.6f, 1.0f })
    {
        Rig r; r.record (0, 48000, sine (300.0, 48000.0)); r.p.deck[0].slew = knob; r.run (640);
        r.p.deck[0].speed = -0.75f;                          // from 1x to -2x
        const double T = slewSeconds (knob); bool falling = true; double was = 1.0;
        r.run ((long) (0.5 * T * 48000.0)); const double half = r.e.view (0).speed;
        for (int i = 0; i < 20; ++i) { r.run ((long) (0.024 * T * 48000.0)); const double v = r.e.view (0).speed; if (v > was + 1e-6) falling = false; was = v; }
        r.run ((long) (0.03 * T * 48000.0) + 64);
        CHECK (std::fabs (half + 0.5) < 0.03 && falling && r.e.view (0).speed == -2.0f, "Slew %g s: half way after half the time (%g), there at the end (%g)", T, half, r.e.view (0).speed.load());
    }
    CHECK (slewSeconds (0.0f) == 0.0 && std::fabs (slewSeconds (1.0f) - 5.0) < 1e-9, "off to 5 s");
    Rig r; r.record (0, 48000, sine (300.0, 48000.0)); r.p.deck[0].slew = 0.8f; r.run (640); r.e.drag (0, true, 0.0f); r.run (9600); r.e.drag (0, false, 0.0f); r.run (4800);
    CHECK (r.e.view (0).speed > 0.02f && r.e.view (0).speed < 0.5f, "a reel let go comes back slowly (%g)", r.e.view (0).speed.load());
}

static void testNewSweeps()
{
    // The same click test as for 0.1.0, with everything new in use
    struct Case { const char* name; std::function<void (Rig&, long)> move; };
    auto four = [] (Rig& r, int mode) { r.p.deck[0].heads = r.p.deck[1].heads = mode; };
    const Case cases[] = {
        { "four playheads, Retrigger fast", [=] (Rig& r, long i) { four (r, FourHeads); if (i % 11 == 0) r.press (0, BtnRetrig); } },
        { "four playheads, Start and Length jumped", [=] (Rig& r, long i) { four (r, FourHeads); if (i % 50 == 0) r.press (0, BtnRetrig); r.p.deck[0].start = (i / 40) % 2 ? 0.1f : 0.7f; r.p.deck[0].length = (i / 70) % 2 ? 0.5f : 1.0f; } },
        { "four playheads, Speed swept through zero", [=] (Rig& r, long i) { four (r, FourHeads); if (i % 90 == 0) r.press (0, BtnRetrig); r.p.deck[0].speed = (float) std::sin (i * 0.002); } },
        { "four playheads coming and going", [=] (Rig& r, long i) { r.p.deck[0].heads = (int) (i / 60) % 3; if (i % 17 == 0) r.press (0, BtnRetrig); if (i % 29 == 0) r.press (0, BtnHeadOff); } },
        { "own speeds", [=] (Rig& r, long i) { four (r, FourFree); r.p.deck[0].speed = (float) std::sin (i * 0.01); if (i % 41 == 0) r.press (0, BtnRetrig); } },
        { "own speeds, reel dragged", [=] (Rig& r, long i) { four (r, FourFree); r.p.deck[0].speed = (float) std::sin (i * 0.01); if (i % 61 == 0) r.press (0, BtnRetrig); r.e.drag (0, (i / 40) % 3 == 1, 3.0f * (float) std::sin (i * 0.05)); } },
        { "one-shot, Retrigger at random", [] (Rig& r, long i) { r.p.deck[0].playMode = r.p.deck[1].playMode = OneShot; if ((i * 7919) % 131 == 0) r.press ((int) i % 2, BtnRetrig); r.p.deck[0].length = 0.6f; } },
        { "one-shot, backwards and turning round", [] (Rig& r, long i) { r.p.deck[0].playMode = OneShot; r.p.deck[0].length = 0.6f; r.p.deck[0].start = 0.3f; if (i % 170 == 0) r.press (0, BtnRetrig); r.p.deck[0].speed = (i / 45) % 2 ? 0.5f : -0.5f; } },
        { "Play mode switched", [] (Rig& r, long i) { r.p.deck[0].playMode = (int) (i / 37) % 2; r.p.deck[0].length = 0.5f; r.p.deck[0].speed = (i / 200) % 2 ? 0.5f : -0.6f; if (i % 60 == 0) r.press (0, BtnRetrig); } },
        { "Quantise switched, Start and Length swept", [] (Rig& r, long i) { r.p.deck[0].quant = (int) (i / 50) % 11; r.p.deck[0].start = 0.5f + 0.5f * (float) std::sin (i * 0.004); r.p.deck[0].length = 0.7f + 0.3f * (float) std::sin (i * 0.003); } },
        { "Retrig every 1/16 and clocks both ways", [] (Rig& r, long i) { r.tempo = 140.0; r.t.playing = true; r.p.deck[0].retrigEvery = 1; r.p.deck[0].clockTo = ClockOther; r.p.deck[1].clockTo = ClockOther; r.p.deck[1].clocks = 1 + (int) (i / 100) % 16; r.p.deck[1].heads = FourHeads; } },
        { "64 clocks of a short loop to itself", [] (Rig& r, long i) { r.p.deck[0].length = 0.5f; r.p.deck[0].clocks = 64; r.p.deck[0].clockTo = ClockThis; r.p.deck[0].heads = (i / 400) % 2 ? FourHeads : OneHead; } },
        { "Slew with Speed jumped", [] (Rig& r, long i) { r.p.deck[0].slew = 0.5f; r.p.deck[0].speed = (i / 60) % 2 ? 0.9f : -0.75f; } },
        { "Erase, Undo, stop and start with four and one-shot", [=] (Rig& r, long i) { four (r, FourHeads); r.p.deck[0].playMode = (int) (i / 300) % 2; r.t.known = true; r.t.playing = (i / 90) % 3 != 0; if (i % 13 == 0) r.press (0, BtnRetrig); if (i % 80 == 10) r.press (0, BtnErase); if (i % 80 == 50) r.press (0, BtnUndo); } },
        { "Link switched with four, own speeds", [=] (Rig& r, long i) { four (r, 1 + (int) (i / 500) % 2); r.p.link = (i / 77) % 2 == 1; if (i % 19 == 0) r.press ((int) i % 2, BtnRetrig); r.p.deck[1].speed = 0.3f; r.p.deck[1].playMode = (int) (i / 700) % 2; } },
        { "Replace and overdub silence with four, own speeds", [=] (Rig& r, long i) { four (r, FourFree); r.p.deck[0].rec = (i / 60) % 2 == 0; r.p.deck[0].recMode = (int) (i / 240) % 2; r.p.deck[0].speed = (i / 70) % 3 ? 0.5f : 0.62f; if (i % 33 == 0) r.press (0, BtnRetrig); } },
        { "Monitor switched", [] (Rig& r, long i) { r.p.deck[0].monitor = r.p.deck[1].monitor = (int) (i / 20) % 3; if (i % 30 == 0) r.p.deck[0].rec = ! r.p.deck[0].rec; } },
    };
    for (const auto& c : cases)
    {
        Rig r;
        r.record (0, 40000, sine (200.0, 48000.0, 0.25f));
        r.p.auxIn = 1.0f;
        r.record (1, 30000, sine (200.0, 48000.0, 0.25f));
        r.p.auxIn = 0.0f;
        const Signal in = std::string (c.name) == "Monitor switched" ? sine (200.0, 48000.0, 0.25f) : Signal();
        r.run (640, in);
        const long from = r.now();
        for (long i = 0; i < 3000; ++i) { c.move (r, i); r.run (64, in); }
        const double w = kTau * 200.0 * 4.0 / 48000.0;
        const float s = sharpest (r.outL, from, r.now()), limit = (float) (2.0 * 0.5 * w * w) + 0.02f;
        CHECK (s < limit, "%s: sharpest %g, limit %g", c.name, s, limit);
        CHECK (peak (r.outL, from, r.now()) < 2.1f && rms (r.outL, from, r.now()) > 0.003, "%s: level (%g, %g)", c.name, peak (r.outL, from, r.now()), rms (r.outL, from, r.now()));
    }
    std::printf ("sweeps, new controls: %d kinds, no clicks\n", (int) (sizeof (cases) / sizeof (cases[0])));
}

static void testNewTogether()
{
    // Link: deck B follows all of it, in step to the sample
    Rig r; r.tempo = 131.0; r.t.playing = true; r.p.link = true; auto& d = r.p.deck[0];
    r.p.deck[1].playMode = OneShot; r.p.deck[1].heads = FourFree; r.p.deck[1].quant = 7; r.p.deck[1].recSync = 8;   // deck B's own must not matter
    d.recSync = 3; r.run (999); d.rec = true; r.run (30000, noise (70)); d.rec = false; r.run (60000, noise (70));
    CHECK (r.e.view (0).loopSeconds > 0.1 && r.e.view (0).loopSeconds == r.e.view (1).loopSeconds, "linked: Rec sync makes two equal loops");
    d.heads = FourHeads; d.retrigEvery = 3; d.clockTo = ClockOther; d.clocks = 3; d.length = 0.9f; d.quant = 5;
    bool together = true;
    auto same = [&] { auto &a = r.e.view (0), &b = r.e.view (1); if (a.heads != b.heads || a.state != b.state) return false; for (int k = 0; k < a.heads; ++k) if (a.headAt[k] != b.headAt[k]) return false; return true; };
    for (int i = 0; i < 400; ++i) { if (i % 40 == 7) r.press (0, BtnRetrig); if (i == 200) d.playMode = OneShot; if (i == 300) d.heads = FourFree; if (i % 50 == 3) d.speed = 0.4f + 0.001f * i; r.run (500); if (! same()) together = false; }
    CHECK (together, "linked with four playheads, grid, clock, one-shot: in step to the sample");
    // Linked while deck A has four playheads running: deck B takes them over
    Rig q; q.record (0, 40000, noise (71), {}, false); q.record (1, 40000, noise (72), {}, false); q.p.deck[0].heads = FourHeads; for (int k = 0; k < 3; ++k) { q.press (0, BtnRetrig); q.run (3000); }
    q.p.link = true; q.run (3000);
    bool eq = q.e.view (0).heads == 4 && q.e.view (1).heads == 4;
    std::vector<double> a, b; for (int k = 0; k < 4; ++k) { a.push_back (q.e.view (0).headAt[k]); b.push_back (q.e.view (1).headAt[k]); } std::sort (a.begin(), a.end()); std::sort (b.begin(), b.end());
    CHECK (eq && a == b, "Link takes over all four playheads (%d, %d)", q.e.view (0).heads.load(), q.e.view (1).heads.load());
    // One-shot recording with Rec sync: starts on the line, ends after one pass
    Rig s; s.tempo = 120.0; s.t.playing = true; s.record (0, 30000, {}, {}, true); s.p.deck[0].recSync = 3; s.p.deck[0].recMode = OneShot; s.p.deck[0].dub = 1.0f; s.p.deck[0].rec = true;
    long recorded = 0; for (int i = 0; i < 3000; ++i) { s.run (32, noise (73)); if (s.e.view (0).state == DeckView::Overdubbing) recorded += 32; if (s.e.takeRecordStopped (0)) s.p.deck[0].rec = false; }
    CHECK (std::labs (recorded - 30000) < 400 && s.e.view (0).state == DeckView::Playing, "one-shot from the line, one pass long (%ld)", recorded);
    // A bounce with everything on is the same twice, and at another block size
    auto bounce = [] (int block)
    {
        Rig z (48000.0, block); z.tempo = 118.0; z.t.playing = true; auto &k = z.p.deck[0], &m = z.p.deck[1];
        k.recSync = 5; m.recSync = 3; k.rec = m.rec = true; z.run (96000, noise (74)); k.rec = m.rec = false; z.run (201600, noise (74));
        k.heads = FourFree; k.retrigEvery = 4; k.clockTo = ClockOther; k.clocks = 6; m.heads = FourHeads; m.playMode = OneShot; m.slew = 0.4f; m.recMode = OneShot; k.speed = -0.4f; m.rec = true; z.run (288000, noise (75)); return z.outL;
    };
    const auto x = bounce (64), y = bounce (64), v = bounce (480);
    CHECK (x == y, "the same twice"); CHECK (difference (x, 0, v, 0, (long) x.size()) < 1e-5, "and at another block size (%g)", difference (x, 0, v, 0, (long) x.size()));
}

// ------------------------------------------------------------------------------------------------ milestone 3

// The pitch of a tone, in cents from 'hz', every 10 ms of a..b (its phase, followed)
static std::vector<double> centsOf (const std::vector<float>& v, long a, long b, double hz, double sr)
{
    std::vector<double> out;
    double z[4] {}, was = 0.0;
    const double g = 1.0 - std::exp (-kTau * 60.0 / sr);
    for (long i = a; i < b; ++i)
    {
        const double ph = kTau * hz * (double) (i - a) / sr;
        z[0] += g * (v[(size_t) i] * std::sin (ph) - z[0]); z[1] += g * (v[(size_t) i] * std::cos (ph) - z[1]);
        z[2] += g * (z[0] - z[2]); z[3] += g * (z[1] - z[3]);
        const long k = i - a, every = (long) (sr / 100.0);
        if (k % every != 0) continue;
        const double p = std::atan2 (z[3], z[2]);
        double d = p - was; while (d > kTau / 2) d -= kTau; while (d < -kTau / 2) d += kTau;
        was = p;
        if (k > (long) (0.1 * sr)) out.push_back (1200.0 * std::log2 (1.0 + d * 100.0 / kTau / hz));
    }
    return out;
}

static void testTapeSound()
{
    const char* names[4] = { "Warm", "Wobble", "Worn", "Broken" };
    // At 0% nothing changes, whatever the type; and turned back to 0% the clean loop is there again, to the last bit
    {
        Rig a, b;
        for (auto* r : { &a, &b }) r->record (0, 48000, noise (80), {}, true);
        for (int type = 0; type < 4; ++type)
        {
            b.p.tapeType = type; a.run (5000); b.run (5000);
            CHECK (difference (a.outL, a.now() - 5000, b.outL, b.now() - 5000, 5000) == 0.0, "%s at 0%%: bit for bit the clean loop", names[type]);
            b.p.deck[0].tape = 1.0f; a.run (30000); b.run (30000);
            CHECK (difference (a.outL, a.now() - 5000, b.outL, b.now() - 5000, 5000) > 0.01, "%s at 100%% is heard", names[type]);
            b.p.deck[0].tape = 0.0f; a.run (5000); b.run (5000); a.run (5000); b.run (5000);
            CHECK (difference (a.outL, a.now() - 5000, b.outL, b.now() - 5000, 5000) == 0.0, "%s turned down again: clean again", names[type]);
        }
        auto x = a.e.snapshot (0), y = b.e.snapshot (0); long wrong = 0;
        for (int64_t i = 0; i < x->length; ++i) if (x->get (0, i) != y->get (0, i)) ++wrong;
        CHECK (wrong == 0, "what is on the tape stayed clean");
        // The track itself never goes through it
        Rig t; t.p.deck[0].tape = t.p.deck[1].tape = 1.0f; t.p.tapeType = TapeBroken; t.run (20000, noise (81));
        long touched = 0; for (long i = 0; i < t.now(); ++i) if (std::fabs (t.at (i) - t.inL[(size_t) i]) > 1e-7f) ++touched;
        CHECK (touched == 0, "the track passes clean (%ld)", touched);
    }
    // What each type does at 100%, at three sample rates
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        for (int type = 0; type < 4; ++type)
        {
            auto play = [&] (const Signal& s, float moving, double seconds)
            {
                TapeSound t; t.prepare (sr); t.set (type, 1.0f); t.restart (true);
                std::vector<float> v; for (long i = 0; i < (long) (seconds * sr); ++i) { float l = s ? s (i) : 0.0f, r = l; t.process (l, r, moving, nullptr); v.push_back (l); }
                return v;
            };
            const long from = (long) (0.5 * sr);
            const auto tone = play (sine (1000.0, sr, 0.2f), 0.0f, 20.0);
            const auto c = centsOf (tone, from, (long) tone.size(), 1000.0, sr);
            const double up = *std::max_element (c.begin(), c.end()), under = *std::min_element (c.begin(), c.end());
            const double least[4] = { 0.0, 30.0, 8.0, 65.0 }, most[4] = { 2.0, 55.0, 22.0, 115.0 };
            CHECK (up > least[type] && -under > least[type] && up < most[type] && -under < most[type], "%s: the pitch sways from %.0f to %.0f cents", names[type], under, up);
            double mean = 0; for (double x : c) mean += x; mean /= (double) c.size();
            CHECK (std::fabs (mean) < 1.5, "%s: and is right on average (%.2f)", names[type], mean);
            auto gain = [&] (double hz, float lev) { const auto v = play (sine (hz, sr, lev), 0.0f, 6.0); return 20.0 * std::log10 (rms (v, from, (long) v.size()) / (lev * 0.70710678)); };
            const double bass = gain (80.0, 0.02f), mid = gain (1000.0, 0.02f), loud = gain (700.0, 0.6f), high = gain (8000.0, 0.02f);
            const double wanted[4] = { 0.0, 0.0, 2.0, 3.0 };
            CHECK (std::fabs (mid - wanted[type]) < 1.6 && std::fabs (loud - mid) < 1.2, "%s: level %+.1f dB quiet, %+.1f dB loud", names[type], mid, loud);
            CHECK (type == TapeWarm ? bass > 2.0 && bass < 3.6 && high < -7.0 && high > -11.0 : type == TapeWobble ? high > -1.0 && std::fabs (bass) < 0.5 : high < -10.0 && bass < -9.0, "%s: lows %+.1f dB, highs %+.1f dB", names[type], bass, high);
            const auto still = play ({}, 0.0f, 3.0), runs = play ({}, 1.0f, 3.0);
            const double hiss = 20.0 * std::log10 (rms (runs, from, (long) runs.size()) + 1e-12);
            CHECK (peak (still, 0, (long) still.size()) < 1e-12f && (type < TapeWorn ? hiss < -200.0 : hiss > -58.0 && hiss < -42.0), "%s: hiss %.0f dB while the tape runs, none when it stands", names[type], hiss);
            // Never late by more than 10 ms
            double back = 0; { TapeSound t; t.prepare (sr); t.set (type, 1.0f); t.restart (true); const long every = (long) (0.05 * sr); long sent = 0; float best = 0; double when = 0;
              for (long i = 0; i < (long) (10.0 * sr); ++i) { if (i % every == 0) { if (sent > 0) back = std::max (back, when); sent = i; best = 0; } float l = i % every == 0 ? 0.3f : 0.0f, r = l; t.process (l, r, 0.0f, nullptr); if (std::fabs (l) > best) { best = std::fabs (l); when = (double) (i - sent) / sr * 1000.0; } } }
            CHECK (back < 10.0, "%s: at most %.1f ms late", names[type], back);
            if (sr == 48000.0) std::printf ("tape %-7s 100%%: pitch %+.0f to %+.0f cents, 80 Hz %+.1f dB, 8 kHz %+.1f dB, loud tones %+.1f dB, hiss %.0f dB, up to %.1f ms late\n", names[type], under, up, bass, high, loud, std::max (-200.0, hiss), back);
        }
    // Two bounces are the same, whatever was played before; at any block size
    for (int type = 0; type < 4; ++type)
    {
        auto bounce = [type] (long before, int block)
        {
            Rig r (48000.0, block); r.t.known = true; r.t.playing = true; r.p.tapeType = type; r.p.deck[0].tape = 0.8f; r.p.deck[1].tape = 0.3f;
            r.record (0, 38400, noise (82)); r.run (before); r.t.playing = false; r.run (9600); r.t.playing = true; const long a = r.now(); r.run (192000);
            return std::vector<float> (r.outL.begin() + a, r.outL.end());
        };
        const auto x = bounce (0, 64), y = bounce (76800 + 12345 / 64 * 64, 64), z = bounce (0, 480);
        CHECK (x == y, "%s: two bounces are the same", names[type]);
        CHECK (difference (x, 0, z, 0, (long) x.size()) < 1e-5, "%s: at another block size too (%g)", names[type], difference (x, 0, z, 0, (long) x.size()));
    }
    // Linked decks share the wobble and the dips, so a loop on both stays together
    {
        double off = 0; std::vector<float> a, b;
        for (int side = 0; side < 2; ++side) { Rig q; q.p.link = true; q.p.tapeType = TapeWobble; q.p.deck[0].tape = 1.0f; q.p.auxOut = side == 0 ? -1.0f : 1.0f; q.record (0, 48000, sine (300.0, 48000.0, 0.3f)); q.run (200000); (side == 0 ? a : b) = q.outL; }
        for (size_t i = a.size() - 150000; i < a.size(); ++i) off = std::max (off, (double) std::fabs (a[i] - b[i]));
        CHECK (off < 1e-6, "linked decks wobble together (%g)", off);
    }
    // It never makes decks that feed each other build up: after the sound stops they do not grow
    for (int type = 0; type < 4; ++type)
    {
        Rig f (48000.0, 256); f.p.tapeType = type; for (auto& d : f.p.deck) { d.tape = 1.0f; d.dub = 0.5f; }
        f.record (0, 24000, noise (83, 0.3f), {}, false); f.record (1, 17000, noise (84, 0.3f), {}, false);
        f.p.feedAB = f.p.feedBA = 0.4f; for (auto& d : f.p.deck) d.rec = true;
        f.run (48000 * 5); const double early = rms (f.outL, f.now() - 48000 * 3, f.now()); f.run (48000 * 60); const double late_ = rms (f.outL, f.now() - 48000 * 3, f.now());
        CHECK (late_ < early * 0.7 + 0.02, "%s: feeding each other for a minute: %g, then %g", names[type], early, late_);
        for (auto& d : f.p.deck) d.dub = 1.0f;
        f.p.feedAB = f.p.feedBA = 1.0f; f.run (48000 * 60, noise (85, 0.5f));
        double mean = 0; for (long i = f.now() - 48000; i < f.now(); ++i) mean += f.at (i);
        CHECK (peak (f.outL, f.now() - 48000, f.now()) < 2.6f && std::fabs (mean / 48000.0) < 0.2, "%s: everything at full for a minute: peak %g, offset %g", names[type], peak (f.outL, f.now() - 48000, f.now()), mean / 48000.0);
    }
}

// The strongest of the tones a chord could be made of: which of them sound?
static double toneIn (const Rig& r, long from, long n, double hz) { return level (r.outL, from, from + n, hz, r.sr); }

static void testNotes()
{
    // A loop of whole waves of 300 Hz: its pitch says which note plays
    const double hz = 300.0;
    auto fresh = [&] (Rig& r, int mode, int heads = OneHead) { r.p.deck[0].notes = mode; r.p.deck[0].heads = heads; r.record (0, 48000, sine (hz, r.sr, 0.3f)); r.run (9600); };
    auto pitch = [&] (Rig& r, double semis) { r.run (19200); const long a = r.now() - 9600; return toneIn (r, a, 9600, hz * std::exp2 (semis / 12.0)); };
    // Pitch: every note in tune, the loop keeps its place, the note stays when the key is let go
    {
        Rig r; fresh (r, NotesPitch);
        CHECK (pitch (r, 0) > 0.29, "before the first note: the loop as it was (%g)", pitch (r, 0));
        for (int n : { 60, 67, 48, 55, 71, 84, 36 })
        {
            r.note (n, true); r.run (4800); r.note (n, false);
            const double want = std::exp2 ((n - 60) / 12.0);
            CHECK (std::fabs (r.e.view (0).speed - want) < 1e-4 * want, "note %d: speed %g, not %g", n, r.e.view (0).speed.load(), want);
            CHECK (pitch (r, n - 60) > 0.28, "note %d is in tune, and stays (%g)", n, pitch (r, n - 60));
        }
        r.note (85, true); r.run (4800); CHECK (std::fabs (r.e.view (0).speed - std::exp2 (13.0 / 12.0)) < 1e-4, "a note above the tape's limit plays an octave lower (%g)", r.e.view (0).speed.load());
        r.note (127, true); r.run (4800); CHECK (r.e.view (0).speed <= 4.0001 && r.e.view (0).speed > 2.0, "the highest note too (%g)", r.e.view (0).speed.load());
        // With the Speed knob, Snap and the Root note
        r.p.deck[0].speed = -0.25f; r.note (67, true); r.run (9600);
        CHECK (std::fabs (r.e.view (0).speed + 0.5 * std::exp2 (7.0 / 12.0)) < 1e-4, "Speed -0.5x and a fifth: %g", r.e.view (0).speed.load());
        r.p.deck[0].speed = 0.53f; r.p.deck[0].snap = SnapOctaves; r.note (61, true); r.run (9600);
        CHECK (std::fabs (r.e.view (0).speed - std::exp2 (1.0 / 12.0)) < 1e-4, "Snap to octaves moves the knob, not the note (%g)", r.e.view (0).speed.load());
        r.p.rootNote = 49; r.run (9600); CHECK (std::fabs (r.e.view (0).speed - 2.0) < 1e-4, "Root note an octave lower: %g", r.e.view (0).speed.load());
        r.p.deck[0].notes = NotesOff; r.run (9600); CHECK (std::fabs (r.e.view (0).speed - 1.0) < 1e-4, "Notes off: the knob alone");
        // Slew: a slide that takes its time
        Rig s; fresh (s, NotesPitch); s.p.deck[0].slew = 0.5f; s.note (72, true); s.run (4800); const float mid = s.e.view (0).speed; s.run (9600);
        CHECK (mid > 1.2f && mid < 1.8f && std::fabs (s.e.view (0).speed - 2.0f) < 1e-5f, "Slew slides from note to note (%g on the way)", mid);
        // The loop keeps its place
        Rig k; k.p.deck[0].notes = NotesPitch; k.record (0, 48000, {}); k.press (0, BtnRetrig); k.run (12000); const double was = k.e.view (0).headSeconds; k.note (60, true); k.run (640); CHECK (k.e.view (0).headSeconds - was < 0.02 && k.e.view (0).headSeconds > was, "Pitch does not start the loop again");
    }
    // A first recording takes no notice of notes, and its join is as clean as ever
    for (int mode : { (int) NotesPitch, (int) NotesRetrig, (int) NotesHeld })
    {
        Rig r; r.p.deck[0].notes = mode; r.p.deck[0].rec = true; r.note (72, true); r.run (20000, noise (90)); r.note (55, true); r.run (10000, noise (90)); r.p.deck[0].rec = false; r.run (24000, noise (90));
        auto s = r.e.snapshot (0); long wrong = 0; for (int64_t i = 0; i < s->length + 11000; ++i) if (s->get (0, i) != r.inL[(size_t) i]) ++wrong;
        CHECK (s->length == 30000 && wrong == 0, "recorded at the knob's speed with notes going on, the tail too (%ld wrong)", wrong);
    }
    // Pitch + retrigger: from Start, on the very sample
    {
        Rig r; r.p.deck[0].notes = NotesRetrig; r.record (0, 48000, noise (91)); r.p.deck[0].start = 0.25f; r.run (7000);
        r.note (60, true, 37); const long a = r.now() + 37; r.run (9600);
        double e = 0; for (long i = 200; i < 9000; ++i) e = std::max (e, (double) std::fabs (r.at (a + i) - r.inL[(size_t) (12000 + i)]));
        CHECK (e < 1e-6, "the root note plays from Start as it was recorded, on the sample (%g)", e);
        r.note (72, true); const long b = r.now(); r.run (4800);
        CHECK (std::fabs (r.e.view (0).headSeconds - (0.25 + 2.0 * (r.now() - b) / 48000.0)) < 1e-4, "an octave up runs twice as fast from the first sample (%g)", r.e.view (0).headSeconds.load());
        CHECK (r.e.view (0).heads == 1, "one playhead");
        // One-shot: each note plays the part once
        r.p.deck[0].playMode = OneShot; r.p.deck[0].length = 1.0f; r.run (60000); CHECK (r.e.view (0).state == DeckView::Resting, "one-shot: over"); r.note (67, true); r.run (4800); CHECK (r.e.view (0).state == DeckView::Playing, "a note plays it again"); r.run (60000); CHECK (r.e.view (0).state == DeckView::Resting, "once");
    }
    // Four playheads: all follow the newest note. Own speeds: each keeps its own, also in a chord.
    {
        Rig r; fresh (r, NotesRetrig, FourHeads); for (int n : { 60, 64, 67 }) { r.note (n, true); r.run (4800); }
        r.run (9600); CHECK (r.e.view (0).heads == 4, "Four: %d playheads", r.e.view (0).heads.load());
        const double all = pitch (r, 7), other = pitch (r, 0); CHECK (other < 0.03 && all > 0.05, "all play the newest note (%g, %g)", all, other);
        Rig f; fresh (f, NotesRetrig, FourFree); for (int n : { 60, 64, 67, 70 }) f.note (n, true); f.run (9600);
        double least = 1; for (int n : { 0, 4, 7, 10 }) least = std::min (least, pitch (f, n));
        CHECK (f.e.view (0).heads == 4 && least > 0.15, "4 free: a chord of four, each its own note (%g)", least);
        f.note (72, true); f.run (4800); CHECK (pitch (f, 12) > 0.15 && pitch (f, 0) < 0.03 && f.e.view (0).heads == 4, "a fifth note takes the oldest one's place (%g, %g)", pitch (f, 12), pitch (f, 0));
    }
    // Held notes: silent without a key, chords, and quickly gone when let go
    {
        Rig r; fresh (r, NotesHeld, FourHeads);
        CHECK (peak (r.outL, r.now() - 4800, r.now()) == 0.0f && r.e.view (0).state == DeckView::Resting, "Held notes: silent without a key");
        r.press (0, BtnRetrig); r.run (2000); CHECK (r.e.view (0).state == DeckView::Resting, "Retrigger plays nothing here");
        for (int n : { 60, 64, 67, 71 }) r.note (n, true);
        double least = 1; for (int n : { 0, 4, 7, 11 }) least = std::min (least, pitch (r, n));
        CHECK (r.e.view (0).heads == 4 && least > 0.15, "a chord of four (%g)", least);
        r.note (64, false); r.run (4800); CHECK (pitch (r, 4) < 0.03 && pitch (r, 0) > 0.2, "one key let go: that note alone stops");
        r.p.deck[0].speed = 0.75f; r.run (9600); CHECK (pitch (r, 12) > 0.2 && pitch (r, 19) > 0.2, "the Speed knob moves them all");
        r.p.deck[0].speed = 0.5f; r.run (4800); for (int n : { 60, 67, 71 }) r.note (n, false); r.run (1440); CHECK (peak (r.outL, r.now() - 64, r.now()) == 0.0f, "all let go: silent within 30 ms");
        r.note (-1, false); r.note (62, true); r.run (4800); r.note (-1, false); r.run (4800); CHECK (peak (r.outL, r.now() - 640, r.now()) == 0.0f, "All notes off");
        // One head: one note at a time
        Rig q; fresh (q, NotesHeld); q.note (60, true); q.run (4800); q.note (67, true); q.run (4800); CHECK (pitch (q, 7) > 0.28 && pitch (q, 0) < 0.02 && q.e.view (0).heads == 1, "One: one note at a time"); q.note (60, false); CHECK (pitch (q, 7) > 0.28, "and it goes on when an older key is let go");
        q.note (67, false); q.run (4800);
        // Recording over it: without a key at the knob's speed; it goes back to waiting afterwards
        q.p.deck[0].rec = true; q.run (24000, noise (92)); CHECK (q.e.view (0).state == DeckView::Overdubbing, "an overdub runs without a key"); q.p.deck[0].rec = false; q.run (9600); CHECK (q.e.view (0).state == DeckView::Resting, "and then it waits for keys again");
        // Switched on while the loop plays, and off again
        Rig w; w.record (0, 48000, sine (hz, 48000.0, 0.3f)); w.p.deck[0].notes = NotesHeld; w.run (4800); CHECK (w.e.view (0).state == DeckView::Resting, "switched on: it waits for keys"); w.p.deck[0].notes = NotesOff; w.run (9600); CHECK (w.e.view (0).state == DeckView::Playing && pitch (w, 0) > 0.28, "switched off: the loop plays by itself again");
        for (int k = 0; k < 2; ++k)                  // the chord comes in the very block in which it is switched on
        {
            Rig v; v.record (0, 48000, sine (hz, 48000.0, 0.3f)); v.run (4800); v.p.deck[0].notes = NotesHeld; v.p.deck[0].heads = FourHeads; for (int n : { 60, 64, 67 }) v.note (n, true, 5 * k); v.run (9600);
            CHECK (v.e.view (0).heads == 3 && pitch (v, 0) > 0.15 && pitch (v, 4) > 0.15 && pitch (v, 7) > 0.15, "switched on and played at once: %d playheads", v.e.view (0).heads.load());
        }
        // Logic stopped: a key plays all the same
        Rig z; z.t.known = z.t.playing = true; fresh (z, NotesHeld); z.t.playing = false; z.run (9600); z.note (60, true); z.run (9600); CHECK (peak (z.outL, z.now() - 4800, z.now()) > 0.25f, "a key plays while Logic is stopped"); z.note (60, false); z.run (9600); CHECK (peak (z.outL, z.now() - 4800, z.now()) == 0.0f, "until it is let go");
    }
    // Notes while recording: the head follows, and what is recorded at a note's pitch plays back right at that pitch
    {
        Rig r; r.p.deck[0].notes = NotesPitch; r.record (0, 48000, {}); r.p.deck[0].dub = 1.0f; r.note (67, true); r.run (4800); r.p.deck[0].rec = true; r.run (96000, sine (500.0, 48000.0, 0.2f)); r.p.deck[0].rec = false; r.run (9600); r.note (55, true); r.run (4800);
        const long a = r.now(); r.run (24000); CHECK (toneIn (r, a, 24000, 250.0) > 0.05, "recorded at a fifth up, played a fourth down: an octave lower (%g)", toneIn (r, a, 24000, 250.0));
    }
    // The octave echo of the README, by hand: a playhead at 2x and then the recording one at 1x
    {
        Rig r; r.record (0, 48000, {}); auto& d = r.p.deck[0]; d.heads = FourFree; d.monitor = MonitorOff; d.dub = 0.6f;
        d.speed = 0.75f; r.press (0, BtnRetrig); r.run (4800); d.speed = 0.5f; r.press (0, BtnRetrig); r.run (4800); r.press (0, BtnHeadOff); r.run (4800);
        d.rec = true; r.run (192000, sine (hz, 48000.0, 0.2f)); const long a = r.now() - 48000;
        CHECK (r.e.view (0).heads == 2 && toneIn (r, a, 48000, 2.0 * hz) > 0.05, "the octave echo by hand (%g)", toneIn (r, a, 48000, 2.0 * hz));
    }
    // Two bounces with notes are the same, and at any block size; Logic's start goes back to the root
    {
        auto bounce = [&] (int block)
        {
            Rig r (48000.0, block); r.t.known = r.t.playing = true; r.p.deck[0].notes = NotesPitch; r.p.deck[1].notes = NotesHeld; r.p.deck[1].heads = FourHeads; r.p.deck[0].tape = 0.5f; r.p.tapeType = TapeWorn; r.p.deck[0].rec = r.p.deck[1].rec = true; r.run (48000, noise (93)); r.p.deck[0].rec = r.p.deck[1].rec = false; r.run (24000);
            r.note (71, true); r.run (4800); r.t.playing = false; r.run (4800); r.note (-1, false); r.t.playing = true; const long a = r.now(); for (int k = 0; k < 20; ++k) { r.note (50 + k * 7 % 24, k % 3 != 2, 100 * k); r.run (4800); }
            return std::vector<float> (r.outL.begin() + a, r.outL.end());
        };
        const auto x = bounce (64), y = bounce (64), z = bounce (480); CHECK (x == y && rms (x, 0, (long) x.size()) > 0.02, "two bounces with notes are the same"); CHECK (difference (x, 0, z, 0, (long) x.size()) < 1e-5, "and at another block size (%g)", difference (x, 0, z, 0, (long) x.size()));
    }
    // Link: deck B plays the same notes, in step to the sample
    {
        Rig r; r.p.link = true; r.p.deck[0].notes = NotesHeld; r.p.deck[0].heads = FourHeads; r.record (0, 48000, noise (94)); bool together = true;
        auto same = [&] { auto &a = r.e.view (0), &b = r.e.view (1); if (a.heads != b.heads || a.state != b.state) return false; for (int k = 0; k < a.heads; ++k) if (a.headAt[k] != b.headAt[k]) return false; return true; };
        for (int i = 0; i < 300; ++i) { r.note (48 + i * 5 % 30, i % 4 != 3, i % 60); if (i % 7 == 3) r.note (48 + (i - 3) * 5 % 30, false); if (i == 100) r.p.deck[0].notes = NotesRetrig; if (i == 200) r.p.deck[0].heads = FourFree; r.run (700); if (! same()) together = false; }
        CHECK (together, "linked decks play notes together, to the sample");
        // Linked while deck A holds a chord
        Rig q; for (int d = 0; d < 2; ++d) q.p.deck[d].notes = d == 0 ? NotesHeld : NotesOff; q.p.deck[0].heads = FourHeads; q.p.auxIn = 0.0f; q.p.deck[0].rec = q.p.deck[1].rec = true; q.run (48000, noise (95)); q.p.deck[0].rec = q.p.deck[1].rec = false; q.run (20000);
        q.note (60, true); q.note (65, true); q.run (4800); q.p.link = true; q.run (4800); CHECK (q.e.view (1).heads == 2, "Link takes over the chord (%d)", q.e.view (1).heads.load()); q.note (-1, false); q.run (4800); CHECK (q.e.view (1).state == DeckView::Resting && q.e.view (0).state == DeckView::Resting, "and lets it go");
    }
}

static void testLastSweeps()
{
    // The click test once more: the tape and the notes in use, and changed all the time. (The tape's hiss and drive are bends
    // of their own, so for Worn and Broken the measure is taken against the same type left alone.)
    struct Case { const char* name; std::function<void (Rig&, long)> move; };
    auto keys = [] (Rig& r, long i, int every) { if (i % every == 0) r.note (48 + (int) ((i / every) * 5 % 18), true, i % 64); if (i % every == every * 2 / 3) r.note (48 + (int) ((i / every) * 5 % 18), false, i % 50); };
    auto four = [] (Rig& r, int mode) { r.p.deck[0].heads = r.p.deck[1].heads = mode; };
    const Case cases[] = {
        { "Tape swept, Warm and Wobble in turns", [] (Rig& r, long i) { r.p.deck[0].tape = 0.5f + 0.5f * (float) std::sin (i * 0.01); r.p.deck[1].tape = (i / 60) % 2 ? 1.0f : 0.0f; r.p.tapeType = (int) (i / 90) % 2; } },
        { "Warm, all controls moved", [] (Rig& r, long i) { r.p.deck[0].tape = 1.0f; r.p.deck[0].speed = (float) std::sin (i * 0.003); r.p.deck[0].start = (i / 40) % 2 ? 0.1f : 0.6f; if (i % 50 == 0) r.press (0, BtnRetrig); } },
        { "Wobble, Logic stopped and started, Link", [] (Rig& r, long i) { r.p.deck[0].tape = 1.0f; r.p.tapeType = TapeWobble; r.t.known = true; r.t.playing = (i / 90) % 3 != 0; r.p.link = (i / 140) % 2 == 1; r.p.onPlay = (int) (i / 700) % 2; } },
        { "Pitch", [=] (Rig& r, long i) { r.p.deck[0].notes = r.p.deck[1].notes = NotesPitch; keys (r, i, 40); } },
        { "Pitch with Slew and Speed through zero", [=] (Rig& r, long i) { r.p.deck[0].notes = NotesPitch; r.p.deck[0].slew = 0.4f; r.p.deck[0].speed = (float) std::sin (i * 0.004); keys (r, i, 60); } },
        { "Pitch + retrigger, fast", [=] (Rig& r, long i) { r.p.deck[0].notes = r.p.deck[1].notes = NotesRetrig; keys (r, i, 9); } },
        { "Pitch + retrigger, backwards, Start moved", [=] (Rig& r, long i) { r.p.deck[0].notes = NotesRetrig; r.p.deck[0].speed = (i / 200) % 2 ? -0.5f : 0.5f; r.p.deck[0].start = (i / 77) % 2 ? 0.2f : 0.5f; r.p.deck[0].length = 0.7f; keys (r, i, 31); } },
        { "Pitch + retrigger, four", [=] (Rig& r, long i) { four (r, FourHeads); r.p.deck[0].notes = NotesRetrig; keys (r, i, 23); } },
        { "Pitch + retrigger, own speeds, chords", [=] (Rig& r, long i) { four (r, FourFree); r.p.deck[0].notes = NotesRetrig; if (i % 70 == 0) for (int n : { 50, 55, 59 }) r.note (n + (int) (i / 70) % 5, true, i % 30); if (i % 9 == 0) r.press (0, BtnRetrig); } },
        { "Pitch + retrigger, one-shot, clocks", [=] (Rig& r, long i) { r.p.deck[0].notes = NotesRetrig; r.p.deck[0].playMode = OneShot; r.p.deck[0].length = 0.6f; r.p.deck[0].clockTo = ClockOther; keys (r, i, 60); } },
        { "Held notes, one", [=] (Rig& r, long i) { r.p.deck[0].notes = NotesHeld; keys (r, i, 25); } },
        { "Held notes, chords, Speed and Length moved", [=] (Rig& r, long i) { four (r, FourHeads); r.p.deck[0].notes = r.p.deck[1].notes = NotesHeld; if (i % 80 == 0) for (int n : { 50, 55, 59 }) r.note (n + (int) (i / 80) % 7, true, i % 30); if (i % 80 == 60) r.note (-1, false); r.p.deck[0].speed = 0.5f + 0.2f * (float) std::sin (i * 0.01); r.p.deck[0].length = (i / 90) % 2 ? 0.5f : 0.9f; } },
        { "Held notes, own speeds, a storm", [=] (Rig& r, long i) { four (r, FourFree); r.p.deck[0].notes = NotesHeld; keys (r, i, 3); } },
        { "Held notes with the reel dragged, Erase, Undo", [=] (Rig& r, long i) { four (r, FourHeads); r.p.deck[0].notes = NotesHeld; keys (r, i, 30); r.e.drag (0, (i / 40) % 3 == 1, 2.0f * (float) std::sin (i * 0.05)); if (i % 200 == 90) r.press (0, BtnErase); if (i % 200 == 130) r.press (0, BtnUndo); } },
        { "Notes and Heads switched while keys are held", [=] (Rig& r, long i) { r.p.deck[0].notes = (int) (i / 47) % 4; four (r, (int) (i / 101) % 3); keys (r, i, 20); r.p.deck[0].playMode = (int) (i / 500) % 2; } },
        { "Link switched with notes", [=] (Rig& r, long i) { four (r, (int) (i / 400) % 3); r.p.deck[0].notes = 1 + (int) (i / 600) % 3; r.p.link = (i / 77) % 2 == 1; keys (r, i, 20); } },
        { "Overdub silence with notes", [=] (Rig& r, long i) { four (r, (int) (i / 700) % 3); r.p.deck[0].notes = 1 + (int) (i / 300) % 3; r.p.deck[0].rec = (i / 60) % 2 == 0; r.p.deck[0].dub = 1.0f; keys (r, i, 22); } },
    };
    for (const auto& c : cases)
    {
        Rig r;
        r.record (0, 40000, sine (200.0, 48000.0, 0.25f));
        r.p.auxIn = 1.0f; r.record (1, 30000, sine (200.0, 48000.0, 0.25f)); r.p.auxIn = 0.0f;
        r.run (640);
        const long from = r.now();
        for (long i = 0; i < 3000; ++i) { c.move (r, i); r.run (64); }
        const double w = kTau * 200.0 * 4.0 / 48000.0;
        const float s = sharpest (r.outL, from, r.now()), limit = (float) (2.0 * 0.5 * w * w) + 0.02f;
        CHECK (s < limit, "%s: sharpest %g, limit %g", c.name, s, limit);
        CHECK (peak (r.outL, from, r.now()) < 2.1f && rms (r.outL, from, r.now()) > 0.003, "%s: level (%g, %g)", c.name, peak (r.outL, from, r.now()), rms (r.outL, from, r.now()));
    }
    // Worn and Broken: types and amounts jumped, against the sharpest bend they have by themselves
    float alone = 0.0f, moved = 0.0f;
    for (int pass = 0; pass < 2; ++pass)
    {
        Rig r; r.record (0, 40000, sine (200.0, 48000.0, 0.25f)); r.p.deck[0].tape = 1.0f; r.p.tapeType = TapeBroken; r.run (9600); const long from = r.now();
        for (long i = 0; i < 6000; ++i) { if (pass == 1) { r.p.tapeType = (int) (i / 50) % 4; r.p.deck[0].tape = (i / 170) % 3 == 0 ? 0.0f : (i / 170) % 3 == 1 ? 1.0f : 0.4f; } r.run (64); }
        (pass == 0 ? alone : moved) = sharpest (r.outL, from, r.now());
    }
    CHECK (moved < 1.3f * alone + 0.01f, "Tape type and amount jumped: sharpest %g, left alone %g", moved, alone);
    std::printf ("sweeps, tape and notes: %d kinds, no clicks\n", (int) (sizeof (cases) / sizeof (cases[0])) + 1);
}

// ---- memory and CPU ----

static double residentMB()
{
#ifdef __linux__
    long pages = 0, res = 0;
    if (FILE* f = std::fopen ("/proc/self/statm", "r")) { if (std::fscanf (f, "%ld %ld", &pages, &res) != 2) res = 0; std::fclose (f); }
    return (double) res * 4096.0 / 1.0e6;
#else
    return 0.0;
#endif
}

static void testMemory()
{
    constexpr double kEmptyLimit = 30.0, kFullLimit = 500.0;          // MB, at 48 kHz
    const auto before = ChunkPool::chunksAlive();
    const double base = residentMB();
    auto e = std::make_unique<Engine>();
    e->prepare (48000.0);
    e->chunkPool().waitUntilTidy();
    const double empty = residentMB() - base;
    CHECK (empty < kEmptyLimit, "an empty plugin's engine holds %.1f MB (limit %g)", empty, kEmptyLimit);

    // Two full 5-minute stereo loops, then both overdubbed all the way round, so both Undo copies are complete
    Params p;
    std::vector<float> a (4096), b (4096);
    auto run = [&] (double seconds)
    {
        for (long left = (long) (seconds * 48000.0); left > 0; left -= 4096)
        {
            for (size_t i = 0; i < a.size(); ++i) a[i] = b[i] = 0.1f * (float) std::sin ((double) i * 0.01);
            e->setParams (p);
            e->process (a.data(), b.data(), a.data(), b.data(), (int) std::min<long> (left, 4096), {});
        }
    };
    p.deck[0].rec = p.deck[1].rec = true; run (301.0);
    p.deck[0].rec = p.deck[1].rec = false; run (1.0);
    e->chunkPool().waitUntilTidy();
    const double loops = residentMB() - base;
    p.deck[0].rec = p.deck[1].rec = true; run (302.0);
    p.deck[0].rec = p.deck[1].rec = false; run (0.1);
    e->chunkPool().waitUntilTidy();
    const double full = residentMB() - base;
    CHECK (e->view (0).loopSeconds > 299.9 && e->view (1).undo == 1, "two full decks with Undo");
    CHECK (full > 440.0 || residentMB() == 0.0, "(the measurement sees the memory: %.0f MB)", full);
    CHECK (full < kFullLimit, "two full decks and both Undo copies: %.0f MB (limit %g)", full, kFullLimit);
    // Erased twice (so Undo holds nothing either), the memory is given back
    e->press (0, BtnErase); e->press (1, BtnErase); run (0.1);
    p.deck[0].rec = p.deck[1].rec = true; run (0.2); p.deck[0].rec = p.deck[1].rec = false; run (0.5);
    e->chunkPool().waitUntilTidy();
    CHECK (ChunkPool::chunksAlive() - before < 80, "erased loops give their memory back (%lld chunks left)", ChunkPool::chunksAlive() - before);
    std::printf ("memory at 48 kHz: empty %.1f MB, two 5-minute loops %.0f MB, with both Undo copies %.0f MB (limits %g and %g)\n", empty, loops, full, kEmptyLimit, kFullLimit);
    e.reset();
    CHECK (ChunkPool::chunksAlive() == before, "closing the plugin frees everything (%lld left)", ChunkPool::chunksAlive() - before);
}

static void testCpu()
{
    auto measure = [] (const char* name, std::function<void (Params&)> set, bool recording)
    {
        Engine e; e.prepare (48000.0);
        Params p;
        std::vector<float> a (512), b (512), c (512), d (512);
        std::mt19937 g (3u);
        for (size_t i = 0; i < 512; ++i) { a[i] = 0.2f * (std::uniform_real_distribution<float> (-1.0f, 1.0f) (g)); b[i] = -a[i]; }
        auto run = [&] (double s) { for (int k = 0; k < (int) (s * 48000.0 / 512.0); ++k) { e.setParams (p); e.process (a.data(), b.data(), c.data(), d.data(), 512, {}); } };
        p.deck[0].rec = p.deck[1].rec = true; run (10.0); p.deck[0].rec = p.deck[1].rec = false; run (1.0);
        set (p);
        p.deck[0].rec = p.deck[1].rec = recording;
        run (1.0);
        double best = 1e9;
        for (int k = 0; k < 5; ++k)
        {
            const auto t0 = std::chrono::steady_clock::now(); run (4.0);
            best = std::min (best, std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / 4.0 * 100.0);
        }
        std::printf ("cpu %-56s %.2f%% of one core\n", name, best);
        return best;
    };
    // Limit: 2%, for everyday use and for the most extreme setting there is.
    constexpr double kLimit = 2.0, kExtremeLimit = 2.0;
    double everyday = measure ("both decks playing at 1x:", [] (Params&) {}, false);
    everyday = std::max (everyday, measure ("both decks overdubbing at 1x, feeding:", [] (Params& p) { p.feedAB = p.feedBA = 0.5f; }, true));
    everyday = std::max (everyday, measure ("both decks at 0.7x:", [] (Params& p) { p.deck[0].speed = p.deck[1].speed = 0.37f; }, false));
    everyday = std::max (everyday, measure ("both decks at 0.7x, Tape on Broken:", [] (Params& p) { p.deck[0].speed = p.deck[1].speed = 0.37f; p.tapeType = TapeBroken; p.deck[0].tape = p.deck[1].tape = 1.0f; }, false));
    const double extreme = measure ("both decks overdubbing at -3.5x (extreme):", [] (Params& p) { p.deck[0].speed = p.deck[1].speed = -0.95f; }, true);
    // Four playheads on both decks: 4%.
    constexpr double kFourLimit = 4.0;
    auto four = [] (Params& p) { for (auto& d : p.deck) { d.heads = FourHeads; d.clockTo = ClockThis; d.clocks = 5; } };
    const double heads = measure ("both decks, four playheads at 0.7x:", [=] (Params& p) { four (p); p.deck[0].speed = p.deck[1].speed = 0.37f; }, false);
    const double most = measure ("both decks, four at -3.5x, overdubbing, Tape on Broken:", [=] (Params& p) { four (p); p.tapeType = TapeBroken; p.deck[0].tape = p.deck[1].tape = 1.0f; p.deck[0].speed = p.deck[1].speed = -0.95f; p.feedAB = p.feedBA = 0.5f; }, true);
    CHECK (heads < kFourLimit && most < kFourLimit, "four playheads on both decks: %.2f%% and %.2f%% (limit %g%%)", heads, most, kFourLimit);
    CHECK (everyday < kLimit, "everyday use %.2f%% (limit %g%%)", everyday, kLimit);
    CHECK (extreme < kExtremeLimit, "extreme setting %.2f%% (limit %g%%)", extreme, kExtremeLimit);
}

int main (int argc, char** argv)
{
    // engine_test [seconds of random everything per sample rate] [nocpu: leave the time measurement out]
    const int soak = argc > 1 ? std::atoi (argv[1]) : 120;
    const bool cpu = ! (argc > 2 && std::string (argv[2]) == "nocpu");
    if (std::getenv ("KIOKUITO_NO_MEMORY_TEST") == nullptr) testMemory();     // (checkers use memory of their own)
    testDry(); testFirstLoop(); testJoin(); testSpeed(); testSweeps(); testOverdub(); testPileUp(); testFeed(); testUndo(); testLink();
    testTransport(); testMaxLength(); testOtherRate(); testShots(); testBadInput();
    testMonitor(); testOneShotRecord(); testOneShotPlay(); testHeads(); testQuantise(); testGrid(); testClock(); testSlew(); testNewSweeps(); testNewTogether();
    testTapeSound(); testNotes(); testLastSweeps();
    testMayhem (soak); if (cpu) testCpu();
    std::printf ("engine tests: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
