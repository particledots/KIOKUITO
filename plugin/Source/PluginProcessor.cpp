#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace KkParams;

KiokuitoAudioProcessor::KiokuitoAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",     juce::AudioChannelSet::stereo(), true)
                          .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output",    juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "Parameters", createLayout())
{
    for (int d = 0; d < 2; ++d)
    {
        for (int c = 0; c < kDeckControls; ++c)
            deckValue[(size_t) d][(size_t) c] = apvts.getRawParameterValue (deckId (d, (DeckControl) c));
        for (auto c : { dErase, dRetrig, dUndo, dHeadOff }) apvts.addParameterListener (deckId (d, c), this);
    }
    auto p = [this] (const char* id) { return apvts.getRawParameterValue (id); };
    auxIn = p (KkParams::auxIn); auxOut = p (KkParams::auxOut); feedAB = p (KkParams::feedAB); feedBA = p (KkParams::feedBA);
    link = p (KkParams::link); maxLoop = p (KkParams::maxLoop); onPlay = p (KkParams::onPlay);
    tapeType = p (KkParams::tapeType); rootNote = p (KkParams::rootNote);

    juce::File folder = defaultLoopFolder();
    if (auto xml = juce::XmlDocument::parse (settingsFile()))
        if (const auto chosen = xml->getStringAttribute ("loopFolder"); juce::File::isAbsolutePath (chosen))
            folder = juce::File (chosen);
    library.setFolder (folder.getFullPathName().toStdString());
    library.toTrash = [] (const std::string& path)
    {
        const juce::File f (juce::String::fromUTF8 (path.c_str()));
        return f.existsAsFile() && (testHome() != juce::File() ? f.moveFileTo (testHome().getChildFile ("Trash " + f.getFileName())) : f.moveToTrash());
    };
    engine.idle (readParams());
    startTimerHz (20);
}

KiokuitoAudioProcessor::~KiokuitoAudioProcessor()
{
    stopTimer();
    for (int d = 0; d < 2; ++d)
        for (auto c : { dErase, dRetrig, dUndo, dHeadOff }) apvts.removeParameterListener (deckId (d, c), this);
}

// ------------------------------------------------------------------------------------------------ controls

bool KiokuitoAudioProcessor::isMomentary (const juce::String& id)
{
    for (int d = 0; d < 2; ++d)
        for (auto c : { dRec, dErase, dRetrig, dUndo, dHeadOff })
            if (id == deckId (d, c)) return true;
    return false;
}

// Erase, Retrigger, Undo and Remove playhead act the moment they go on, from the panel or from automation.
void KiokuitoAudioProcessor::parameterChanged (const juce::String& id, float value)
{
    if (value < 0.5f) return;
    for (int d = 0; d < 2; ++d)
    {
        if (id == deckId (d, dErase))       engine.press (d, kiokuito::BtnErase);
        else if (id == deckId (d, dRetrig)) engine.press (d, kiokuito::BtnRetrig);
        else if (id == deckId (d, dUndo))   engine.press (d, kiokuito::BtnUndo);
        else if (id == deckId (d, dHeadOff)) engine.press (d, kiokuito::BtnHeadOff);
    }
}

static constexpr std::array<int, 16> clocksPerLoop { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 16, 24, 32, 64 };     // the Clock menu

