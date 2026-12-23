// Loop files: ordinary WAV files. Plain C++17, no JUCE.
//
//   Written: 24-bit stereo at the loop's own sample rate, exactly as long as the loop, so it can be dropped into any
//   program. A small extra part named "kiok", which other programs skip, holds the loop's own number (to find the file
//   again when it was moved or renamed) and the quarter of a second recorded past the end (for the join).
//   Read: 8, 16, 24 or 32-bit whole numbers or 32 / 64-bit float, any sample rate, mono or more channels (the first two
//   are used). The reading of the WAV format follows Phenome-Eon's ReelFile, here a piece at a time.

#pragma once

#include "TapeMemory.h"

#include <string>

namespace kiokuito::files
{
    struct Info
    {
        uint64_t id = 0;             // 0: not one of ours
        double rate = 0.0;
        int64_t frames = 0;
        bool cut = false;            // longer than 'longestSeconds': only the first part was read
    };

    // Bytes a loop takes as a file.
    uint64_t sizeOf (const Shot&);
    // Writes under a temporary name in the same folder and renames when complete. Never replaces a file: when 'path' is
    // taken, " 2", " 3" ... is added and 'path' says so. False, with a sentence, if anything goes wrong (nothing is left behind).
    bool write (std::string& path, const Shot& shot, uint64_t id, std::string& why);
    bool read (const std::string& path, Shot& shot, Info& info, double longestSeconds, std::string& why);
    // Just the loop's number (0 if the file is not ours or cannot be read).
    uint64_t readId (const std::string& path);
}
