// KiokuitoCheck: runs the plugin layer without a host.
//
//   1. The list of controls is exactly the stored one (golden/layout-0.1.0.txt: ids, order, version, ranges, defaults,
//      menu lists). From 0.1.0 on nothing may be renamed, reordered, re-ranged or removed; new controls only at the end.
//   2. Saved projects: this version's state comes back exactly, and a project saved by every earlier version
//      (golden/state-<version>.xml, written once by that version) loads with every control as it was saved. Only Tape and
//      Notes, which did nothing before 0.3.0, come back at 0% and Off from older ones. A project never opens with Record,
//      Erase, Retrigger or Undo pressed. Presets: what they set and what they leave alone.
//   3. Sound through the plugin: the track passes untouched; every bus layout; the side chain stands in for a silent track;
//      Record, Erase, Undo and Retrigger from automation; Logic's Play and Stop;
//      notes from MIDI, on their samples.
//   4. Loops kept with a project: saved, closed and reopened, the loops are back exactly; copies of the plugin; missing files.
//   5. Bounces, many times faster than real time: nothing recorded is lost, and two bounces are the same to the last bit.
//   6. The panel: every zoom, every text fits and touches nothing, no controls overlap, every control is there and works,
//      buttons, menus, reels and status words do what they say.
//   7. Drawing: the fixed artwork is a stored picture; the live update costs much less than drawing the whole panel.
//   8. Heavy random automation through the plugin stays finite and bounded. CPU of the whole plugin layer.
//
// The build workflow runs it on every push and fails if any check fails. "--snapshot <folder>" writes panel pictures.

#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <random>
#include <vector>

using namespace kiokuito;
using namespace KkParams;

