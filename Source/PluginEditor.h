#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"

namespace ac
{
namespace col
{
    // taken from the logo: space black, the lime-to-violet ring, the yellow face
    const juce::Colour bg      { 0xff07060c };
    const juce::Colour panel   { 0xff110f1b };
    const juce::Colour panel2  { 0xff1c182b };
    const juce::Colour line    { 0xff372e55 };
    const juce::Colour accent  { 0xff9bff1f };   // antenna lime
    const juce::Colour accent2 { 0xff9166ff };   // ring violet
    const juce::Colour skin    { 0xffffd60b };   // alien yellow: the main action on each screen
    const juce::Colour text    { 0xfff3f1ea };
    const juce::Colour dim     { 0xffa29bb9 };
    const juce::Colour warn    { 0xffff4a68 };

    juce::Colour track (int i);
}

// The shared shapes of the alien look.
namespace ui
{
    // An eye-like leaf: two opposite corners sweep round, the other two stay pointed.
    juce::Path leaf (juce::Rectangle<float> r, float size);
    inline void fillLeaf (juce::Graphics& g, juce::Rectangle<float> r, float size) { g.fillPath (leaf (r, size)); }
    inline void drawLeaf (juce::Graphics& g, juce::Rectangle<float> r, float size, float w) { g.strokePath (leaf (r, size), juce::PathStrokeType (w)); }
    juce::ColourGradient ring (juce::Rectangle<float> r, float alpha = 1.0f);          // lime to violet, like the logo's ring
    void stitches (juce::Graphics&, float x, float centreY, juce::Colour);             // the scar on the alien's forehead (18 px wide)
   #if JUCE_MAC
    inline juce::FontOptions font (float size) { return juce::FontOptions ("DIN Alternate", size, juce::Font::bold); }   // part of macOS
    // Help and tooltips are written with Windows key names. (Cmd+Q quits a Mac app and Cmd+Space is Spotlight, so those two stay on Ctrl.)
    inline juce::String keys (const juce::String& s)
    {
        return s.replace ("Ctrl+Q", "\x01").replace ("Ctrl+Espac", "\x03").replace ("Ctrl+Space", "\x02").replace ("Ctrl", "Cmd").replace ("\x01", "Ctrl+Q").replace ("\x02", "Ctrl+Space").replace ("\x03", "Ctrl+Espac").replace ("Alt ", "Option ");
    }
   #else
    inline juce::FontOptions font (float size) { return juce::FontOptions ("Bahnschrift", size, juce::Font::bold); }   // part of Windows 10 and 11
    inline juce::String keys (const juce::String& s) { return s; }
   #endif
}

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float min, float max, juce::Slider::SliderStyle, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    juce::Rectangle<int> getTooltipBounds (const juce::String& t, juce::Point<int> p, juce::Rectangle<int> area) override { return LookAndFeel_V4::getTooltipBounds (ui::keys (t), p, area); }
    void drawTooltip (juce::Graphics& g, const juce::String& t, int w, int h) override { LookAndFeel_V4::drawTooltip (g, ui::keys (t), w, h); }
    void drawProgressBar (juce::Graphics&, juce::ProgressBar&, int w, int h, double progress, const juce::String& text) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int h) override { return juce::Font (ui::font (juce::jmin (14.5f, h * 0.5f))); }
};

// Rotary knob with a caption above.
struct Knob : public juce::Component
{
    Knob (const juce::String& caption);
    void resized() override;
    void setTooltips (const juce::String& t) { slider.setTooltip (t); label.setTooltip (t); }
    juce::Slider slider;
    juce::Label label;
};

class ArrangementView;
class PadsPanel;
class MixerView;
class TempoMatchView;
class PianoRollView;
class KeysPanel;
class HelpView;
class IconButton;
class CardButton;
class QuantizePanel;

