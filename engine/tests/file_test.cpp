// Loop files and the library, with real files on disk. Plain C++, no JUCE. Runs on every push.

#include <kiokuito/LoopLibrary.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <unistd.h>

using namespace kiokuito;
namespace fs = std::filesystem;

static int checks = 0, failures = 0;
#define CHECK(cond, ...)                                                                                        \
    do { ++checks; if (! (cond)) { std::printf ("FAIL line %d: %s   ", __LINE__, #cond); std::printf (__VA_ARGS__); std::printf ("\n"); ++failures; } } while (0)

static float noiseAt (long i, unsigned seed) { uint32_t x = (uint32_t) i * 2654435761u + seed * 977u; x ^= x >> 15; x *= 2246822519u; x ^= x >> 13; x *= 3266489917u; x ^= x >> 16; return 0.6f * ((float) (x & 0xffffff) / 8388608.0f - 1.0f); }

// One plugin copy: engine + library, driven like the plugin does it.
struct Plugin
{
    Engine e;
    LoopLibrary lib { e };
    Params p;
    double sr;
    long clock = 0;
    explicit Plugin (const std::string& folder, double rate = 48000.0) : sr (rate) { e.prepare (sr); lib.setFolder (folder); }
    void run (long n, unsigned seed = 0)
    {
        std::vector<float> a (256), b (256);
        for (; n > 0; n -= 256)
        {
            for (int i = 0; i < 256; ++i) { a[(size_t) i] = seed ? noiseAt (clock + i, seed) : 0.0f; b[(size_t) i] = seed ? noiseAt (clock + i, seed + 1) : 0.0f; }
            e.setParams (p);
            e.process (a.data(), b.data(), a.data(), b.data(), 256, {});
            clock += 256;
        }
        lib.tick();
    }
    void record (int d, long n, unsigned seed) { p.deck[d].rec = true; run (n, seed); p.deck[d].rec = false; run (20000, seed); }
    void settle() { lib.waitForWrites(); run (2048); e.idle (p); lib.tick(); }
    std::shared_ptr<Shot> shot (int d) { return e.snapshot (d); }
    LoopLibrary::Status st (int d) { return lib.status (d); }
    std::string msg() { return lib.message(); }
};
using St = LoopLibrary::Status;

static double difference (const Shot& a, const Shot& b)
{
    if (a.length != b.length) return 1.0e9;
    double d = 0;
    for (int64_t i = 0; i < a.length + std::min (a.tail, b.tail); ++i) for (int c = 0; c < 2; ++c) d = std::max (d, (double) std::fabs (a.get (c, i) - b.get (c, i)));
    return d;
}
static int countFiles (const fs::path& p) { int n = 0; std::error_code ec; for (fs::recursive_directory_iterator it (p, ec), e; ! ec && it != e; ++it) if (it->is_regular_file()) ++n; return n; }
static fs::path fresh (const char* name) { const auto p = fs::temp_directory_path() / ("kiokuito-test-" + std::to_string (::getpid())) / name; fs::remove_all (p); fs::create_directories (p); return p; }

static void put (std::ofstream& f, uint32_t v, int n) { for (int i = 0; i < n; ++i) f.put ((char) (v >> (8 * i))); }
static void foreignWav (const fs::path& p, int format, int bits, int channels, int rate, int frames, std::function<double (int, int)> v)
{
    std::ofstream f (p, std::ios::binary);
    const uint32_t bytes = (uint32_t) (frames * channels * bits / 8);
    f << "RIFF"; put (f, 4 + 24 + 12 + 8 + bytes, 4); f << "WAVEfmt "; put (f, 16, 4); put (f, (uint32_t) format, 2); put (f, (uint32_t) channels, 2); put (f, (uint32_t) rate, 4);
    put (f, (uint32_t) (rate * channels * bits / 8), 4); put (f, (uint32_t) (channels * bits / 8), 2); put (f, (uint32_t) bits, 2);
    f << "LIST"; put (f, 4, 4); f << "abcd";                 // something to skip
    f << "data"; put (f, bytes, 4);
    for (int i = 0; i < frames; ++i) for (int c = 0; c < channels; ++c)
    {
        const double x = v (i, c);
        if (format == 3 && bits == 32) { float y = (float) x; f.write ((char*) &y, 4); }
        else if (format == 3) f.write ((const char*) &x, 8);
        else if (bits == 8) put (f, (uint32_t) (int) std::lround (x * 127.0 + 128.0), 1);
        else put (f, (uint32_t) (int64_t) std::llround (x * (std::pow (2.0, bits - 1) - 1)), bits / 8);
    }
}

// ------------------------------------------------------------------------------------------------

static void testFormats()
{
    const auto dir = fresh ("formats");
    // Ours: 24 bit, exact to the last of the 24 bits, the tail too; longer than one piece; every sample rate
    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        Plugin a (dir.string(), sr);
        a.record (0, 60000, 3);
        auto s = a.shot (0);
        std::string path = (dir / ("ours " + std::to_string ((int) sr) + ".wav")).string(), why;
        CHECK (files::write (path, *s, 0x1234567890abcdefull, why), "%s", why.c_str());
        Shot t; files::Info info;
        CHECK (files::read (path, t, info, 300.0, why), "%s", why.c_str());
        CHECK (difference (*s, t) <= 0.5 / 8388608.0 + 1e-9 && t.tail == s->tail && t.rate == sr && info.id == 0x1234567890abcdefull, "%g Hz: comes back (difference %g)", sr, difference (*s, t));
        CHECK (files::readId (path) == 0x1234567890abcdefull, "the loop's number is found quickly");
        CHECK (fs::file_size (path) == files::sizeOf (*s), "size %lld, foretold %lld", (long long) fs::file_size (path), (long long) files::sizeOf (*s));
        // saved, loaded and saved again: the same bytes
        std::string again = (dir / "again.wav").string();
        files::write (again, t, 0x1234567890abcdefull, why);
        std::ifstream x (path, std::ios::binary), y (again, std::ios::binary);
        CHECK (std::equal (std::istreambuf_iterator<char> (x), {}, std::istreambuf_iterator<char> (y), {}), "loading and saving again loses nothing");
        fs::remove (again);
    }
    // Everybody else's
    auto tone = [] (int i, int c) { return (c == 0 ? 0.5 : c == 1 ? -0.25 : 0.9) * std::sin (i * 0.05); };
    for (auto [format, bits] : { std::pair<int, int> { 1, 8 }, { 1, 16 }, { 1, 24 }, { 1, 32 }, { 3, 32 }, { 3, 64 } })
        for (int channels : { 1, 2, 4 })
        {
            const auto p = dir / "foreign.wav";
            foreignWav (p, format, bits, channels, 44100, 5000, tone);
            Shot t; files::Info info; std::string why;
            const bool ok = files::read (p.string(), t, info, 300.0, why);
            double err = 0; if (ok) for (int i = 0; i < 5000; ++i) for (int c = 0; c < 2; ++c) err = std::max (err, std::fabs (t.get (c, i) - tone (i, channels == 1 ? 0 : c)));
            CHECK (ok && t.length == 5000 && info.id == 0 && err < (bits == 8 ? 0.02 : 0.001) && t.tail >= 400, "%d-bit %s, %d channels: %s, error %g", bits, format == 3 ? "float" : "whole", channels, why.c_str(), err);
        }
    // Too long: the first five minutes
    foreignWav (dir / "long.wav", 1, 16, 1, 8000, 8000 * 320, [] (int, int) { return 0.1; });
    { Shot t; files::Info info; std::string why; CHECK (files::read ((dir / "long.wav").string(), t, info, 300.0, why) && t.length == 2400000 && info.cut, "cut at 5 minutes"); }
    // Damaged: refused with a sentence, never a crash
    std::ofstream (dir / "junk.wav") << "this is not sound at all, whatever its name says";
    std::ofstream (dir / "empty.wav");
    foreignWav (dir / "whole.wav", 1, 16, 2, 44100, 4000, tone);
    for (int size : { 0, 11, 13, 40, 47, 60, 61, 200 })
    {
        fs::copy_file (dir / "whole.wav", dir / "short.wav", fs::copy_options::overwrite_existing); fs::resize_file (dir / "short.wav", (uintmax_t) size);
        Shot t; files::Info i; std::string why; const bool ok = files::read ((dir / "short.wav").string(), t, i, 300.0, why);
        CHECK (ok || ! why.empty(), "cut to %d bytes", size);
    }
    for (const char* n : { "junk.wav", "empty.wav", "not there.wav" }) { Shot t; files::Info i; std::string why; CHECK (! files::read ((dir / n).string(), t, i, 300.0, why) && ! why.empty(), "%s", n); }
}

static void testPanelSave()
{
    const auto dir = fresh ("panel");
    Plugin a (dir.string());
    CHECK (! a.lib.save (0) && a.msg().find ("empty") != std::string::npos, "saving an empty deck says so: %s", a.msg().c_str());
    a.record (0, 40000, 5);
    CHECK (a.st (0).what == St::NotSaved, "a new recording is not saved");
    CHECK (a.lib.save (0), "saving");
    a.settle();
    CHECK (a.st (0).what == St::Saved && ! a.st (0).withProject && fs::exists (dir / "Saved loops" / a.st (0).name), "saved as %s", a.st (0).name.c_str());
    CHECK (! a.lib.save (0) && countFiles (dir) == 1, "saving again without a change makes no second file: %s", a.msg().c_str());
    const auto first = a.st (0).name;
    a.p.deck[0].rec = true; a.run (9000, 6); a.p.deck[0].rec = false; a.run (2000);
    CHECK (a.st (0).what == St::NotSaved, "an overdub makes it unsaved");
    a.e.press (0, BtnUndo); a.run (2000);
    CHECK (a.st (0).what == St::Saved && a.st (0).name == first, "Undo makes it the saved loop again");
    a.e.press (0, BtnUndo); a.run (2000);
    a.lib.save (0); a.settle();
    CHECK (countFiles (dir) == 2 && a.st (0).name != first, "the changed loop gets a file of its own; the first one stays");
    // Same second, same deck letter, another copy of the plugin: still two files
    Plugin b (dir.string()); b.record (0, 30000, 7); b.lib.save (0); b.settle();
    a.e.press (0, BtnErase); a.run (1000); a.record (0, 30000, 8); a.lib.save (0); a.settle();
    CHECK (countFiles (dir) == 4, "copies of the plugin never share a file (%d files)", countFiles (dir));

    // Load: exact; undoable; a foreign file too
    auto want = a.shot (0);
    Plugin c (dir.string()); c.record (0, 25000, 9);
    c.lib.load (0, (dir / "Saved loops" / a.st (0).name).string());
    c.settle();
    CHECK (c.st (0).what == St::Saved && difference (*want, *c.shot (0)) < 1e-6, "loaded: %s", c.msg().c_str());
    c.e.press (0, BtnUndo); c.run (2000);
    CHECK (c.st (0).what == St::NotSaved && c.e.view (0).loopSeconds > 0.4, "Undo brings back what was on the deck before");
    c.lib.load (0, (dir / "nothing.wav").string()); c.settle();
    CHECK (c.st (0).what == St::NotSaved && c.msg().find ("not loaded") != std::string::npos, "a file that is not there changes nothing: %s", c.msg().c_str());
}

static void testFailures()
{
    const auto dir = fresh ("failures");
    Plugin a (dir.string());
    a.record (0, 40000, 11);
    a.lib.freeBytes = [] (const std::string&) -> uint64_t { return 1000; };
    a.lib.save (0); a.settle();
    CHECK (a.st (0).what == St::NotSaved && a.msg().find ("NOT saved") != std::string::npos && countFiles (dir) == 0, "disk full: %s", a.msg().c_str());
    CHECK (a.e.view (0).loopSeconds > 0.8, "and the loop is still there");
    const auto l = a.lib.forProject (0); a.settle();
    CHECK (l.now.valid() && a.msg().find ("could NOT be kept") != std::string::npos, "a project save on a full disk says so: %s", a.msg().c_str());
    a.lib.freeBytes = [] (const std::string&) -> uint64_t { return 1ull << 40; };
    a.lib.save (0); a.settle();
    CHECK (a.st (0).what == St::Saved, "room again: saved");
    // The drive goes away (its folder turns into something that can't be written to)
    std::ofstream (dir / "gone") << "x";
    Plugin b ((dir / "gone").string());
    b.record (1, 30000, 12); b.lib.save (1); b.settle();
    CHECK (b.st (1).what == St::NotSaved && b.msg().find ("NOT saved") != std::string::npos, "folder gone: %s", b.msg().c_str());
#ifdef __linux__
    // A real write error in the middle of the file
    if (fs::exists ("/dev/full"))
    {
        const auto d2 = fresh ("full");
        auto s = a.shot (0);
        fs::create_symlink ("/dev/full", d2 / "x.wav.part");
        std::string p = (d2 / "x.wav").string(), why;
        CHECK (! files::write (p, *s, 5, why) && ! fs::exists (d2 / "x.wav"), "a write that breaks off leaves nothing behind (%s)", why.c_str());
    }
#endif
}

static void testProjects()
{
    const auto dir = fresh ("projects");
    LoopLibrary::ProjectLink a0, a1;
    std::shared_ptr<Shot> want0, want1;
    {
        Plugin a (dir.string());
        a.record (0, 50000, 21); a.record (1, 33000, 22);
        a0 = a.lib.forProject (0); a1 = a.lib.forProject (1);
        CHECK (a.st (0).what == St::NotSaved, "kept with a project is not the same as saved: the panel still says so");
        const auto again = a.lib.forProject (0);
        CHECK (again.now.id == a0.now.id, "asked again without a change: the same file");
        want0 = a.shot (0); want1 = a.shot (1);
    }                                                          // closing the plugin at once: the files are still finished
    CHECK (countFiles (dir / "Project loops") == 2, "two decks, two files (%d)", countFiles (dir));
    {
        Plugin b (dir.string());
        b.lib.fromProject (0, a0); b.lib.fromProject (1, a1);
        CHECK (b.lib.forProject (0).now.id == a0.now.id, "a project saved while the loops are still loading keeps its links");
        b.settle();
        CHECK (difference (*want0, *b.shot (0)) < 1e-6 && difference (*want1, *b.shot (1)) < 1e-6, "reopened: both loops are back");
        CHECK (b.st (0).what == St::Saved && b.st (0).withProject && b.lib.forProject (0).now.id == a0.now.id && countFiles (dir) == 2, "and saving the project again writes nothing new");
        // Logic hands the same project data over again (it does that): nothing changes, also after an edit
        b.p.deck[0].rec = true; b.run (8000, 23); b.p.deck[0].rec = false; b.run (3000);
        const auto stamp = b.e.view (0).stamp.load();
        const auto edited = b.lib.forProject (0); b.settle();
        b.lib.fromProject (0, edited); b.settle();
        CHECK (b.e.view (0).stamp == stamp, "the same project data again leaves the deck alone");
        CHECK (countFiles (dir) == 3 && edited.now.id != a0.now.id && edited.before.id == a0.now.id, "a changed loop gets a new file; the one before stays and is named as the fallback");
        // Closed without saving: the project still names the first copy, which is still there
        Plugin c (dir.string()); c.lib.fromProject (0, a0); c.settle();
        CHECK (difference (*want0, *c.shot (0)) < 1e-6, "closing without saving: the project opens as it was saved");
        // The newest file is lost: the one before is used
        for (auto& f : fs::recursive_directory_iterator (dir)) if (f.is_regular_file() && files::readId (f.path().string()) == edited.now.id) { fs::remove (f.path()); break; }
        Plugin d (dir.string()); d.lib.fromProject (0, edited); d.settle();
        CHECK (d.e.view (0).stamp != 0 && d.msg().find ("the one before it") != std::string::npos, "fallback: %s", d.msg().c_str());
    }
    // Moved and renamed inside the folder; the whole folder moved; the drive unplugged and plugged in again
    {
        for (auto& f : fs::recursive_directory_iterator (dir)) if (f.is_regular_file() && files::readId (f.path().string()) == a0.now.id) { fs::create_directories (dir / "my" / "songs"); fs::rename (f.path(), dir / "my" / "songs" / "Renamed.wav"); break; }
        Plugin b (dir.string()); b.lib.fromProject (0, a0); b.settle();
        CHECK (b.e.view (0).stamp != 0 && b.st (0).name == "Renamed.wav", "found again after being moved and renamed (%s)", b.st (0).name.c_str());
        const auto away = dir.parent_path() / "projects-away";
        fs::remove_all (away); fs::rename (dir, away);
        Plugin c (dir.string()); c.lib.fromProject (0, a0); c.lib.fromProject (1, a1); c.settle();
        CHECK (c.st (0).what == St::Missing && c.st (1).what == St::Missing && c.e.view (0).stamp == 0, "missing: %s", c.msg().c_str());
        CHECK (c.lib.forProject (0).now.id == a0.now.id && c.lib.forProject (1).now.id == a1.now.id, "saving the project meanwhile keeps the links");
        CHECK (! fs::exists (dir), "and nothing is made or written over");
        fs::rename (away, dir);
        std::this_thread::sleep_for (std::chrono::milliseconds (2100));
        c.lib.tick(); c.settle();
        CHECK (c.st (1).what == St::Saved, "the drive is back: the loop comes back by itself (%s)", c.msg().c_str());
        c.record (0, 20000, 24);
        CHECK (c.st (0).what != St::Missing, "recording on a deck whose loop is missing goes on as normal");
        // Choosing the folder where the loops are now
        fs::remove_all (away); fs::rename (dir, away);
        Plugin e (dir.string()); e.lib.fromProject (1, a1); e.settle();
        CHECK (e.st (1).what == St::Missing, "missing again");
        e.lib.setFolder (away.string()); e.settle();
        CHECK (e.st (1).what == St::Saved && difference (*want1, *e.shot (1)) < 1e-6, "found after choosing the folder");
        fs::remove_all (away);
    }
}

static void testForeignInProject()
{
    // A WAV file from elsewhere: the project gets a copy of its own, so it does not depend on that file
    const auto dir = fresh ("foreign"), other = fresh ("elsewhere");
    foreignWav (other / "Break.wav", 1, 16, 2, 44100, 44100, [] (int i, int) { return 0.5 * std::sin (i * 0.03); });
    Plugin a (dir.string());
    a.lib.load (0, (other / "Break.wav").string()); a.settle();
    CHECK (a.st (0).what == St::Saved && a.st (0).name == "Break.wav" && std::fabs (a.e.view (0).loopSeconds - 1.0) < 1e-9, "loaded, 44.1 kHz in a 48 kHz project (%s)", a.msg().c_str());
    const auto l = a.lib.forProject (0); a.settle();
    fs::remove_all (other);
    Plugin b (dir.string()); b.lib.fromProject (0, l); b.settle();
    CHECK (b.st (0).what == St::Saved && std::fabs (b.e.view (0).loopSeconds - 1.0) < 1e-9, "the project has its own copy");
    // A copied plugin (same project data twice) reads the same file, then each writes its own
    Plugin c (dir.string()); c.lib.fromProject (0, l); c.settle();
    for (auto* p : { &b, &c }) { p->p.deck[0].rec = true; p->run (6000, 31); p->p.deck[0].rec = false; p->run (2000); }
    const auto lb = b.lib.forProject (0), lc = c.lib.forProject (0); b.settle(); c.settle();
    CHECK (lb.now.id != lc.now.id && countFiles (dir) == 3, "two copies of the plugin write two files (%d)", countFiles (dir));
    // Undo right back to a loop that has a file: that file again
    b.e.press (0, BtnUndo); b.run (2000);
    CHECK (b.lib.forProject (0).now.id == l.now.id, "undone to the earlier loop: the project names its file again");
}

static void testBigAndBusy()
{
    // Saving a long loop while audio runs and records: the sound goes on, the file is the loop at that instant
    const auto dir = fresh ("busy");
    Plugin a (dir.string());
    a.p.deck[0].rec = true; a.run (48000 * 60, 41); a.p.deck[0].rec = false; a.run (20000, 41);
    auto want = a.shot (0);
    a.lib.save (0);
    a.p.deck[0].rec = true; a.run (48000 * 20, 42); a.p.deck[0].rec = false; a.run (2000);
    a.settle();
    const auto files_ = dir / "Saved loops";
    std::string path; for (auto& f : fs::directory_iterator (files_)) path = f.path().string();
    Shot t; files::Info i; std::string why;
    CHECK (files::read (path, t, i, 300.0, why) && difference (*want, t) < 1e-6, "a minute-long loop saved while recording over it");
    CHECK (a.st (0).what == St::NotSaved, "and what was recorded since is not saved");
    std::printf ("files: one minute of loop at 48 kHz is %.1f MB\n", (double) fs::file_size (path) / 1e6);
}

static void testThreads()
{
    // As in Logic: one thread makes the sound, another presses buttons, saves, loads and saves the project, all at once.
    const auto dir = fresh ("threads");
    Engine e; LoopLibrary lib (e); lib.setFolder (dir.string());
    e.prepare (48000.0);
    std::atomic<bool> stop { false }; std::atomic<bool> bad { false }; std::atomic<bool> rec { false };
    std::thread audio ([&]
    {
        Params p; std::vector<float> a (128), b (128);
        for (long c = 0; ! stop; c += 128)
        {
            for (int i = 0; i < 128; ++i) { a[(size_t) i] = noiseAt (c + i, 51); b[(size_t) i] = -a[(size_t) i]; }
            p.deck[0].rec = rec; p.deck[1].rec = ! rec; p.deck[0].speed = 0.4f; p.deck[1].start = (float) (c % 48000) / 48000.0f;
            e.setParams (p); e.process (a.data(), b.data(), a.data(), b.data(), 128, {});
            for (float x : a) if (! std::isfinite (x) || std::fabs (x) > 8.0f) bad = true;
            if ((c / 128) % 8 == 0) std::this_thread::sleep_for (std::chrono::milliseconds (1));
        }
    });
    LoopLibrary::ProjectLink link;
    std::string some;
    for (int i = 0; i < 300; ++i)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds (5));
        if (i % 9 == 0) rec = ! rec;
        if (i % 13 == 0) lib.save (i % 2);
        if (i % 17 == 0) { const auto l = lib.forProject (i % 2); if (l.now.valid()) link = l; }
        if (i % 19 == 0 && link.now.valid()) lib.fromProject (i % 2, link);
        if (i % 23 == 0) e.press (i % 2, i % 3 == 0 ? BtnErase : BtnUndo);
        if (i % 29 == 0 && ! some.empty()) lib.load (i % 2, some);
        if (i % 5 == 0) { lib.tick(); e.idle (Params()); }
        const auto s = lib.status (0); if (s.what == St::Saved && ! s.name.empty()) some = (dir / "Saved loops" / s.name).string();
        (void) lib.freeGB();
    }
    stop = true; audio.join();
    lib.waitForWrites();
    CHECK (! bad, "sound stays sane");
    int broken = 0, all = 0;
    for (auto& f : fs::recursive_directory_iterator (dir)) if (f.is_regular_file()) { ++all; Shot t; files::Info i; std::string why; if (! files::read (f.path().string(), t, i, 300.0, why) || i.id == 0) ++broken; }
    CHECK (broken == 0 && all > 3, "%d files written meanwhile, %d broken", all, broken);
}

