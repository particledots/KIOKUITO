// Logic's musical grid: where the next 1/16, 1/4, bar, 4 bars ... line is. Plain C++17, no JUCE.
//
// Everything is counted in quarter notes from the start of the song, as Logic tells it. Lines within a bar start afresh at
// every bar line; lines of several bars are counted from bar 1 as if the time signature had always been the present one.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace kiokuito
{
    // What Logic says about the song at the first sample of a block.
    struct Transport
    {
        bool known = false, playing = false;
        int64_t position = -1;       // samples into the song, -1 = not told
        bool musical = false;        // the three below are known
        double quarters = 0.0;       // the place in the song, in quarter notes
        double perMinute = 120.0;    // the tempo
        double barStart = 0.0;       // where the present bar began, in quarter notes
        double barLength = 4.0;      // how long a bar is, in quarter notes
    };

    // The menus Rec sync and Retrig every: Off, 1/16, 1/8, 1/4, 1/2, 1 bar, 2, 4, 8 bars
    inline double gridStep (int entry) { return entry >= 1 && entry <= 4 ? 0.125 * (double) (1 << entry) : 0.0; }
    inline int gridBars (int entry)    { return entry >= 5 && entry <= 8 ? 1 << (entry - 5) : 0; }

    // The first line of a grid after 'from' (never 'from' itself).
    inline double nextLine (int entry, double from, double barStart, double barLength)
    {
        const double bar = barLength > 0.01 ? barLength : 4.0;
        const double inBars = std::floor ((from - barStart) / bar);
        if (const int n = gridBars (entry); n > 0)
        {
            const double number = std::round (barStart / bar);               // the present bar, counted from the start (0 = bar 1)
            double m = (std::floor ((number + inBars) / n) + 1.0) * n;
            double q = barStart + (m - number) * bar;
            while (q <= from) { m += n; q = barStart + (m - number) * bar; }
            return q;
        }
        const double step = gridStep (entry);
        if (step <= 0.0) return 1.0e300;
        const double base = barStart + inBars * bar, end = base + bar;
        double q = base + (std::floor ((from - base) / step) + 1.0) * step;
        while (q <= from) q += step;
        return q > end - 1.0e-6 && end > from ? end : q;
    }

    // Tells on which samples of a block a grid has its lines. Follows Logic's position from block to block, so that a line is
    // never missed nor counted twice, whatever the block size; a jump in the song (start, cycle) starts it afresh.
    class GridWatch
    {
    public:
        void reset() { rolling = false; }
        void begin (int menuEntry, const Transport& t, double sampleRate, int samples)
        {
            entry = menuEntry;
            next = -1;
            if (entry <= 0 || ! t.musical || ! t.playing || samples <= 0) { rolling = false; return; }
            perSample = t.perMinute / 60.0 / sampleRate;
            if (! (perSample > 0.0) || ! std::isfinite (t.quarters)) { rolling = false; return; }
            start = t.quarters;
            barStart = t.barStart;
            barLength = t.barLength;
            count = samples;
            const double slack = 0.001 * sampleRate * perSample;             // 1 ms
            if (! rolling || std::fabs (start - expected) > slack) done = start - slack;
            done = std::max (done, start - 4.0 * perSample);                 // (after another menu entry was chosen)
            rolling = true;
            expected = start + count * perSample;
            find();
        }
        // True when sample i of the block is on a line. Call for every i in turn.
        bool hit (int i)
        {
            ++since;
            if (i != next) return false;
            done = std::max (done, line);
            find();
            if (since < 200) return false;                                   // the same line, seen again across a jump
            since = 0;
            return true;
        }
    private:
        void find()
        {
            line = nextLine (entry, done, barStart, barLength);
            const double at = (line - start) / perSample;
            next = at < (double) count - 0.5 ? (int) std::lround (std::max (0.0, at)) : -1;
        }
        int entry = 0, next = -1, count = 0;
        long since = 1000000;
        bool rolling = false;
        double perSample = 1.0, start = 0.0, barStart = 0.0, barLength = 4.0, done = 0.0, expected = 0.0, line = 0.0;
    };
}