static int checks = 0, failures = 0;
#define CHECK(cond, ...)                                                   \
    do {                                                                   \
        ++checks;                                                          \
        if (! (cond)) {                                                    \
            std::printf ("FAIL line %d: %s   ", __LINE__, #cond);          \
            std::printf (__VA_ARGS__);                                     \
            std::printf ("\n");                                            \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static constexpr int kShippedControls = 61;                   // 0.1.0
static const char* const kVersions[] = { "0.1.0", "0.2.0", "0.3.0", "0.3.1" };  // every version whose saved state is stored in golden/
using Proc = KiokuitoAudioProcessor;

static std::vector<juce::RangedAudioParameter*> allParams (Proc& proc)
{
    std::vector<juce::RangedAudioParameter*> v;
    for (auto* base : proc.getParameters())
        if (auto* p = dynamic_cast<juce::RangedAudioParameter*> (base)) v.push_back (p);
    return v;
}
static float realValue (juce::RangedAudioParameter* p) { return p->convertFrom0to1 (p->getValue()); }
static juce::RangedAudioParameter* param (Proc& proc, const juce::String& id) { return dynamic_cast<juce::RangedAudioParameter*> (proc.getValueTreeState().getParameter (id)); }
static void set (Proc& proc, const juce::String& id, float v) { auto* p = param (proc, id); p->setValueNotifyingHost (p->convertTo0to1 (v)); }
static bool momentary (const juce::String& id) { for (auto* n : { "rec", "erase", "retrig", "undo", "headOff" }) if (id == juce::String (n) + "A" || id == juce::String (n) + "B") return true; return false; }

// ------------------------------------------------------------------------------------------------ 1. the control list

static juce::StringArray dumpLayout (Proc& proc)
{
    juce::StringArray lines;
    int i = 0;
    for (auto* p : allParams (proc))
    {
        const auto& r = p->getNormalisableRange();
        juce::String line;
        line << i++ << " " << p->paramID << " v" << p->getVersionHint() << " | " << p->getName (100)
             << " | range " << juce::String (r.start, 4) << ".." << juce::String (r.end, 4) << " step " << juce::String (r.interval, 4)
             << " skew " << juce::String (r.skew, 4)
             << " | default " << juce::String (p->convertFrom0to1 (p->getDefaultValue()), 4);
        if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (p)) line << " | choices " << c->choices.joinIntoString (";");
        if (dynamic_cast<juce::AudioParameterBool*> (p) != nullptr) line << " | switch";
        if (! p->isAutomatable()) line << " | not automatable";
        lines.add (line);
    }
    return lines;
}

static void testControlList (Proc& proc, const juce::File& goldenDir)
{
    const auto now = dumpLayout (proc);
    juce::StringArray old;
    old.addLines (goldenDir.getChildFile ("layout-0.1.0.txt").loadFileAsString());
    old.removeEmptyStrings();
    CHECK (old.size() == kShippedControls, "reference list has %d controls", old.size());
    CHECK (now.size() >= old.size(), "control count %d is smaller than the shipped %d", now.size(), old.size());
    int same = 0;
    for (int i = 0; i < old.size() && i < now.size(); ++i)
    {
        if (old[i] == now[i]) ++same;
        else std::printf ("control %d differs:\n   shipped: %s\n   now:     %s\n", i, old[i].toRawUTF8(), now[i].toRawUTF8());
    }
    CHECK (same == old.size(), "%d of %d controls identical to 0.1.0 (ids, order, version, range, default, menus)", same, old.size());
    for (int i = old.size(); i < now.size(); ++i)
        CHECK (now[i].contains (" v2 "), "control added after 0.1.0 must be version 2: %s", now[i].toRawUTF8());
    for (auto* p : allParams (proc))
        CHECK (p->paramID.containsOnly ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"), "id %s", p->paramID.toRawUTF8());
    // both decks have the same controls
    int unequal = 0;
    for (int c = 0; c < kDeckControls; ++c)
    {
        auto a = now[c].fromFirstOccurrenceOf (" | range", true, false), b = now[c + kDeckControls].fromFirstOccurrenceOf (" | range", true, false);
        if (a != b) ++unequal;
    }
    CHECK (unequal == 0, "%d controls differ between the decks", unequal);
    std::printf ("control list: %d controls, first %d identical to 0.1.0\n", now.size(), same);
}

// Written once per version (an existing file is never replaced): the control list of 0.1.0, and a saved state in the
// shape this version writes: every control at a random value, and a loop on each deck (whose files no longer exist).
static void writeGolden (const juce::File& goldenDir)
{
    goldenDir.createDirectory();
    const auto list = goldenDir.getChildFile ("layout-0.1.0.txt");
    if (! list.existsAsFile() && juce::String (JucePlugin_VersionString) == "0.1.0")
    {
        Proc proc;
        list.replaceWithText (dumpLayout (proc).joinIntoString ("\n") + "\n", false, false, "\n");
        std::printf ("wrote %s\n", list.getFullPathName().toRawUTF8());
    }
    const auto f = goldenDir.getChildFile (juce::String ("state-") + JucePlugin_VersionString + ".xml");
    if (f.existsAsFile()) { std::printf ("%s exists: not replaced\n", f.getFullPathName().toRawUTF8()); return; }
    Proc proc;
    proc.applyPreset (6);                                     // (its name is saved; the controls are moved all over afterwards)
    std::mt19937 g (2026u);
    for (auto* p : allParams (proc))
        p->setValueNotifyingHost (std::uniform_real_distribution<float> (0.0f, 1.0f) (g));
    proc.setZoom (3);
    juce::MemoryBlock block;
    proc.getStateInformation (block);
    if (auto xml = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize()))
    {
        for (int d = 0; d < 2; ++d)
        {
            auto* e = xml->createNewChildElement ("LOOP");
            e->setAttribute ("deck", d);
            e->setAttribute ("nowId", d == 0 ? "a1b2c3d4e5f60718" : "1122334455667788");
            e->setAttribute ("nowPath", juce::String ("/Volumes/Loops/KIOKUITO/Project loops/2026-12-23 09.00.00 ") + (d == 0 ? "A" : "B") + ".wav");
            e->setAttribute ("nowInFolder", juce::String ("Project loops/2026-12-23 09.00.00 ") + (d == 0 ? "A" : "B") + ".wav");
        }
        xml->createNewChildElement ("OLDLOOPS")->setAttribute ("ids", "99aa bb00cc11dd22ee33");
        xml->writeTo (f);
        std::printf ("wrote %s\n", f.getFullPathName().toRawUTF8());
    }
}

// ------------------------------------------------------------------------------------------------ audio helpers

struct FakeLogic : public juce::AudioPlayHead
{
    bool playing = true;
    double quarters = -1000.0;                                // where the song is; not told while below -100
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo i;
        i.setIsPlaying (playing);
        i.setBpm (120.0);
        if (quarters > -100.0)
        {
            i.setPpqPosition (quarters);
            i.setTimeSignature (juce::AudioPlayHead::TimeSignature { 3, 4 });
            i.setPpqPositionOfLastBarStart (std::floor (quarters / 3.0) * 3.0);
        }
        return i;
    }
};

static float noiseAt (long i, unsigned seed) { uint32_t x = (uint32_t) i * 2654435761u + seed * 977u; x ^= x >> 15; x *= 2246822519u; x ^= x >> 13; x *= 3266489917u; x ^= x >> 16; return 0.4f * ((float) (x & 0xffffff) / 8388608.0f - 1.0f); }

struct Runner
{
    Proc proc;
    FakeLogic logic;
    double rate;
    int block, channels;
    juce::AudioBuffer<float> buffer;
    juce::MidiBuffer midi;
    std::vector<float> in, out, outR;
    long clock = 0;

    explicit Runner (double sr = 48000.0, int blockSize = 256) : rate (sr), block (blockSize)
    {
        proc.setPlayHead (&logic);
        proc.setRateAndBufferSizeDetails (sr, blockSize);
        proc.prepareToPlay (sr, blockSize);
        channels = std::max (proc.getTotalNumInputChannels(), proc.getTotalNumOutputChannels());
        buffer.setSize (channels, blockSize);
    }
    void run (long samples, unsigned seed = 0, unsigned sideSeed = 0)
    {
        for (; samples > 0; samples -= block)
        {
            buffer.clear();
            for (int i = 0; i < block; ++i)
            {
                const float v = seed ? noiseAt (clock + i, seed) : 0.0f;
                buffer.setSample (0, i, v);
                buffer.setSample (1, i, -v);
                if (sideSeed && channels > 3) { buffer.setSample (2, i, noiseAt (clock + i, sideSeed)); buffer.setSample (3, i, noiseAt (clock + i, sideSeed)); }
            }
            const float* l = buffer.getReadPointer (0);
            in.insert (in.end(), l, l + block);
            proc.processBlock (buffer, midi);
            clock += block;
            if (logic.playing && logic.quarters > -100.0) logic.quarters += block * 2.0 / rate;
            out.insert (out.end(), l, l + block);
            outR.insert (outR.end(), buffer.getReadPointer (1), buffer.getReadPointer (1) + block);
        }
        proc.tickNow();
    }
    void tap (const juce::String& id) { set (proc, id, 1.0f); set (proc, id, 0.0f); }
    void record (int d, long n, unsigned seed) { set (proc, deckId (d, dRec), 1.0f); run (n, seed); set (proc, deckId (d, dRec), 0.0f); run (20480, seed); }
    void settle() { for (int i = 0; i < 3; ++i) { proc.getLibrary().waitForWrites(); run (2048); proc.tickNow(); } }
    const DeckView& view (int d) { return proc.getEngine().view (d); }
};

static double rmsOf (const std::vector<float>& v, size_t a, size_t b) { double s = 0; for (size_t i = a; i < b; ++i) s += (double) v[i] * v[i]; return std::sqrt (s / (double) std::max<size_t> (1, b - a)); }
static double loopDifference (Proc& a, Proc& b, int d)
{
    auto x = a.getEngine().snapshot (d), y = b.getEngine().snapshot (d);
    if (x == nullptr || y == nullptr || x->length != y->length) return 1.0e9;
    double e = 0;
    for (int64_t i = 0; i < x->length; ++i) for (int c = 0; c < 2; ++c) e = std::max (e, (double) std::fabs (x->get (c, i) - y->get (c, i)));
    return e;
}
static juce::MemoryBlock saveProject (Proc& p) { juce::MemoryBlock b; p.getStateInformation (b); return b; }
static void openProject (Proc& p, const juce::MemoryBlock& b) { p.setStateInformation (b.getData(), (int) b.getSize()); }
static int filesIn (const juce::File& f) { return f.getNumberOfChildFiles (juce::File::findFiles, "*"); }

// Fresh places for settings and loops, so nothing real is touched.
static juce::File freshHome (const juce::String& name)
{
    const auto f = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("kiokuito-check-" + juce::String (juce::Time::getHighResolutionTicks())).getChildFile (name);
    f.createDirectory();
    Proc::testHome() = f;
    return f;
}

// ------------------------------------------------------------------------------------------------ 2. saved projects

static void testSavedProjects (const juce::File& goldenDir)
{
    freshHome ("saved");
    {
        Proc a;
        std::mt19937 g (31u);
        for (auto* p : allParams (a)) p->setValueNotifyingHost (std::uniform_real_distribution<float> (0.0f, 1.0f) (g));
        a.setZoom (4);
        const auto block = saveProject (a);
        Proc b;
        openProject (b, block);
        int wrong = 0;
        auto pa = allParams (a), pb = allParams (b);
        for (size_t i = 0; i < pa.size(); ++i)
        {
            const float want = momentary (pa[i]->paramID) ? 0.0f : realValue (pa[i]);
            if (std::fabs (realValue (pb[i]) - want) > 1.0e-4f) { ++wrong; std::printf ("  %s is %g, expected %g\n", pa[i]->paramID.toRawUTF8(), realValue (pb[i]), want); }
        }
        CHECK (wrong == 0, "project saved by this version: %d controls changed", wrong);
        CHECK (b.getZoom() == 4, "zoom saved with the project (%d)", b.getZoom());
    }
    for (const char* version : kVersions)
    {
        const auto f = goldenDir.getChildFile (juce::String ("state-") + version + ".xml");
        auto xml = juce::XmlDocument::parse (f);
        CHECK (xml != nullptr, "stored state of %s exists (%s)", version, f.getFullPathName().toRawUTF8());
        if (xml == nullptr) continue;
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary (*xml, block);
        Proc loaded;
        openProject (loaded, block);
        const bool beforeTape = juce::String (version) < "0.3.0";
        int checked = 0, wrong = 0;
        for (auto* e : xml->getChildWithTagNameIterator ("PARAM"))
        {
            const auto id = e->getStringAttribute ("id");
            auto* p = param (loaded, id);
            if (p == nullptr) { ++wrong; std::printf ("  %s: control %s is gone\n", version, id.toRawUTF8()); continue; }
            ++checked;
            const bool silent = beforeTape && (id.startsWith ("tapeA") || id.startsWith ("tapeB") || id.startsWith ("notes"));
            const float want = momentary (id) || silent ? 0.0f : (float) e->getDoubleAttribute ("value");
            if (std::fabs (realValue (p) - want) > 1.0e-4f) { ++wrong; std::printf ("  %s: %s is %g, saved %g\n", version, id.toRawUTF8(), realValue (p), want); }
        }
        CHECK (checked >= kShippedControls && wrong == 0, "project saved by %s: %d controls restored, %d wrong", version, checked, wrong);
        CHECK (loaded.getZoom() == xml->getIntAttribute ("zoom"), "%s: zoom", version);
        CHECK (loaded.shownPreset() == xml->getIntAttribute ("preset", -1) && (! beforeTape || loaded.shownPreset() == -1), "%s: preset", version);
        // its loops are named (their files do not exist here), and saving the project again keeps the links
        loaded.getLibrary().waitForWrites();
        loaded.tickNow();
        CHECK (loaded.getLibrary().status (0).what == LoopLibrary::Status::Missing && loaded.getLibrary().status (1).what == LoopLibrary::Status::Missing, "%s: both loops are known, and missing", version);
        CHECK (loaded.getLibrary().forProject (0).now.id == 0xa1b2c3d4e5f60718ull && loaded.getLibrary().forProject (1).now.id == 0x1122334455667788ull, "%s: the links are kept", version);
        if (xml->getChildByName ("OLDLOOPS") != nullptr)
            CHECK (loaded.getLibrary().replacedIds() == std::vector<uint64_t> ({ 0x99aaull, 0xbb00cc11dd22ee33ull }), "%s: the replaced copies are known", version);
        std::printf ("saved project of %s: %d controls restored exactly\n", version, checked);
    }
    // First load: the engine's own defaults
    Proc fresh;
    const Params want, got = fresh.readParams();
    bool same = got.auxIn == want.auxIn && got.auxOut == want.auxOut && got.feedAB == want.feedAB && got.feedBA == want.feedBA && got.link == want.link
                && got.maxMinutes == want.maxMinutes && got.onPlay == want.onPlay && got.tapeType == want.tapeType && got.rootNote == want.rootNote;
    for (int d = 0; d < 2; ++d)
    {
        const auto &a = want.deck[d], &b = got.deck[d];
        same = same && a.rec == b.rec && a.recStyle == b.recStyle && std::fabs (a.speed - b.speed) < 1e-5f && a.snap == b.snap && a.start == b.start && a.length == b.length
               && std::fabs (a.fadeMs - b.fadeMs) < 1e-3f && a.inLevel == b.inLevel && std::fabs (a.dub - b.dub) < 1e-5f && a.outLevel == b.outLevel
               && a.slew == b.slew && a.monitor == b.monitor && a.recMode == b.recMode && a.playMode == b.playMode && a.heads == b.heads && a.quant == b.quant
               && a.recSync == b.recSync && a.retrigEvery == b.retrigEvery && a.clocks == b.clocks && a.clockTo == b.clockTo && a.tape == b.tape && a.notes == b.notes;
    }
    CHECK (same, "the control defaults are the engine's first-load settings");
    CHECK (Proc::kZooms[fresh.getZoom()] == 1.0f, "default zoom 100%%");
    // Rubbish as project data is ignored
    juce::MemoryBlock junk ("not a project", 13);
    openProject (fresh, junk);
    CHECK (fresh.readParams().maxMinutes == 5, "rubbish as project data changes nothing");
}

static void testPresets()
{
    freshHome ("presets");
    // What a preset may never touch
    auto leftAlone = [] (const juce::String& id)
    {
        if (momentary (id)) return true;
        for (auto* n : { "inLevelA", "inLevelB", "outLevelA", "outLevelB", "auxIn", "auxOut", "feedAB", "feedBA", "link", "maxLoop", "onPlay", "rootNote" }) if (id == n) return true;
        return false;
    };
    Runner r;
    r.record (0, 24064, 51); r.record (1, 20480, 52); r.settle();
    const auto a = r.proc.getEngine().snapshot (0), b = r.proc.getEngine().snapshot (1);
    CHECK (r.proc.shownPreset() == -1, "no preset at first");
    std::mt19937 g (61u);
    juce::StringArray seen;
    for (int i = 0; i < presets::kCount; ++i)
    {
        for (auto* p : allParams (r.proc)) if (! momentary (p->paramID) && p->paramID != maxLoop) p->setValueNotifyingHost (std::uniform_real_distribution<float> (0.0f, 1.0f) (g));
        std::vector<float> before; for (auto* p : allParams (r.proc)) before.push_back (p->getValue());
        r.proc.applyPreset (i);
        int touched = 0, wrong = 0, k = 0; juce::String all;
        for (auto* p : allParams (r.proc)) { if (leftAlone (p->paramID) && p->getValue() != before[(size_t) k]) ++touched; if (! leftAlone (p->paramID)) all << juce::String (p->getValue(), 4) << " "; ++k; }
        const auto want = presets::get (i); const auto got = r.proc.readParams();
        for (int d = 0; d < 2; ++d)
        {
            const auto &x = want.deck, &y = got.deck[d];
            auto near_ = [&wrong] (float u, float v) { if (std::fabs (u - v) > 2.0e-3f) ++wrong; };
            near_ (x.speed, y.speed); near_ (x.start, y.start); near_ (x.length, y.length); near_ (x.fadeMs, y.fadeMs); near_ (x.dub, y.dub); near_ (x.slew, y.slew); near_ (x.tape, y.tape);
            if (x.recStyle != y.recStyle || x.snap != y.snap || x.monitor != y.monitor || x.recMode != y.recMode || x.playMode != y.playMode || x.heads != y.heads || x.quant != y.quant || x.recSync != y.recSync
                || x.retrigEvery != y.retrigEvery || x.clocks != y.clocks || x.clockTo != y.clockTo || x.notes != y.notes) ++wrong;
        }
        CHECK (touched == 0 && wrong == 0 && got.tapeType == want.tapeType && r.proc.shownPreset() == i, "preset %s: %d controls that are not its business, %d settings wrong", presets::name (i), touched, wrong);
        CHECK (! seen.contains (all), "preset %s is like another one", presets::name (i)); seen.add (all);
        if (i == 0) { int off = 0; for (auto* p : allParams (r.proc)) if (! leftAlone (p->paramID) && std::fabs (p->getValue() - p->getDefaultValue()) > 1e-4f) ++off; CHECK (off == 0, "Init: %d controls not at their defaults", off); }
        r.run (20480, 53);
        Proc again; openProject (again, saveProject (r.proc)); CHECK (again.shownPreset() == i, "the preset's name is saved with the project (%d)", again.shownPreset());
    }
    auto same = [] (const std::shared_ptr<Shot>& x, const std::shared_ptr<Shot>& y) { if (x == nullptr || y == nullptr || x->length != y->length) return false; for (int64_t i = 0; i < x->length; ++i) if (x->get (0, i) != y->get (0, i)) return false; return true; };
    CHECK (same (a, r.proc.getEngine().snapshot (0)) && same (b, r.proc.getEngine().snapshot (1)), "all presets later, both loops are untouched");
    CHECK (r.proc.getNumPrograms() == 1, "the presets are not Logic's own, so Logic can never set one by itself");
    // How loud they are, beside Init, with the same loop: none is a shock (those for notes with the root held)
    double least = 100, most = -100, init = 0;
    for (int i = 0; i < presets::kCount; ++i)
    {
        Runner q; q.logic.quarters = 0.0; q.record (0, 96000, 54); q.proc.applyPreset (i); q.midi.clear();
        q.run (4096); q.midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0); q.run (256); q.midi.clear(); const auto from = q.out.size(); q.run (48000 * 4);
        const double lev = 20.0 * std::log10 (rmsOf (q.out, from, q.out.size()) + 1e-9); if (i == 0) init = lev;
        least = std::min (least, lev - init); most = std::max (most, lev - init);
        CHECK (lev - init > -9.0 && lev - init < 5.0, "preset %s: %+.1f dB beside Init", presets::name (i), lev - init);
    }
    std::printf ("saved project: %d presets set what they should and nothing else; %+.1f to %+.1f dB beside Init\n", presets::kCount, least, most);
}

