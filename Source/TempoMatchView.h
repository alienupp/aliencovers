#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include "TempoTools.h"

namespace ac
{
// Tempo & Key Match: drop audio files, AlienCovers detects each one's BPM and key, you pick a target
// tempo and/or key (typed, chosen, or taken from a reference song) and export new WAVs - pitch-shifted
// and time-stretched in one pass, or turntable style.
class TempoMatchView : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit TempoMatchView (AlienCoversProcessor&);
    ~TempoMatchView() override;

    std::function<void()> onClose;

    void addFiles (const juce::Array<juce::File>&);
    void setReference (const juce::File&);
    void takeOver (TempoMatchView& old);   // same files and settings (the editor was rebuilt in another language)
    bool isBusy() const;                   // analysing or exporting
    void togglePreview();   // Space: preview the selected file with the changes

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int x, int y) override { dragPoint = { x, y }; dragging = true; repaint(); }
    void fileDragMove (const juce::StringArray&, int x, int y) override { dragPoint = { x, y }; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragging = false; repaint(); }
    void filesDropped (const juce::StringArray&, int x, int y) override;

    struct Item
    {
        juce::File file;
        juce::AudioBuffer<float> audio;
        double sampleRate = 0;
        tempo::Analysis analysis;
        tempo::KeyAnalysis keyAnalysis;
        double sourceBpm = 0;       // detected, or corrected by the user
        tempo::Key sourceKey;       // detected, or corrected by the user
        bool keyCorrected = false;
        bool ready = false, failed = false, busy = false;
        juce::String status;
        std::shared_ptr<const juce::AudioBuffer<float>> rendered, original;
        juce::String renderedFor;   // settings the cached render was made with
    };

    // What will happen to one file with the current settings
    struct Plan
    {
        double fromBpm = 0, toBpm = 0;   // equal = tempo unchanged
        double semitones = 0;
        tempo::Key resultKey;
        bool tempoChange = false, keyChange = false, missingKey = false;
        bool keepPitch = true, formants = true;
        juce::String signature() const;
    };
    Plan planFor (const Item&) const;

private:
    class Row;
    enum KeyMode { keepKey = 1, shiftKey = 2, firstKeyId = 10 };   // combo ids; key i = firstKeyId + i
    void timerCallback() override;
    void rebuildRows();
    void syncRows();
    void select (int index);
    void previewItem (int index, bool converted);
    void exportAll();
    void setTarget (double bpm, bool fromReference);
    void setTargetKey (const tempo::Key&);
    void setShift (int semitones);
    void updateKeyControls();
    void chooseFiles (bool reference);

    AlienCoversProcessor& proc;
    std::vector<std::shared_ptr<Item>> items;
    juce::OwnedArray<Row> rows;
    juce::Component rowHolder;
    juce::Viewport viewport;
    int selected = -1;

    juce::TextButton backButton { TRANS ("BACK") }, addButton { TRANS ("ADD AUDIO FILES") }, referenceButton { TRANS ("MATCH A SONG...") },
                     minusButton { "-" }, plusButton { "+" }, keepTempoButton { TRANS ("KEEP TEMPO") },
                     shiftDown { "-" }, shiftUp { "+" },
                     previewButton { TRANS ("PREVIEW") }, exportButton { TRANS ("EXPORT ALL") },
                     folderButton { TRANS ("CHANGE") }, openFolderButton { TRANS ("OPEN FOLDER") };
    juce::Label targetLabel, targetValue, keyLabel, shiftValue, referenceLabel, folderLabel, statusLabel;
    juce::ComboBox keyBox;
    juce::ToggleButton keepPitch { TRANS ("Keep pitch while changing tempo (off = turntable: speed and pitch move together)") },
                       keepFormants { TRANS ("Natural vocals when changing key (keep formants)") },
                       refTempo { TRANS ("its tempo") }, refKey { TRANS ("its key") };

    double target = 0;   // 0 = keep each file's tempo
    int shift = 0;
    tempo::Key targetKey;
    juce::File referenceFile, outputFolder;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::ThreadPool pool { juce::ThreadPoolOptions{}.withNumberOfThreads (2) };
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    juce::Rectangle<int> dropZone, panelZone;
    juce::Point<int> dragPoint;
    bool dragging = false;
    int exportsPending = 0, exportsDone = 0, exportFailures = 0;
};
} // namespace ac
