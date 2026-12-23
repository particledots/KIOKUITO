#include <kiokuito/LoopFile.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <new>

#include <fcntl.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace kiokuito::files
{

namespace
{
    struct Closer { void operator() (std::FILE* f) const { if (f != nullptr) std::fclose (f); } };
    using File = std::unique_ptr<std::FILE, Closer>;

    uint32_t rd32 (const uint8_t* p) { return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24); }
    uint16_t rd16 (const uint8_t* p) { return (uint16_t) (p[0] | (p[1] << 8)); }
    uint64_t rd64 (const uint8_t* p) { return (uint64_t) rd32 (p) | ((uint64_t) rd32 (p + 4) << 32); }
    void wr32 (std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back ((uint8_t) (x >> (8 * i))); }
    void wr16 (std::vector<uint8_t>& v, uint16_t x) { v.push_back ((uint8_t) x); v.push_back ((uint8_t) (x >> 8)); }
    void tag (std::vector<uint8_t>& v, const char* t) { for (int i = 0; i < 4; ++i) v.push_back ((uint8_t) t[i]); }

    constexpr uint32_t kOurHeader = 4 + 8 + 4;             // version, number, tail frames

    void pack (const Shot& s, int64_t from, int n, std::vector<uint8_t>& out)
    {
        out.resize ((size_t) n * 6);
        uint8_t* o = out.data();
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < 2; ++c)
            {
                const float x = s.get (c, from + i);
                const double y = std::isfinite (x) ? std::round ((double) x * 8388608.0) : 0.0;
                const auto v = (int32_t) std::min (8388607.0, std::max (-8388608.0, y));
                *o++ = (uint8_t) v; *o++ = (uint8_t) (v >> 8); *o++ = (uint8_t) (v >> 16);
            }
    }
}

uint64_t sizeOf (const Shot& s) { return 52 + kOurHeader + (uint64_t) (s.length + s.tail) * 6; }

bool write (std::string& path, const Shot& s, uint64_t id, std::string& why)
{
    std::error_code ec;
    const fs::path wanted (path);
    fs::create_directories (wanted.parent_path(), ec);
    if (! fs::is_directory (wanted.parent_path(), ec)) { why = "the loop folder can't be reached"; return false; }

    // Claim a name nobody has: the file is made only if there is none (also safe between several copies of the plugin).
    fs::path final_ = wanted;
    for (int k = 2;; ++k)
    {
        const int fd = ::open (final_.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0644);
        if (fd >= 0) { ::close (fd); break; }
        if (errno != EEXIST || k > 999) { why = "the loop folder can't be written to"; return false; }
        final_ = wanted.parent_path() / (wanted.stem().string() + " " + std::to_string (k) + wanted.extension().string());
    }
    fs::path temp = final_;
    temp += ".part";

    const auto rate = (uint32_t) std::llround (s.rate);
    const auto tail = (uint32_t) std::max (0, s.tail);
    const uint32_t ours = kOurHeader + tail * 6, data = (uint32_t) (s.length * 6);
    std::vector<uint8_t> h;
    tag (h, "RIFF"); wr32 (h, 4 + (8 + 16) + (8 + ours) + (8 + data)); tag (h, "WAVE");
    tag (h, "fmt "); wr32 (h, 16);
    wr16 (h, 1); wr16 (h, 2); wr32 (h, rate); wr32 (h, rate * 6); wr16 (h, 6); wr16 (h, 24);
    tag (h, "kiok"); wr32 (h, ours); wr32 (h, 1); wr32 (h, (uint32_t) id); wr32 (h, (uint32_t) (id >> 32)); wr32 (h, tail);

    bool ok = false;
    {
        File f (std::fopen (temp.c_str(), "wb"));
        ok = f != nullptr;
        std::vector<uint8_t> b;
        auto put = [&] (const std::vector<uint8_t>& v) { ok = ok && std::fwrite (v.data(), 1, v.size(), f.get()) == v.size(); };
        auto frames = [&] (int64_t from, int64_t count)
        {
            for (int64_t i = 0; ok && i < count; i += 8192) { pack (s, from + i, (int) std::min<int64_t> (8192, count - i), b); put (b); }
        };
        if (ok) put (h);
        frames (s.length, tail);
        h.clear(); tag (h, "data"); wr32 (h, data);
        put (h);
        frames (0, s.length);
        if (ok) ok = std::fflush (f.get()) == 0 && ::fsync (fileno (f.get())) == 0;
    }
    if (ok) { fs::rename (temp, final_, ec); ok = ! ec; }
    if (! ok)
    {
        fs::remove (temp, ec);
        fs::remove (final_, ec);
        why = "the disk is full or was disconnected";
        return false;
    }
    path = final_.string();
    return true;
}

namespace
{
    struct Layout
    {
        int format = 0, channels = 0, bits = 0;
        uint32_t rate = 0;
        long long dataAt = -1, dataBytes = 0, oursAt = -1;
        uint32_t oursBytes = 0;
        uint64_t id = 0;
        uint32_t tail = 0;
    };