// ------------------------------------------------------------------------------------------------ 3. sound

static void testSound()
{
    freshHome ("sound");
    {
        Runner r;
        r.run (20000, 3);
        CHECK (r.in == r.out, "first load: the track passes through untouched, bit for bit");
        r.record (0, 24064, 4);
        CHECK (std::fabs (r.view (0).loopSeconds * 48000.0 - 24064.0) < 0.5, "Record from its control: a loop of %g samples", r.view (0).loopSeconds * 48000.0);
        const auto a = r.out.size(); r.run (24064 * 2);
        CHECK (rmsOf (r.out, a, r.out.size()) > 0.15, "and it plays (%g)", rmsOf (r.out, a, r.out.size()));
        r.tap (deckId (0, dErase)); r.run (2048);
        CHECK (r.view (0).state == DeckView::Empty, "Erase");
        r.tap (deckId (0, dUndo)); r.run (2048);
        CHECK (r.view (0).state == DeckView::Playing, "Undo");
        r.run (5000); r.tap (deckId (0, dRetrig)); r.run (256);
        CHECK (r.view (0).headSeconds < 0.006, "Retrigger (%g)", r.view (0).headSeconds.load());
        // Logic stops while recording: the Rec button goes off by itself
        set (r.proc, deckId (0, dRec), 1.0f); r.run (4000, 5); r.logic.playing = false; r.run (2048);
        CHECK (realValue (param (r.proc, deckId (0, dRec))) == 0.0f && r.view (0).state == DeckView::Paused, "Logic stopped: Rec goes off, the deck pauses");
        r.logic.playing = true; r.run (2048);
        CHECK (r.view (0).state == DeckView::Playing, "Logic plays: so does the deck");
    }
    // Milestone 2 through its controls: Logic's bars (here of three quarters), the minus button, the clock menu
    {
        Runner r; r.logic.quarters = 0.0;                     // 120 bpm: a bar of 3/4 = 72000 samples
        set (r.proc, deckId (0, dRecSync), 5.0f);
        r.run (5120, 13); set (r.proc, deckId (0, dRec), 1.0f); r.run (70144, 13);
        CHECK (r.view (0).state == DeckView::RecordingFirst, "Rec sync: recording from the bar line");
        set (r.proc, deckId (0, dRec), 0.0f); r.run (92160, 13);
        CHECK (std::lround (r.view (0).loopSeconds * 48000.0) == 72000, "a loop of one bar of 3/4 (%g samples)", r.view (0).loopSeconds * 48000.0);
        auto s = r.proc.getEngine().snapshot (0); long wrong = 0; for (int64_t i = 0; s != nullptr && i < s->length; ++i) if (s->get (0, i) != r.in[(size_t) (72000 + i)]) ++wrong;
        CHECK (s != nullptr && wrong == 0, "exactly that bar (%ld wrong)", wrong);
        set (r.proc, deckId (0, dHeads), 1.0f); r.run (4096);
        for (int k = 0; k < 3; ++k) { r.tap (deckId (0, dRetrig)); r.run (4096); }
        CHECK (r.view (0).heads == 4, "four playheads (%d)", r.view (0).heads.load());
        r.tap (deckId (0, dHeadOff)); r.run (4096);
        CHECK (r.view (0).heads == 3, "Remove playhead (%d)", r.view (0).heads.load());
        set (r.proc, deckId (0, dClockDiv), 12.0f); CHECK (r.proc.readParams().deck[0].clocks == 16, "the Clock menu's thirteenth entry is 16 per loop");
        // A project opened over an armed deck: nothing starts recording
        Runner q; set (q.proc, deckId (0, dMonitor), 1.0f); const auto project = saveProject (q.proc);
        set (q.proc, deckId (0, dRec), 1.0f); q.run (2048, 14); const int was = q.view (0).waiting;
        openProject (q.proc, project); q.run (4096, 14);
        CHECK (was == DeckView::Armed && q.view (0).state == DeckView::Empty && q.view (0).waiting == DeckView::Nothing, "a project opened over an armed deck does not start a recording");
        // When armed, all the way through the switch: arm, record, stop; then the switch is off again
        q.record (0, 0, 14); set (q.proc, deckId (0, dRec), 1.0f); q.run (2048, 14); CHECK (q.view (0).state == DeckView::RecordingFirst || q.view (0).waiting == DeckView::Armed, "armed");
    }
    // Buttons while Logic is not running the plugin at all
    {
        Runner r; r.record (0, 20000, 6);
        juce::Thread::sleep (300);
        r.tap (deckId (0, dErase)); r.proc.tickNow();
        CHECK (r.view (0).state == DeckView::Empty, "Erase works while Logic is stopped");
        r.tap (deckId (0, dUndo)); r.proc.tickNow();
        CHECK (r.view (0).state != DeckView::Empty, "Undo too");
    }
    // Notes from MIDI: any channel, on their exact sample, through every kind of message
    {
        Runner r; r.record (0, 48128, 16); r.run (4096);
        auto send = [&] (const juce::MidiMessage& m, int at) { r.midi.clear(); r.midi.addEvent (m, at); r.run (256); r.midi.clear(); };
        send (juce::MidiMessage::noteOn (1, 72, 0.5f), 10); r.run (4096); CHECK (std::fabs (r.view (0).speed - 1.0) < 1e-6 && r.proc.noteSeen(), "Notes off: notes do nothing");
        set (r.proc, "notesA", 1.0f); r.run (512); send (juce::MidiMessage::noteOn (7, 72, 0.5f), 10); r.run (8192); CHECK (std::fabs (r.view (0).speed - 2.0) < 1e-4, "Pitch: an octave up on channel 7 (%g)", r.view (0).speed.load());
        set (r.proc, rootNote, 72.0f); r.run (8192); CHECK (std::fabs (r.view (0).speed - 1.0) < 1e-4, "Root note C4 (%g)", r.view (0).speed.load());
        set (r.proc, "notesA", 2.0f); r.run (8192); const auto from = r.out.size(); send (juce::MidiMessage::noteOn (1, 72, 0.5f), 100); r.run (4096);
        double e = 0; for (size_t i = 200; i < 3000; ++i) e = std::max (e, (double) std::fabs (r.out[from + 100 + i] - r.in[i])); CHECK (e < 1e-6, "Pitch + retrigger: from Start, on the note's sample (%g)", e);
        set (r.proc, "notesA", 3.0f); r.run (4096); CHECK (r.view (0).state == DeckView::Resting, "Held notes: waiting");
        send (juce::MidiMessage::noteOn (1, 72, 0.5f), 0); r.run (4096); CHECK (r.view (0).state == DeckView::Playing, "a key"); send (juce::MidiMessage::noteOn (1, 72, 0.0f), 0); r.run (4096); CHECK (r.view (0).state == DeckView::Resting, "a note-on without velocity lets go");
        send (juce::MidiMessage::noteOn (2, 70, 0.5f), 0); r.run (1024); send (juce::MidiMessage::allNotesOff (2), 0); r.run (4096); CHECK (r.view (0).state == DeckView::Resting, "All notes off");
        // More than anyone can play, in one block; then all let go
        r.midi.clear(); for (int i = 0; i < 3000; ++i) r.midi.addEvent (juce::MidiMessage::noteOn (1, i % 128, 0.5f), i % 256); for (int i = 0; i < 128; ++i) r.midi.addEvent (juce::MidiMessage::noteOff (1, i), 255); r.run (256); r.midi.clear(); r.run (4096);
        CHECK (r.view (0).state == DeckView::Resting, "3000 notes in a block: no key hangs");
        // An over-long block keeps its notes in place
        Runner q (48000.0, 64); q.record (0, 32768, 17); set (q.proc, "notesA", 3.0f); q.run (4096);
        juce::AudioBuffer<float> big (q.channels, 40000); big.clear(); juce::MidiBuffer m; m.addEvent (juce::MidiMessage::noteOn (1, 60, 0.5f), 20000); m.addEvent (juce::MidiMessage::noteOff (1, 60), 30000); q.proc.processBlock (big, m);
        auto loudest = [&] (int a, int b) { return big.getMagnitude (0, a, b - a); };
        CHECK (loudest (0, 20000) == 0.0f && loudest (20100, 30000) > 0.2f && loudest (32000, 40000) == 0.0f && m.isEmpty(), "an over-long block: the note from 20000 to 30000 (%g %g %g)", loudest (0, 20000), loudest (20100, 30000), loudest (32000, 40000));
    }
    // Bus layouts
    {
        Proc p;
        auto layout = p.getBusesLayout();
        const auto off = juce::AudioChannelSet::disabled(), mono = juce::AudioChannelSet::mono(), stereo = juce::AudioChannelSet::stereo();
        auto ok = [&] (juce::AudioChannelSet in, juce::AudioChannelSet side, juce::AudioChannelSet out)
        {
            layout.inputBuses.getReference (0) = in; layout.inputBuses.getReference (1) = side; layout.outputBuses.getReference (0) = out;
            return p.checkBusesLayoutSupported (layout);
        };
        CHECK (ok (stereo, off, stereo) && ok (mono, off, stereo) && ok (mono, off, mono) && ok (stereo, stereo, stereo) && ok (mono, mono, stereo), "mono, stereo and mono-to-stereo, with and without side chain");
        CHECK (! ok (off, off, stereo) && ! ok (stereo, off, juce::AudioChannelSet::create5point1()), "nothing else");
        // mono in, mono out
        CHECK (p.setBusesLayout ([&] { auto l = layout; l.inputBuses.getReference (0) = mono; l.inputBuses.getReference (1) = off; l.outputBuses.getReference (0) = mono; return l; }()), "mono can be set");
        p.setRateAndBufferSizeDetails (44100.0, 128); p.prepareToPlay (44100.0, 128);
        juce::AudioBuffer<float> b (1, 128); juce::MidiBuffer m; bool same = true;
        for (int k = 0; k < 50; ++k) { for (int i = 0; i < 128; ++i) b.setSample (0, i, noiseAt (k * 128 + i, 7)); auto before = b; p.processBlock (b, m); for (int i = 0; i < 128; ++i) if (std::fabs (b.getSample (0, i) - before.getSample (0, i)) > 1e-7f) same = false; }
        CHECK (same, "a mono track passes through untouched");
    }
    // The side chain is heard only when the track has been silent for two seconds
    {
        Runner r;
        r.run (48000, 8, 9);
        CHECK (r.in == r.out, "with sound on the track the side chain is ignored");
        r.run (48000 * 3, 0, 9);
        const auto n = r.out.size();
        double err = 0; for (size_t i = n - 20000; i < n; ++i) err = std::max (err, (double) std::fabs (r.out[i] - noiseAt ((long) i, 9)));
        CHECK (err < 1e-6, "with a silent track the side chain stands in (%g)", err);
    }
    // A block larger than announced, and an empty one
    {
        Runner r (48000.0, 64);
        juce::AudioBuffer<float> big (r.channels, 40000), none (r.channels, 0);
        juce::MidiBuffer m;
        for (int c = 0; c < r.channels; ++c) for (int i = 0; i < 40000; ++i) big.setSample (c, i, c < 2 ? noiseAt (i, 12) : 0.0f);
        auto before = big;
        r.proc.processBlock (big, m);
        r.proc.processBlock (none, m);
        bool same = true; for (int i = 0; i < 40000; ++i) if (big.getSample (1, i) != before.getSample (1, i)) same = false;
        CHECK (same, "an over-long block passes whole");
    }
}

