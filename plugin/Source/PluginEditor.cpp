#include "PluginEditor.h"
#include <kiokuito/Curves.h>

using namespace KkStyle;
using namespace KkParams;
using Kind = KkSegments::Kind;
using J = juce::Justification;
using View = kiokuito::DeckView;
using LoopStatus = kiokuito::LoopLibrary::Status;

namespace
{
    // Section geometry (panel units), shared by the controls and the artwork. The numbers are the approved draft's.
    constexpr float kDeckX[2] = { 16.0f, 600.0f }, kDeckW = 424.0f;
    constexpr float kTopY = 58.0f, kTopH = 226.0f;           // the deck: reel, time, buttons
    constexpr float kLoopY = 298.0f, kSoundY = 428.0f, kRowH = 116.0f;
    constexpr float kModesY = 558.0f, kModesH = 152.0f;
    constexpr float kMidX = 452.0f, kMidW = 136.0f, kMidC = 520.0f;
    constexpr float kReelX = 112.0f, kReelY = kTopY + 118.0f, kRightX = 222.0f;
    constexpr float kFlowY[3] = { 94.0f, 198.0f, 464.0f };   // the lines: input, feed, output

    // The modes' rows: label, control
    struct Mode { const char* label; DeckControl id; };
    constexpr Mode kLeft[5]  = { { "MONITOR", dMonitor }, { "RECORD", dRecMode }, { "PLAY", dPlayMode }, { "HEADS", dHeads }, { "QUANTISE", dQuant } };
    constexpr Mode kRight[5] = { { "REC SYNC", dRecSync }, { "RETRIG EVERY", dRetrigEvery }, { "CLOCK", dClockDiv }, { "CLOCK TO", dClockTo }, { "NOTES", dNotes } };
    float modeY (int row) { return kModesY + 17.0f + 25.0f * (float) row; }

    juce::Font valueFont()  { return font (11.0f); }
    juce::Font smallFont()  { return font (10.5f, false, 1.2f); }
    juce::Font buttonFont() { return font (10.0f, false, 1.0f); }
    juce::Font timeFont()   { return font (19.0f, false, 0.5f); }

    void frame (juce::Graphics& g, float x, float y, float w, float h, const juce::String& title, bool centred = false)
    {
        g.setColour (gold());
        g.drawRoundedRectangle (x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f, 10.0f, 0.9f);
        const float tw = widthOf (title, capsFont());
        const float tx = centred ? x + 0.5f * (w - tw) : x + 18.0f;
        g.setColour (panel());
        g.fillRect (tx - 6.0f, y - 5.0f, tw + 12.0f, 10.0f);
        textIn (g, title, capsFont(), tx, y + 4.4f, goldText(), J::centredLeft);
    }
    void node (juce::Graphics& g, float x, float y)
    {
        g.setColour (panel());
        g.fillEllipse (x - 2.6f, y - 2.6f, 5.2f, 5.2f);
        g.setColour (gold());
        g.drawEllipse (x - 2.6f, y - 2.6f, 5.2f, 5.2f, 0.9f);
    }
    // The label under a knob.
    void knobLabel (juce::Graphics& g, const char* s, float cx, float cy, float ring)
    {
        textIn (g, s, rowFont(), cx, cy + ring + 19.0f, text(), J::centred);
    }

    juce::Point<float> onCircle (float cx, float cy, float r, float turns)
    {
        const float a = turns * juce::MathConstants<float>::twoPi;
        return { cx + r * std::sin (a), cy - r * std::cos (a) };
    }

    // "0:31", or "7.34 s" for short loops
    juce::String clockText (double s, bool fine)
    {
        if (fine) return juce::String (s, s < 1.0 ? 3 : 2);
        const int t = (int) std::floor (s + 1.0e-6);
        return juce::String (t / 60) + ":" + juce::String (t % 60).paddedLeft ('0', 2);
    }
    juce::String lengthWords (double s)
    {
        if (s <= 0.0) return "0 s";
    if (s < 1.0) return juce::String (s * 1000.0, s < 0.01 ? 1 : 0) + " ms";
        return s < 10.0 ? juce::String (s, 2) + " s" : clockText (s, false);
    }

    // The words, shortened with "..." if they do not fit.
    juce::String fitted (const juce::String& s, const juce::Font& f, float width)
    {
        if (widthOf (s, f) <= width) return s;
        juce::String t = s;
        while (t.isNotEmpty() && widthOf (t.trimEnd() + "...", f) > width) t = t.dropLastCharacters (1);
        return t.trimEnd() + "...";
    }
}

// ================================================================================================ reel

KkReel::KkReel (KiokuitoAudioProcessor& p, int d) : proc (p), deck (d) { setName ("reel"); }

void KkReel::tick()
{
    const auto& v = proc.getEngine().view (deck);
    const double total = v.loopSeconds.load();
    state = v.state.load();
    const bool first = state == View::RecordingFirst;
    start  = total > 0.0 && ! first ? (float) (v.startSeconds.load() / total) : 0.0f;
    length = total > 0.0 && ! first ? (float) (v.lengthSeconds.load() / total) : 1.0f;
    head   = total > 0.0 && ! first ? (float) (v.headSeconds.load() / total) : 0.0f;
    const float speed = first ? std::fabs (v.speed.load()) : v.speed.load();
    direction = state == View::Empty || state == View::Resting || std::fabs (speed) < 0.001f ? 0 : speed > 0.0f ? 1 : -1;
    turn = (float) std::fmod (v.turned.load() * 0.5, 1.0);                    // half a turn a second at original speed
    juce::String now;
    now << state << " " << juce::String (start, 4) << " " << juce::String (length, 4) << " " << juce::String (head, 4) << " "
        << juce::String (turn, 3) << " " << direction;
    others = first || total <= 0.0 ? 0 : juce::jlimit (0, kiokuito::kMostHeads - 1, v.heads.load() - 1);
    for (int i = 0; i < others; ++i)
    {
        older[(size_t) i] = (float) (v.headAt[i + 1].load() / total);
        now << " " << juce::String (older[(size_t) i], 4);
    }
    bool changed = now != shown;
    for (size_t i = 0; i < bars.size(); ++i)
    {
        const float b = v.bars[i].load (std::memory_order_relaxed);
        if (std::fabs (b - bars[i]) > 0.004f) { bars[i] = b; changed = true; }
    }
    if (changed) { shown = now; repaint(); }
    if (holding && juce::Time::getMillisecondCounterHiRes() - lastMove > 60.0 && pushed != 0.0f) sendDrag (true, 0.0f);     // held still
}

