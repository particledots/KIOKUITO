// The KIOKUITO panel in the "gold sections" look. Laid out at 1040 x 790 units like the approved draft (2026-12-23, with
// the reels of the first draft) and scaled to the window by the Zoom menu (75% to 200%, saved with the project).
//
// Drawing is split in two so the panel stays light to draw (as in TZULATOR):
//   - the fixed artwork (frames, titles, labels, flow lines) is a child component drawn once into a stored picture (again
//     only when the window opens or the zoom changes);
//   - 30 times a second only the live parts are redrawn, and only if what they show has changed: the reels, the times,
//     the values, the messages. Nothing is drawn while the window is closed.

#pragma once

#include "PluginProcessor.h"
#include "Controls.h"

#include <array>
#include <set>

// A reel: the loop's sound drawn round it, the part that plays (gold arc), the play head (blue), and the turning reel.
// Dragging it holds and pushes the tape by hand, like the module's touch plates.
class KkReel : public juce::Component
{
public:
    KkReel (KiokuitoAudioProcessor&, int deck);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool hitTest (int x, int y) override;
    void tick();                                             // takes over what the deck is doing; redraws if it changed
    static constexpr float kR = 88.0f, kScale = 88.0f / 104.0f, kHalf = 108.0f;     // the ring's radius; half the component
private:
    float angleOf (const juce::MouseEvent&) const;
    void sendDrag (bool held, float speed);
    KiokuitoAudioProcessor& proc;
    const int deck;
    int state = 0, others = 0;
    std::array<float, kiokuito::kMostHeads> older {};        // where the older playheads are
    float start = 0.0f, length = 1.0f, head = 0.0f, turn = 0.0f;
    int direction = 0;
    std::array<float, kiokuito::kPictureBars> bars {};
    juce::String shown;
    bool holding = false;
    float lastAngle = 0.0f, pushed = 0.0f;
    double lastMove = 0.0;
};

// The Old loops list, over the middle of the panel: loop files no open KIOKUITO uses. Files are chosen by clicking them; the
// Trash button asks once more before it does anything.
class KkOldLoops : public juce::Component
{
public:
    explicit KkOldLoops (KiokuitoAudioProcessor&);
    void open();
    void close();
    void tick();                                             // takes over a new list; called with the panel's
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    static juce::Rectangle<int> place() { return { 210, 118, 620, 520 }; }      // on the panel

    // For the check program
    KkPush& trashButton() { return trash; }
    KkPush& allButton() { return all; }
    KkPush& closeButton() { return closer; }
    juce::StringArray shownRows() const;
    int chosenCount() const;
    juce::Point<int> rowCentre (int row) const;
private:
    static constexpr int kRows = 14;
    static constexpr float kTop = 104.0f, kRowHeight = 24.0f;
    struct Row { int loop = -1; juce::String title; };       // a loop, or a heading
    void scroll (int by);
    void refreshButtons();
    juce::String sizeWords (bool onlyChosen) const;
    KiokuitoAudioProcessor& proc;
    std::vector<kiokuito::LoopLibrary::OldLoop> loops;
    std::vector<Row> rows;
    std::set<uint64_t> chosen;
    int first = 0, number = 0;
    bool asking = false, looking = false;
    KkPush all { "CHOOSE ALL REPLACED" }, trash { "MOVE TO TRASH" }, closer { "CLOSE" }, up { "UP" }, down { "DOWN" };
};

class KiokuitoPanel : public juce::Component, private juce::Timer
{
public:
    explicit KiokuitoPanel (KiokuitoAudioProcessor&);
    ~KiokuitoPanel() override;

    void paintOverChildren (juce::Graphics&) override;
    void attachPopups (juce::Component* parent);
    std::function<void()> onTick;
    void tickNow() { timerCallback(); }                      // for the check program: what the timer does 30 times a second

    std::function<void (int)> onZoomChosen;
    std::function<void()> onOldLoops;
    juce::ComboBox& getZoomMenu() { return zoomMenu; }
    juce::ComboBox& getPresetMenu() { return presetMenu; }
    juce::PopupMenu rootMenu() const;
    void chooseRoot (int note);

    // For the check program
    juce::Component& getBackdrop() { return backdrop; }
    const juce::Array<juce::Rectangle<int>>& lastTickAreas() const { return tickAreas; }
    std::vector<juce::Rectangle<float>> textBoxes();
    juce::Component* findControl (const juce::String& id) const;
    juce::String shownText (const juce::String& id) const;

    // The words on the panel about a deck and its loop (also used by the check program).
    juce::String statusWords (int deck) const;
    juce::String detailWords (int deck) const;
    juce::String messageWords() const;

private:
    struct Backdrop : public juce::Component { void paint (juce::Graphics& g) override { KiokuitoPanel::paintArt (g); } };
    // One live part: where it is, how to draw it, and what it depends on (redrawn when that changes).
    struct Live
    {
        juce::String id;
        juce::Rectangle<float> area;
        std::function<juce::String()> state;
        std::function<void (juce::Graphics&, const juce::String&)> draw;
        juce::String shown;
    };

    static void paintArt (juce::Graphics&);
    void timerCallback() override;
    void keep (const juce::String& name, std::unique_ptr<juce::Component>, juce::Rectangle<float>);
    void knob (const juce::String& id, float cx, float cy, float ring);
    void segs (const juce::String& id, juce::StringArray labels, juce::Rectangle<float>, KkSegments::Kind, float rowH = 15.0f);
    void menu (const juce::String& id, juce::Rectangle<float>, const juce::StringArray& shorter = {});
    void button (const juce::String& id, float cx, float cy, bool latching);
    KkPush& push (const juce::String& name, const juce::String& label, juce::Rectangle<float>, std::function<void()>);
    void value (const juce::String& id, float cx, float y, float width, std::function<juce::String()> text);
    void buildDeck (int deck);
    void updateDimming();
    void updateLamps();
    void updateMenus();
    juce::RangedAudioParameter& param (const juce::String& id) const;
    float raw (const juce::String& id) const;
    void chooseLoop (int deck);
    void chooseFolder();

    KiokuitoAudioProcessor& proc;
    KkLookAndFeel lnf;
    Backdrop backdrop;
    std::vector<std::unique_ptr<juce::Component>> owned;
    std::vector<std::pair<juce::String, juce::Component*>> byId;
    std::vector<Live> lives;
    juce::Array<juce::Rectangle<int>> tickAreas;
    struct PresetMenu : public juce::ComboBox { void showPopup() override { setSelectedId (0, juce::dontSendNotification); juce::ComboBox::showPopup(); } };
    juce::ComboBox zoomMenu;
    PresetMenu presetMenu;
    KkReel* reels[2] {};
    std::unique_ptr<juce::FileChooser> chooser;
    int ticks = 0, lastMessage = 0, messageAge = 100000, recTicks = 0;
    juce::String folderText, spaceText;
};

class KiokuitoAudioProcessorEditor : public juce::AudioProcessorEditor
{
public:
    explicit KiokuitoAudioProcessorEditor (KiokuitoAudioProcessor&);
    void paint (juce::Graphics&) override;
    void resized() override;
    KiokuitoPanel& getPanel() { return panel; }
    KkOldLoops& getOldLoops() { return oldLoops; }

private:
    void applyZoom (int zoomIndex);
    KiokuitoAudioProcessor& proc;
    KiokuitoPanel panel;
    KkOldLoops oldLoops;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KiokuitoAudioProcessorEditor)
};