// ------------------------------------------------------------------------------------------------ 4. loops and projects

static void testLoopsInProjects()
{
    const auto home = freshHome ("projects"), folder = home.getChildFile ("KIOKUITO");
    juce::MemoryBlock project;
    Runner a;
    a.record (0, 60160, 21); a.record (1, 33280, 22);
    set (a.proc, deckId (1, dSpeed), -0.3f);
    project = saveProject (a.proc);
    CHECK (project.getSize() < 20000, "the project stays small: %d bytes", (int) project.getSize());
    a.settle();
    CHECK (filesIn (folder.getChildFile ("Project loops")) == 2, "two loops, two files in Project loops");
    CHECK (saveProject (a.proc) == project && filesIn (folder.getChildFile ("Project loops")) == 2, "saved again without a change: the same data, no new files");
    {
        Runner b;
        openProject (b.proc, project);
        b.settle();
        CHECK (loopDifference (a.proc, b.proc, 0) < 1e-6 && loopDifference (a.proc, b.proc, 1) < 1e-6, "reopened: both loops are back");
        CHECK (b.proc.getLibrary().status (0).what == LoopLibrary::Status::Saved && std::fabs (b.proc.readParams().deck[1].speed + 0.3f) < 1e-4f, "with their settings");
        // The panel's Save, then Load on another deck
        CHECK (b.proc.getLibrary().save (0), "Save");
        b.settle();
        const auto saved = folder.getChildFile ("Saved loops").findChildFiles (juce::File::findFiles, false, "*.wav");
        CHECK (saved.size() == 1, "one file in Saved loops");
        b.proc.loadLoop (1, saved[0]);
        b.settle();
        CHECK (b.view (1).loopSeconds == b.view (0).loopSeconds, "loaded onto deck B");
        // A project opened at another sample rate
        Runner c (44100.0);
        openProject (c.proc, project);
        c.settle();
        CHECK (std::fabs (c.view (0).loopSeconds - 60160.0 / 48000.0) < 1e-9, "at another sample rate the loop is just as long (%g s)", c.view (0).loopSeconds.load());
        CHECK (loopDifference (a.proc, c.proc, 0) < 1e-6, "and still the same sound, sample for sample");
    }
    // The project remembers which copies it no longer uses, and the Old loops list knows them again
    {
        Runner b; openProject (b.proc, project); b.settle();
        const auto was = b.proc.getLibrary().forProject (0).now.id;
        set (b.proc, deckId (0, dRec), 1.0f); b.run (4096, 25); set (b.proc, deckId (0, dRec), 0.0f); b.run (4096);
        saveProject (b.proc); b.settle(); const auto later = saveProject (b.proc);
        CHECK (b.proc.getLibrary().replacedIds() == std::vector<uint64_t> { was }, "one replaced copy");
        Runner c; openProject (c.proc, later); c.settle();
        CHECK (c.proc.getLibrary().replacedIds() == std::vector<uint64_t> { was }, "still known when the project is opened again");
        CHECK (saveProject (c.proc) == later, "and saved again the same");
    }
    // A project saved while a recording is running never opens recording
    set (a.proc, deckId (0, dRec), 1.0f); a.run (4096, 23);
    const auto running = saveProject (a.proc);
    CHECK (a.view (0).state == DeckView::Overdubbing, "saving does not stop the recording");
    { Runner b; openProject (b.proc, running); b.settle(); CHECK (b.view (0).state == DeckView::Playing && realValue (param (b.proc, deckId (0, dRec))) == 0.0f, "reopened: playing, not recording"); }
    set (a.proc, deckId (0, dRec), 0.0f); a.run (4096);

    // The loop folder is remembered on this computer; loops found when the folder is chosen
    const auto other = home.getChildFile ("Elsewhere");
    folder.moveFileTo (other);
    {
        Runner b; openProject (b.proc, project); b.settle();
        CHECK (b.proc.getLibrary().status (0).what == LoopLibrary::Status::Missing && ! folder.exists(), "folder gone: loop missing, nothing made");
        b.run (20000, 24);
        CHECK (b.view (0).state == DeckView::Empty, "the deck stays empty and usable");
        b.proc.setLoopFolder (other); b.settle();
        CHECK (loopDifference (a.proc, b.proc, 1) < 1e-6, "the folder chosen: the loops are back");
        Proc next;
        CHECK (next.getLoopFolder() == other, "the next plugin uses the chosen folder (%s)", next.getLoopFolder().getFullPathName().toRawUTF8());
    }
    std::printf ("saved project with loops: opened, moved, reopened at another rate; project data %d bytes\n", (int) project.getSize());
}

// ------------------------------------------------------------------------------------------------ 5. bounces