static void testOldLoops()
{
    const auto dir = fresh ("old"), bin = fresh ("bin");
    auto ids = [] (const std::vector<LoopLibrary::OldLoop>& v, bool replaced) { std::set<uint64_t> s; for (auto& o : v) if (o.replaced == replaced) s.insert (o.id); return s; };
    auto list = [] (Plugin& p) { p.lib.lookForOldLoops(); p.lib.waitForWrites(); return p.lib.oldLoops(); };
    auto intoBin = [bin] (const std::string& f) { std::error_code ec; fs::rename (f, bin / fs::path (f).filename(), ec); return ! ec; };
    LoopLibrary::ProjectLink other;
    { Plugin o (dir.string()); o.record (0, 9000, 90); other = o.lib.forProject (0); o.settle(); }      // another project, closed

    Plugin a (dir.string());
    a.lib.toTrash = intoBin;
    a.record (0, 9000, 91); const auto one = a.lib.forProject (0); a.settle();
    CHECK (ids (list (a), true).empty() && ids (list (a), false) == std::set<uint64_t> { other.now.id }, "a loop in use is not listed; another project's is, marked separately");
    a.p.deck[0].rec = true; a.run (5120, 92); a.p.deck[0].rec = false; a.run (2048); const auto two = a.lib.forProject (0); a.settle(); a.lib.forProject (0);
    CHECK (two.now.id != one.now.id && ids (list (a), true) == std::set<uint64_t> { one.now.id }, "a copy replaced by a newer one is listed as that");
    CHECK (a.lib.replacedIds() == std::vector<uint64_t> { one.now.id }, "and the project is told");
    a.lib.save (0); a.settle();
    CHECK (countFiles (dir / "Saved loops") == 1 && list (a).size() == 2, "what the user saved is never listed (%d)", (int) list (a).size());

    // A second copy of the plugin still uses the first loop: it is not offered
    {
        Plugin b (dir.string()); b.lib.fromProject (0, one); b.settle();
        CHECK (ids (list (a), true).empty(), "not while another open KIOKUITO uses it");
        a.lib.trash ({ { one.now.id, one.now.path, "x", 1, true } }); a.lib.waitForWrites();
        CHECK (fs::exists (one.now.path) && a.msg().find ("nothing was deleted") != std::string::npos, "even when asked to: %s", a.msg().c_str());
    }
    // Reopened: the project still knows its replaced copies
    { Plugin c (dir.string()); c.lib.addReplaced (a.lib.replacedIds()); c.lib.fromProject (0, two); c.settle(); const auto l = list (c); CHECK (ids (l, true).count (one.now.id) == 1 && ids (l, false).count (other.now.id) == 1, "known again in the reopened project"); }

    // Nothing goes unless chosen; no Trash: nothing happens
    a.lib.toTrash = [] (const std::string&) { return false; };
    auto l = list (a); const auto before = countFiles (dir);
    a.lib.trash (l); a.lib.waitForWrites();
    CHECK (countFiles (dir) == before && a.msg() == "2 could not be moved to the Trash: nothing was deleted.", "no Trash: %s", a.msg().c_str());
    a.lib.toTrash = intoBin;
    a.lib.trash ({ l[0] }); a.lib.waitForWrites();
    CHECK (l[0].id == one.now.id && ! fs::exists (one.now.path) && countFiles (bin) == 1 && fs::exists (other.now.path) && countFiles (dir) == before - 1, "only the chosen file is moved: %s", a.msg().c_str());
    CHECK (list (a).size() == 1 && a.lib.replacedIds().empty(), "and it is off the list");
    // Undo brings the loop back whose file is gone: the project writes it again
    a.e.press (0, BtnUndo); a.run (4096);
    const auto again = a.lib.forProject (0); a.settle();
    CHECK (again.now.valid() && again.now.id != one.now.id && files::readId (again.now.path) == again.now.id, "a loop whose old copy went to the Trash is written again when it is needed");
    // The same when the file was thrown away in the Finder
    fs::remove (again.now.path);
    const auto third = a.lib.forProject (0); a.settle();
    CHECK (third.now.id != again.now.id && files::readId (third.now.path) == third.now.id, "also when its file was thrown away elsewhere");
    // Put back from the Trash, it is found
    fs::rename (bin / fs::path (one.now.path).filename(), one.now.path);
    { Plugin d (dir.string()); d.lib.fromProject (0, one); d.settle(); CHECK (d.shot (0) != nullptr && d.shot (0)->length > 0, "put back from the Trash: the project finds it"); }
    // Folder gone, folder empty
    Plugin e ((dir / "nowhere").string()); CHECK (list (e).empty(), "no folder: an empty list");
    int n = 0; e.lib.oldLoops (&n); list (e); int m = 0; e.lib.oldLoops (&m); CHECK (m == n + 1, "the number tells when a list is new");
}

int main()
{
    testThreads();
    testFormats(); testPanelSave(); testFailures(); testProjects(); testForeignInProject(); testBigAndBusy(); testOldLoops();
    std::error_code ec;
    fs::remove_all (fs::temp_directory_path() / ("kiokuito-test-" + std::to_string (::getpid())), ec);
    std::printf ("file tests: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