void KkReel::paint (juce::Graphics& g)
{
    const float c = kHalf, R = kR, k = kScale;
    const bool empty = state == View::Empty;
    auto line = [&g] (juce::Point<float> a, juce::Point<float> b, float w) { g.drawLine ({ a, b }, w); };
    auto ring = [&g, c] (float r, juce::Colour col, float w) { g.setColour (col); g.drawEllipse (c - r, c - r, 2.0f * r, 2.0f * r, w); };
    auto arc = [&g, c] (float r, float from, float to, juce::Colour col, float w)
    {
        juce::Path p;
        p.addCentredArc (c, c, r, r, 0.0f, from * juce::MathConstants<float>::twoPi, to * juce::MathConstants<float>::twoPi, true);
        g.setColour (col);
        g.strokePath (p, juce::PathStrokeType (w));
    };

    // The tape ring: the whole recording, clockwise from the top
    ring (R, faint(), 0.7f);
    ring (R - 16.0f * k, faint(), 0.7f);
    {
        juce::Path lines;
        const int n = kiokuito::kPictureBars;
        for (int i = 0; i < n; ++i)
        {
            const float level = empty ? 0.0f : juce::jlimit (0.0f, 1.0f, std::sqrt (bars[(size_t) i]));
            const float h = 6.5f * k * juce::jmax (0.08f, level), at = (float) i / (float) n;
            lines.startNewSubPath (onCircle (c, c, R - 8.0f * k - h, at));
            lines.lineTo (onCircle (c, c, R - 8.0f * k + h, at));
        }
        g.setColour (wave());
        g.strokePath (lines, juce::PathStrokeType (1.1f));
    }

    if (! empty)
    {
        // The part that plays: a gold arc outside the ring; the rest is darkened
        const bool full = length >= 0.9995f;
        arc (R + 5.0f * k, start, start + length, gold(), 2.2f);
        if (! full) arc (R - 8.0f * k, start + length, start + 1.0f, panel().withAlpha (0.55f), 15.0f * k);
        g.setColour (gold());
        line (onCircle (c, c, R - 1.0f, start), onCircle (c, c, R + 10.0f * k, start), 1.2f);
        if (! full) line (onCircle (c, c, R - 1.0f, start + length), onCircle (c, c, R + 10.0f * k, start + length), 1.2f);
        // The older playheads, thinner; then the newest, the one that records
        g.setColour (lamp().withAlpha (0.75f));
        for (int i = 0; i < others; ++i) line (onCircle (c, c, R - 19.0f * k, older[(size_t) i]), onCircle (c, c, R + 1.0f * k, older[(size_t) i]), 1.1f);
        const auto tip = onCircle (c, c, R + 3.0f * k, head);
        g.setColour (lamp());
        line (onCircle (c, c, R - 19.0f * k, head), tip, 1.8f);
        g.fillEllipse (tip.x - 2.6f, tip.y - 2.6f, 5.2f, 5.2f);
    }

    // The reel: tape, flange, three windows, hub
    const float rp = R - 24.0f * k;
    g.setColour (juce::Colour (0xFF17140F));
    g.fillEllipse (c - rp, c - rp, 2.0f * rp, 2.0f * rp);
    ring (rp, skirtLine(), 1.0f);
    const float rf = rp - 12.0f * k;
    g.setColour (skirt());
    g.fillEllipse (c - rf, c - rf, 2.0f * rf, 2.0f * rf);
    ring (rf, gold(), 0.8f);
    const float ri = 18.0f * k, ro = rp - 20.0f * k, tau = juce::MathConstants<float>::twoPi;
    for (int w = 0; w < 3; ++w)
    {
        const float mid = turn + (float) w / 3.0f, a = 22.0f / 360.0f, b = 30.0f / 360.0f;
        juce::Path p;
        p.addCentredArc (c, c, ro, ro, 0.0f, (mid - a) * tau, (mid + a) * tau, true);
        p.lineTo (onCircle (c, c, ri, mid + b));
        p.addCentredArc (c, c, ri, ri, 0.0f, (mid + b) * tau, (mid - b) * tau, false);
        p.closeSubPath();
        g.setColour (panel());
        g.fillPath (p);
        g.setColour (gold());
        g.strokePath (p, juce::PathStrokeType (0.7f));
    }
    const float rh = 11.0f * k;
    g.setColour (cap());
    g.fillEllipse (c - rh, c - rh, 2.0f * rh, 2.0f * rh);
    ring (rh, capLine(), 0.8f);
    g.setColour (pointer());
    for (int w = 0; w < 3; ++w)
    {
        const float at = turn + 1.0f / 6.0f + (float) w / 3.0f;
        line (onCircle (c, c, 4.0f * k, at), onCircle (c, c, 10.0f * k, at), 1.5f);
    }

    // The way the tape runs
    if (direction != 0)
    {
        const float r = R + 15.0f * k, from = -62.0f / 360.0f, to = -38.0f / 360.0f;
        arc (r, from, to, gold(), 0.9f);
        const float at = (direction > 0 ? to : from) * tau, s = (float) direction;
        const juce::Point<float> out (std::sin (at), -std::cos (at)), along (std::cos (at) * s, std::sin (at) * s);
        const auto tip = juce::Point<float> (c, c) + out * r;
        juce::Path p;
        p.startNewSubPath (tip - along * 5.0f + out * 3.0f);
        p.lineTo (tip);
        p.lineTo (tip - along * 5.0f - out * 3.0f);
        g.strokePath (p, juce::PathStrokeType (0.9f));
    }
}

bool KkReel::hitTest (int x, int y) { return juce::Point<float> ((float) x - kHalf, (float) y - kHalf).getDistanceFromOrigin() < kR; }

float KkReel::angleOf (const juce::MouseEvent& e) const
{
    return std::atan2 (e.position.x - kHalf, kHalf - e.position.y) / juce::MathConstants<float>::twoPi;       // turns, clockwise
}

void KkReel::sendDrag (bool held, float speed)
{
    pushed = speed;
    proc.getEngine().drag (deck, held, juce::jlimit (-4.0f, 4.0f, speed));
}

void KkReel::mouseDown (const juce::MouseEvent& e)
{
    holding = true;
    lastAngle = angleOf (e);
    lastMove = juce::Time::getMillisecondCounterHiRes();
    sendDrag (true, 0.0f);
}

void KkReel::mouseDrag (const juce::MouseEvent& e)
{
    const double now = juce::Time::getMillisecondCounterHiRes(), dt = now - lastMove;
    if (dt < 4.0) return;
    float turned = angleOf (e) - lastAngle;
    turned -= std::round (turned);
    lastAngle = angleOf (e);
    lastMove = now;
    const float speed = turned / (float) (dt * 0.001) * 2.0f;                 // half a turn a second is original speed
    sendDrag (true, pushed + 0.5f * (speed - pushed));
}

void KkReel::mouseUp (const juce::MouseEvent&) { holding = false; sendDrag (false, 0.0f); }

// ================================================================================================ old loops

