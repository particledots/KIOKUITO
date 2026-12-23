#include <kiokuito/LoopLibrary.h>

#include <ctime>
#include <filesystem>
#include <random>

namespace fs = std::filesystem;

namespace kiokuito
{

namespace
{
    const char* const kLetter[2] = { "A", "B" };
    std::string nameOf (const std::string& p) { return fs::path (p).filename().string(); }
    std::string timeText (const char* format)
    {
        const std::time_t t = std::time (nullptr);
        std::tm v {};
        localtime_r (&t, &v);
        char b[64];
        std::strftime (b, sizeof (b), format, &v);
        return b;
    }
    std::string hex (uint64_t v) { char b[24]; std::snprintf (b, sizeof (b), "%016llx", (unsigned long long) v); return b; }
}

LoopLibrary::LoopLibrary (Engine& e) : engine (e)
{
    freeBytes = [] (const std::string& p) -> uint64_t
    {
        std::error_code ec;
        fs::path q (p);
        while (! q.empty() && ! fs::exists (q, ec) && q != q.root_path()) q = q.parent_path();
        const auto s = fs::space (q, ec);
        return ec ? 0 : (uint64_t) s.available;
    };
    helper = std::thread ([this] { run(); });
}

LoopLibrary::~LoopLibrary()
{
    { const std::lock_guard<std::mutex> g (m); for (auto& t : turn) ++t; }      // loads still waiting are dropped; writes are not
    { const std::lock_guard<std::mutex> g (qm); quit = true; }
    wake.notify_all();
    helper.join();
}

uint64_t LoopLibrary::newId()
{
    static std::mutex lock;
    static std::mt19937_64 g { ((uint64_t) std::random_device{}() << 32) ^ std::random_device{}()
                               ^ (uint64_t) std::chrono::high_resolution_clock::now().time_since_epoch().count() };
    const std::lock_guard<std::mutex> l (lock);
    uint64_t v = 0;
    while (v == 0) v = g();
    return v;
}

// ------------------------------------------------------------------------------------------------ the helper thread

void LoopLibrary::run()
{
    std::unique_lock<std::mutex> g (qm);
    for (;;)
    {
        wake.wait (g, [this] { return quit || ! jobs.empty(); });
        if (jobs.empty()) return;                          // (quitting: everything asked for has been done)
        auto job = std::move (jobs.front());
        jobs.pop_front();
        working = true;
        g.unlock();
        job();
        job = nullptr;
        g.lock();
        working = false;
        idle.notify_all();
    }
}

void LoopLibrary::ask (std::function<void()> f)
{
    { const std::lock_guard<std::mutex> g (qm); jobs.push_back (std::move (f)); }
    wake.notify_one();
}

void LoopLibrary::waitForWrites()
{
    std::unique_lock<std::mutex> g (qm);
    idle.wait (g, [this] { return jobs.empty() && ! working; });
}

void LoopLibrary::say (const std::string& s) { text = s; ++textNumber; }
std::string LoopLibrary::message (int* number) const
{
    const std::lock_guard<std::mutex> g (m);
    if (number != nullptr) *number = textNumber;
    return text;
}

// ------------------------------------------------------------------------------------------------ the folder

std::string LoopLibrary::folder() const { const std::lock_guard<std::mutex> g (m); return home; }

void LoopLibrary::setFolder (const std::string& p)
{
    ProjectLink again[2];
    {
        const std::lock_guard<std::mutex> g (m);
        if (p == home) return;
        home = p;
        for (int d = 0; d < 2; ++d) { again[d] = missing[d]; missing[d] = {}; }
    }
    for (int d = 0; d < 2; ++d) if (again[d].now.valid()) fromProject (d, again[d]);      // a missing loop may be in the new folder
}

double LoopLibrary::freeGB() const
{
    const auto p = folder();
    std::error_code ec;
    if (p.empty()) return -1.0;
    if (! fs::is_directory (p, ec) && ! fs::is_directory (fs::path (p).parent_path(), ec)) return -1.0;
    return (double) freeBytes (p) / 1.0e9;
}

LoopLibrary::Link LoopLibrary::linkTo (const std::string& path, uint64_t id) const
{
    Link l;
    l.id = id;
    l.path = path;
    if (! home.empty())
    {
        const auto r = fs::path (path).lexically_relative (fs::path (home)).generic_string();
        if (! r.empty() && r.rfind ("..", 0) != 0 && r != ".") l.relative = r;
    }
    return l;
}

bool LoopLibrary::store (std::string& path, const Shot& shot, uint64_t id, std::string& why)
{
    const auto need = files::sizeOf (shot) + 20000000ull;
    const auto dir = fs::path (path).parent_path().string();
    const auto have = freeBytes (dir);
    if (have > 0 && have < need) { why = "there is not enough room on the disk"; return false; }
    return files::write (path, shot, id, why);
}

// ------------------------------------------------------------------------------------------------ the panel

bool LoopLibrary::save (int d)
{
    auto shot = engine.snapshot (d);
    const std::string deck = std::string ("Deck ") + kLetter[d];
    const std::lock_guard<std::mutex> g (m);
    if (shot == nullptr) { say (deck + " is empty: there is nothing to save."); return false; }
    if (home.empty()) { say ("Choose a loop folder first (Loop files > Folder)."); return false; }
    auto& r = records[shot->stamp];
    if (r.panel.valid())
    {
        say (r.panelDone ? deck + " is already saved as " + nameOf (r.panel.path) : deck + " is being saved.");
        return false;
    }
    const auto id = newId();
    const auto path = (fs::path (home) / "Saved loops" / ("KIOKUITO " + std::string (kLetter[d]) + " " + timeText ("%Y-%m-%d %H.%M.%S") + ".wav")).string();
    r.panel = linkTo (path, id);
    say ("Saving " + deck + " ...");
    ask ([this, d, deck, shot, id, path]
    {
        auto where = path;
        std::string why;
        const bool ok = store (where, *shot, id, why);
        const std::lock_guard<std::mutex> g2 (m);
        auto& rec = records[shot->stamp];
        if (ok)
        {
            rec.panel = linkTo (where, id);
            rec.panelDone = true;
            lastDone[d] = rec.panel;
            say (deck + " saved as " + nameOf (where));
        }
        else
        {
            rec.panel = {};
            say (deck + " was NOT saved: " + why + ". The loop is still on the deck.");
        }
    });
    return true;
}

void LoopLibrary::load (int d, const std::string& path)
{
    unsigned mine;
    {
        const std::lock_guard<std::mutex> g (m);
        mine = ++turn[d];
        pending[d] = {};
        loadingName[d] = nameOf (path);
        loadingStamp[d] = 0;
        say ("Loading " + nameOf (path) + " ...");
    }
    ask ([this, d, path, mine]
    {
        { const std::lock_guard<std::mutex> g (m); if (mine != turn[d]) return; }
        auto shot = std::make_shared<Shot>();
        files::Info info;
        std::string why;
        const bool ok = files::read (path, *shot, info, 300.0, why);
        const std::lock_guard<std::mutex> g (m);
        if (mine != turn[d]) return;
        const std::string deck = std::string ("Deck ") + kLetter[d];
        if (! ok)
        {
            loadingName[d].clear();
            say (nameOf (path) + " was not loaded: " + why + ".");
            return;
        }
        shot->stamp = engine.newStamp();
        auto& r = records[shot->stamp];
        // A file of ours can be linked to as it is. Any other WAV file gets a copy of its own when the project is saved.
        r.panel = linkTo (path, info.id);
        r.panelDone = true;
        if (info.id != 0) lastDone[d] = r.panel;
        missing[d] = {};
        loadingStamp[d] = shot->stamp;
        engine.load (d, shot);
        say (deck + " loaded " + nameOf (path) + (info.cut ? " (only the first 5 minutes: a deck holds no more)" : ""));
    });
}

LoopLibrary::Status LoopLibrary::status (int d) const
{
    const std::lock_guard<std::mutex> g (m);
    Status s;
    const auto stamp = engine.view (d).stamp.load();
    if (! loadingName[d].empty() && (loadingStamp[d] == 0 || stamp < loadingStamp[d])) { s.what = Status::Loading; s.name = loadingName[d]; return s; }
    if (stamp == 0)
    {
        if (missing[d].now.valid()) { s.what = Status::Missing; s.name = nameOf (missing[d].now.path); }
        return s;
    }
    s.what = Status::NotSaved;
    const auto it = records.find (stamp);
    if (it == records.end()) return s;
    const auto& r = it->second;
    if (! r.panel.path.empty())
    {
        s.what = r.panelDone ? Status::Saved : Status::Saving;
        s.name = nameOf (r.panel.path);
    }
    else if (r.restored)
    {
        s.what = Status::Saved;
        s.name = nameOf (r.project.path);
        s.withProject = true;
    }
    return s;
}

// ------------------------------------------------------------------------------------------------ the project

bool LoopLibrary::alreadyThere (int d, uint64_t id) const
{
    const auto it = records.find (engine.view (d).stamp.load());
    return it != records.end() && (it->second.panel.id == id || it->second.project.id == id);
}

LoopLibrary::ProjectLink LoopLibrary::forProject (int d)
{
    {
        const std::lock_guard<std::mutex> g (m);
        if (pending[d].now.valid()) return pending[d];     // still on its way from the last project data
        const auto stamp = engine.view (d).stamp.load();
        if (stamp == 0 && missing[d].now.valid()) return missing[d];
        const auto it = records.find (stamp);
        if (stamp != 0 && it != records.end())
        {
            const auto& r = it->second;
            if (r.panel.valid()) return { r.panel, r.panelDone ? Link() : lastDone[d] };
            if (r.project.valid()) return { r.project, r.projectDone ? Link() : lastDone[d] };
        }
    }
    auto shot = engine.snapshot (d);
    if (shot == nullptr) return {};
    const std::lock_guard<std::mutex> g (m);
    if (home.empty()) return {};
    auto& r = records[shot->stamp];
    if (r.panel.valid())   return { r.panel, r.panelDone ? Link() : lastDone[d] };
    if (r.project.valid()) return { r.project, r.projectDone ? Link() : lastDone[d] };
    const auto id = newId();
    const auto path = (fs::path (home) / "Project loops" / (timeText ("%Y-%m-%d %H.%M.%S ") + kLetter[d] + " " + hex (id) + ".wav")).string();
    r.project = linkTo (path, id);
    const ProjectLink out { r.project, lastDone[d] };
    ask ([this, d, shot, id, path]
    {
        auto where = path;
        std::string why;
        const bool ok = store (where, *shot, id, why);
        const std::lock_guard<std::mutex> g2 (m);
        auto& rec = records[shot->stamp];
        if (ok)
        {
            rec.project = linkTo (where, id);
            rec.projectDone = true;
            lastDone[d] = rec.project;
        }
        else
        {
            rec.project = {};                              // so the next project save tries again
            say (std::string ("Deck ") + kLetter[d] + " could NOT be kept with the project: " + why + ". The loop is still on the deck.");
        }
    });
    return out;
}

std::string LoopLibrary::find (const Link& l, bool search) const
{
    if (! l.valid()) return {};
    const auto base = folder();
    if (! base.empty() && ! l.relative.empty())
    {
        const auto p = (fs::path (base) / l.relative).string();
        if (files::readId (p) == l.id) return p;
    }
    if (! l.path.empty() && files::readId (l.path) == l.id) return l.path;
    std::error_code ec;
    if (! search || base.empty() || ! fs::is_directory (base, ec)) return {};
    int seen = 0;
    for (fs::recursive_directory_iterator it (base, fs::directory_options::skip_permission_denied, ec), end; ! ec && it != end && ++seen < 50000; it.increment (ec))
    {
        const auto& p = it->path();
        std::error_code e2;
        if (it->is_regular_file (e2) && (p.extension() == ".wav" || p.extension() == ".WAV") && files::readId (p.string()) == l.id) return p.string();
    }
    return {};
}

void LoopLibrary::fromProject (int d, const ProjectLink& link)
{
    if (! link.now.valid()) return;                        // the project has no loop for this deck: what is on it stays
    unsigned mine;
    {
        const std::lock_guard<std::mutex> g (m);
        if (pending[d].now.id == link.now.id || alreadyThere (d, link.now.id)) return;
        mine = ++turn[d];
        pending[d] = link;
        missing[d] = {};
        loadingName[d] = nameOf (link.now.path);
        loadingStamp[d] = 0;
    }
    ++loadsWaiting;
    ask ([this, d, link, mine] { restoreNow (d, link, mine, true); --loadsWaiting; });
}

void LoopLibrary::restoreNow (int d, ProjectLink link, unsigned mine, bool search)
{
    { const std::lock_guard<std::mutex> g (m); if (mine != turn[d]) return; }
    const std::string deck = std::string ("Deck ") + kLetter[d];
    auto shot = std::make_shared<Shot>();
    files::Info info;
    std::string why, path = find (link.now, search);
    bool ok = ! path.empty() && files::read (path, *shot, info, 300.0, why), older = false;
    if (! ok && link.before.valid())
    {
        shot = std::make_shared<Shot>();
        path = find (link.before, search);
        ok = older = ! path.empty() && files::read (path, *shot, info, 300.0, why);
    }
    const std::lock_guard<std::mutex> g (m);
    if (mine != turn[d]) return;
    pending[d] = {};
    if (! ok)
    {
        loadingName[d].clear();
        const bool known = missing[d].now.id == link.now.id;
        missing[d] = link;
        if (! known) say (deck + ": loop missing (" + nameOf (link.now.path) + "). Connect its drive, or choose its folder.");
        return;
    }
    missing[d] = {};
    shot->stamp = engine.newStamp();
    auto& r = records[shot->stamp];
    const auto l = linkTo (path, info.id);
    // A file from "Saved loops" (or anywhere but "Project loops") is one the user saved: show it by name.
    if (fs::path (path).parent_path().filename() == "Project loops") { r.project = l; r.projectDone = r.restored = true; }
    else { r.panel = l; r.panelDone = true; }
    lastDone[d] = l;
    loadingStamp[d] = shot->stamp;
    engine.load (d, shot);
    if (older) say (deck + ": the newest copy of the loop is missing; the one before it was loaded.");
}

void LoopLibrary::tick()
{
    ProjectLink look[2];
    unsigned mine[2] {};
    {
        const std::lock_guard<std::mutex> g (m);
        for (int d = 0; d < 2; ++d)
        {
            const auto stamp = engine.view (d).stamp.load();
            if (! loadingName[d].empty() && loadingStamp[d] != 0 && stamp >= loadingStamp[d]) loadingName[d].clear();
            if (stamp != 0 && missing[d].now.valid()) missing[d] = {};       // something else is on the deck now
        }
        for (auto it = records.begin(); records.size() > 64 && it != records.end();)       // (old versions nobody can go back to)
            it = it->first == engine.view (0).stamp.load() || it->first == engine.view (1).stamp.load() ? std::next (it) : records.erase (it);
        const auto now = std::chrono::steady_clock::now();
        if (now < nextLook) return;
        nextLook = now + std::chrono::seconds (2);
        for (int d = 0; d < 2; ++d) if (missing[d].now.valid()) { look[d] = missing[d]; mine[d] = turn[d]; }
    }
    // A missing loop's drive may have been connected: look again where it was (without searching).
    for (int d = 0; d < 2; ++d)
        if (look[d].now.valid())
        {
            auto l = look[d];
            const auto t = mine[d];
            ask ([this, d, l, t] { if (! find (l.now, false).empty()) restoreNow (d, l, t, false); });
        }
}

} // namespace kiokuito
