// The sound of the tape, laid over what a deck plays. Plain C++17, no JUCE.
//
// Only what is HEARD of a loop (and so what the other deck is fed) goes through here: what is on the tape stays clean, so
// turning Tape down always gives the clean loop back, and bouncing from deck to deck builds the sound up.
//
//   wobble     a delay that sways: slow (wow), fast (flutter) and by chance. Both channels sway together.
//   tone       low cut, high cut, a little lift of the lows
//   drive      a soft curve. Its loss of level is made good slowly, and only as far as it lost any, so that quiet sound is
//              not turned up by it: decks that feed each other do not build up because of it.
//   dips       short losses of level, by chance
//   hiss       only while the tape moves
//
// At Tape 0% nothing is touched, to the last bit. The chance is made by a counter that starts afresh with Logic's Play, so
// two bounces are the same. The four types differ only in the numbers of tapeRecipe(): that is the one place to change
// how they sound.

#pragma once

#include "Curves.h"
#include "Params.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace kiokuito
{
    struct TapeRecipe
    {
        double wowMs = 0.0, wowHz = 1.0;             // how far the slow wobble sways to each side, and how fast
        double flutterMs = 0.0, flutterHz = 8.0;
        double lowCut = 5.0, highCut = 20000.0;      // Hz
        double lift = 0.0;                           // dB, below about 150 Hz
        double drive = 0.0;                          // 0 = a straight line
        double trim = 0.0;                           // dB, for what the cuts take away
        double hiss = 0.0;                           // level
        double dip = 0.0;                            // how much of the level goes at the deepest (0..1)
        double dipEvery = 3.0, dipLong = 0.12;       // seconds, on average
    };

    // What a type does at an amount of 0..1. At 1: the figures in the README.
    inline TapeRecipe tapeRecipe (int type, float amount)
    {
        const double a = std::min (1.0, std::max (0.0, (double) amount));
        auto cut = [a] (double from, double to) { return from * std::pow (to / from, a); };        // (even steps to the ear)
        TapeRecipe r;
        switch (type)
        {
            case TapeWobble:
                r.wowMs = 4.6 * std::pow (a, 1.3);   r.wowHz = 1.0;
                r.flutterMs = 0.05 * a;              r.flutterHz = 8.3;
                r.highCut = cut (20000.0, 14000.0);  r.lowCut = cut (5.0, 25.0);
                r.drive = 0.4 * a;
                break;
            case TapeWorn:
                r.wowMs = 0.9 * a;                   r.wowHz = 1.3;
                r.flutterMs = 0.05 * a;              r.flutterHz = 9.1;
                r.highCut = cut (20000.0, 3600.0);   r.lowCut = cut (5.0, 190.0);
                r.drive = 1.0 * a;                   r.trim = 2.0 * a;
                r.hiss = 0.0050 * std::pow (a, 1.5);
                r.dip = 0.45 * a;                    r.dipEvery = 2.2; r.dipLong = 0.14;
                break;
            case TapeBroken:
                r.wowMs = 4.0 * std::pow (a, 1.3);   r.wowHz = 2.1;
                r.flutterMs = 0.16 * a;              r.flutterHz = 10.7;
                r.highCut = cut (20000.0, 2700.0);   r.lowCut = cut (5.0, 260.0);
                r.drive = 9.0 * a * a;               r.trim = 3.0 * a;
                r.hiss = 0.0090 * std::pow (a, 1.5);
                r.dip = 0.93 * a;                    r.dipEvery = 0.9; r.dipLong = 0.13;
                break;
            default:                                 // Warm
                r.wowMs = 0.10 * a;                  r.wowHz = 0.7;
                r.highCut = cut (20000.0, 5500.0);   r.lowCut = cut (5.0, 20.0);
                r.lift = 3.5 * a;
                r.drive = 4.0 * a;
                break;
        }
        return r;
    }

    class TapeSound
    {
    public:
        void prepare (double sampleRate)
        {
            sr = sampleRate;
            slow = 1.0 - std::exp (-kEvery / (0.12 * sr));
            quick = (float) (1.0 - std::exp (-1.0 / (0.02 * sr)));
            loud = (float) (1.0 - std::exp (-1.0 / (0.15 * sr)));
            move = (float) (1.0 - std::exp (-1.0 / (0.012 * sr)));
            size = 1;
            while (size < (int) (0.03 * sr) + 2 * kTaps) size *= 2;
            for (auto& l : line) l.assign ((size_t) (size + kTaps), 0.0f);
            running = false;
            mix = 0.0f;
        }

        // Before each block. 'type' and 'amount' may jump: everything glides.
        void set (int type, float amount)
        {
            if (type == setType && amount == setAmount) return;
            setType = type;
            setAmount = amount;
            goal = tapeRecipe (type, amount);
            settled = false;
        }

        // Logic starts to play: the chance starts afresh, so that a bounce is the same each time. 'silent': nothing of the
        // deck is heard at this instant, so everything starts afresh at once; else the wobble moves over in 50 ms.
        void restart (bool silent)
        {
            if (silent)
            {
                running = setAmount > 0.0f;
                mix = running ? 1.0f : 0.0f;
                wait = 0;
                if (running) begin();
                return;
            }
            if (! running) return;
            const double was = sway;
            startMotion();
            offset = was;                            // (the wobble starts from the middle)
            offsetStep = std::fabs (was) * kEvery / (0.05 * sr);
            sway = was;
        }

        // One sample. 'moving': how fast the tape runs and how far it is faded in (0..1), for the hiss.
        // 'lead': deck A's, for deck B, which shares its wobble and dips while 'linked'.
        void process (float& l, float& r, float moving, const TapeSound* lead = nullptr, bool linked = false)
        {
            if (! running)
            {
                if (setAmount <= 0.0f) return;
                running = true;
                begin();
                wait = (int) (0.012 * sr);           // (until the delay holds sound)
            }
            if (--countdown <= 0) { countdown = kEvery; tick(); }
            sway += swayStep;
            dip += dipStep;
            const double goalShare = lead != nullptr && linked ? 1.0 : 0.0;
            if (share != goalShare) share = goalShare > share ? std::min (1.0, share + 20.0 / sr) : std::max (0.0, share - 20.0 / sr);
            double s = sway, d = dip;
            if (share > 0.0 && lead != nullptr) { s += share * (lead->sway - s); d += share * (lead->dip - d); }

            at = (at + 1) & (size - 1);
            const float in[2] = { l, r };
            for (int c = 0; c < 2; ++c)
            {
                line[c][(size_t) at] = in[c];
                if (at < kTaps) line[c][(size_t) (at + size)] = in[c];
            }
            const double back = std::min ((double) (size - kTaps), std::max (0.5 * kTaps, 0.5 * kTaps + (reach + s) * sr));
            const auto whole = (int) back;
            weights ((float) (back - whole));
            const int first = (at - whole - kTaps / 2) & (size - 1);

            hissLevel += move * ((float) now.hiss * std::min (1.0f, std::max (0.0f, moving)) - hissLevel);
            makeup += quick * (makeupGoal - makeup);
            const float level = makeup * trimG * (float) (1.0 - d);
            // Both channels at once, side by side
            const Four l1 = load (line[0].data() + first) * w[0], l2 = load (line[0].data() + first + 4) * w[1];
            const Four r1 = load (line[1].data() + first) * w[0], r2 = load (line[1].data() + first + 4) * w[1];
            const Four ls = l1 + l2, rs = r1 + r2;
            Four v { ls[0] + ls[1] + ls[2] + ls[3], rs[0] + rs[1] + rs[2] + rs[3], 0.0f, 0.0f };
            v = low.highpass (lowC, v);
            bass += bassG * (v - bass);
            v = high.lowpass (highC, v + liftG * bass);
            float power = v[0] * v[0] + v[1] * v[1], bent = power;
            if (drive >= 0.01f)
            {
                const Four u { limited (v[0]), limited (v[1]), 0.0f, 0.0f }, q = u * u;
                v = u * (27.0f + q) / ((27.0f + 9.0f * q) * drive);
                bent = v[0] * v[0] + v[1] * v[1];
            }
            last += lastG * (v - last);
            v = last * level;
            if (hissLevel > 1.0e-8f)
            {
                const float n = noise();
                hissState += 0.5f * (Four { 1.7f * n, 1.7f * noise(), 0.0f, 0.0f } - hissState);
                v += hissLevel * hissState;
            }
            const float wet[2] = { tapeLimit (0.0f, v[0]), tapeLimit (0.0f, v[1]) };
            powerIn  += loud * (power - powerIn);
            powerOut += loud * (bent - powerOut);

            l += mix * (wet[0] - l);
            r += mix * (wet[1] - r);
            if (wait > 0) --wait;
            else
            {
                const float step = (float) (50.0 / sr);
                mix = setAmount > 0.0f ? std::min (1.0f, mix + step) : std::max (0.0f, mix - step);
                if (mix <= 0.0f) running = false;
            }
        }

    private:
        static constexpr int kTaps = 8, kEvery = 16;
        static constexpr double kTwoPi = 6.283185307179586;

        // Four numbers worked on together (GCC and Clang): here the two channels, or four neighbouring samples
        typedef float Four __attribute__ ((vector_size (16)));
        static Four load (const float* p) { Four f; std::memcpy (&f, p, sizeof f); return f; }

        // Two poles, for the cuts
        struct Coeff { float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f, k = 1.4142f; };
        struct Filter
        {
            Four s1 {}, s2 {}, band {}, lowest {};
            void run (const Coeff& c, Four x)
            {
                const Four v3 = x - s2;
                band = c.a1 * s1 + c.a2 * v3;
                lowest = s2 + c.a2 * s1 + c.a3 * v3;
                s1 = 2.0f * band - s1 + 1.0e-20f;
                s2 = 2.0f * lowest - s2 + 1.0e-20f;
            }
            Four lowpass (const Coeff& c, Four x)  { run (c, x); return lowest; }
            Four highpass (const Coeff& c, Four x) { run (c, x); return x - c.k * band - lowest; }
        };
        Coeff coeff (double hz) const
        {
            const auto g = (float) std::tan (0.5 * kTwoPi * std::min (hz, 0.45 * sr) / sr);
            Coeff c;
            c.a1 = 1.0f / (1.0f + g * (g + c.k));
            c.a2 = g * c.a1;
            c.a3 = g * c.a2;
            return c;
        }

        void begin()
        {
            for (auto& l : line) std::fill (l.begin(), l.end(), 0.0f);
            low = high = Filter();
            bass = last = hissState = Four {};
            powerIn = powerOut = hissLevel = 0.0f;
            makeup = makeupGoal = 1.0f;
            now = goal;
            tone();
            startMotion();
            sway = dip = 0.0;
        }
        void startMotion()
        {
            phase[0] = phase[1] = phase[2] = 0.0;
            wander = wander1 = wanderGoal = offset = 0.0;
            wanderLeft = dipLeft = countdown = 0;
            dipTotal = 1;
            random = 0x9e3779b9u;
            hissRandom = 7u;
            untilDip = 0.6 * now.dipEvery;
        }
        float chance() { random ^= random << 13; random ^= random >> 17; random ^= random << 5; return (float) (random >> 8) / 16777216.0f; }
        float noise()  { hissRandom = hissRandom * 1664525u + 1013904223u; return (float) (hissRandom >> 8) / 8388608.0f - 1.0f; }

        // Every 16 samples: the settings glide to where they are wanted, and the next piece of wobble and dip
        void tick()
        {
            if (! settled)
            {
                settled = true;
                auto to = [this] (double& v, double t)
                {
                    v += slow * (t - v);
                    if (std::fabs (t - v) < 1.0e-5 * std::fabs (t) + 1.0e-9) v = t; else settled = false;
                };
                to (now.wowMs, goal.wowMs);   to (now.wowHz, goal.wowHz);     to (now.flutterMs, goal.flutterMs); to (now.flutterHz, goal.flutterHz);
                to (now.lowCut, goal.lowCut); to (now.highCut, goal.highCut); to (now.lift, goal.lift);           to (now.drive, goal.drive);
                to (now.trim, goal.trim);
                to (now.hiss, goal.hiss);     to (now.dip, goal.dip);
                now.dipEvery = goal.dipEvery;
                now.dipLong = goal.dipLong;
                tone();
            }
            // The curve's loss, made good. Quiet sound loses nothing, so its level stays what it was.
            makeupGoal = powerOut > 1.0e-9f ? std::min (6.0f, std::max (1.0f, std::sqrt (powerIn / powerOut))) : 1.0f;

            const double dt = kEvery / sr;
            const double f[3] = { now.wowHz, now.wowHz * 0.618, now.flutterHz };
            for (int k = 0; k < 3; ++k) { phase[k] += kTwoPi * f[k] * dt; if (phase[k] >= kTwoPi) phase[k] -= kTwoPi; }
            if ((wanderLeft -= dt) <= 0.0) { wanderGoal = 2.0 * chance() - 1.0; wanderLeft = (0.25 + 0.6 * chance()) / std::max (0.3, now.wowHz); }
            const double g = std::min (1.0, 9.0 * now.wowHz * dt);
            wander1 += g * (wanderGoal - wander1);
            wander += g * (wander1 - wander);
            if (offset != 0.0) offset = offset > 0.0 ? std::max (0.0, offset - offsetStep) : std::min (0.0, offset + offsetStep);
            const double wow = 0.60 * std::sin (phase[0]) + 0.22 * std::sin (phase[1]) + 0.18 * wander;
            swayStep = (0.001 * (now.wowMs * wow + now.flutterMs * std::sin (phase[2])) + offset - sway) / kEvery;

            if ((dipLeft -= dt) <= 0.0 && (untilDip -= dt) <= 0.0)
            {
                dipTotal = dipLeft = now.dipLong * (0.4 + 1.2 * chance());
                dipDepth = 0.35 + 0.65 * chance();
                untilDip = now.dipEvery * (0.35 + 1.3 * chance());
            }
            double wanted = 0.0;
            if (dipLeft > 0.0) { const double s = std::sin (0.5 * kTwoPi * dipLeft / dipTotal); wanted = now.dip * dipDepth * s * s; }
            dipStep = std::min (0.03, std::max (-0.03, wanted - dip)) / kEvery;      // (also when it all starts afresh: no jump)
        }
        void tone()
        {
            lowC = coeff (now.lowCut);
            highC = coeff (now.highCut);
            bassG = (float) (1.0 - std::exp (-kTwoPi * 130.0 / sr));
            lastG = (float) (1.0 - std::exp (-kTwoPi * 2.5 * now.highCut / sr));     // (takes the edge off what the curve adds)
            liftG = (float) (std::pow (10.0, now.lift / 20.0) - 1.0);
            drive = (float) now.drive;
            trimG = (float) std::pow (10.0, now.trim / 20.0);
            reach = 0.001 * (now.wowMs + now.flutterMs);
        }
        // A soft curve, straight through the middle: tanh (d x) / d, the tanh as a fraction (close enough, and quick)
        float limited (float x) const { return std::min (3.0f, std::max (-3.0f, drive * x)); }

        // The sound between two samples: a short windowed sinc, from a table. The weights run with time: the oldest first.
        void weights (float part)
        {
            const auto& t = rows;
            const float p = part * (float) kRows;
            const int row = std::min (kRows - 1, (int) p);
            const float f = p - (float) row;
            for (int k = 0; k < 2; ++k)
            {
                const Four a = load (t.v[row] + 4 * k), b = load (t.v[row + 1] + 4 * k);
                w[k] = a + f * (b - a);
            }
        }
        static constexpr int kRows = 256;
        struct Table
        {
            float v[kRows + 1][kTaps];
            Table()
            {
                for (int r = 0; r <= kRows; ++r)
                {
                    double sum = 0.0, x[kTaps];
                    for (int k = 0; k < kTaps; ++k)
                    {
                        const double d = (double) (k - kTaps / 2) + (double) r / kRows, h = d / (0.5 * kTaps);
                        const double win = std::fabs (h) < 1.0 ? std::pow (std::cos (0.25 * kTwoPi * h), 1.4) : 0.0;
                        x[k] = (std::fabs (d) < 1.0e-9 ? 1.0 : std::sin (0.5 * kTwoPi * d) / (0.5 * kTwoPi * d)) * win;
                        sum += x[k];
                    }
                    for (int k = 0; k < kTaps; ++k) v[r][k] = (float) (x[k] / sum);
                }
            }
        };
        static const Table& table() { static const Table t; return t; }
        const Table& rows = table();

        double sr = 48000.0, slow = 0.01;
        float quick = 0.001f, loud = 0.001f, move = 0.001f;
        int setType = -1;
        float setAmount = 0.0f, mix = 0.0f;
        bool running = false, settled = false;
        int wait = 0;
        TapeRecipe goal, now;

        std::vector<float> line[2];
        int size = 1, at = 0, countdown = 0;
        Four w[2] {};
        Filter low, high;
        Coeff lowC, highC;
        Four bass {}, last {}, hissState {};
        float bassG = 0.0f, lastG = 1.0f, liftG = 0.0f, trimG = 1.0f, drive = 0.0f;
        float powerIn = 0.0f, powerOut = 0.0f, makeup = 1.0f, makeupGoal = 1.0f;
        float hissLevel = 0.0f;
        uint32_t random = 1u, hissRandom = 7u;

        double phase[3] {}, wander = 0.0, wander1 = 0.0, wanderGoal = 0.0, wanderLeft = 0.0;
        double untilDip = 0.0, dipLeft = 0.0, dipTotal = 1.0, dipDepth = 0.0;
        double sway = 0.0, swayStep = 0.0, dip = 0.0, dipStep = 0.0, reach = 0.0, offset = 0.0, offsetStep = 0.0, share = 0.0;
    };
}
