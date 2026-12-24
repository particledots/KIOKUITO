// Reads the tape between its samples, at any speed. Plain C++17, no JUCE.
//
// A windowed-sinc reader: eight zero crossings each side (Kaiser window). Above original speed the filter is stretched, so
// that what would fold back into the audible range is removed first (clean at 2x and 4x). Exactly on a sample at up to
// original speed the sample itself comes back, bit for bit. Each deck has its own reader (it remembers the last speed).
//
// Several playheads together use "quick" readers: at a steady speed of 1.5x or more it works the filter out once, as a
// curve for each weight, and then only follows the curves (checked against the exact ones by the engine test).

#pragma once

#include "TapeMemory.h"

#include <algorithm>
#include <cmath>

namespace kiokuito
{
    class TapeReader
    {
    public:
        static constexpr int kCrossings = 8;
        static constexpr double kMaxStride = 20.0;     // 4x with a 192 kHz loop in a 44.1 kHz project is 17.4
        static constexpr int kMost = kCrossings * 20 + 2;

        explicit TapeReader (bool quickOne = false) : quick (quickOne) { retune (1.0); }

        // How far from the read point (in frames) the reader looks at this stride.
        static int reach (double stride) { return (int) std::ceil (kCrossings * std::min (kMaxStride, std::max (1.0, stride))) + 1; }

        // The sound at 'pos' (frames from the start of the tape). 'stride' = frames moved per output sample, unsigned.
        void read (const Tape& tape, double pos, double stride, float& l, float& r)
        {
            const auto base = (int64_t) std::floor (pos + 0.5);        // the nearest frame, so the smallest distance is exact
            const double frac = pos - (double) base;                   // -0.5 .. +0.5
            if (stride <= 1.0 + 1.0e-9 && frac == 0.0)
            {
                const auto* c = tape.chunk ((int) (base >> Chunk::kShift));
                if (base < 0 || c == nullptr) { l = r = 0.0f; return; }
                l = c->ch[0][base & Chunk::kMask];
                r = c->ch[1][base & Chunk::kMask];
                return;
            }
            const double s = std::min (kMaxStride, std::max (1.0, stride));
            if (s != tuned) retune (s);

            // The weight of the frame i places from 'base' is sinc (x) * window (x), with x = (i - frac) / s.
            // sin (pi x) comes from the stored sines of i / s by the angle-difference formula, so no table is looked up.
            // (At a steady 1x, 2x or 4x the distances stay the same from sample to sample, and so do the weights.)
            const float inv = (float) (1.0 / s);
            const int lo = -half, total = 2 * half + 1;
            if (frac != lastFrac && quick && s >= 1.5 && ++steady > 64)
            {
                lastFrac = frac;
                if (! curvesReady) makeCurves (s);
                const float f = (float) frac;
                const float *a0 = curves[0], *a1 = curves[1], *a2 = curves[2], *a3 = curves[3], *a4 = curves[4], *a5 = curves[5];
                for (int k = 0; k < total; ++k) w[k] = a0[k] + f * (a1[k] + f * (a2[k] + f * (a3[k] + f * (a4[k] + f * a5[k]))));
            }
            else if (frac != lastFrac)
            {
            lastFrac = frac;
            const double f = std::fabs (frac) < 1.0e-6 ? 1.0e-6 : frac, a = kPi * f / s;
            const float ca = (float) std::cos (a), sa = (float) std::sin (a);
            const float ff = (float) f, piInv = (float) (1.0 / kPi);
            const float* si = sine + kMost + lo;
            const float* co = cosine + kMost + lo;
            for (int k = 0; k < total; ++k)
            {
                const float x = ((float) (k + lo) - ff) * inv;
                const float t = x * x * (1.0f / (kCrossings * kCrossings));
                const float win = 1.000000000f + t * (-3.740882649f + t * (6.128228327f + t * (-5.878840635f + t * (3.712447861f
                                  + t * (-1.610823637f + t * (0.457665054f + t * (-0.065455921f)))))));
                const float v = (si[k] * ca - co[k] * sa) * piInv / x * win;
                w[k] = t < 1.0f ? v : 0.0f;
            }
            }

            float sl = 0.0f, sr = 0.0f;
            const int64_t first = base + lo;
            int done = 0;
            while (done < total)
            {
                const int64_t fr = first + done;
                if (fr < 0) { done += (int) std::min<int64_t> (total - done, -fr); continue; }
                const int at = (int) (fr & Chunk::kMask), n = std::min (total - done, Chunk::kFrames - at);
                if (const auto* c = tape.chunk ((int) (fr >> Chunk::kShift)))
                {
                    const float *p = c->ch[0] + at, *q = c->ch[1] + at, *v = w + done;
                    float xl = 0.0f, xr = 0.0f;
                    for (int i = 0; i < n; ++i) { xl += p[i] * v[i]; xr += q[i] * v[i]; }
                    sl += xl;
                    sr += xr;
                }
                done += n;
            }
            l = sl * inv;
            r = sr * inv;
        }