    bool scan (std::FILE* f, Layout& L, bool untilOurs)
    {
        uint8_t b[40];
        if (::fseeko (f, 0, SEEK_END) != 0) return false;
        const long long size = ::ftello (f);
        std::rewind (f);
        if (std::fread (b, 1, 12, f) != 12 || std::memcmp (b, "RIFF", 4) != 0 || std::memcmp (b + 8, "WAVE", 4) != 0) return false;
        long long pos = 12;
        while (pos + 8 <= size)
        {
            if (::fseeko (f, pos, SEEK_SET) != 0 || std::fread (b, 1, 8, f) != 8) break;
            const long long len = rd32 (b + 4), body = pos + 8, room = size - body;
            if (std::memcmp (b, "fmt ", 4) == 0 && len >= 16)
            {
                uint8_t q[40] {};
                const auto n = (size_t) std::min<long long> (len, 40);
                if (std::fread (q, 1, n, f) != n) break;
                L.format = rd16 (q); L.channels = rd16 (q + 2); L.rate = rd32 (q + 4); L.bits = rd16 (q + 14);
                if (L.format == 0xFFFE && len >= 26) L.format = rd16 (q + 24);
            }
            else if (std::memcmp (b, "kiok", 4) == 0 && len >= (long long) kOurHeader && len <= room)
            {
                uint8_t q[kOurHeader];
                if (std::fread (q, 1, kOurHeader, f) != kOurHeader) break;
                L.id = rd64 (q + 4);
                L.tail = std::min (rd32 (q + 12), (uint32_t) ((len - kOurHeader) / 6));
                L.oursAt = body + kOurHeader;
                if (untilOurs) return true;
            }
            else if (std::memcmp (b, "data", 4) == 0 && L.dataAt < 0)
            {
                L.dataAt = body;
                L.dataBytes = std::min (len, room);
                if (untilOurs) return true;
            }
            if (len > room) break;
            pos = body + len + (len & 1);
        }
        return L.dataAt >= 0 && L.channels > 0;
    }

    float sample (const uint8_t* p, int format, int bits)
    {
        float x = 0.0f;
        if (format == 3)
        {
            if (bits == 32) std::memcpy (&x, p, 4);
            else { double d; std::memcpy (&d, p, 8); x = (float) d; }
        }
        else if (bits == 8)  x = (float) ((int) p[0] - 128) / 128.0f;
        else if (bits == 16) x = (float) (int16_t) rd16 (p) / 32768.0f;
        else if (bits == 24) x = (float) ((double) (int32_t) ((uint32_t) p[0] << 8 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 24) / 2147483648.0);
        else                 x = (float) ((double) (int32_t) rd32 (p) / 2147483648.0);
        return std::isfinite (x) ? x : 0.0f;
    }
}

uint64_t readId (const std::string& path)
{
    File f (std::fopen (path.c_str(), "rb"));
    Layout L;
    if (f != nullptr) scan (f.get(), L, true);
    return L.id;
}

bool read (const std::string& path, Shot& s, Info& info, double longest, std::string& why)
{
    File f (std::fopen (path.c_str(), "rb"));
    if (f == nullptr) { why = "the file can't be opened"; return false; }
    Layout L;
    if (! scan (f.get(), L, false)) { why = "that is not a WAV file with sound in it"; return false; }
    const bool known = (L.format == 1 && (L.bits == 8 || L.bits == 16 || L.bits == 24 || L.bits == 32)) || (L.format == 3 && (L.bits == 32 || L.bits == 64));
    if (! known || L.rate < 1000 || L.rate > 400000) { why = "that kind of WAV file can't be read (use 16, 24 or 32 bit)"; return false; }

    const int bytes = L.bits / 8, frame = bytes * L.channels;
    int64_t frames = L.dataBytes / frame;
    const auto longestFrames = (int64_t) std::min (longest * (double) L.rate, (double) Tape::kMaxChunks * Chunk::kFrames - (double) L.rate);
    info.cut = frames > longestFrames;
    frames = std::min (frames, longestFrames);
    if (frames < 64) { why = "the file is too short to be a loop"; return false; }

    std::vector<uint8_t> raw;
    std::vector<float> l, r;
    auto take = [&] (long long at, int64_t count, int fmt, int bits, int chans) -> bool
    {
        const int by = bits / 8, fr = by * chans;
        if (::fseeko (f.get(), at, SEEK_SET) != 0) return false;
        for (int64_t done = 0; done < count;)
        {
            const int n = (int) std::min<int64_t> (8192, count - done);
            raw.resize ((size_t) (n * fr)); l.resize ((size_t) n); r.resize ((size_t) n);
            if (std::fread (raw.data(), 1, raw.size(), f.get()) != raw.size()) return false;
            for (int i = 0; i < n; ++i)
            {
                l[(size_t) i] = sample (raw.data() + i * fr, fmt, bits);
                r[(size_t) i] = chans > 1 ? sample (raw.data() + i * fr + by, fmt, bits) : l[(size_t) i];
            }
            s.append (l.data(), r.data(), n);
            done += n;
        }
        return true;
    };
    try
    {
        if (! take (L.dataAt, frames, L.format, L.bits, L.channels)) { why = "the file could not be read to its end"; return false; }
        s.length = frames;
        s.rate = (double) L.rate;
        const bool ourTail = L.id != 0 && ! info.cut && L.tail >= 210 && L.format == 1 && L.bits == 24 && L.channels == 2;
        if (ourTail)
        {
            if (! take (L.oursAt, L.tail, 1, 24, 2)) { why = "the file could not be read to its end"; return false; }
            s.tail = (int) L.tail;
        }
        else
        {
            // No recorded tail: run back over the end of the loop, so the join fades from something that carries on smoothly.
            const int n = (int) std::max<int64_t> (400, std::min<int64_t> (frames, L.rate / 4));
            l.resize ((size_t) n); r.resize ((size_t) n);
            for (int i = 0; i < n; ++i)
            {
                const auto from = frames - 1 - std::min<int64_t> (i, frames - 1);
                l[(size_t) i] = s.get (0, from);
                r[(size_t) i] = s.get (1, from);
            }
            s.append (l.data(), r.data(), n);
            s.tail = n;
        }
    }
    catch (const std::bad_alloc&) { why = "there is not enough memory for it"; return false; }
    info.id = info.cut ? 0 : L.id;
    info.rate = (double) L.rate;
    info.frames = frames;
    return true;
}

} // namespace kiokuito::files