KkOldLoops::KkOldLoops (KiokuitoAudioProcessor& p) : proc (p)
{
    setName ("oldLoopsList");
    setOpaque (true);
    setBounds (place());
    all.setBounds (24, 480, 176, 22);
    trash.setBounds (212, 480, 270, 22);
    closer.setBounds (516, 480, 80, 22);
    up.setBounds (536, 446, 60, 18);
    down.setBounds (468, 446, 60, 18);
    for (auto* b : { &all, &trash, &closer, &up, &down }) addAndMakeVisible (*b);
    closer.onClick = [this] { close(); };
    up.onClick = [this] { scroll (-kRows + 2); };
    down.onClick = [this] { scroll (kRows - 2); };
    all.onClick = [this]
    {
        for (const auto& o : loops) if (o.replaced) chosen.insert (o.id);
        asking = false;
        refreshButtons();
    };
    trash.onClick = [this]
    {
        if (! asking) { asking = true; refreshButtons(); return; }
        std::vector<kiokuito::LoopLibrary::OldLoop> gone;
        for (const auto& o : loops) if (chosen.count (o.id) != 0) gone.push_back (o);
        chosen.clear();
        asking = false;
        proc.getLibrary().trash (std::move (gone));
        refreshButtons();
    };
}

void KkOldLoops::open()
{
    chosen.clear();
    loops.clear();
    rows.clear();
    first = 0;
    asking = false;
    looking = true;
    proc.getLibrary().oldLoops (&number);
    proc.getLibrary().lookForOldLoops();
    refreshButtons();
    setVisible (true);
    toFront (false);
}

void KkOldLoops::close() { asking = false; setVisible (false); }

void KkOldLoops::tick()
{
    if (! isVisible()) return;
    int now = 0;
    auto list = proc.getLibrary().oldLoops (&now);
    if (now == number) return;
    number = now;
    looking = false;
    loops = std::move (list);
    rows.clear();
    std::set<uint64_t> still;
    for (const bool replaced : { true, false })
    {
        bool any = false;
        for (int i = 0; i < (int) loops.size(); ++i)
        {
            const auto& o = loops[(size_t) i];
            if (o.replaced != replaced) continue;
            if (! any) rows.push_back ({ -1, replaced ? "REPLACED BY A NEWER COPY" : "MAY BELONG TO OTHER PROJECTS" });
            any = true;
            rows.push_back ({ i, {} });
            if (chosen.count (o.id) != 0) still.insert (o.id);
        }
    }
    chosen = still;
    asking = false;
    scroll (0);
    refreshButtons();
}

void KkOldLoops::scroll (int by)
{
    first = juce::jlimit (0, juce::jmax (0, (int) rows.size() - kRows), first + by);
    repaint();
}

void KkOldLoops::refreshButtons()
{
    const bool some = ! chosen.empty(), many = (int) rows.size() > kRows;
    bool replaced = false;
    for (const auto& o : loops) replaced = replaced || o.replaced;
    trash.setWords (asking ? "REALLY? CLICK AGAIN: " + juce::String (chosenCount()) + (chosenCount() == 1 ? " LOOP" : " LOOPS") : juce::String ("MOVE TO TRASH"));
    for (auto [b, on] : { std::pair<KkPush*, bool> { &trash, some }, { &all, replaced }, { &up, many }, { &down, many } })
    {
        b->setEnabled (on);
        setDim (*b, ! on);
    }
    repaint();
}

int KkOldLoops::chosenCount() const { return (int) chosen.size(); }

juce::String KkOldLoops::sizeWords (bool onlyChosen) const
{
    double mb = 0.0;
    int n = 0;
    for (const auto& o : loops) if (! onlyChosen || chosen.count (o.id) != 0) { mb += (double) o.bytes / 1.0e6; ++n; }
    return juce::String (n) + (n == 1 ? " loop, " : " loops, ") + (mb < 1000.0 ? (mb < 10.0 ? juce::String (mb, 1) : juce::String (juce::roundToInt (mb))) + " MB" : juce::String (mb / 1000.0, 1) + " GB");
}

// "2026-12-23 09.00.00 A 0123456789abcdef.wav" as "2026-12-23  09:00   deck A"
static juce::String oldLoopWords (const juce::String& name)
{
    const auto t = juce::StringArray::fromTokens (name, " ", {});
    if (t.size() < 4 || t[0].length() != 10 || t[1].length() != 8) return name;
    return t[0] + "   " + t[1].substring (0, 5).replaceCharacter ('.', ':') + "   deck " + t[2];
}

juce::StringArray KkOldLoops::shownRows() const
{
    juce::StringArray s;
    for (int i = first; i < juce::jmin (first + kRows, (int) rows.size()); ++i)
        s.add (rows[(size_t) i].loop < 0 ? rows[(size_t) i].title : oldLoopWords (juce::String::fromUTF8 (loops[(size_t) rows[(size_t) i].loop].name.c_str())));
    return s;
}

juce::Point<int> KkOldLoops::rowCentre (int row) const { return { 200, (int) (kTop + kRowHeight * ((float) row + 0.5f)) }; }

void KkOldLoops::mouseDown (const juce::MouseEvent& e)
{
    const int row = (int) std::floor (((float) e.y - kTop) / kRowHeight);
    if (row < 0 || row >= kRows || first + row >= (int) rows.size() || e.x < 24 || e.x > getWidth() - 24) return;
    const auto& r = rows[(size_t) (first + row)];
    if (r.loop < 0) return;
    const auto id = loops[(size_t) r.loop].id;
    if (chosen.erase (id) == 0) chosen.insert (id);
    asking = false;
    refreshButtons();
}

void KkOldLoops::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    if (std::fabs (w.deltaY) > 0.0f) scroll (w.deltaY > 0.0f ? -1 : 1);
}

