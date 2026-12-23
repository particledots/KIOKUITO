// Proves that a project made with 0.1.0 sounds the same: today's engine, with every newer control at its default, runs beside
// the engine of 0.1.0 itself (fetched from this repo's history by the build workflow) through the same random use of every
// 0.1.0 control, and what comes out is compared sample by sample.
//
// Built from this file twice: once against the old engine (-DKIOKUITO_OLD -Dkiokuito=kiokuito_old), once against today's.
//   compare_test [seconds for each round]

#include <kiokuito/Engine.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

// One round: the same seed gives the same sequence of settings, buttons and sound.
#ifdef KIOKUITO_OLD
 #define ROUND roundOld
#else
 #define ROUND roundNew
#endif

std::vector<float> ROUND (unsigned seed, double sr, double seconds)
{
    using namespace kiokuito;
    std::mt19937 g (seed);
    auto u = [&g] { return (float) (g() >> 8) / 16777216.0f; };
    Engine e;
    e.prepare (sr);
    Params p;
    Transport t;
    t.known = t.playing = true;
    std::vector<float> a (2048), b (2048), c (2048), d (2048), all;
    std::shared_ptr<Shot> kept;
    double phase = 0.0;
    const long total = (long) (sr * seconds);
    for (long done = 0; done < total;)
    {
        const int n = 1 + (int) (u() * u() * 2000.0f);
        for (int i = 0; i < n; ++i)
        {
            phase += 0.02 + 0.015 * std::sin ((double) (done + i) * 0.0001);
            a[(size_t) i] = 0.3f * (float) std::sin (phase) + 0.1f * (u() - 0.5f);
            b[(size_t) i] = 0.3f * (float) std::sin (phase * 1.5);
        }
        for (auto& k : p.deck)
        {
            if (u() < 0.03f) k.rec = ! k.rec;
            if (u() < 0.02f) k.recStyle = (int) (u() * 1.99f);
            if (u() < 0.05f) k.speed = u() < 0.4f ? 0.5f : 2.0f * u() - 1.0f;
            if (u() < 0.02f) k.snap = (int) (u() * 3.99f);
            if (u() < 0.05f) k.start = u() < 0.4f ? 0.0f : u();
            if (u() < 0.05f) k.length = u() < 0.4f ? 1.0f : u();
            if (u() < 0.04f) k.fadeMs = 1.0f + 249.0f * u();
            if (u() < 0.03f) k.inLevel = u();
            if (u() < 0.03f) k.dub = u();
            if (u() < 0.03f) k.outLevel = u();
        }
        if (u() < 0.03f) p.auxIn = 2.0f * u() - 1.0f;
        if (u() < 0.03f) p.auxOut = 2.0f * u() - 1.0f;
        if (u() < 0.03f) p.feedAB = u();
        if (u() < 0.03f) p.feedBA = 0.7f * u();
        if (u() < 0.01f) p.link = ! p.link;
        if (u() < 0.01f) p.onPlay = u() < 0.5f ? 0 : 1;
        if (u() < 0.02f) t.playing = ! t.playing;
        for (int k = 0; k < 2; ++k)
        {
            if (u() < 0.03f) e.press (k, BtnRetrig);
            if (u() < 0.005f) e.press (k, BtnErase);
            if (u() < 0.02f) e.press (k, BtnUndo);
            if (u() < 0.02f) e.drag (k, u() < 0.4f, 6.0f * (u() - 0.5f));
            if (u() < 0.003f) if (auto s = e.snapshot (k)) kept = s;
            if (u() < 0.003f && kept != nullptr) { kept->stamp = e.newStamp(); e.load (k, kept); }
        }
        e.setParams (p);
        e.process (a.data(), b.data(), c.data(), d.data(), n, t);
        for (int i = 0; i < n; ++i) { all.push_back (c[(size_t) i]); all.push_back (d[(size_t) i]); }
        for (int k = 0; k < 2; ++k) { all.push_back ((float) e.view (k).headSeconds.load()); all.push_back ((float) e.view (k).state.load()); }
        done += n;
    }
    return all;
}

#ifndef KIOKUITO_OLD
std::vector<float> roundOld (unsigned seed, double sr, double seconds);

int main (int argc, char** argv)
{
    const double seconds = argc > 1 ? std::atof (argv[1]) : 40.0;
    int rounds = 0, failed = 0;
    double worst = 0.0, loudest = 0.0;
    long samples = 0, equal = 0;
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        for (unsigned seed = 1; seed <= 8; ++seed)
        {
            const auto was = roundOld (seed, sr, seconds), now = roundNew (seed, sr, seconds);
            double off = was.size() == now.size() ? 0.0 : 1.0e9;
            for (size_t i = 0; i < std::min (was.size(), now.size()); ++i)
            {
                off = std::max (off, (double) std::fabs (was[i] - now[i]));
                loudest = std::max (loudest, (double) std::fabs (was[i]));
                equal += was[i] == now[i] ? 1 : 0;
            }
            samples += (long) was.size();
            if (off > 1.0e-4) { std::printf ("FAIL seed %u at %g Hz: differs by %g\n", seed, sr, off); ++failed; }
            worst = std::max (worst, off);
            ++rounds;
        }
    std::printf ("compare tests: %d rounds against the engine of 0.1.0, %ld million values, %.2f%% the same to the last bit, largest difference %.2g; %d failed\n",
                 rounds, samples / 1000000, 100.0 * (double) equal / (double) samples, worst, failed);
    return failed == 0 ? 0 : 1;
}
#endif
