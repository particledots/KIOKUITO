// What the knobs mean: speed, length, levels, crossfaders. Shared by the sound, the panel's read-outs and Logic's
// read-outs, so they always agree. Plain C++17, no JUCE. The Steps list is the one of Phenome-Eon's Pitch Snap.

#pragma once

#include "Params.h"

#include <algorithm>
#include <cmath>

namespace kiokuito
{
    // ---- speed ----
    // Knob -1..+1. Middle = stopped. Each half: a quarter of the way = half speed, half way = original, three quarters =
    // double, the end = four times. Below half speed it brakes evenly to a stop. Left of the middle plays backwards.
    // Close to a landmark (stop, 0.5x, 1x, 2x, 4x) the knob settles exactly on it, so original speed is easy to find.
    inline constexpr float kNotchWidth = 0.008f;

    inline float speedFromKnob (float knob, int snap)
    {
        const float x = std::isfinite (knob) ? std::min (1.0f, std::max (-1.0f, knob)) : 0.0f;
        const float sign = x < 0.0f ? -1.0f : 1.0f;
        float d = std::fabs (x);
        if (d < kNotchWidth) return 0.0f;
        for (float notch : { 0.25f, 0.5f, 0.75f, 1.0f })
            if (std::fabs (d - notch) < kNotchWidth) d = notch;

        float rate = d >= 0.25f ? std::exp2 ((d - 0.5f) * 4.0f) : 2.0f * d;
        if (snap == SnapOff) return sign * rate;

        if (snap == SnapOctaves)
        {
            if (d < 0.125f) return 0.0f;                                  // stopped, 0.5, 1, 2 or 4
            return sign * std::exp2 (std::round (std::log2 (std::max (0.5f, rate))));
        }
        const float st = 12.0f * std::log2 (rate);
        if (st < -36.0f) return sign * rate;                              // braking to a stop stays smooth
        if (snap == SnapSemitones) return sign * std::exp2 (std::round (st) / 12.0f);
        float best = 0.0f;                                                // Steps: octaves and fifths
        for (float s : { -36.0f, -31.0f, -24.0f, -19.0f, -12.0f, -7.0f, 0.0f, 7.0f, 12.0f, 19.0f, 24.0f })
            if (std::fabs (st - s) < std::fabs (st - best)) best = s;
        return sign * std::exp2 (best / 12.0f);
    }

    // Which of the nine landmarks (-4 -2 -1 -0.5 0 0.5 1 2 4) a speed is on, or -1.
    inline int speedNotch (float rate)
    {
        const float marks[9] = { -4.0f, -2.0f, -1.0f, -0.5f, 0.0f, 0.5f, 1.0f, 2.0f, 4.0f };
        for (int i = 0; i < 9; ++i)
            if (std::fabs (rate - marks[i]) < 0.0005f) return i;
        return -1;
    }

    // ---- notes ----
    // What a note makes of a speed: the root note leaves it alone, others move it by their semitones. What would be faster
    // than the tape can run (4x) is played in a lower octave, so it stays in tune. note < 0: no note.
    inline float speedWithNote (float speed, int note, int root)
    {
        if (note < 0) return speed;
        double r = (double) speed * std::exp2 ((note - root) / 12.0);
        while (std::fabs (r) > 4.0001) r *= 0.5;
        return (float) r;
    }

    // ---- slew ----
    // How long a change of speed takes: at once at the bottom, then 10 ms to 5 s.
    inline double slewSeconds (float knob)
    {
        const double k = std::min (1.0, std::max (0.0, (double) knob));
        return k <= 0.0 ? 0.0 : 0.01 * std::pow (500.0, k);
    }

    // ---- quantise ----
    // The Quantise menu: how many equal parts the loop is divided into (0 = off).
    inline int quantiseParts (int entry)
    {
        const int parts[11] = { 0, 2, 3, 4, 6, 8, 12, 16, 24, 32, 64 };
        return entry >= 0 && entry < 11 ? parts[entry] : 0;
    }

    // ---- length ----
    // How much of a loop of 'total' seconds plays: from 1 ms to all of it. Finer near the bottom.
    inline constexpr double kShortestSeconds = 0.001;
    inline double lengthSeconds (float knob, double total)
    {
        const double k = std::min (1.0, std::max (0.0, (double) knob));
        if (k >= 0.9995 || total <= kShortestSeconds) return total;
        return kShortestSeconds + (total - kShortestSeconds) * k * k * k;
    }

    // ---- levels ----
    // Input: silent at the bottom, 0 dB exactly in the middle, +12 dB at the top.
    inline float inputGain (float knob)
    {
        const float k = std::min (1.0f, std::max (0.0f, knob));
        if (std::fabs (k - 0.5f) < 0.004f) return 1.0f;
        if (k < 0.5f) return 4.0f * k * k;
        return std::exp2 ((k - 0.5f) * 2.0f * 1.9931569f);                // 10^(12/20)
    }
    inline float outputGain (float knob)
    {
        const float k = std::min (1.0f, std::max (0.0f, knob));
        return k >= 0.9995f ? 1.0f : k * k;
    }
    // A crossfader's gain for deck 0 (A) or 1 (B): both full in the middle, the far deck fades as it moves away.
    inline float crossGain (float fader, int deck)
    {
        const float f = std::min (1.0f, std::max (-1.0f, fader));
        const float away = deck == 0 ? f : -f;
        if (away <= 0.0f) return 1.0f;
        return away >= 0.9995f ? 0.0f : std::cos (away * 1.57079633f);
    }

    // What is written to the tape never passes full scale, however many layers pile up. A layer that adds nothing leaves
    // the old sound exactly as it was, so Dub level 100% loses nothing.
    inline float tapeLimit (float old, float sum)
    {
        const float a = std::fabs (sum);
        const float knee = std::min (0.98f, std::max (0.9f, std::fabs (old)));
        if (! (a > knee)) return std::isfinite (sum) ? sum : 0.0f;
        if (std::fabs (sum) <= std::fabs (old)) return sum;
        const float room = 1.0f - knee;
        const float u = (a - knee) / room, y = u < 1.0e6f ? knee + room * u / (1.0f + u) : 1.0f;
        return std::isfinite (sum) ? (sum < 0.0f ? -y : y) : 0.0f;
    }
}