void KkOldLoops::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.fillAll (panel());
    g.setColour (gold());
    g.drawRoundedRectangle (b.reduced (4.5f), 10.0f, 0.9f);
    g.drawRoundedRectangle (b.reduced (8.5f), 7.0f, 0.5f);
    textIn (g, "OLD LOOPS", capsFont(), 0.5f * b.getWidth(), 34, goldText(), J::centred);
    const auto f = font (11.5f);
    textIn (g, "Loop files that no open KIOKUITO uses. Loops you saved with SAVE are not listed.", f, 26, 58, text(), J::centredLeft);
    textIn (g, "Save the Logic project first: until then its file on disk may still need the older copies.", f, 26, 74, muted(), J::centredLeft);
    textIn (g, "Older versions of a project, and copies made with Save As, may need them too.", f, 26, 90, muted(), J::centredLeft);
    g.setColour (faint());
    g.fillRect (24.0f, kTop - 3.0f, b.getWidth() - 48.0f, 0.7f);
    g.fillRect (24.0f, kTop + kRows * kRowHeight + 1.0f, b.getWidth() - 48.0f, 0.7f);
    if (rows.empty())
        textIn (g, looking ? "Looking ..." : "There are none.", f, 0.5f * b.getWidth(), kTop + 90.0f, muted(), J::centred);
    for (int i = 0; i < kRows && first + i < (int) rows.size(); ++i)
    {
        const auto& r = rows[(size_t) (first + i)];
        const float y = kTop + kRowHeight * ((float) i + 0.5f);
        if (r.loop < 0) { textIn (g, r.title, rowFont(), 26, y + 4.0f, goldText(), J::centredLeft); continue; }
        const auto& o = loops[(size_t) r.loop];
        const bool on = chosen.count (o.id) != 0;
        drawLamp (g, 40.0f, y, on, on ? 3.4f : 3.0f);
        textIn (g, fitted (oldLoopWords (juce::String::fromUTF8 (o.name.c_str())), font (12.0f), 420.0f), font (12.0f), 56, y + 4.2f, on ? text() : soft(), J::centredLeft);
        textIn (g, juce::String ((double) o.bytes / 1.0e6, 1) + " MB", font (12.0f), b.getWidth() - 40.0f, y + 4.2f, on ? text() : soft(), J::centredRight);
    }
    if (! loops.empty())
        textIn (g, sizeWords (false) + (chosen.empty() ? juce::String() : "   -   chosen: " + sizeWords (true)), f, 26, 459, muted(), J::centredLeft);
}

// ================================================================================================ panel

KiokuitoPanel::KiokuitoPanel (KiokuitoAudioProcessor& p) : proc (p)
{
    setLookAndFeel (&lnf);

    // The fixed artwork, drawn once into a stored picture
    backdrop.setBounds (0, 0, panelW, panelH);
    backdrop.setInterceptsMouseClicks (false, false);
    backdrop.setBufferedToImage (true);
    addAndMakeVisible (backdrop);

    // Header: Preset and Zoom
    presetMenu.setName ("Preset");
    presetMenu.setTextWhenNothingSelected ("PRESET");
    for (int i = 0; i < kiokuito::presets::kCount; ++i) presetMenu.addItem (juce::String (kiokuito::presets::name (i)).toUpperCase(), i + 1);
    presetMenu.setBounds (812, 14, 100, 22);
    presetMenu.onChange = [this] { if (const int i = presetMenu.getSelectedId() - 1; i >= 0) proc.applyPreset (i); };
    addAndMakeVisible (presetMenu);
    for (int i = 0; i < KiokuitoAudioProcessor::kNumZooms; ++i)
        zoomMenu.addItem ("ZOOM " + juce::String (juce::roundToInt (KiokuitoAudioProcessor::kZooms[i] * 100.0f)) + "%", i + 1);
    zoomMenu.setSelectedId (proc.getZoom() + 1, juce::dontSendNotification);
    zoomMenu.setBounds (922, 14, 100, 22);
    zoomMenu.setName ("Zoom");
    zoomMenu.onChange = [this]
    {
        const int z = zoomMenu.getSelectedId() - 1;
        if (z >= 0 && onZoomChosen) onZoomChosen (z);
    };
    addAndMakeVisible (zoomMenu);

    buildDeck (0);
    buildDeck (1);

    // The middle: input, feed, link, maximum length, output, Logic's Play, loop files
    auto& state = proc.getValueTreeState();
    keep (auxIn, std::make_unique<KkFader> (state, auxIn), { 470, 77, 100, 20 });
    keep (auxOut, std::make_unique<KkFader> (state, auxOut), { 470, 447, 100, 20 });
    for (const char* id : { auxIn, auxOut })
        value (id, kMidC, juce::String (id) == auxIn ? 114.0f : 484.0f, 72.0f, [this, id] { return crossText (raw (id)).toUpperCase(); });
    knob (feedAB, 486, 185, 25);
    knob (feedBA, 554, 185, 25);
    value (feedAB, 486, 243, 40, [this] { return feedText (raw (feedAB)); });
    value (feedBA, 554, 243, 40, [this] { return feedText (raw (feedBA)); });
    button (KkParams::link, 474, 296, true);
    segs (maxLoop, { "3 MIN", "5 MIN" }, { 460, 355, 120, 22 }, Kind::Pill);
    segs (onPlay, { "RESTART LOOPS", "KEEP GOING" }, { 460, 527, 122, 36 }, Kind::List, 18.0f);
    push ("folder", "FOLDER", { 462, 604, 116, 20 }, [this] { chooseFolder(); });
    push ("oldLoops", "OLD LOOPS", { 462, 664, 116, 20 }, [this] { if (onOldLoops) onOldLoops(); });
    menu (tapeType, { 724, 739, 92, 20 });
    // Root note is a number to Logic; here it is shown like the menus beside it
    push (rootNote, "C3", { 934, 739, 76, 20 }, [this]
    {
        auto notes = rootMenu();
        notes.setLookAndFeel (&lnf);
        notes.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (findControl (rootNote)),
                             [safe = juce::Component::SafePointer<KiokuitoPanel> (this)] (int n) { if (safe != nullptr && n > 0) safe->chooseRoot (n); });
    });

    lives.push_back ({ "maxLoopHint", { 456, 380, 128, 28 }, [this] { return juce::String (proc.bothDecksEmpty() ? "free" : "locked"); },
                       [] (juce::Graphics& g, const juce::String& s)
                       {
                           const auto f = font (9.5f);
                           textIn (g, s == "locked" ? "empty both decks" : "for each deck,", f, kMidC, 391, muted(), J::centred);
                           textIn (g, s == "locked" ? "to change this" : "in stereo", f, kMidC, 403, muted(), J::centred);
                       }, {} });
    lives.push_back ({ "folderText", { 456, 628, 128, 32 }, [this] { return folderText + "\n" + spaceText; },
                       [] (juce::Graphics& g, const juce::String& s)
                       {
                           const auto f = font (10.5f);
                           textIn (g, fitted (s.upToFirstOccurrenceOf ("\n", false, false), f, 122.0f), f, kMidC, 640, muted(), J::centred);
                           textIn (g, s.fromFirstOccurrenceOf ("\n", false, false), f, kMidC, 654, muted(), J::centred);
                       }, {} });
    lives.push_back ({ "message", { 30, 736, 584, 30 }, [this] { return messageWords(); },
                       [] (juce::Graphics& g, const juce::String& s)
                       {
                           const auto f = font (12.0f);
                           if (s.isNotEmpty()) textIn (g, fitted (s, f, 580.0f), f, 34, 754, text(), J::centredLeft);
                       }, {} });
    timerCallback();
    startTimerHz (30);
}

