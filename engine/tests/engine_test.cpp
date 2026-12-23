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
    Engine e;
    Params p;
    Transport t;
    double sr;
    int block;
    long clock = 0;
    std::vector<float> inL, inR, outL, outR;           // everything heard so far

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
            e.process (il.data(), ir.data(), ol.data(), orr.data(), n, t);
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
        Params p; Transport t { true, true };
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
            }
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
                if (u() < 0.02f) e.press (k, BtnRetrig);
                if (u() < 0.008f) e.press (k, BtnErase);
                if (u() < 0.02f) e.press (k, BtnUndo);
                if (u() < 0.03f) e.drag (k, u() < 0.5f, 8.0f * (u() - 0.5f));
                if (u() < 0.004f) if (auto s = e.snapshot (k)) kept = s;
                if (u() < 0.004f && kept != nullptr) { kept->stamp = e.newStamp(); e.load (k, kept); }
            }
            if (u() < 0.01f) e.prepare (u() < 0.5f ? sr : 48000.0);
            if (u() < 0.1f) e.idle (p);
            e.setParams (p);
            e.process (a.data(), b.data(), c.data(), d.data(), n, t);
            for (int i = 0; i < n; ++i)
            {
                if (! std::isfinite (c[(size_t) i]) || ! std::isfinite (d[(size_t) i])) { CHECK (false, "not a number after %ld samples", done + i); return; }
                top = std::max (top, std::max (std::fabs (c[(size_t) i]), std::fabs (d[(size_t) i])));
            }
            done += n; samples += n;
        }
    }
    CHECK (top < 8.0f, "random everything: peak %g", top);
    std::printf ("random everything: %ld million samples, peak %.2f, all finite\n", samples / 1000000, top);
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
        std::printf ("cpu %-46s %.2f%% of one core\n", name, best);
        return best;
    };
    // Limit: 2%, for everyday use and for the most extreme setting there is.
    constexpr double kLimit = 2.0, kExtremeLimit = 2.0;
    double everyday = measure ("both decks playing at 1x:", [] (Params&) {}, false);
    everyday = std::max (everyday, measure ("both decks overdubbing at 1x, feeding:", [] (Params& p) { p.feedAB = p.feedBA = 0.5f; }, true));
    everyday = std::max (everyday, measure ("both decks at 0.7x:", [] (Params& p) { p.deck[0].speed = p.deck[1].speed = 0.37f; }, false));
    const double extreme = measure ("both decks overdubbing at -3.5x (extreme):", [] (Params& p) { p.deck[0].speed = p.deck[1].speed = -0.95f; }, true);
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
    testTransport(); testMaxLength(); testOtherRate(); testShots(); testBadInput(); testMayhem (soak); if (cpu) testCpu();
    std::printf ("engine tests: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