static void testBounce()
{
    const auto home = freshHome ("bounce");
    // Recording by automation in a bounce that runs as fast as it can: nothing is lost
    Runner r (48000.0, 1024);
    r.proc.setNonRealtime (true);
    set (r.proc, deckId (0, dRec), 1.0f); set (r.proc, deckId (1, dRec), 1.0f);
    const auto t0 = std::chrono::steady_clock::now();
    r.run (48000L * 120 / 1024 * 1024, 41);
    const double took = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    set (r.proc, deckId (0, dRec), 0.0f); set (r.proc, deckId (1, dRec), 0.0f);
    r.run (20480, 41);
    auto s = r.proc.getEngine().snapshot (1);
    long wrong = 0;
    if (s != nullptr) for (int64_t i = 0; i < s->length; ++i) if (s->get (0, i) != r.in[(size_t) i]) ++wrong;
    CHECK (s != nullptr && s->length > 5000000 && wrong == 0, "two minutes recorded on both decks in %.1f s: %ld samples lost", took, wrong);

    // Two bounces of the same project are identical
    const auto project = saveProject (r.proc);
    r.settle();
    auto bounce = [&]
    {
        Runner b (48000.0, 512);
        b.proc.setNonRealtime (true);
        openProject (b.proc, project);
        set (b.proc, deckId (0, dSpeed), 0.37f); set (b.proc, deckId (1, dSpeed), -0.61f); set (b.proc, deckId (0, dLength), 0.3f);
        b.logic.playing = false; b.settle();
        b.proc.prepareToPlay (48000.0, 512); b.logic.playing = true;
        const auto from = b.out.size();
        for (int k = 0; k < 40; ++k) { set (b.proc, deckId (0, dStart), 0.5f + 0.4f * std::sin ((float) k)); if (k == 10) set (b.proc, deckId (1, dRec), 1.0f); if (k == 20) set (b.proc, deckId (1, dRec), 0.0f); b.run (5120, 42 + (unsigned) k); }
        return std::vector<float> (b.out.begin() + (long) from, b.out.end());
    };
    // (the same input clock in both, so the same input)
    const auto one = bounce(), two = bounce();
    CHECK (one == two && rmsOf (one, 0, one.size()) > 0.05, "two bounces of a project, with automation and recording, are the same to the last bit");
    // A bounce begun the moment the project is opened has the loops from its first sample
    {
        Runner b (48000.0, 512);
        b.proc.setNonRealtime (true);
        openProject (b.proc, project);
        b.run (4096);
        CHECK (rmsOf (b.out, 1024, 4096) > 0.05, "a bounce right after opening the project waits for its loops (%g)", rmsOf (b.out, 1024, 4096));
    }
    std::printf ("bounce: two decks recorded %.0f times faster than real time without losing a sample; two bounces identical\n", 120.0 / took);
}

// ------------------------------------------------------------------------------------------------ 6. panel

static std::vector<juce::Component*> controlsOf (KiokuitoPanel& panel)
{
    std::vector<juce::Component*> controls;
    for (auto* c : panel.getChildren()) if (c != &panel.getBackdrop()) controls.push_back (c);
    return controls;
}

// Texts: on the panel, none touching another, none on a control. Returns how many texts there are.
static int checkTexts (KiokuitoPanel& panel, const char* what)
{
    using namespace KkStyle;
    const auto boxes = panel.textBoxes();
    int outside = 0, touching = 0, onControl = 0;
    for (size_t i = 0; i < boxes.size(); ++i)
    {
        const auto& b = boxes[i];
        if (b.getX() < 4.0f || b.getRight() > (float) panelW - 4.0f || b.getY() < 0.0f || b.getBottom() > (float) panelH) ++outside;
        for (size_t j = i + 1; j < boxes.size(); ++j)
            if (b.reduced (0.3f).intersects (boxes[j].reduced (0.3f)))
                if (++touching < 8) std::printf ("  %s: texts touch: %s and %s\n", what, b.toString().toRawUTF8(), boxes[j].toString().toRawUTF8());
        for (auto* c : controlsOf (panel))
        {
            const auto r = c->getBounds().toFloat();
            const auto m = r.getCentre();
            bool hit;
            if (dynamic_cast<KkKnob*> (c) != nullptr)      hit = b.getConstrainedPoint (m).getDistanceFrom (m) < r.getWidth() * 0.5f - 2.5f;
            else if (dynamic_cast<KkReel*> (c) != nullptr) hit = b.getConstrainedPoint (m).getDistanceFrom (m) < KkReel::kR + 10.0f;
            else                                           hit = b.reduced (0.3f).intersects (r.reduced (1.0f));
            if (hit && ++onControl < 8)
                std::printf ("  %s: text %s lies on control %s %s\n", what, b.toString().toRawUTF8(), c->getName().toRawUTF8(), c->getBounds().toString().toRawUTF8());
        }
    }
    CHECK (outside == 0 && touching == 0 && onControl == 0, "%s: %d texts: %d off the panel, %d pairs touching, %d on a control",
           what, (int) boxes.size(), outside, touching, onControl);
    return (int) boxes.size();
}