kiokuito::Params KiokuitoAudioProcessor::readParams() const
{
    auto f = [] (const std::atomic<float>* a) { return a->load (std::memory_order_relaxed); };
    auto i = [] (const std::atomic<float>* a) { return juce::roundToInt (a->load (std::memory_order_relaxed)); };
    kiokuito::Params P;
    for (int d = 0; d < 2; ++d)
    {
        const auto& v = deckValue[(size_t) d];
        auto& k = P.deck[d];
        k.rec = f (v[dRec]) > 0.5f;    k.recStyle = i (v[dRecStyle]);
        k.speed = f (v[dSpeed]);       k.snap = i (v[dSnap]);
        k.start = f (v[dStart]);       k.length = f (v[dLength]);     k.fadeMs = f (v[dFade]);
        k.inLevel = f (v[dInLevel]);   k.dub = f (v[dDub]);           k.outLevel = f (v[dOutLevel]);
        k.slew = f (v[dSlew]);         k.monitor = i (v[dMonitor]);
        k.recMode = i (v[dRecMode]);   k.playMode = i (v[dPlayMode]); k.heads = i (v[dHeads]);
        k.quant = i (v[dQuant]);       k.recSync = i (v[dRecSync]);   k.retrigEvery = i (v[dRetrigEvery]);
        k.clocks = clocksPerLoop[(size_t) juce::jlimit (0, 15, i (v[dClockDiv]))];
        k.clockTo = i (v[dClockTo]);
        k.tape = f (v[dTape]);         k.notes = i (v[dNotes]);
    }
    P.auxIn = f (auxIn); P.auxOut = f (auxOut); P.feedAB = f (feedAB); P.feedBA = f (feedBA);
    P.link = f (link) > 0.5f;
    P.maxMinutes = i (maxLoop) == 0 ? 3 : 5;
    P.onPlay = i (onPlay);
    P.tapeType = i (tapeType);
    P.rootNote = i (rootNote);
    return P;
}

// A preset sets LOOP, SOUND (but not the player's Input and Output) and MODES of both decks, and Tape type. The loops, Rec
// and everything in the middle of the panel stay as they are.
void KiokuitoAudioProcessor::applyPreset (int index)
{
    if (index < 0 || index >= kiokuito::presets::kCount) return;
    const auto preset = kiokuito::presets::get (index);
    auto set = [this] (const juce::String& id, float value)
    {
        auto* p = apvts.getParameter (id);
        const float v = p->convertTo0to1 (value);
        if (std::fabs (p->getValue() - v) < 1.0e-7f) return;
        p->beginChangeGesture();
        p->setValueNotifyingHost (v);
        p->endChangeGesture();
    };
    const auto& k = preset.deck;
    const auto clocks = std::find (clocksPerLoop.begin(), clocksPerLoop.end(), k.clocks) - clocksPerLoop.begin();
    const std::pair<DeckControl, float> settings[] = {
        { dRecStyle, (float) k.recStyle }, { dSpeed, k.speed }, { dSnap, (float) k.snap }, { dStart, k.start }, { dLength, k.length }, { dFade, k.fadeMs },
        { dDub, k.dub }, { dSlew, k.slew }, { dTape, k.tape }, { dMonitor, (float) k.monitor }, { dRecMode, (float) k.recMode }, { dPlayMode, (float) k.playMode },
        { dHeads, (float) k.heads }, { dQuant, (float) k.quant }, { dRecSync, (float) k.recSync }, { dRetrigEvery, (float) k.retrigEvery },
        { dClockDiv, (float) clocks }, { dClockTo, (float) k.clockTo }, { dNotes, (float) k.notes } };
    for (int d = 0; d < 2; ++d)
        for (const auto& [control, value] : settings) set (deckId (d, control), value);
    set (KkParams::tapeType, (float) preset.tapeType);
    presetShown = index;
}

bool KiokuitoAudioProcessor::bothDecksEmpty() const
{
    return engine.view (0).state.load() == kiokuito::DeckView::Empty && engine.view (1).state.load() == kiokuito::DeckView::Empty;
}

void KiokuitoAudioProcessor::timerCallback()
{
    engine.idle (readParams());
    library.tick();
    if (engine.takeOutOfMemory()) library.tell ("The computer has no memory left: recording stopped. What was recorded so far is on the deck.");
    // A deck that stopped recording by itself (full, erased, Logic stopped): switch its Rec button off
    for (int d = 0; d < 2; ++d)
        if (engine.takeRecordStopped (d))
            if (auto* p = apvts.getParameter (deckId (d, dRec)); p != nullptr && p->getValue() > 0.5f)
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost (0.0f);
                p->endChangeGesture();
            }
}

// ------------------------------------------------------------------------------------------------ sound

void KiokuitoAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.setParams (readParams());
    engine.prepare (sampleRate);
    setLatencySamples (0);
    const auto n = (size_t) juce::jmax (samplesPerBlock, 16384);
    inL.assign (n, 0.0f);
    inR.assign (n, 0.0f);
    quietFor = 0;
    sideMix = 0.0f;
}

bool KiokuitoAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mono = juce::AudioChannelSet::mono(), stereo = juce::AudioChannelSet::stereo();
    const auto out = layouts.getMainOutputChannelSet();
    if (out != mono && out != stereo) return false;
    if (layouts.inputBuses.size() != 2) return false;
    const auto in = layouts.getChannelSet (true, 0), side = layouts.getChannelSet (true, 1);
    return (in == mono || in == stereo) && (side.isDisabled() || side == mono || side == stereo);
}

// Notes from any channel. How hard a key is struck, pitch bend and pedals are not used.
int KiokuitoAudioProcessor::collectNotes (const juce::MidiBuffer& midi)
{
    int n = 0;
    for (const auto m : midi)
    {
        if (m.numBytes < 1 || m.numBytes > 3) continue;
        const auto message = m.getMessage();
        kiokuito::NoteEvent e;
        e.at = m.samplePosition;
        if (message.isNoteOnOrOff()) { e.note = message.getNoteNumber(); e.on = message.isNoteOn(); }
        else if (! message.isAllNotesOff() && ! message.isAllSoundOff()) continue;
        if (e.on) seenNote = true;
        if (n < (int) notes.size()) notes[(size_t) n++] = e;
        else if (! e.on) notes.back() = { e.at, -1, false };      // (more than 1024 in one block: rather silence than a key that hangs)
    }
    return n;
}

void KiokuitoAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int noteCount = collectNotes (midi);
    midi.clear();
    const int total = buffer.getNumSamples();
    auto out = getBusBuffer (buffer, false, 0);
    const int numOut = out.getNumChannels();
    if (numOut == 0 || total == 0 || inL.empty()) return;

    kiokuito::Transport t;
    if (auto* ph = getPlayHead())
        if (const auto pos = ph->getPosition())
        {
            t.known = true;
            t.playing = pos->getIsPlaying();
            if (const auto s = pos->getTimeInSamples()) t.position = *s;
            const auto quarters = pos->getPpqPosition();
            const auto tempo = pos->getBpm();
            if (quarters.hasValue() && tempo.hasValue() && *tempo > 1.0)
            {
                t.musical = true;
                t.quarters = *quarters;
                t.perMinute = *tempo;
                if (const auto sig = pos->getTimeSignature(); sig.hasValue() && sig->numerator > 0 && sig->denominator > 0) t.barLength = 4.0 * sig->numerator / sig->denominator;
                const auto bar = pos->getPpqPositionOfLastBarStart();
                t.barStart = bar.hasValue() ? *bar : std::floor (t.quarters / t.barLength) * t.barLength;
            }
        }
    engine.setParams (readParams());
    // A bounce that starts right after the project was opened waits until its loops are there (it may: it is not real time).
    if (isNonRealtime() && library.projectLoading()) library.waitForWrites();

    // The inputs and the output share memory, so the inputs are copied out first (in pieces, should a block be over-long).
    auto in = getBusBuffer (buffer, true, 0);
    juce::AudioBuffer<float> side;
    if (auto* bus = getBus (true, 1); bus != nullptr && bus->isEnabled()) side = getBusBuffer (buffer, true, 1);
    int note = 0;
    for (int from = 0; from < total;)
    {
        const int n = juce::jmin (total - from, (int) inL.size());
        const auto* first = notes.data() + note;
        int count = 0;
        for (; note < noteCount && (notes[(size_t) note].at < from + n || from + n >= total); ++note, ++count) notes[(size_t) note].at = juce::jmax (0, notes[(size_t) note].at - from);
        const int inCh = in.getNumChannels(), sideCh = side.getNumChannels();
        const float* l = inCh > 0 ? in.getReadPointer (0) + from : nullptr;
        const float* r = inCh > 1 ? in.getReadPointer (1) + from : l;
        const float* sl = sideCh > 0 ? side.getReadPointer (0) + from : nullptr;
        const float* sr = sideCh > 1 ? side.getReadPointer (1) + from : sl;

        float trackPeak = 0.0f, sidePeak = 0.0f;
        if (l != nullptr)  trackPeak = juce::jmax (in.getMagnitude (0, from, n), inCh > 1 ? in.getMagnitude (1, from, n) : 0.0f);
        if (sl != nullptr) sidePeak = side.getMagnitude (0, from, n);
        quietFor = trackPeak > 1.0e-6f ? 0 : juce::jmin (quietFor + n, 100000000L);
        const bool stand = sl != nullptr && (double) quietFor > 2.0 * getSampleRate() && (sidePeak > 1.0e-6f || sideMix > 0.5f);
        const float step = (float) (1.0 / (0.02 * juce::jmax (1.0, getSampleRate())));
        if (! stand && sideMix <= 0.0f)
        {
            for (int i = 0; i < n; ++i) { inL[(size_t) i] = l != nullptr ? l[i] : 0.0f; inR[(size_t) i] = r != nullptr ? r[i] : 0.0f; }
        }
        else
            for (int i = 0; i < n; ++i)
            {
                sideMix = stand ? juce::jmin (1.0f, sideMix + step) : juce::jmax (0.0f, sideMix - step);
                const float a = l != nullptr ? l[i] : 0.0f, b = r != nullptr ? r[i] : 0.0f;
                const float c = sl != nullptr ? sl[i] : 0.0f, d = sr != nullptr ? sr[i] : 0.0f;
                inL[(size_t) i] = a + sideMix * (c - a);
                inR[(size_t) i] = b + sideMix * (d - b);
            }

        if (numOut > 1)
            engine.process (inL.data(), inR.data(), out.getWritePointer (0) + from, out.getWritePointer (1) + from, n, t, first, count);
        else
        {
            engine.process (inL.data(), inR.data(), inL.data(), inR.data(), n, t, first, count);
            auto* o = out.getWritePointer (0) + from;
            for (int i = 0; i < n; ++i) o[i] = 0.5f * (inL[(size_t) i] + inR[(size_t) i]);
        }
        if (t.position >= 0) t.position += n;
        t.quarters += n * t.perMinute / 60.0 / juce::jmax (1.0, getSampleRate());
        from += n;
    }
    for (int c = 2; c < numOut; ++c) out.clear (c, 0, total);
}

