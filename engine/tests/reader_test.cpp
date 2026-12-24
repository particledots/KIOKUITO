// The quick tape reader (several playheads) against the exact one. Plain C++, no JUCE. Runs on every push.
//
// A program of its own on purpose: TapeReader is all in its header, and only Deck.cpp is built with the settings that make it
// fast. A test that used it inside engine_test would bring a slower copy, and the linker could give that one to the decks
// too, which would spoil the CPU measurement there.

#include <kiokuito/TapeReader.h>

#include <cmath>
#include <cstdio>
#include <vector>

using namespace kiokuito;

static float noiseAt (long i, unsigned seed) { uint32_t x = (uint32_t) i * 2654435761u + seed * 977u; x ^= x >> 15; x *= 2246822519u; x ^= x >> 13; x *= 3266489917u; x ^= x >> 16; return 0.5f * ((float) (x & 0xffffff) / 8388608.0f - 1.0f); }

int main()
{
    ChunkPool pool;
    double worst = 0.0;
    int places = 0;
    {
        Shot shot;
        std::vector<float> l (40000), r (40000);
        for (long i = 0; i < 40000; ++i) { l[(size_t) i] = noiseAt (i, 59); r[(size_t) i] = noiseAt (i, 58); }
        shot.append (l.data(), r.data(), 40000);
        shot.length = 40000;
        shot.rate = 48000.0;
        shot.stamp = 1;
        Tape tape;
        tape.take (shot, pool);
        for (double stride : { 1.0, 1.5, 1.7, 2.0, 3.48, 4.0, 8.7, 17.4 })
        {
            TapeReader exact, quick (true);
            for (int i = 0; i < 1500; ++i, ++places)
            {
                const double at = 1000.0 + 0.7137 * i * stride;
                float a, b, c, d;
                exact.read (tape, at, stride, a, b);
                quick.read (tape, at, stride, c, d);
                worst = std::max (worst, (double) std::max (std::fabs (a - c), std::fabs (b - d)));
            }
        }
        tape.clear (pool);
    }
    const bool ok = worst < 3.0e-5;
    if (! ok) std::printf ("FAIL the quick reader differs by %g\n", worst);
    std::printf ("speed of 1.5x and more, several playheads: %.0f dB from the exact reader (%d places)\n", 20.0 * std::log10 (worst + 1e-12), places);
    return ok ? 0 : 1;
}