static void testPanel()
{
    using namespace KkStyle;
    const auto home = freshHome ("panel");
    const float w = titleWidth();
    CHECK (w > 60.0f && w <= titleRight - titleLeft, "title width %.1f fits the title area (%.0f)", w, titleRight - titleLeft);
    std::printf ("title \"KIOKUITO\": %.1f of %.0f panel units\n", w, titleRight - titleLeft);

    // Every zoom: window size, and the title in the drawn pixels
    for (int z = 0; z < Proc::kNumZooms; ++z)
    {
        Proc proc;
        proc.setZoom (z);
        std::unique_ptr<juce::AudioProcessorEditor> ed (proc.createEditor());
        const float s = Proc::kZooms[z];
        CHECK (ed->getWidth() == juce::roundToInt (panelW * s) && ed->getHeight() == juce::roundToInt (panelH * s), "zoom %.0f%%: window %d x %d", s * 100.0f, ed->getWidth(), ed->getHeight());
        const auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
        CHECK (img.isValid() && img.getWidth() == ed->getWidth(), "zoom %.0f%%: the panel draws", s * 100.0f);
        int spill = 0, inside = 0;
        for (int y = (int) (10 * s); y < (int) (40 * s); ++y)
        {
            for (int x = (int) std::ceil (titleLeft * s); x < (int) (titleRight * s); ++x) if (img.getPixelAt (x, y).getBrightness() > 0.6f) ++inside;
            for (int x = (int) std::ceil ((ornamentLeftEnd + 1.5f) * s); x < (int) ((titleLeft - 0.5f) * s); ++x) if (img.getPixelAt (x, y).getBrightness() > 0.6f) ++spill;
            for (int x = (int) std::ceil ((titleRight + 0.5f) * s); x < (int) ((ornamentRightStart - 1.5f) * s); ++x) if (img.getPixelAt (x, y).getBrightness() > 0.6f) ++spill;
        }
        CHECK (inside > 60 && spill == 0, "zoom %.0f%%: title drawn inside its ornaments (%d lit pixels inside, %d outside)", s * 100.0f, inside, spill);
    }

    Runner r;
    auto& proc = r.proc;
    std::unique_ptr<juce::AudioProcessorEditor> edBase (proc.createEditor());
    auto* ed = dynamic_cast<KiokuitoAudioProcessorEditor*> (edBase.get());
    if (ed == nullptr) { CHECK (false, "the panel opens"); return; }
    auto& panel = ed->getPanel();
    CHECK (panel.getBackdrop().getCachedComponentImage() != nullptr, "the panel's fixed artwork is stored as a picture");
    const int texts = checkTexts (panel, "first load");

    // Controls: inside the panel, not overlapping, labels and menu entries fit
    const auto controls = controlsOf (panel);
    int menus = 0, tooWide = 0, switches = 0, notFit = 0, outside = 0, overlapping = 0;
    for (auto* c : controls)
    {
        if (c->getX() < 0 || c->getY() < 0 || c->getRight() > panelW || c->getBottom() > panelH) ++outside;
        if (auto* cb = dynamic_cast<juce::ComboBox*> (c))
        {
            ++menus;
            const float room = KkLookAndFeel::menuTextRoom (*cb);
            for (int i = 0; i < cb->getNumItems(); ++i)
                if (const float t = widthOf (cb->getItemText (i), menuFont()); t > room && ++tooWide < 8) std::printf ("  menu text too wide: %s (%.1f of %.1f)\n", cb->getItemText (i).toRawUTF8(), t, room);
        }
        if (auto* sg = dynamic_cast<KkSegments*> (c)) { ++switches; if (! sg->labelsFit() && ++notFit < 8) std::printf ("  switch labels do not fit: %s\n", sg->getLabels().joinIntoString (",").toRawUTF8()); }
        if (auto* pb = dynamic_cast<KkPush*> (c)) if (! pb->labelFits() && ++notFit < 8) std::printf ("  button label does not fit: %s\n", pb->getName().toRawUTF8());
    }
    auto isReel = [] (juce::Component* c) { return dynamic_cast<KkReel*> (c) != nullptr; };
    for (size_t i = 0; i < controls.size(); ++i)
        for (size_t j = i + 1; j < controls.size(); ++j)
        {
            auto *a = controls[i], *b = controls[j];
            bool hit = a->getBounds().intersects (b->getBounds());
            if (hit && (isReel (a) || isReel (b)))                 // a reel is round
            {
                const auto m = (isReel (a) ? a : b)->getBounds().toFloat().getCentre();
                hit = (isReel (a) ? b : a)->getBounds().toFloat().getConstrainedPoint (m).getDistanceFrom (m) < KkReel::kR + 10.0f;
            }
            if (hit && ++overlapping < 6) std::printf ("  controls overlap: %s (%s) and %s (%s)\n", a->getName().toRawUTF8(), a->getBounds().toString().toRawUTF8(), b->getName().toRawUTF8(), b->getBounds().toString().toRawUTF8());
        }
    CHECK (outside == 0 && overlapping == 0, "%d controls outside the panel, %d pairs overlap", outside, overlapping);
    CHECK (tooWide == 0 && notFit == 0, "%d menu entries too wide (of %d menus), %d labels that do not fit", tooWide, menus, notFit);
    std::printf ("panel: %d texts and %d controls, none touching or overlapping; %d menus and %d switches whose texts all fit\n", texts, (int) controls.size(), menus, switches);

    // Every control of the list is on the panel, and works
    int missing = 0, wrongState = 0;
    for (int i = 0; i < (int) allParams (proc).size(); ++i)
    {
        const auto id = allParams (proc)[(size_t) i]->paramID;
        auto* c = panel.findControl (id);
        if (c == nullptr) { ++missing; std::printf ("  not on the panel: %s\n", id.toRawUTF8()); continue; }
        const bool idle = id.startsWith ("headOff");           // (dimmed with one playhead, as there is none to remove)
        if (! c->isEnabled() || idle != (dimOf (*c) < 0.99f)) { ++wrongState; std::printf ("  %s should work\n", id.toRawUTF8()); }
    }
    CHECK (missing == 0 && wrongState == 0, "%d controls not on the panel, %d wrongly dimmed or lit", missing, wrongState);

    // Every knob at each end, and in between: the values still fit
    for (const float end : { 0.0f, 0.333f, 0.77f, 1.0f })
    {
        for (auto* p : allParams (proc)) if (dynamic_cast<juce::AudioParameterFloat*> (p) != nullptr) p->setValueNotifyingHost (end);
        panel.tickNow();
        checkTexts (panel, "every knob at one end");
    }
    for (auto* p : allParams (proc)) p->setValueNotifyingHost (p->getDefaultValue());
    CHECK (panel.findControl ("speedA") != nullptr && (panel.tickNow(), panel.shownText ("speedA")) == "1.00x" && panel.shownText ("inLevelA") == "0.0 dB" && panel.shownText ("lengthA") == "full" && panel.shownText ("auxIn") == "BOTH",
           "values read %s, %s, %s, %s", panel.shownText ("speedA").toRawUTF8(), panel.shownText ("inLevelA").toRawUTF8(), panel.shownText ("lengthA").toRawUTF8(), panel.shownText ("auxIn").toRawUTF8());

    // Recording from the panel, and what it says at each step
    auto* rec = dynamic_cast<KkButton*> (panel.findControl ("recA"));
    auto tick = [&] { proc.tickNow(); panel.tickNow(); };
    auto says = [&] (int d, const char* status, const char* detail, const char* when)
    {
        tick();
        CHECK (panel.statusWords (d) == status && panel.detailWords (d).startsWith (detail), "%s: \"%s\" / \"%s\"", when, panel.statusWords (d).toRawUTF8(), panel.detailWords (d).toRawUTF8());
        checkTexts (panel, when);
    };
    says (0, "EMPTY", "press REC", "empty deck");
    CHECK (panel.findControl (maxLoop)->isEnabled(), "Max loop can be chosen while both decks are empty");
    rec->press(); rec->release(); r.run (30720, 3);
    says (0, "NOT SAVED", "recording: first loop", "first recording");
    rec->press(); rec->release(); r.run (20480);
    says (0, "NOT SAVED", "kept when you save", "recorded");
    CHECK (! panel.findControl (maxLoop)->isEnabled() && dimOf (*panel.findControl (maxLoop)) < 0.99f, "Max loop is greyed out while a deck holds a loop");
    rec->press(); rec->release(); r.run (4096, 3);
    says (0, "NOT SAVED", "recording: overdub", "overdub");
    rec->press(); rec->release(); r.run (2048);
    dynamic_cast<KkPush*> (panel.findControl ("saveA"))->click();
    r.settle();
    says (0, "SAVED", "KIOKUITO A", "saved");
    CHECK (panel.messageWords().contains ("saved as"), "and the message says so: %s", panel.messageWords().toRawUTF8());
    CHECK (filesIn (home.getChildFile ("KIOKUITO/Saved loops")) == 1, "one file");
    auto hit = [&] (const char* id) { auto* b = dynamic_cast<KkButton*> (panel.findControl (id)); b->press(); r.run (512); b->release(); r.run (2048); };
    hit ("eraseA"); says (0, "EMPTY", "press REC", "erased");
    hit ("undoA");  says (0, "SAVED", "KIOKUITO A", "undone");
    r.logic.playing = false; r.run (2048); says (0, "SAVED", "paused", "Logic stopped");
    hit ("retrigA"); says (0, "SAVED", "KIOKUITO A", "Retrig while stopped");
    r.logic.playing = true; r.run (2048);
    dynamic_cast<KkPush*> (panel.findControl ("saveB"))->click(); tick();
    CHECK (panel.messageWords().contains ("Deck B is empty"), "saving an empty deck: %s", panel.messageWords().toRawUTF8());
    // A recording that can't get anywhere says why
    set (proc, "speedB", 0.0f); set (proc, "recB", 1.0f); for (int i = 0; i < 15; ++i) { r.run (512, 3); panel.tickNow(); }
    CHECK (panel.messageWords().contains ("Speed is stopped"), "recording with the tape stopped: %s", panel.messageWords().toRawUTF8());
    checkTexts (panel, "speed message");
    set (proc, "recB", 0.0f); r.run (1024); set (proc, "speedB", 0.5f); r.run (1024);
    juce::Thread::sleep (300); set (proc, "recB", 1.0f); for (int i = 0; i < 15; ++i) panel.tickNow();
    CHECK (panel.messageWords().contains ("press Play in Logic"), "recording while Logic is stopped: %s", panel.messageWords().toRawUTF8());
    checkTexts (panel, "waiting message");
    set (proc, "recB", 0.0f); r.run (1024);

    // Link: one click on, deck B's controls dim, another click off
    auto* lk = dynamic_cast<KkButton*> (panel.findControl (KkParams::link));
    lk->press(); lk->release(); r.run (1024); tick();
    CHECK (proc.readParams().link && dimOf (*panel.findControl ("speedB")) < 0.99f && dimOf (*panel.findControl ("speedA")) > 0.99f, "Link dims deck B's controls");
    lk->press(); lk->release(); tick();
    CHECK (! proc.readParams().link && dimOf (*panel.findControl ("speedB")) > 0.99f, "and lights them again");

    // Reels: only the round part takes the mouse; holding stops the tape, letting go lets it run
    auto* reel = dynamic_cast<KkReel*> (panel.findControl ("reelA"));
    CHECK (reel->hitTest (108, 30) && ! reel->hitTest (3, 3), "the reel is round to the mouse too");
    auto mouse = [&] (float x, float y) { return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), { x, y }, {}, 1.0f, 0, 0, 0, 0, reel, reel, juce::Time::getCurrentTime(), { x, y }, juce::Time::getCurrentTime(), 1, false); };
    reel->mouseDown (mouse (108, 40)); r.run (24000);
    CHECK (std::fabs (r.view (0).speed) < 0.01f, "the reel held: the tape stands still (%g)", r.view (0).speed.load());
    juce::Thread::sleep (20); reel->mouseDrag (mouse (98, 41)); juce::Thread::sleep (20); reel->mouseDrag (mouse (88, 43)); r.run (4800);
    CHECK (r.view (0).speed < -0.02f, "pulled backwards: it runs backwards (%g)", r.view (0).speed.load());
    reel->mouseUp (mouse (88, 43)); r.run (24000);
    CHECK (std::fabs (r.view (0).speed - 1.0f) < 1e-4f, "let go: back to Speed (%g)", r.view (0).speed.load());

    // Milestone 2 on the panel: words and lamps
    {
        Runner q; q.logic.quarters = 1.0;
        std::unique_ptr<juce::AudioProcessorEditor> e2 (q.proc.createEditor());
        auto& pn = dynamic_cast<KiokuitoAudioProcessorEditor*> (e2.get())->getPanel();
        auto* rq = dynamic_cast<KkButton*> (pn.findControl ("recA"));
        auto press = [&] { rq->press(); rq->release(); q.run (2048, 15); };
        auto words = [&] (const char* detail, int lamp, const char* when)      // lamp: 0 dark, 1 lit, 2 blinking
        {
            int lit = 0; for (int i = 0; i < 32; ++i) { q.proc.tickNow(); pn.tickNow(); if (rq->lampLit()) ++lit; }
            CHECK (pn.detailWords (0).startsWith (detail) && (lamp == 0 ? lit == 0 : lamp == 1 ? lit == 32 : lit == 16), "%s: \"%s\", lamp lit %d of 32", when, pn.detailWords (0).toRawUTF8(), lit);
            CHECK (widthOf (pn.detailWords (0), font (11.0f)) <= 188.0f, "%s: the words fit (%.0f)", when, widthOf (pn.detailWords (0), font (11.0f)));
            checkTexts (pn, when);
        };
        set (q.proc, "monitorA", 1.0f); q.run (512);
        press(); words ("armed", 2, "armed");
        press(); words ("recording: first", 1, "armed, second press");
        press(); q.proc.tickNow(); q.run (20480); words ("kept when", 0, "armed, third press");
        CHECK (realValue (param (q.proc, "recA")) == 0.0f, "and the switch is off again");
        press(); dynamic_cast<KkButton*> (pn.findControl ("eraseA"))->press(); dynamic_cast<KkButton*> (pn.findControl ("eraseA"))->release(); q.run (2048); q.proc.tickNow(); q.run (2048);
        words ("kept when", 0, "disarmed");
        set (q.proc, "monitorA", 0.0f); set (q.proc, "recSyncA", 8.0f); q.run (512);
        press(); words ("waiting: records from", 2, "waiting for the line");
        q.logic.playing = false; q.run (2048); words ("waiting: records when", 2, "waiting for Play");
        press(); words ("paused", 0, "called off");
        q.logic.playing = true; set (q.proc, "recSyncA", 0.0f); q.run (2048); press(); set (q.proc, "recSyncA", 8.0f); q.run (512); press(); words ("recording: stops", 0, "waiting to stop");
        set (q.proc, "recSyncA", 0.0f); q.run (2048);
        set (q.proc, "playModeA", 1.0f); q.run (102400); words ("one-shot", 0, "one-shot, waiting");
        set (q.proc, "headsA", 1.0f); set (q.proc, "slewA", 0.5f); set (q.proc, "playModeA", 0.0f); q.run (4096);
        for (int k = 0; k < 3; ++k) { q.tap ("retrigA"); q.run (2560); }
        pn.tickNow();
        auto* minus = dynamic_cast<KkPush*> (pn.findControl ("headOffA"));
        CHECK (dimOf (*minus) > 0.99f && q.view (0).heads == 4 && pn.shownText ("slewA") == "224 ms", "four playheads; Slew reads %s", pn.shownText ("slewA").toRawUTF8());
        minus->click(); q.run (2048); CHECK (q.view (0).heads == 3, "the minus button");
        checkTexts (pn, "four playheads");
    }

    // Milestone 3 on the panel: the PRESET menu, Tape, Root note, and the words about notes
    {
        Runner q;
        std::unique_ptr<juce::AudioProcessorEditor> e2 (q.proc.createEditor());
        auto& pn = dynamic_cast<KiokuitoAudioProcessorEditor*> (e2.get())->getPanel();
        auto& menu = pn.getPresetMenu();
        pn.tickNow();
        CHECK (menu.isEnabled() && menu.getNumItems() == presets::kCount && menu.getSelectedId() == 0 && menu.getTextWhenNothingSelected() == "PRESET", "the PRESET menu: %d entries, none chosen", menu.getNumItems());
        q.record (0, 24064, 18);
        menu.setSelectedId (8, juce::sendNotificationSync); q.run (4096); pn.tickNow();
        CHECK (q.proc.readParams().deck[1].notes == NotesHeld && menu.getText() == "TAPE KEYS" && pn.shownText ("tapeA") == "35%", "Tape Keys chosen (%s, Tape %s)", menu.getText().toRawUTF8(), pn.shownText ("tapeA").toRawUTF8());
        CHECK (pn.detailWords (0) == "plays while a key is held" && pn.messageWords().startsWith ("No notes yet"), "%s / %s", pn.detailWords (0).toRawUTF8(), pn.messageWords().toRawUTF8());
        CHECK (widthOf (pn.detailWords (0), font (11.0f)) <= 188.0f && widthOf (pn.messageWords(), font (12.0f)) <= 580.0f, "the words fit (%.0f, %.0f)", widthOf (pn.detailWords (0), font (11.0f)), widthOf (pn.messageWords(), font (12.0f)));
        checkTexts (pn, "Tape Keys");
        q.midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.5f), 0); q.run (256); q.midi.clear(); q.run (2048); pn.tickNow();
        CHECK (pn.messageWords().isEmpty() && q.view (0).state == DeckView::Playing, "a note: the message goes, the loop plays (%s)", pn.messageWords().toRawUTF8());
        // The same preset again, after a knob was moved
        set (q.proc, "tapeA", 0.9f); menu.setSelectedId (0, juce::dontSendNotification); menu.setSelectedId (8, juce::sendNotificationSync);
        CHECK (std::fabs (q.proc.readParams().deck[0].tape - 0.35f) < 1e-4f, "the same preset can be chosen again");
        CHECK (pn.rootMenu().getNumItems() == 73, "Root note: %d notes", pn.rootMenu().getNumItems());
        int fits = 0; for (int n = 24; n <= 96; ++n) { pn.chooseRoot (n); pn.tickNow(); if (q.proc.readParams().rootNote == n && dynamic_cast<KkPush*> (pn.findControl (rootNote))->labelFits()) ++fits; }
        CHECK (fits == 73, "each can be chosen, and its name fits (%d)", fits);
        for (int t = 0; t < 4; ++t) { set (q.proc, tapeType, (float) t); CHECK (q.proc.readParams().tapeType == t, "Tape type"); }
        std::printf ("panel: PRESET menu with %d entries, Tape, Tape type, Notes and Root note work\n", menu.getNumItems());
    }

    // The Old loops list
    {
        const auto place = freshHome ("oldloops");
        Runner q; q.record (0, 20480, 16); saveProject (q.proc); q.settle();
        for (int k = 0; k < 3; ++k) { set (q.proc, "recA", 1.0f); q.run (4096, 17 + (unsigned) k); set (q.proc, "recA", 0.0f); q.run (4096); saveProject (q.proc); q.settle(); }
        { Runner o; for (int k = 0; k < 16; ++k) { set (o.proc, "recA", 1.0f); o.run (4096, 30 + (unsigned) k); set (o.proc, "recA", 0.0f); o.run (4096); saveProject (o.proc); o.settle(); } }
        const auto loops = place.getChildFile ("KIOKUITO/Project loops");
        CHECK (filesIn (loops) == 20, "%d files", filesIn (loops));
        std::unique_ptr<juce::AudioProcessorEditor> e2 (q.proc.createEditor());
        auto* ed2 = dynamic_cast<KiokuitoAudioProcessorEditor*> (e2.get());
        auto& pn = ed2->getPanel(); auto& list = ed2->getOldLoops();
        auto look = [&] { q.proc.getLibrary().waitForWrites(); pn.tickNow(); };
        auto fits = [&] (const char* when)
        {
            std::vector<juce::Rectangle<float>> boxes; textLog() = &boxes;
            juce::Image img (juce::Image::ARGB, list.getWidth(), list.getHeight(), true); juce::Graphics g (img); list.paint (g); textLog() = nullptr;
            int bad = 0;
            for (size_t i = 0; i < boxes.size(); ++i)
            {
                if (! list.getLocalBounds().toFloat().reduced (12.0f).contains (boxes[i])) ++bad;
                for (size_t j = i + 1; j < boxes.size(); ++j) if (boxes[i].reduced (0.3f).intersects (boxes[j].reduced (0.3f))) ++bad;
                for (auto* c : list.getChildren()) if (boxes[i].intersects (c->getBounds().toFloat())) ++bad;
            }
            for (auto* c : list.getChildren()) if (auto* p = dynamic_cast<KkPush*> (c)) if (! p->labelFits()) ++bad;
            CHECK (bad == 0, "Old loops, %s: %d of %d texts out of place", when, bad, (int) boxes.size());
        };
        CHECK (! list.isVisible(), "closed at first");
        dynamic_cast<KkPush*> (pn.findControl ("oldLoops"))->click();
        CHECK (list.isVisible(), "the button opens it"); fits ("looking");
        look();
        auto shown = list.shownRows();
        CHECK (shown[0] == "REPLACED BY A NEWER COPY" && shown[4] == "MAY BELONG TO OTHER PROJECTS" && shown[1].contains ("deck A"), "three replaced, then the others: %s", shown.joinIntoString (" / ").toRawUTF8());
        fits ("open");
        auto clickRow = [&] (int row) { const auto at = list.rowCentre (row).toFloat(); list.mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, {}, 1.0f, 0, 0, 0, 0, &list, &list, juce::Time::getCurrentTime(), at, juce::Time::getCurrentTime(), 1, false)); };
        CHECK (! list.trashButton().isEnabled(), "nothing chosen: no Trash");
        clickRow (0); CHECK (list.chosenCount() == 0, "a heading can not be chosen");
        clickRow (5); clickRow (6); clickRow (6); CHECK (list.chosenCount() == 1, "a click chooses, another lets go");
        list.allButton().click(); CHECK (list.chosenCount() == 4, "all replaced ones, and the one chosen before");
        list.trashButton().click(); look(); CHECK (filesIn (loops) == 20, "the first click only asks"); fits ("asking");
        clickRow (5); CHECK (list.chosenCount() == 3, "changing the choice asks again"); list.trashButton().click(); look(); CHECK (filesIn (loops) == 20, "so nothing went");
        list.trashButton().click(); look();
        CHECK (filesIn (loops) == 17 && list.shownRows()[0] == "MAY BELONG TO OTHER PROJECTS", "the second click moves the three (%d files left)", filesIn (loops));
        CHECK (pn.messageWords().startsWith ("3 old loops moved to the Trash"), "%s", pn.messageWords().toRawUTF8());
        const auto top = list.shownRows()[1]; juce::MouseWheelDetails wheel {}; wheel.deltaY = -1.0f; list.mouseWheelMove (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), {}, {}, 1.0f, 0, 0, 0, 0, &list, &list, juce::Time::getCurrentTime(), {}, juce::Time::getCurrentTime(), 1, false), wheel);
        CHECK (list.shownRows()[0] == top, "the wheel scrolls");
        fits ("scrolled");
        Runner p; openProject (p.proc, saveProject (q.proc)); p.settle(); CHECK (loopDifference (p.proc, q.proc, 0) < 1e-6, "the project's own loop is untouched");
        list.closeButton().click(); CHECK (! list.isVisible(), "Close closes");
        std::printf ("panel: Old loops list opened, chosen from, emptied into the Trash; nothing in use offered\n");
        freshHome ("panel2");
    }

    // Zoom menu
    auto& zoom = panel.getZoomMenu();
    CHECK (zoom.getNumItems() == 5 && zoom.getItemText (1) == "ZOOM 100%", "Zoom menu: %d entries", zoom.getNumItems());
    zoom.setSelectedId (4, juce::sendNotificationSync);
    CHECK (proc.getZoom() == 3 && ed->getWidth() == juce::roundToInt (panelW * 1.5f), "choosing Zoom 150%% resizes the window (%d)", ed->getWidth());

    // Missing loops and a disconnected folder, on the panel
    {
        Proc p;
        openProject (p, [&] { auto xml = juce::XmlDocument::parse (juce::File (KIOKUITO_GOLDEN_DIR).getChildFile ("state-0.1.0.xml")); juce::MemoryBlock b; if (xml) juce::AudioProcessor::copyXmlToBinary (*xml, b); return b; }());
        p.getLibrary().waitForWrites();
        std::unique_ptr<juce::AudioProcessorEditor> e2 (p.createEditor());
        auto& pn = dynamic_cast<KiokuitoAudioProcessorEditor*> (e2.get())->getPanel();
        p.tickNow(); pn.tickNow();
        CHECK (pn.statusWords (0) == "LOOP MISSING" && pn.messageWords().contains ("missing"), "a missing loop: %s, %s", pn.statusWords (0).toRawUTF8(), pn.messageWords().toRawUTF8());
        checkTexts (pn, "loop missing");
        p.setLoopFolder (juce::File ("/not/there/A very long folder name that can not possibly fit")); pn.tickNow();
        for (int i = 0; i < 61; ++i) pn.tickNow();
        checkTexts (pn, "a long folder name");
        p.setLoopFolder (home.getChildFile ("KIOKUITO"));
    }
}