// ------------------------------------------------------------------------------------------------ loop files

juce::File KiokuitoAudioProcessor::settingsFile()
{
    const auto base = testHome() != juce::File() ? testHome() : juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
#if JUCE_MAC
                                                                    .getChildFile ("Application Support")
#endif
                                                                    .getChildFile ("particledots");
    return base.getChildFile ("KIOKUITO.settings");
}

juce::File KiokuitoAudioProcessor::defaultLoopFolder()
{
    const auto base = testHome() != juce::File() ? testHome() : juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    return base.getChildFile ("KIOKUITO");
}

void KiokuitoAudioProcessor::setLoopFolder (const juce::File& f)
{
    library.setFolder (f.getFullPathName().toStdString());
    juce::XmlElement x ("KIOKUITO");
    x.setAttribute ("loopFolder", f.getFullPathName());
    settingsFile().getParentDirectory().createDirectory();
    x.writeTo (settingsFile());
}

void KiokuitoAudioProcessor::loadLoop (int deck, const juce::File& f)
{
    library.load (deck, f.getFullPathName().toStdString());
    // A loaded loop is a change to the project, but no control moved: touch one, so that Logic offers to save.
    if (auto* p = apvts.getParameter (KkParams::maxLoop))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->getValue());
        p->endChangeGesture();
    }
}

juce::AudioProcessorEditor* KiokuitoAudioProcessor::createEditor() { return new KiokuitoAudioProcessorEditor (*this); }