KiokuitoPanel::~KiokuitoPanel()
{
    stopTimer();
    for (int d = 0; d < 2; ++d) proc.getEngine().drag (d, false, 0.0f);
    owned.clear();
    setLookAndFeel (nullptr);
}

void KiokuitoPanel::buildDeck (int d)
{
    const float x = kDeckX[d], rx = x + kRightX;
    auto id = [d] (DeckControl c) { return deckId (d, c); };
    const juce::String n = d == 0 ? "A" : "B";

    {
        auto r = std::make_unique<KkReel> (proc, d);
        reels[d] = r.get();
        keep ("reel" + n, std::move (r), { x + kReelX - KkReel::kHalf, kReelY - KkReel::kHalf, 2.0f * KkReel::kHalf, 2.0f * KkReel::kHalf });
    }
    push ("save" + n, "SAVE", { rx, 142, 90, 20 }, [this, d] { proc.getLibrary().save (d); });
    push ("load" + n, "LOAD", { rx + 98, 142, 90, 20 }, [this, d] { chooseLoop (d); });
    const DeckControl round[4] = { dRec, dErase, dRetrig, dUndo };
    for (int i = 0; i < 4; ++i) button (id (round[i]), rx + 18.0f + 50.6f * (float) i, 190, i == 0);
    segs (id (dRecStyle), { "OVERDUB", "REPLACE" }, { rx, 237, 188, 22 }, Kind::Pill);

    knob (id (dSpeed), x + 56, 344, 27);
    segs (id (dSnap), { "OFF", "OCTAVES", "STEPS", "SEMITONES" }, { x + 108, 331, 92, 62 }, Kind::List, 15.5f);
    knob (id (dStart), x + 240, 343, 28);
    knob (id (dLength), x + 312, 343, 28);
    knob (id (dFade), x + 382, 343, 28);
    const DeckControl sound[5] = { dInLevel, dDub, dOutLevel, dSlew, dTape };
    for (int i = 0; i < 5; ++i) knob (id (sound[i]), x + 56.0f + 78.0f * (float) i, 473, 28);

    for (int i = 0; i < 5; ++i)
    {
        const bool heads = kLeft[i].id == dHeads, notes = kRight[i].id == dNotes;
        menu (id (kLeft[i].id), { x + 92, modeY (i), heads ? 74.0f : 108.0f, 20 }, heads ? juce::StringArray { "ONE", "FOUR", "4 FREE" } : juce::StringArray());
        menu (id (kRight[i].id), { x + 306, modeY (i), 104, 20 }, notes ? juce::StringArray { "OFF", "PITCH", "PITCH+TRIG", "HELD" } : juce::StringArray());
    }
    push (id (dHeadOff), juce::String::fromUTF8 ("\xe2\x80\x93"), { x + 170, modeY (3), 30, 20 }, [this, name = id (dHeadOff)]
    {
        auto& p = param (name);
        p.beginChangeGesture();
        p.setValueNotifyingHost (1.0f);
        p.setValueNotifyingHost (0.0f);
        p.endChangeGesture();
    });

    // ---- live parts ----
    const auto& view = proc.getEngine().view (d);
    lives.push_back ({ "time" + n, { rx - 2, 72, 192, 26 },
                       [&view, this]
                       {
                           const double total = view.loopSeconds.load();
                           if (view.state.load() == View::Empty) return "0:00||" + juce::String (proc.getEngine().maxMinutes()) + ":00";
                           const bool fine = total < 10.0 && view.state.load() != View::RecordingFirst;
                           return clockText (view.headSeconds.load(), fine) + "|"
                                  + (view.state.load() == View::RecordingFirst ? juce::String() : clockText (total, fine) + (fine ? " s" : "")) + "|"
                                  + juce::String (proc.getEngine().maxMinutes()) + ":00";
                       },
                       [rx] (juce::Graphics& g, const juce::String& s)
                       {
                           juce::StringArray t;
                           t.addTokens (s, "|", "");
                           textIn (g, t[0], timeFont(), rx, 92, text(), J::centredLeft);
                           if (t[1].isNotEmpty()) textIn (g, "/ " + t[1], font (12.0f, false, 0.5f), rx + widthOf (t[0], timeFont()) + 7.0f, 92, muted(), J::centredLeft);
                           textIn (g, "MAX " + t[2], font (10.0f, false, 0.8f), rx + 188, 92, muted(), J::centredRight);
                       }, {} });
    lives.push_back ({ "status" + n, { rx - 4, 99, 194, 38 }, [this, d] { return statusWords (d) + "|" + detailWords (d); },
                       [rx] (juce::Graphics& g, const juce::String& s)
                       {
                           const auto what = s.upToFirstOccurrenceOf ("|", false, false), detail = s.fromFirstOccurrenceOf ("|", false, false);
                           if (what == "NOT SAVED" || what == "LOOP MISSING")
                           {
                               const auto f = font (11.0f, true, 1.5f);       // a solid cream tag: stands out without a new colour
                               const float w = widthOf (what, f) + 14.0f;
                               g.setColour (cap());
                               g.fillRoundedRectangle (rx, 101.5f, w, 17.0f, 8.5f);
                               textIn (g, what, f, rx + 0.5f * w, 114, pointer(), J::centred);
                           }
                           else
                           {
                               drawLamp (g, rx + 5, 110, what == "SAVED");
                               textIn (g, what, rowFont(), rx + 15, 114, what == "SAVED" ? text() : muted(), J::centredLeft);
                           }
                           textIn (g, fitted (detail, valueFont(), 188.0f), valueFont(), rx, 132, muted(), J::centredLeft);
                       }, {} });
    // The landmark the speed is on lights up beside the Speed knob
    lives.push_back ({ "notch" + n, { x + 18, 304, 76, 76 }, [&view] { return juce::String (kiokuito::speedNotch (view.speed.load())); },
                       [x] (juce::Graphics& g, const juce::String& s)
                       {
                           const int i = s.getIntValue();
                           if (i < 0) return;
                           const auto p = onCircle (x + 56, 344, 32.5f, (-135.0f + 270.0f * (float) i / 8.0f) / 360.0f);
                           g.setColour (lamp());
                           g.fillEllipse (p.x - 2.2f, p.y - 2.2f, 4.4f, 4.4f);
                       }, {} });
    // Values (what the deck does: with Link on, deck B shows deck A's)
    auto own = [this, d] (DeckControl c) { return raw (deckId (raw (KkParams::link) > 0.5f ? 0 : d, c)); };
    value (id (dSpeed), x + 56, 404, 70, [own] { return speedText (kiokuito::speedFromKnob (own (dSpeed), juce::roundToInt (own (dSnap)))); });
    value (id (dStart), x + 240, 404, 66, [own, &view]
    {
        const double total = view.state.load() == View::RecordingFirst ? 0.0 : view.loopSeconds.load();
        return total > 0.0 ? lengthWords (view.startSeconds.load()) : percentText (own (dStart));
    });
    value (id (dLength), x + 312, 404, 66, [own, &view]
    {
        const float k = own (dLength);
        if (k >= 0.9995f) return juce::String ("full");
        const double total = view.state.load() == View::RecordingFirst ? 0.0 : view.loopSeconds.load();
        return total > 0.0 ? lengthWords (view.lengthSeconds.load()) : juce::String (k * k * k * 100.0f, 1) + "%";
    });
    value (id (dFade), x + 382, 404, 62, [own] { return fadeText (own (dFade)); });
    value (id (dInLevel), x + 56, 534, 72, [own] { return inLevelText (own (dInLevel)); });
    value (id (dDub), x + 134, 534, 72, [own] { return percentText (own (dDub)); });
    value (id (dOutLevel), x + 212, 534, 72, [own] { return outLevelText (own (dOutLevel)); });
    value (id (dTape), x + 368, 534, 72, [own] { return percentText (own (dTape)); });
    value (id (dSlew), x + 290, 534, 72, [own] { return slewText (own (dSlew)); });
}