// ------------------------------------------------------------------------------------------------ 7. drawing cost

static void testDrawingCost()
{
    freshHome ("drawing");
    for (const int z : { 1, 4 })
    {
        Runner r (48000.0, 512);
        auto& proc = r.proc;
        proc.setZoom (z);
        r.record (0, 48128, 5); r.record (1, 40000, 6);
        std::unique_ptr<juce::AudioProcessorEditor> edBase (proc.createEditor());
        auto* ed = dynamic_cast<KiokuitoAudioProcessorEditor*> (edBase.get());
        const float s = Proc::kZooms[z];
        auto& panel = ed->getPanel();
        r.run (1536); panel.tickNow(); r.run (1536); panel.tickNow();
        auto areas = panel.lastTickAreas();
        CHECK (areas.size() <= 4, "zoom %.0f%%: a tick while playing redraws the reels and little else (%d other parts)", s * 100.0f, areas.size());
        for (const char* id : { "reelA", "reelB" }) areas.add (panel.findControl (id)->getBounds());

        juce::Image img (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true);
        juce::RectangleList<int> live;
        for (const auto& a : areas) live.add (a.toFloat().transformedBy (juce::AffineTransform::scale (s)).getSmallestIntegerContainer());
        auto timeIt = [&] (bool liveOnly, int n)
        {
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < n; ++i) { juce::Graphics g (img); if (liveOnly) g.reduceClipRegion (live); ed->paintEntireComponent (g, true); }
            return std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count() / n;
        };
        auto& backdrop = panel.getBackdrop();
        backdrop.setBufferedToImage (false);
        timeIt (false, 3);
        const double whole = timeIt (false, 20);
        backdrop.setBufferedToImage (true);
        timeIt (true, 3);
        const double tick = timeIt (true, 60);
        std::printf ("drawing at zoom %.0f%%: live update %.2f ms, whole panel every time %.2f ms\n", s * 100.0f, tick, whole);
        CHECK (tick < 0.6 * whole, "zoom %.0f%%: the live update (%.2f ms) is much lighter than the whole panel (%.2f ms)", s * 100.0f, tick, whole);
        CHECK (tick < 10.0, "zoom %.0f%%: the live update takes %.2f ms (limit 10 ms; 30 updates a second)", s * 100.0f, tick);
        // Nothing playing: nothing is redrawn
        r.logic.playing = false; r.run (8192); panel.tickNow(); r.run (2048); panel.tickNow();
        for (const auto& t : panel.lastTickAreas()) std::printf ("  redrawn while nothing moves: %s\n", t.toString().toRawUTF8());
        CHECK (panel.lastTickAreas().isEmpty(), "nothing moving: nothing is redrawn (%d parts)", panel.lastTickAreas().size());
    }
}

