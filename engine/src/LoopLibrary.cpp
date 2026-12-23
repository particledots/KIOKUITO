#include <kiokuito/LoopLibrary.h>

#include <algorithm>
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
    // Every open KIOKUITO in this program, so that none offers for the Trash what another is using. Lock this before any 'm'.
    std::mutex openLock;
    std::set<LoopLibrary*>& openOnes() { static std::set<LoopLibrary*> s; return s; }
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
    toTrash = [] (const std::string&) { return false; };
    { const std::lock_guard<std::mutex> g (openLock); openOnes().insert (this); }
    helper = std::thread ([this] { run(); });
}

LoopLibrary::~LoopLibrary()
{
    { const std::lock_guard<std::mutex> g (m); for (auto& t : turn) ++t; }      // loads still waiting are dropped; writes are not
    { const std::lock_guard<std::mutex> g (qm); quit = true; }
    wake.notify_all();
    helper.join();
    const std::lock_guard<std::mutex> g (openLock);
    openOnes().erase (this);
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
    const auto link = makeLink (d);
    const std::lock_guard<std::mutex> g (m);
    given[d] = link;
    handed (link.now);
    handed (link.before);
    return link;
}

LoopLibrary::ProjectLink LoopLibrary::makeLink (int d)
{
    {
        const std::lock_guard<std::mutex> g (m);
        if (pending[d].now.valid()) return pending[d];     // still on its way from the last project data
        const auto stamp = engine.view (d).stamp.load();
        if (stamp == 0 && missing[d].now.valid()) return missing[d];
        const auto it = records.find (stamp);
        if (stamp != 0 && it != records.end())
        {
            auto& r = it->second;
            // Its copy was thrown away in the Finder meanwhile (the folder is there, the file is not): write it again
            if (! r.panel.valid() && r.project.valid() && r.projectDone)
            {
                std::error_code e1, e2;
                const fs::path f (r.project.path);
                if (fs::is_directory (f.parent_path(), e1) && ! fs::exists (f, e2) && ! e1 && ! e2) { r.project = {}; r.projectDone = r.restored = false; }
            }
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
            if (given[d].now.id == id) given[d].before = {};       // complete: the one before it is not needed any more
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
        given[d] = link;
        handed (link.now);
        handed (link.before);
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
    if (! older && given[d].now.id == link.now.id) given[d].before = {};     // (its newest copy is there: the one before it is not needed)
    engine.load (d, shot);
    if (older) say (deck + ": the newest copy of the loop is missing; the one before it was loaded.");
}

// ------------------------------------------------------------------------------------------------ the Old loops list

void LoopLibrary::handed (const Link& l)
{
    if (l.id == 0 || std::find (had.begin(), had.end(), l.id) != had.end()) return;
    had.push_back (l.id);
    if (had.size() > 1000) had.erase (had.begin(), had.end() - 1000);
}

// What this copy of the plugin needs: what its project names, what is on its decks, what is on its way or missing. (m is held)
void LoopLibrary::addInUse (std::set<uint64_t>& ids) const
{
    for (int d = 0; d < 2; ++d)
    {
        for (const auto* p : { &given[d], &pending[d], &missing[d] }) { ids.insert (p->now.id); ids.insert (p->before.id); }
        const auto it = records.find (engine.view (d).stamp.load());
        if (it != records.end()) { ids.insert (it->second.panel.id); ids.insert (it->second.project.id); }
    }
    for (const auto& [stamp, rec] : records) if (! rec.projectDone) ids.insert (rec.project.id);          // still being written
}

// 'openLock' is held.
std::set<uint64_t> LoopLibrary::inUseAnywhere (std::set<uint64_t>* replaced)
{
    std::set<uint64_t> ids;
    for (auto* l : openOnes())
    {
        const std::lock_guard<std::mutex> g (l->m);
        l->addInUse (ids);
        if (replaced != nullptr) replaced->insert (l->had.begin(), l->had.end());
    }
    return ids;
}

// These files are gone: a loop they held (it can come back with Undo) is written again when the project needs it.
void LoopLibrary::forget (const std::set<uint64_t>& ids)
{
    const std::lock_guard<std::mutex> g (m);
    for (auto& [stamp, rec] : records)
    {
        if (ids.count (rec.panel.id) != 0)   { rec.panel = {}; rec.panelDone = false; }
        if (ids.count (rec.project.id) != 0) { rec.project = {}; rec.projectDone = rec.restored = false; }
    }
    for (auto& l : lastDone) if (ids.count (l.id) != 0) l = {};
    had.erase (std::remove_if (had.begin(), had.end(), [&] (uint64_t i) { return ids.count (i) != 0; }), had.end());
}

std::vector<uint64_t> LoopLibrary::replacedIds() const
{
    const std::lock_guard<std::mutex> g (m);
    std::vector<uint64_t> v;
    for (const auto i : had)
        if (i != given[0].now.id && i != given[1].now.id && i != given[0].before.id && i != given[1].before.id) v.push_back (i);
    return v;
}

void LoopLibrary::addReplaced (const std::vector<uint64_t>& ids)
{
    const std::lock_guard<std::mutex> g (m);
    for (const auto i : ids) { Link l; l.id = i; handed (l); }
}

std::vector<LoopLibrary::OldLoop> LoopLibrary::oldLoops (int* number) const
{
    const std::lock_guard<std::mutex> g (m);
    if (number != nullptr) *number = oldNumber;
    return old;
}

void LoopLibrary::lookForOldLoops() { ask ([this] { listOldLoops(); }); }

void LoopLibrary::listOldLoops()
{
    std::vector<OldLoop> found;
    std::error_code ec;
    const auto dir = fs::path (folder()) / "Project loops";
    if (! folder().empty() && fs::is_directory (dir, ec))
        for (fs::directory_iterator it (dir, fs::directory_options::skip_permission_denied, ec), end; ! ec && it != end; it.increment (ec))
        {
            std::error_code e2;
            const auto& p = it->path();
            if (! it->is_regular_file (e2) || p.extension() != ".wav") continue;
            OldLoop o;
            o.id = files::readId (p.string());
            if (o.id == 0) continue;                       // not one of ours
            o.path = p.string();
            o.name = p.filename().string();
            o.bytes = (uint64_t) it->file_size (e2);
            found.push_back (std::move (o));
        }
    std::set<uint64_t> used, replaced;
    { const std::lock_guard<std::mutex> g (openLock); used = inUseAnywhere (&replaced); }
    found.erase (std::remove_if (found.begin(), found.end(), [&] (const OldLoop& o) { return used.count (o.id) != 0; }), found.end());
    for (auto& o : found) o.replaced = replaced.count (o.id) != 0;
    std::sort (found.begin(), found.end(), [] (const OldLoop& a, const OldLoop& b) { return a.replaced != b.replaced ? a.replaced : a.name > b.name; });      // the newest first
    const std::lock_guard<std::mutex> g (m);
    old = std::move (found);
    ++oldNumber;
}

void LoopLibrary::trash (std::vector<OldLoop> chosen)
{
    ask ([this, chosen = std::move (chosen)]
    {
        int moved = 0, kept = 0;
        double mb = 0.0;
        for (const auto& o : chosen)
        {
            // Looked at again just before: still that file, and nobody has begun to use it
            const std::lock_guard<std::mutex> g (openLock);
            std::error_code ec;
            const bool there = files::readId (o.path) == o.id && inUseAnywhere().count (o.id) == 0;
            if (there && toTrash (o.path) && ! fs::exists (o.path, ec) && fs::is_directory (fs::path (o.path).parent_path(), ec))
            {
                ++moved;
                mb += (double) o.bytes / 1.0e6;
                for (auto* l : openOnes()) l->forget ({ o.id });
            }
            else ++kept;
        }
        listOldLoops();
        const std::lock_guard<std::mutex> g (m);
        std::string t;
        if (moved > 0) t = std::to_string (moved) + (moved == 1 ? " old loop" : " old loops") + " moved to the Trash (" + std::to_string ((long) std::max (1.0, mb + 0.5)) + " MB).";
        if (kept > 0) t += (t.empty() ? "" : " ") + std::to_string (kept) + " could not be moved to the Trash: nothing was deleted.";
        if (! t.empty()) say (t);
    });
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