// ------------------------------------------------------------------------------------------------ making controls

juce::RangedAudioParameter& KiokuitoPanel::param (const juce::String& id) const
{
    auto* p = dynamic_cast<juce::RangedAudioParameter*> (proc.getValueTreeState().getParameter (id));
    jassert (p != nullptr);
    return *p;
}

// Every note from C0 to C6, an octave in each column
juce::PopupMenu KiokuitoPanel::rootMenu() const
{
    juce::PopupMenu m;
    const int now = juce::roundToInt (raw (rootNote));
    for (int n = 24; n <= 96; ++n)
    {
        if (n % 12 == 0 && n > 24) m.addColumnBreak();
        m.addItem (n, juce::MidiMessage::getMidiNoteName (n, true, true, 3), true, n == now);
    }
    return m;
}

void KiokuitoPanel::chooseRoot (int note)
{
    auto& p = param (rootNote);
    p.beginChangeGesture();
    p.setValueNotifyingHost (p.convertTo0to1 ((float) note));
    p.endChangeGesture();
}

// The menu shows the preset chosen last. While it is open nothing is chosen in it, so the same one can be chosen again.
void KiokuitoPanel::updateMenus()
{
    const int shown = proc.shownPreset() + 1;
    if (! presetMenu.isPopupActive() && presetMenu.getSelectedId() != shown) presetMenu.setSelectedId (shown, juce::dontSendNotification);
    if (auto* b = dynamic_cast<KkPush*> (findControl (rootNote))) b->setWords (juce::MidiMessage::getMidiNoteName (juce::roundToInt (raw (rootNote)), true, true, 3));
}

float KiokuitoPanel::raw (const juce::String& id) const { return proc.getValueTreeState().getRawParameterValue (id)->load(); }

void KiokuitoPanel::keep (const juce::String& name, std::unique_ptr<juce::Component> c, juce::Rectangle<float> r)
{
    c->setName (name);
    c->setBounds (r.toNearestInt());
    addAndMakeVisible (*c);
    byId.push_back ({ name, c.get() });
    owned.push_back (std::move (c));
}

void KiokuitoPanel::knob (const juce::String& id, float cx, float cy, float ring)
{
    const float r = ring + 2.0f;
    keep (id, std::make_unique<KkKnob> (proc.getValueTreeState(), id.toRawUTF8()), { cx - r, cy - r, 2.0f * r, 2.0f * r });
}

void KiokuitoPanel::segs (const juce::String& id, juce::StringArray labels, juce::Rectangle<float> r, Kind kind, float rowH)
{
    keep (id, std::make_unique<KkSegments> (param (id), std::move (labels), kind, rowH), r);
}

void KiokuitoPanel::menu (const juce::String& id, juce::Rectangle<float> r, const juce::StringArray& shorter)
{
    keep (id, std::make_unique<KkMenu> (proc.getValueTreeState(), id.toRawUTF8(), id, shorter), r);
}

void KiokuitoPanel::button (const juce::String& id, float cx, float cy, bool latching)
{
    keep (id, std::make_unique<KkButton> (param (id), latching), { cx - 16.0f, cy - 16.0f, 32, 32 });
}

KkPush& KiokuitoPanel::push (const juce::String& name, const juce::String& label, juce::Rectangle<float> r, std::function<void()> f)
{
    auto b = std::make_unique<KkPush> (label);
    auto& ref = *b;
    b->onClick = std::move (f);
    keep (name, std::move (b), r);
    return ref;
}

void KiokuitoPanel::value (const juce::String& id, float cx, float y, float width, std::function<juce::String()> words)
{
    const bool caps = id == auxIn || id == auxOut;
    lives.push_back ({ id, { cx - 0.5f * width, y - 11.0f, width, 15.0f }, std::move (words),
                       [cx, y, caps] (juce::Graphics& g, const juce::String& s) { textIn (g, s, caps ? font (10.0f, false, 0.6f) : valueFont(), cx, y, muted(), J::centred); }, {} });
}

void KiokuitoPanel::attachPopups (juce::Component* parent)
{
    for (auto& c : owned)
        if (auto* s = dynamic_cast<juce::Slider*> (c.get())) s->setPopupDisplayEnabled (true, true, parent);
}

juce::Component* KiokuitoPanel::findControl (const juce::String& id) const
{
    for (const auto& [name, c] : byId) if (name == id) return c;
    return nullptr;
}

juce::String KiokuitoPanel::shownText (const juce::String& id) const
{
    for (const auto& l : lives) if (l.id == id) return l.shown;
    return {};
}

// ------------------------------------------------------------------------------------------------ files

void KiokuitoPanel::chooseLoop (int d)
{
    auto from = proc.getLoopFolder().getChildFile ("Saved loops");
    if (! from.isDirectory()) from = proc.getLoopFolder();
    if (! from.isDirectory()) from = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    chooser = std::make_unique<juce::FileChooser> (juce::String ("Load a WAV file onto deck ") + (d == 0 ? "A" : "B")
                                                   + " (Undo brings back what is on it now)", from, "*.wav");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, d] (const juce::FileChooser& c) { if (const auto f = c.getResult(); f != juce::File()) proc.loadLoop (d, f); });
}

void KiokuitoPanel::chooseFolder()
{
    auto from = proc.getLoopFolder();
    if (! from.isDirectory()) from = from.getParentDirectory();
    chooser = std::make_unique<juce::FileChooser> ("Choose where KIOKUITO keeps its loops (for example a folder on an external drive)", from, "");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [this] (const juce::FileChooser& c) { if (const auto f = c.getResult(); f.isDirectory()) { proc.setLoopFolder (f); ticks = 0; } });
}

// ------------------------------------------------------------------------------------------------ words

