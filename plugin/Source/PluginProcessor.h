// The plugin wrapper. It talks to Logic, passes the control values and the sound to the engine, and keeps the loops with
// the project through the loop library. It contains no sound-making code.

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <kiokuito/Engine.h>
#include <kiokuito/LoopLibrary.h>
#include <kiokuito/Presets.h>
#include "Parameters.h"

#include <array>

class KiokuitoAudioProcessor : public juce::AudioProcessor,
                               private juce::AudioProcessorValueTreeState::Listener,
                               private juce::Timer
{
public:
    KiokuitoAudioProcessor();
    ~KiokuitoAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return true; }          // notes play the loops (Notes)
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Init"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& getValueTreeState() { return apvts; }
    kiokuito::Params readParams() const;
    kiokuito::Engine& getEngine() { return engine; }
    kiokuito::LoopLibrary& getLibrary() { return library; }
    void loadLoop (int deck, const juce::File&);                  // the panel's Load button
    void setLoopFolder (const juce::File&);                       // the panel's Folder button; remembered on this computer
    juce::File getLoopFolder() const { return juce::File (juce::String::fromUTF8 (library.folder().c_str())); }
    bool bothDecksEmpty() const;

    // The PRESET menu. Not a control for Logic, and not Logic's own presets: only the panel sets one. The entry chosen last is
    // saved with the project; -1 = none yet.
    void applyPreset (int);
    int  shownPreset() const { return presetShown.load(); }
    bool noteSeen() const { return seenNote.load(); }             // Logic has sent a note since the plugin was opened
    void tickNow() { timerCallback(); }                           // for the check program: what happens 20 times a second

    // The panel's zoom (saved with the project). Index into kZooms.
    static constexpr int kNumZooms = 5;
    static constexpr float kZooms[kNumZooms] = { 0.75f, 1.0f, 1.25f, 1.5f, 2.0f };
    static constexpr int kDefaultZoom = 1;
    int getZoom() const { return zoom.load(); }
    void setZoom (int z) { zoom = juce::jlimit (0, kNumZooms - 1, z); }

    // For the check program: keeps its settings and loops away from the real ones.
    static juce::File& testHome() { static juce::File f; return f; }

private:
    void parameterChanged (const juce::String& id, float value) override;
    void timerCallback() override;
    static juce::File settingsFile();
    static juce::File defaultLoopFolder();
    static bool isMomentary (const juce::String& id);

    juce::AudioProcessorValueTreeState apvts;
    kiokuito::Engine engine;
    kiokuito::LoopLibrary library { engine };                     // (after the engine: it is closed first)
    std::array<std::array<std::atomic<float>*, KkParams::kDeckControls>, 2> deckValue {};
    std::atomic<float> *auxIn {}, *auxOut {}, *feedAB {}, *feedBA {}, *link {}, *maxLoop {}, *onPlay {}, *tapeType {}, *rootNote {};
    std::atomic<int> zoom { kDefaultZoom }, presetShown { -1 };

    // The notes of a block, on their exact samples
    std::array<kiokuito::NoteEvent, 1024> notes {};
    std::atomic<bool> seenNote { false };
    int collectNotes (const juce::MidiBuffer&);

    // The side chain stands in for the track while the track has been silent for 2 seconds (as in Hashigo LPF, MODUQUAD
    // and Resona): on a Software Instrument track Logic can deliver the audio only there.
    std::vector<float> inL, inR;
    long quietFor = 0;
    float sideMix = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KiokuitoAudioProcessor)
};