    private:
        static constexpr double kPi = 3.14159265358979323846;
        // One weight, exactly.
        static double weightAt (double x)
        {
            const double t = x * x / (kCrossings * kCrossings);
            if (t >= 1.0) return 0.0;
            const double win = 1.0 + t * (-3.740882649 + t * (6.128228327 + t * (-5.878840635 + t * (3.712447861 + t * (-1.610823637 + t * (0.457665054 + t * (-0.065455921)))))));
            return (std::fabs (x) < 1.0e-9 ? 1.0 : std::sin (kPi * x) / (kPi * x)) * win;
        }
        // For every weight the curve (six terms) through its exact values at six places between two samples: Newton's
        // divided differences, then multiplied out.
        void makeCurves (double s)
        {
            static constexpr int N = 6;
            double at[N];
            for (int j = 0; j < N; ++j) at[j] = 0.5 * std::cos (kPi * (j + 0.5) / N);
            for (int k = 0; k < 2 * half + 1; ++k)
            {
                double d[N], c[N] {};
                for (int j = 0; j < N; ++j) d[j] = weightAt (((double) (k - half) - at[j]) / s);
                for (int j = 1; j < N; ++j) for (int i = N - 1; i >= j; --i) d[i] = (d[i] - d[i - 1]) / (at[i] - at[i - j]);
                for (int j = N - 1; j >= 0; --j)
                {
                    for (int i = N - 1; i > 0; --i) c[i] = c[i - 1] - at[j] * c[i];
                    c[0] = d[j] - at[j] * c[0];
                }
                for (int i = 0; i < N; ++i) curves[i][k] = (float) c[i];
            }
            curvesReady = true;
        }
        void retune (double s)
        {
            tuned = s;
            steady = 0;
            curvesReady = false;
            lastFrac = 9.0;
            half = std::min (kMost - 1, (int) std::ceil (kCrossings * s) + 1);
            const double c1 = std::cos (kPi / s), s1 = std::sin (kPi / s);
            double c = 1.0, sn = 0.0;
            for (int i = 0; i <= half; ++i)
            {
                cosine[kMost + i] = cosine[kMost - i] = (float) c;
                sine[kMost + i] = (float) sn;
                sine[kMost - i] = (float) -sn;
                const double next = c * c1 - sn * s1;
                sn = sn * c1 + c * s1;
                c = next;
            }
        }
        const bool quick;
        bool curvesReady = false;
        int steady = 0;              // weights worked out since the speed last changed
        float curves[6][2 * kMost + 2] {};
        double tuned = 0.0, lastFrac = 9.0;
        float w[2 * kMost + 2] {};
        int half = 0;
        float sine[2 * kMost + 1] {}, cosine[2 * kMost + 1] {};
    };
}