juce::String KiokuitoPanel::statusWords (int d) const
{
    if (proc.getEngine().view (d).state.load() == View::RecordingFirst) return "NOT SAVED";
    switch (proc.getLibrary().status (d).what)
    {
        case LoopStatus::Saved:    return "SAVED";
        case LoopStatus::NotSaved: return "NOT SAVED";
        case LoopStatus::Saving:   return "SAVING";
        case LoopStatus::Loading:  return "LOADING";
        case LoopStatus::Missing:  return "LOOP MISSING";
        case LoopStatus::Empty:    break;
    }
    return "EMPTY";
}

juce::String KiokuitoPanel::detailWords (int d) const
{
    const int state = proc.getEngine().view (d).state.load(), waiting = proc.getEngine().view (d).waiting.load();
    if (waiting == View::Armed)         return "armed: REC records, ERASE disarms";
    if (waiting == View::ForLine)       return "waiting: records from the next line";
    if (waiting == View::ForPlay)       return "waiting: records when Logic plays";
    if (waiting == View::ForLineToStop) return "recording: stops on the next line";
    if (state == View::RecordingFirst) return "recording: first loop";
    if (state == View::Overdubbing)    return "recording: overdub";
    if (state == View::Replacing)      return "recording: replace";
    const auto s = proc.getLibrary().status (d);
    if (s.what == LoopStatus::Loading || s.what == LoopStatus::Missing || s.what == LoopStatus::Saving) return juce::String::fromUTF8 (s.name.c_str());
    if (state == View::Paused && proc.readParams().deck[proc.readParams().link ? 0 : d].notes == kiokuito::NotesHeld) return "plays while a key is held";
    if (state == View::Paused)         return proc.readParams().deck[proc.readParams().link ? 0 : d].playMode == kiokuito::OneShot ? "one-shot: RETRIG plays it" : "paused: Play or RETRIG starts it";
    if (state == View::Resting)        return proc.readParams().deck[proc.readParams().link ? 0 : d].notes == kiokuito::NotesHeld ? "plays while a key is held" : "one-shot: RETRIG plays it";
    if (s.what == LoopStatus::Saved)   return s.withProject ? juce::String ("kept with this project") : juce::String::fromUTF8 (s.name.c_str()).upToLastOccurrenceOf (".", false, false);
    if (s.what == LoopStatus::NotSaved) return "kept when you save the project";
    return "press REC to record a loop";
}

juce::String KiokuitoPanel::messageWords() const
{
    const auto P = proc.readParams();
    // Things that would leave you wondering come first
    for (int d = 0; d < 2; ++d)
    {
        const auto& k = P.deck[P.link ? 0 : d];
        const juce::String deck = d == 0 ? "Deck A" : "Deck B";
        const int state = proc.getEngine().view (d).state.load(), waiting = proc.getEngine().view (d).waiting.load();
        const bool recording = state == View::RecordingFirst || state == View::Overdubbing || state == View::Replacing;
        const bool wanted = k.monitor == kiokuito::MonitorArmed ? recording || (k.rec && ! proc.getEngine().audioRunning()) : k.rec;
        if (! wanted || recTicks < 10 || waiting == View::ForPlay || waiting == View::ForLine) continue;
        if (! proc.getEngine().audioRunning()) return deck + " is waiting for sound: press Play in Logic.";
        if (kiokuito::speedFromKnob (k.speed, k.snap) == 0.0f) return deck + ": Speed is stopped, so the tape stands still and nothing is recorded.";
    }
    if (messageAge < 30 * 12) return juce::String::fromUTF8 (proc.getLibrary().message().c_str());
    // Waiting for notes that can not come: Logic sends none to an Audio FX slot
    if (! proc.noteSeen())
        for (int d = 0; d < 2; ++d)
            if (P.deck[P.link ? 0 : d].notes != kiokuito::NotesOff && proc.getEngine().view (d).state.load() != View::Empty)
                return "No notes yet. Logic sends them only to a Software Instrument track's instrument slot.";
    return {};
}

void KiokuitoPanel::updateDimming()
{
    const bool linked = raw (KkParams::link) > 0.5f, open = proc.bothDecksEmpty();
    for (int d = 0; d < 2; ++d)
        for (int c = 0; c < kDeckControls; ++c)
            if (auto* k = findControl (deckId (d, (DeckControl) c)))
                setDim (*k, (d == 1 && linked) || (c == dHeadOff && juce::roundToInt (raw (deckId (d, dHeads))) == kiokuito::OneHead));
    if (auto* m = findControl (maxLoop)) { m->setEnabled (open); setDim (*m, ! open); }
}

// REC's lamp blinks while the deck is armed or waits for its line; with "When armed" it is lit only while recording.
void KiokuitoPanel::updateLamps()
{
    for (int d = 0; d < 2; ++d)
    {
        auto* rec = dynamic_cast<KkButton*> (findControl (deckId (d, dRec)));
        if (rec == nullptr) continue;
        const auto& v = proc.getEngine().view (d);
        const int waiting = v.waiting.load(), state = v.state.load();
        const bool arming = juce::roundToInt (raw (deckId (raw (KkParams::link) > 0.5f ? 0 : d, dMonitor))) == kiokuito::MonitorArmed;
        int show = -1;
        if (waiting == View::Armed || waiting == View::ForLine || waiting == View::ForPlay) show = (ticks / 8) % 2;
        else if (arming && proc.getEngine().audioRunning()) show = state == View::RecordingFirst || state == View::Overdubbing || state == View::Replacing ? 1 : 0;
        rec->showLamp (show);
    }
}

void KiokuitoPanel::timerCallback()
{
    if (ticks++ % 60 == 0)
    {
        const auto f = proc.getLoopFolder();
        folderText = f.getParentDirectory().getFileName() + " / " + f.getFileName();
        const double gb = proc.getLibrary().freeGB();
        spaceText = gb < 0.0 ? juce::String ("not connected") : gb < 10.0 ? juce::String (gb, 1) + " GB free" : juce::String (juce::roundToInt (gb)) + " GB free";
    }
    int number = 0;
    proc.getLibrary().message (&number);
    if (number != lastMessage) { lastMessage = number; messageAge = 0; } else ++messageAge;
    const auto P = proc.readParams();
    recTicks = P.deck[0].rec || P.deck[1].rec ? recTicks + 1 : 0;
    updateDimming();
    updateLamps();
    updateMenus();
    if (onTick) onTick();
    for (auto* r : reels) r->tick();

    tickAreas.clearQuick();
    for (auto& l : lives)
    {
        const auto now = l.state();
        if (now == l.shown) continue;
        l.shown = now;
        tickAreas.add (l.area.getSmallestIntegerContainer());
        repaint (tickAreas.getLast());
    }
}