// ------------------------------------------------------------------------------------------------ 8. automation, CPU

static void testAutomation()
{
    freshHome ("automation");
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        Runner r (rate, 512);
        std::unique_ptr<juce::AudioProcessorEditor> open (r.proc.createEditor());
        auto& panel = dynamic_cast<KiokuitoAudioProcessorEditor*> (open.get())->getPanel();
        std::mt19937 g (77u + (unsigned) rate);
        auto ps = allParams (r.proc);
        double top = 0; bool finite = true;
        for (int b = 0; b < 1500; ++b)
        {
            for (auto* p : ps) if (std::uniform_int_distribution<int> (0, 9) (g) == 0) p->setValueNotifyingHost (std::uniform_real_distribution<float> (0.0f, 1.0f) (g));
            if (b % 101 == 0) r.logic.playing = ! r.logic.playing;
            r.midi.clear(); for (int k = 0; k < 3; ++k) { const int n = std::uniform_int_distribution<int> (0, 127) (g), at = std::uniform_int_distribution<int> (0, 511) (g); r.midi.addEvent (k == 0 ? juce::MidiMessage::noteOff (1, n) : juce::MidiMessage::noteOn (1, n, 0.7f), at); }
            if (b % 97 == 0) r.proc.applyPreset (b / 97 % presets::kCount);
            r.run (512, 9);
            if (b % 5 == 0) panel.tickNow();
            if (b % 211 == 0) { const auto s = saveProject (r.proc); if (b % 422 == 0) openProject (r.proc, s); }
        }
        for (float v : r.out) { if (! std::isfinite (v)) finite = false; top = std::max (top, (double) std::fabs (v)); }
        CHECK (finite && top < 10.0, "automation at %.0f Hz: max %g", rate, top);
        std::printf ("heavy automation through the plugin, every control, %.0f Hz: max output %.2f\n", rate, top);
    }
}

static void testCpu()
{
    freshHome ("cpu");
    Runner r (48000.0, 512);
    set (r.proc, "recA", 1.0f); set (r.proc, "recB", 1.0f); r.run (48000 * 5, 5); set (r.proc, "recA", 0.0f); set (r.proc, "recB", 0.0f); r.run (20480);
    const auto t0 = std::chrono::steady_clock::now();
    const int blocks = (int) (20.0 * 48000.0 / 512.0);
    for (int b = 0; b < blocks; ++b) { r.buffer.clear(); r.proc.processBlock (r.buffer, r.midi); }
    const double c = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count() / 20.0 * 100.0;
    std::printf ("plugin cpu (%% of one core, 48 kHz, 512 block), both decks playing: %.2f\n", c);
    CHECK (c < 2.0, "both decks playing cost %.2f%% (limit 2%%)", c);
}

// ------------------------------------------------------------------------------------------------ pictures

static void writeSnapshots (const juce::File& dir)
{
    dir.createDirectory();
    freshHome ("pictures");
    auto shoot = [&] (Runner& r, const juce::String& name, int zoom)
    {
        r.proc.setZoom (zoom);
        std::unique_ptr<juce::AudioProcessorEditor> editor (r.proc.createEditor());
        auto& panel = dynamic_cast<KiokuitoAudioProcessorEditor*> (editor.get())->getPanel();
        for (int k = 0; k < 14; ++k) { r.run (1536, r.proc.readParams().deck[1].rec ? 8u : 0u); panel.tickNow(); }
        const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
        juce::PNGImageFormat png;
        juce::FileOutputStream out (dir.getChildFile (name));
        out.setPosition (0);
        out.truncate();
        png.writeImageToStream (image, out);
    };
    { Runner r; shoot (r, "panel-first-load.png", 1); }
    auto busy = [] (Runner& r)
    {
        // music-like loops, so the ring shows something: bursts that fade
        auto loop = [&r] (int d, long n, int beats)
        {
            set (r.proc, deckId (d, dRec), 1.0f);
            for (long done = 0; done < n; done += r.block)
            {
                r.buffer.clear();
                for (int i = 0; i < r.block; ++i)
                {
                    const double at = std::fmod ((double) (done + i) / (double) n * beats, 1.0);
                    const float v = (float) (0.8 * std::exp (-3.5 * at)) * std::sin ((float) (done + i) * 0.05f);
                    r.buffer.setSample (0, i, v); r.buffer.setSample (1, i, v);
                }
                r.proc.processBlock (r.buffer, r.midi);
            }
            set (r.proc, deckId (d, dRec), 0.0f); r.run (20480);
        };
        set (r.proc, auxIn, -1.0f); loop (0, 48000 * 24, 8);
        set (r.proc, auxIn, 1.0f);  loop (1, 48000 * 14, 5);
        set (r.proc, auxIn, 0.0f);
        r.proc.getLibrary().save (0); r.settle();
        set (r.proc, "snapA", 1.0f); set (r.proc, "startA", 0.12f); set (r.proc, "lengthA", 0.82f); set (r.proc, "speedB", -0.25f); set (r.proc, feedAB, 0.28f);
        r.run (48000 * 5);
        set (r.proc, "recB", 1.0f);
    };
    // Milestone 2 in use: four playheads on deck A, deck B armed; and the Old loops list
    {
        Runner r; busy (r); set (r.proc, "recB", 0.0f); r.run (4096);
        set (r.proc, "headsA", 1.0f); set (r.proc, "slewA", 0.6f); set (r.proc, "retrigEveryA", 5.0f); set (r.proc, "clockToA", 2.0f); set (r.proc, "quantB", 3.0f); set (r.proc, "monitorB", 1.0f); r.run (1024);
        for (int k = 0; k < 3; ++k) { r.tap ("retrigA"); r.run (48000 * 3); }
        set (r.proc, "recB", 1.0f); r.run (1024);
        shoot (r, "panel-modes.png", 1);
        for (int k = 0; k < 6; ++k) { set (r.proc, "recA", 1.0f); r.run (4096, 3); set (r.proc, "recA", 0.0f); r.run (4096); saveProject (r.proc); r.settle(); }
        { Runner o; for (int k = 0; k < 5; ++k) { set (o.proc, "recB", 1.0f); o.run (4096, 5); set (o.proc, "recB", 0.0f); o.run (4096); saveProject (o.proc); o.settle(); } }
        std::unique_ptr<juce::AudioProcessorEditor> editor (r.proc.createEditor());
        auto* e = dynamic_cast<KiokuitoAudioProcessorEditor*> (editor.get());
        e->getOldLoops().open(); r.proc.getLibrary().waitForWrites(); e->getPanel().tickNow(); e->getOldLoops().allButton().click();
        const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
        juce::FileOutputStream out (dir.getChildFile ("panel-old-loops.png")); out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (image, out);
    }
    // Milestone 3 in use: chords from held notes on both decks
    {
        Runner r; busy (r); set (r.proc, "recB", 0.0f); r.run (4096); r.proc.applyPreset (7);
        r.midi.clear(); for (int n : { 48, 55, 64 }) r.midi.addEvent (juce::MidiMessage::noteOn (1, n, 0.7f), 0); r.run (256); r.midi.clear(); r.run (48000 * 4);
        shoot (r, "panel-tape-keys.png", 1);
    }
    for (auto [name, zoom] : { std::pair<const char*, int> { "panel-playing.png", 1 }, { "panel-playing-75.png", 0 }, { "panel-playing-200.png", 4 } }) { Runner r; busy (r); shoot (r, name, zoom); }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::File golden (KIOKUITO_GOLDEN_DIR);
    freshHome ("start");
    if (argc > 2 && juce::String (argv[1]) == "--snapshot") { writeSnapshots (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2])); return 0; }
    if (argc > 1 && juce::String (argv[1]) == "--write-golden") { writeGolden (golden); return 0; }
    { Proc proc; testControlList (proc, golden); }
    testSavedProjects (golden);
    testPresets();
    testSound();
    testLoopsInProjects();
    testBounce();
    testPanel();
    testDrawingCost();
    testAutomation();
    testCpu();
    std::printf ("plugin checks: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
