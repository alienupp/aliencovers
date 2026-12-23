#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include "VocalTuner.h"

namespace ac
{
class AlienCoversEditor;

// Note + chord editor for MIDI tracks; pitch editor + tuner + AI voice for audio (vocal) tracks.
class PianoRollView : public juce::Component, private juce::Timer, private juce::ScrollBar::Listener
{
public:
    PianoRollView (AlienCoversEditor&, AlienCoversProcessor&);
    ~PianoRollView() override;

    void setSong (std::shared_ptr<Song>);
    void setTrack (int index);
    void refresh();   // the song changed elsewhere (undo, other views)

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    // --- geometry ---------------------------------------------------------------------------------
    float xOf (double t) const { return (float) grid.getX() + (float) ((t - t0) * pxPerSec); }
    double timeAt (float x) const { return t0 + (x - (float) grid.getX()) / pxPerSec; }
    float yOf (float pitch) const { return (float) grid.getY() + (topPitch - pitch) * rowH; }   // top of the row
    int pitchAt (float y) const { return (int) std::floor (topPitch - (y - (float) grid.getY()) / rowH) + 1; }
    double beatPos (double t) const;
    double timeAtBeat (double b) const;
    double snap (double t) const;
    double gridStep (double t) const;   // seconds of one grid division at t
    void updateScrollBar();

    // --- MIDI editing -------------------------------------------------------------------------------
    int noteAt (juce::Point<float>, bool& onRightEdge) const;
    juce::Rectangle<float> noteRect (const NoteEvent&) const;
    void commit();
    void reloadNotes();
    void audition (int pitch, float vel = 0.8f);
    void deleteSelected();
    void transposeSelected (int semis);
    void quantizeSelected();
    void duplicateSelected();
    void showChordMenu (int chordIndex, double time);

    // --- audio / tuner ----------------------------------------------------------------------------
    Track* track() const;
    bool isAudioTrack() const;
    void analyseIfNeeded();
    void rebuildCurve();
    int blobAt (juce::Point<float>) const;
    void applyTuning();
    void showVoiceDialog();
    void importTake();
    void toggleRecord();
    void syncTunerControls();
    void tuneChanged();

    void timerCallback() override;
    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;

    AlienCoversEditor& editor;
    AlienCoversProcessor& proc;
    std::shared_ptr<Song> song;
    int trackIndex = -1;

    juce::Rectangle<int> bar1, bar2, ruler, chordLane, keys, grid;
    double t0 = 0, pxPerSec = 60;
    float topPitch = 84, rowH = 12;

    std::vector<NoteEvent> notes;
    std::vector<bool> selected;
    enum class Drag { none, move, resize, velocity, box, blob, seek };
    Drag drag = Drag::none;
    std::vector<NoteEvent> before;
    int anchor = -1, lastAuditioned = -1, blobDragged = -1;
    juce::Point<float> downPos;
    juce::Rectangle<float> boxRect;
    bool changed = false;

    // tuner state
    std::shared_ptr<tuner::PitchTrack> pitch;
    const AudioClip* analysedClip = nullptr;
    bool analysing = false, rendering = false, tuningStale = false;
    std::atomic<float> renderProgress { 0 };
    std::vector<float> curve;
    std::vector<NoteEvent> guideNotes;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);

    // toolbar
    juce::ComboBox trackBox, gridBox;
    juce::TextButton zoomIn { "+" }, zoomOut { "-" }, followButton { TRANS ("FOLLOW") }, quantizeButton { TRANS ("QUANTIZE") },
                     importButton { TRANS ("IMPORT TAKE") }, recordButton { TRANS ("RECORD TAKE") }, monitorButton { TRANS ("MONITOR") },
                     applyButton { TRANS ("APPLY TUNING") }, abButton { TRANS ("TUNED") }, voiceButton { TRANS ("AI VOICE...") };
    juce::ComboBox modeBox, guideBox;
    juce::Slider amount, speed, flatten;
    juce::ToggleButton formants { TRANS ("Natural formants") };
    juce::Label hint, status;
    juce::ScrollBar hbar { false };
    std::unique_ptr<juce::FileChooser> chooser;
};
} // namespace ac
