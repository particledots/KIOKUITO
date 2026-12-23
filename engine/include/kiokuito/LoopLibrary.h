// Keeps track of which file holds which loop. Plain C++17 (std::filesystem), no JUCE, so it is tested with real files.
//
//   - Save (the panel's button) writes the loop to a new file in "Saved loops".
//   - A project keeps a link per deck. When Logic asks for the project's data and the loop on a deck is in no file yet, it
//     is written to a new file in "Project loops"; if it is in a file already, the link simply names that file.
//   - No file is ever written over, and none is ever deleted here. The copy a project used before stays where it is
//     (Logic does not say whether it really saved, and another version of the project may still need it).
//   - The Old loops list shows the files in "Project loops" that no open KIOKUITO uses: those this project (or another open
//     one) has replaced by a newer copy, and the rest, which may belong to other projects. Only the files the user picks
//     there are moved to the computer's Trash; if there is no Trash for that drive, nothing happens to them.
//   - Each file carries its own number, so a file that was moved or renamed inside the loop folder is found again.
//   - All reading and writing happens on a helper thread. Closing the plugin waits for writing to finish.

#pragma once

#include "Engine.h"
#include "LoopFile.h"

#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace kiokuito
{
    class LoopLibrary
    {
    public:
        explicit LoopLibrary (Engine&);
        ~LoopLibrary();

        // ---- the loop folder ----
        void setFolder (const std::string&);
        std::string folder() const;
        double freeGB() const;                            // -1 if the folder can't be reached

        // ---- the panel ----
        bool save (int deck);                             // false: nothing to do (the message says why)
        void load (int deck, const std::string& path);

        struct Status
        {
            enum What { Empty, Saved, NotSaved, Saving, Loading, Missing } what = Empty;
            std::string name;                             // the file's name, where there is one
            bool withProject = false;                     // Saved: the file is this project's own copy
        };
        Status status (int deck) const;
        // The newest message, and a number that goes up with each one.
        std::string message (int* number = nullptr) const;
        void tell (const std::string& s) { const std::lock_guard<std::mutex> g (m); say (s); }

        // ---- the project ----
        struct Link
        {
            uint64_t id = 0;
            std::string path, relative;                   // where it was; the same seen from the loop folder
            bool valid() const { return id != 0; }
        };
        struct ProjectLink { Link now, before; };         // before: the last one known to be complete on disk
        ProjectLink forProject (int deck);
        void fromProject (int deck, const ProjectLink&);

        // The copies this project no longer uses (kept with the project, so they are known when it is opened again).
        std::vector<uint64_t> replacedIds() const;
        void addReplaced (const std::vector<uint64_t>&);

        // ---- the Old loops list ----
        struct OldLoop
        {
            uint64_t id = 0;
            std::string path, name;
            uint64_t bytes = 0;
            bool replaced = false;                        // by a newer copy; otherwise it may belong to another project
        };
        void lookForOldLoops();                           // on the helper thread; the number goes up when the list is ready
        std::vector<OldLoop> oldLoops (int* number = nullptr) const;
        void trash (std::vector<OldLoop>);                // moves them to the Trash, then looks again
        std::function<bool (const std::string&)> toTrash; // how that is done here (set by the plugin; false = could not)

        void tick();                                      // a few times a second
        void waitForWrites();                             // until everything asked for so far is done
        bool projectLoading() const                       // loops of the project are still being read
        {
            return loadsWaiting.load() > 0;
        }

        // For the tests: what the disk says it has free.
        std::function<uint64_t (const std::string&)> freeBytes;

    private:
        struct Record { Link panel, project; bool panelDone = false, projectDone = false, restored = false; };
        void run();
        void ask (std::function<void()>);
        void say (const std::string&);
        Link linkTo (const std::string& path, uint64_t id) const;
        bool store (std::string& path, const Shot&, uint64_t id, std::string& why);
        std::string find (const Link&, bool search) const;
        void restoreNow (int deck, ProjectLink, unsigned turn, bool search);
        ProjectLink makeLink (int deck);
        void handed (const Link&);                        // the project has had this file (m is held)
        void addInUse (std::set<uint64_t>&) const;
        void forget (const std::set<uint64_t>&);
        static std::set<uint64_t> inUseAnywhere (std::set<uint64_t>* replaced = nullptr);
        void listOldLoops();
        bool alreadyThere (int deck, uint64_t id) const;
        static uint64_t newId();

        Engine& engine;
        mutable std::mutex m;
        std::string home, text;
        int textNumber = 0;
        std::map<uint64_t, Record> records;               // by version stamp
        Link lastDone[2];
        ProjectLink given[2];                             // what the project's data names now
        std::vector<uint64_t> had;                        // every copy the project's data has named, oldest first
        std::vector<OldLoop> old;
        int oldNumber = 0;
        ProjectLink pending[2], missing[2];
        std::atomic<int> loadsWaiting { 0 };
        unsigned turn[2] { 0, 0 };                        // goes up with every load, so an older one still on its way is dropped
        std::string loadingName[2];
        uint64_t loadingStamp[2] { 0, 0 };
        std::chrono::steady_clock::time_point nextLook;

        std::mutex qm;
        std::condition_variable wake, idle;
        std::deque<std::function<void()>> jobs;
        bool working = false, quit = false;
        std::thread helper;
    };
}