namespace
{
    void writeLink (juce::XmlElement& e, const juce::String& prefix, const kiokuito::LoopLibrary::Link& l)
    {
        if (! l.valid()) return;
        e.setAttribute (prefix + "Id", juce::String::toHexString ((juce::int64) l.id));
        e.setAttribute (prefix + "Path", juce::String::fromUTF8 (l.path.c_str()));
        if (! l.relative.empty()) e.setAttribute (prefix + "InFolder", juce::String::fromUTF8 (l.relative.c_str()));
    }
    kiokuito::LoopLibrary::Link readLink (const juce::XmlElement& e, const juce::String& prefix)
    {
        kiokuito::LoopLibrary::Link l;
        l.id = (uint64_t) e.getStringAttribute (prefix + "Id").getHexValue64();
        l.path = e.getStringAttribute (prefix + "Path").toStdString();
        l.relative = e.getStringAttribute (prefix + "InFolder").toStdString();
        return l;
    }
}

void KiokuitoAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    for (auto child : state)                                      // a project never opens recording or erasing
        if (isMomentary (child["id"].toString())) child.setProperty ("value", 0.0f, nullptr);
    state.setProperty ("zoom", zoom.load(), nullptr);
    if (presetShown >= 0) state.setProperty ("preset", presetShown.load(), nullptr);
    else state.removeProperty ("preset", nullptr);
    if (auto xml = state.createXml())
    {
        xml->setAttribute ("pluginVersion", JucePlugin_VersionString);
        for (int d = 0; d < 2; ++d)
        {
            const auto link_ = library.forProject (d);
            if (! link_.now.valid()) continue;
            auto* e = xml->createNewChildElement ("LOOP");
            e->setAttribute ("deck", d);
            writeLink (*e, "now", link_.now);
            writeLink (*e, "before", link_.before);
        }
        // The copies this project no longer uses, for the Old loops list
        if (const auto ids = library.replacedIds(); ! ids.empty())
        {
            juce::StringArray words;
            for (const auto id : ids) words.add (juce::String::toHexString ((juce::int64) id));
            xml->createNewChildElement ("OLDLOOPS")->setAttribute ("ids", words.joinIntoString (" "));
        }
        copyXmlToBinary (*xml, destData);
    }
}

void KiokuitoAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    kiokuito::LoopLibrary::ProjectLink links[2];
    for (auto* e = xml->getChildByName ("LOOP"); e != nullptr;)
    {
        auto* next = e->getNextElementWithTagName ("LOOP");
        const int d = e->getIntAttribute ("deck", -1);
        if (d == 0 || d == 1) links[d] = { readLink (*e, "now"), readLink (*e, "before") };
        xml->removeChildElement (e, true);
        e = next;
    }
    std::vector<uint64_t> replaced;
    if (auto* e = xml->getChildByName ("OLDLOOPS"))
    {
        for (const auto& w : juce::StringArray::fromTokens (e->getStringAttribute ("ids"), " ", {}))
            if (const auto id = (uint64_t) w.getHexValue64(); id != 0) replaced.push_back (id);
        xml->removeChildElement (e, true);
    }
    library.addReplaced (replaced);
    auto tree = juce::ValueTree::fromXml (*xml);
    for (auto child : tree)
        if (isMomentary (child["id"].toString())) child.setProperty ("value", 0.0f, nullptr);
    // Tape and Notes did nothing before 0.3.0. Should they have been moved all the same (in Logic's own list of controls),
    // they go back to doing nothing, so that the project sounds as it did.
    if (const auto version = tree["pluginVersion"].toString(); version.startsWith ("0.1.") || version.startsWith ("0.2."))
        for (auto child : tree)
            for (int d = 0; d < 2; ++d)
                if (const auto id = child["id"].toString(); id == deckId (d, dTape) || id == deckId (d, dNotes)) child.setProperty ("value", 0.0f, nullptr);
    engine.holdSwitches (true);                                   // (an armed deck must not take this for a press)
    apvts.replaceState (tree);
    engine.holdSwitches (false);
    if (tree.hasProperty ("zoom")) setZoom ((int) tree["zoom"]);
    presetShown = tree.hasProperty ("preset") ? juce::jlimit (-1, kiokuito::presets::kCount - 1, (int) tree["preset"]) : -1;
    for (int d = 0; d < 2; ++d) library.fromProject (d, links[d]);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new KiokuitoAudioProcessor(); }