void KiokuitoPanel::paintOverChildren (juce::Graphics& g)
{
    for (const auto& l : lives)
        if (g.clipRegionIntersects (l.area.getSmallestIntegerContainer()))
            l.draw (g, l.shown);
}

// ------------------------------------------------------------------------------------------------ fixed artwork

std::vector<juce::Rectangle<float>> KiokuitoPanel::textBoxes()
{
    std::vector<juce::Rectangle<float>> boxes;
    textLog() = &boxes;
    juce::Image img (juce::Image::ARGB, panelW, panelH, true);
    juce::Graphics g (img);
    paintArt (g);
    for (const auto& l : lives) l.draw (g, l.shown);
    textLog() = nullptr;
    return boxes;
}

void KiokuitoPanel::paintArt (juce::Graphics& g)
{
    g.setColour (panel());
    g.fillRoundedRectangle (0.0f, 0.0f, (float) panelW, (float) panelH, 12.0f);

    // Header: the title between two gold ornament lines
    textIn (g, "KIOKUITO", titleFont(), 520.0f + 0.5f * titleSpacing, titleBaseline, goldText(), J::centred);
    g.setColour (gold());
    g.fillRect (270.0f, 24.6f, ornamentLeftEnd - 270.0f, 0.8f);
    g.fillRect (ornamentRightStart, 24.6f, 770.0f - ornamentRightStart, 0.8f);
    g.fillEllipse (268.2f, 23.2f, 3.6f, 3.6f);
    g.fillEllipse (768.2f, 23.2f, 3.6f, 3.6f);
    textAt (g, "PARTICLEDOTS", 22.0f, 29.0f, muted(), 11.0f, J::centredLeft, false, 2.5f);

    for (int d = 0; d < 2; ++d)
    {
        const float x = kDeckX[d], rx = x + kRightX;
        frame (g, x, kTopY, kDeckW, kTopH, d == 0 ? "DECK A" : "DECK B");
        const char* round[4] = { "REC", "ERASE", "RETRIG", "UNDO" };
        for (int i = 0; i < 4; ++i) textIn (g, round[i], buttonFont(), rx + 18.0f + 50.6f * (float) i, 221, text(), J::centred);

        frame (g, x, kLoopY, kDeckW, kRowH, "LOOP");
        g.setColour (muted());
        for (int i = 0; i < 9; ++i)
        {
            const auto p = onCircle (x + 56, 344, 32.5f, (-135.0f + 270.0f * (float) i / 8.0f) / 360.0f);
            g.fillEllipse (p.x - 1.3f, p.y - 1.3f, 2.6f, 2.6f);
        }
        knobLabel (g, "SPEED", x + 56, 343, 28);
        textIn (g, "SNAP", rowFont(), x + 112, 325, goldText(), J::centredLeft);
        knobLabel (g, "START", x + 240, 343, 28);
        knobLabel (g, "LENGTH", x + 312, 343, 28);
        knobLabel (g, "FADE", x + 382, 343, 28);

        frame (g, x, kSoundY, kDeckW, kRowH, "SOUND");
        const char* sound[5] = { "INPUT", "DUB LEVEL", "OUTPUT", "SLEW", "TAPE" };
        for (int i = 0; i < 5; ++i) knobLabel (g, sound[i], x + 56.0f + 78.0f * (float) i, 473, 28);

        frame (g, x, kModesY, kDeckW, kModesH, "MODES");
        for (int i = 0; i < 5; ++i)
        {
            textIn (g, kLeft[i].label, smallFont(), x + 16, modeY (i) + 14.0f, text(), J::centredLeft);
            textIn (g, kRight[i].label, smallFont(), x + 212, modeY (i) + 14.0f, text(), J::centredLeft);
        }
    }

    // The middle
    frame (g, kMidX, 58, kMidW, 72, "INPUT", true);
    frame (g, kMidX, 144, kMidW, 108, "FEED", true);
    frame (g, kMidX, 266, kMidW, 60, "LINK", true);
    frame (g, kMidX, 340, kMidW, 74, "MAX LOOP", true);
    frame (g, kMidX, 428, kMidW, 72, "OUTPUT", true);
    frame (g, kMidX, 514, kMidW, 60, "ON PLAY", true);
    frame (g, kMidX, 588, kMidW, 122, "LOOP FILES", true);
    for (float y : { 114.0f, 484.0f })
    {
        textIn (g, "A", valueFont(), 474, y, text(), J::centred);
        textIn (g, "B", valueFont(), 566, y, text(), J::centred);
    }
    knobLabel (g, "A > B", 486, 185, 25);
    knobLabel (g, "B > A", 554, 185, 25);
    textIn (g, "B FOLLOWS", buttonFont(), 496, 294, text(), J::centredLeft);
    textIn (g, "DECK A", buttonFont(), 496, 307, text(), J::centredLeft);

    // The flow lines: track into the decks, deck to deck, decks to the output
    for (float y : kFlowY)
        for (float x : { 440.0f, 588.0f })
        {
            g.setColour (gold());
            g.fillRect (x, y - 0.45f, 12.0f, 0.9f);
            node (g, x - 0.5f, y);
            node (g, x + 11.5f, y);
        }

    frame (g, 16, 724, 1008, 50, "MESSAGES");
    textIn (g, "TAPE TYPE", smallFont(), 628, 753.5f, text(), J::centredLeft);
    textIn (g, "ROOT NOTE", smallFont(), 838, 753.5f, text(), J::centredLeft);
}

// ================================================================================================ editor

KiokuitoAudioProcessorEditor::KiokuitoAudioProcessorEditor (KiokuitoAudioProcessor& p)
    : juce::AudioProcessorEditor (p), proc (p), panel (p), oldLoops (p)
{
    addAndMakeVisible (panel);
    panel.setBounds (0, 0, panelW, panelH);
    panel.attachPopups (this);
    panel.onZoomChosen = [this] (int z) { applyZoom (z); };
    addChildComponent (oldLoops);
    oldLoops.setLookAndFeel (&panel.getLookAndFeel());
    panel.onOldLoops = [this] { oldLoops.open(); };
    panel.onTick = [this] { oldLoops.tick(); };
    setResizable (false, false);
    applyZoom (proc.getZoom());
}

void KiokuitoAudioProcessorEditor::applyZoom (int z)
{
    proc.setZoom (z);
    const float s = KiokuitoAudioProcessor::kZooms[proc.getZoom()];
    setSize (juce::roundToInt ((float) panelW * s), juce::roundToInt ((float) panelH * s));
}

void KiokuitoAudioProcessorEditor::paint (juce::Graphics& g) { g.fillAll (window()); }

void KiokuitoAudioProcessorEditor::resized()
{
    const float s = (float) getWidth() / (float) panelW;
    panel.setTransform (juce::AffineTransform::scale (s));
    oldLoops.setTransform (juce::AffineTransform::scale (s));
}