// =============================================================================================
class AlienCoversEditor : public juce::AudioProcessorEditor,
                          public juce::FileDragAndDropTarget,
                          private juce::Timer
{
public:
    explicit AlienCoversEditor (AlienCoversProcessor&);
    ~AlienCoversEditor() override;

    // For a rebuild in another language (see EditorShell)
    struct ViewState { int track = 0, panel = 0, view = 0; bool tempo = false; };
    ViewState viewState() const;
    void restore (const ViewState&, AlienCoversEditor& old);
    bool canRebuild() const;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dragHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragHover = false; repaint(); }
    void filesDropped (const juce::StringArray&, int, int) override;

    void selectTrack (int index);
    int getSelectedTrack() const { return selectedTrack; }
    void selectionChanged();   // called by the arrangement when the range selection changes

    // Shared by the synth panel, track headers and mixer strips
    void choosePlugin (bool instrument, std::function<void (const juce::PluginDescription&)> onChosen);
    void showTrackMenu (int track);          // sound, rename, delete...
    void showAddTrackMenu();
    void dropOnTrack (int track, const juce::File&);   // audio track: becomes its audio; MIDI track: its sample
    void showAudioMenu (juce::Component& target);
    void markMixerDirty() { proc.mixerDirty = true; }
    void showHelp (bool show, int topic = 0);
    void chooseTrackSample (int track);
    void loadTrackSample (int track, const juce::File&);
    void showMessage (const juce::String&);
    void mixerChanged();   // something in the mixer changed: autosave + refresh views
    void openInEditor (int track);   // piano roll on that track
    void addVocalTrack();

private:
    void timerCallback() override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    void rebuildForSong();
    void refreshSynthPanel();
    void startAnalysis (const juce::File&);
    void chooseSongFile();
    void openExistingProject();
    juce::File exportsFolder() const;
    void exportSong (bool stems);
    void exportMidiFile();
    void dragMidiOut();
    void updateVisibility();
    void writeMacro (std::function<void (Track&)> fn);
    enum Panel { soundPanel = 0, keysPanel = 1, padsPanel = 2 };
    void showPanel (Panel);
    void showPads (bool pads) { showPanel (pads ? padsPanel : soundPanel); }
    void showFileMenu();
    juce::PopupMenu languageMenu();
    void redoMidi();             // new MIDI from the stems of the open song
    bool hasReusableStems() const;
    void showExportStemsMenu();
    void runExport (const juce::File&, AlienCoversProcessor::ExportWhat);
    void renameTrackDialog (int track);
    void deleteTrackDialog (int track);
    void importAudioTrack (const juce::File&);
    void updatePerformanceText();
    void refreshRecents();
    void openProject (const juce::File& folder);
    void installEngine();
    void rebuildNow();   // after a track was added / removed / renamed
    void showMixer (bool mixer);
    void showView (int view);   // 0 arrangement, 1 mixer, 2 editor
    void showTempo (bool tempo);
    void showRestyleDialog();
    void toggleRecord();
    void nudge (double bars);
    void removeKeyboardFocusFromControls (juce::Component&);
    bool editRange (double& a, double& b, bool wholeSongIfNone);

    AlienCoversProcessor& proc;
    LookAndFeel lnf;
    juce::Image logo, logoSmall, space;   // space: the cached background

    // header
    juce::TextButton fileButton { TRANS ("FILE") }, audioButton { TRANS ("AUDIO") }, helpButton { TRANS ("HELP") }, langButton, restyleButton { TRANS ("RESTYLE") }, addTrackButton { TRANS ("+ TRACK") };
    juce::TextButton arrangeTab { TRANS ("ARRANGE") }, mixerTab { TRANS ("MIXER") }, editTab { TRANS ("EDITOR") }, tempoButton { TRANS ("TEMPO & KEY") };
    juce::TextButton hearMidi { TRANS ("MIDI") }, hearStems { TRANS ("STEMS") };
    juce::TooltipWindow tooltips { this, 600 };

    // start screen
    std::unique_ptr<CardButton> chooseButton, startBeatButton, startTempoButton;
    juce::TextButton cancelButton { TRANS ("CANCEL") }, installButton { TRANS ("INSTALL") };
    juce::OwnedArray<juce::TextButton> recentButtons;
    juce::Array<juce::File> recents;
    juce::Rectangle<int> sideArea, songBar, hearArea;
    bool engineReady = false;
    juce::ComboBox qualityBox;
    juce::Slider quantizeSlider;
    juce::Label qualityLabel { {}, TRANS ("Separation") }, quantizeLabel { {}, TRANS ("Quantize") };
    double progressValue = 0;
    juce::ProgressBar progressBar { progressValue };
    juce::Label statusLabel;
    bool dragHover = false;

    // arrangement + transport + edit tools
    std::unique_ptr<ArrangementView> arrangement;
    std::unique_ptr<MixerView> mixer;
    std::unique_ptr<TempoMatchView> tempoView;
    std::unique_ptr<PianoRollView> roll;
    std::unique_ptr<IconButton> playButton, stopButton, recButton, loopButton, metroButton, undoButton;
    juce::TextButton cutButton { TRANS ("CUT") }, dupButton { TRANS ("DUPLICATE") }, clearButton { TRANS ("CLEAR") }, quantButton { TRANS ("QUANTIZE") };
    std::function<void()> quantizeTrack;   // Ctrl+Q
    std::unique_ptr<QuantizePanel> quantPanel;
    float quantStrength = 1.0f;            // the strength last chosen in the panel
    double quantizeGrid() { auto s = proc.getSong(); return s != nullptr && s->gridDivision == 3 ? 1.0 / 3.0 : 0.25; }   // triplet songs
    juce::Label timeLabel, hintLabel;
    juce::ToggleButton followHost { TRANS ("Follow DAW") }, midiSelected { TRANS ("Keys play selected") };

    // bottom-left: synth panel / pads
    juce::TextButton synthTab { TRANS ("SOUND") }, keysTab { TRANS ("KEYS") }, padsTab { TRANS ("PADS") };
    std::unique_ptr<KeysPanel> keysView;
    std::unique_ptr<HelpView> help;
    std::unique_ptr<PadsPanel> pads;
    juce::Label synthTitle;
    juce::ComboBox instrumentBox;
    juce::TextButton instExtraButton { TRANS ("LOAD SAMPLE") };   // LOAD SAMPLE, or OPEN VST when the track has a VST instrument
    Knob toneKnob { TRANS ("TONE") }, attackKnob { TRANS ("ATTACK") }, releaseKnob { TRANS ("RELEASE") }, octaveKnob { TRANS ("OCTAVE") },
         panKnob { TRANS ("PAN") }, reverbKnob { TRANS ("SPACE") }, volumeKnob { TRANS ("LEVEL") };

    // master / karaoke
    Knob transposeKnob { TRANS ("KEY") }, speedKnob { TRANS ("TEMPO") }, masterKnob { TRANS ("MASTER") },
         referenceKnob { TRANS ("ORIGINAL") }, guideKnob { TRANS ("GUIDE VOX") };

    // export
    juce::TextButton exportMixButton { TRANS ("EXPORT SONG") }, exportStemsButton { TRANS ("EXPORT STEMS") },
                     exportMidiButton { TRANS ("EXPORT MIDI") }, dragMidiButton { TRANS ("DRAG MIDI") };
    juce::Label exportStatus;

    using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
    using BA = juce::AudioProcessorValueTreeState::ButtonAttachment;
    std::unique_ptr<SA> transposeAtt, speedAtt, masterAtt, referenceAtt, guideAtt;
    std::unique_ptr<BA> followAtt, midiSelAtt;

    std::unique_ptr<juce::FileChooser> chooser;
    int shownSongVersion = -1, shownEditVersion = -1, shownLoopVersion = 0;
    int selectedTrack = 0, autosaveTicks = 0;
    double shownPerformance = -1;
    const void* shownSong = nullptr;   // identity only
    Panel panel = soundPanel;
    bool mixerVisible = false, rollVisible = false, tempoMode = false, midiDragActive = false, lastBusy = false, focusedOnce = false;
    juce::Rectangle<int> dropArea, synthArea, masterArea, exportArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AlienCoversEditor)
};

// What the app's window or the DAW holds. It replaces the editor inside it when the language changes.
class EditorShell : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit EditorShell (AlienCoversProcessor&);
    void resized() override { if (editor != nullptr) editor->setBounds (getLocalBounds()); }
    AlienCoversEditor& inner() { return *editor; }

private:
    void build();
    void timerCallback() override;

    AlienCoversProcessor& proc;
    std::unique_ptr<AlienCoversEditor> editor;
    int shown = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EditorShell)
};
} // namespace ac

using AlienCoversEditor = ac::AlienCoversEditor;
