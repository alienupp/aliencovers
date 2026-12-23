#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "CoverPlayer.h"
#include "EngineRunner.h"
#include "Language.h"
#include "PluginHost.h"

class AlienCoversProcessor : public juce::AudioProcessor
{
public:
    AlienCoversProcessor();
    ~AlienCoversProcessor() override;

    // --- AudioProcessor ---------------------------------------------------------------------
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "AlienCovers"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 2.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // --- Song / project ---------------------------------------------------------------------
    // Message thread. mixerOverride: use this mixer state instead of the folder's mixer.xml.
    bool loadSongFolder (const juce::File& folder, juce::String& error, const juce::ValueTree* mixerOverride = nullptr);
    std::shared_ptr<Song> getSong() const { return song; }
    void newBeat (double bpm);            // empty project with a Drum Pads track
    void saveProject();                   // writes song.mid + song.json into the song folder

    // --- Editing (message thread). Ranges are in song seconds. ---------------------------------
    void cutRange (double a, double b);                       // ripple delete across all tracks
    void duplicateRange (double a, double b);                 // insert a copy right after the range
    void clearRange (int track, double a, double b);          // track < 0 = all tracks
    void quantizeRange (int track, double a, double b, double gridBeats, float strength);
    // Live quantize: begin, preview as often as needed, end. The whole session is one undo step.
    void beginQuantize();
    void previewQuantize (int track, double a, double b, double gridBeats, float strength);
    void endQuantize (bool keep);
    bool undo();
    bool canUndo() const { return ! undoStack.empty(); }

    // --- Transport ---------------------------------------------------------------------------
    void play()  { playing = true; }
    void stop();
    void seek (double seconds) { seekRequest = seconds; }
    bool isPlaying() const { return playing.load() || hostPlaying.load(); }
    double getPosition() const { return position.load(); }
    bool followsHost() const;

    std::atomic<bool> loopEnabled { false }, metronome { false };
    std::atomic<double> loopStart { 0.0 }, loopEnd { 0.0 };

    // --- Drum pads ----------------------------------------------------------------------------
    void padHit (int note, float velocity);   // message thread (mouse / keyboard)
    int padTrackIndex() const;
    int ensurePadTrack();
    // REC: pads record into the pad tracks; a MIDI keyboard (or the on-screen keys) into the selected track.
    void setRecording (bool shouldRecord);
    std::vector<std::vector<NoteEvent>> quantizeBase;   // the notes when the quantize session began
    float quantizeWas = 0;
    double importQuantize = 0;                // strength for the song being analysed
    std::atomic<int> liveTrack { 0 };         // the selected track: what a MIDI keyboard plays
    void playKey (int note, float velocity);  // on-screen / computer keyboard; velocity <= 0 = note off
    void drainRecordedNotes();                // message thread: moves recorded notes into the song (UI timer)
    std::atomic<int> recordedNotes { 0 };     // since REC was pressed (UI feedback)
    std::atomic<bool> recording { false }, quantizeRecording { true };

    // Writes a genre loop (see GenrePresets.h) into the Pad tracks at the loop start (or the bar
    // under the playhead), sets the kit, loops it, and - in a beat project - adopts the preset tempo.
    void loadGenrePreset (int presetIndex, int bars, bool withBass, bool replaceExisting);
    std::atomic<int> loopVersion { 0 };   // bumps when the processor changes the loop range itself

    // --- Mixer: VST3 plugins (track < 0 = master), samples, meters. Message thread. --------------
    bool setInsertPlugin (int track, int slot, const juce::PluginDescription&, juce::String& error);
    void removeInsertPlugin (int track, int slot);
    bool setInstrumentPlugin (int track, const juce::PluginDescription&, juce::String& error);
    void removeInstrumentPlugin (int track);
    PluginSlot* getInsert (int track, int slot) const;
    bool loadTrackSample (int track, const juce::File&, juce::String& error);   // switches the track to Sampler
    bool loadPadSample (int note, const juce::File&, juce::String& error);      // one drum pad
    void clearPadSample (int note);
    SamplePtr getPadSample (int note) const;
    int padTrackForNote (int note);   // creates the pad tracks if needed
    float takeMasterPeak (int channel) { return channel == 0 ? player.masterMeterL.exchange (0.0f) : player.masterMeterR.exchange (0.0f); }
    juce::ValueTree fullMixerState() const;   // channel settings + samples + plugin states
    PluginHost pluginHost;
    std::atomic<bool> mixerDirty { false };   // UI sets it; the editor autosaves the project

    // --- Piano roll (message thread) ------------------------------------------------------------
    void setTrackNotes (int track, std::vector<NoteEvent> notes);   // one undo step, saved
    void previewNote (int track, int note, float velocity);          // audition; velocity <= 0 = note off
    void setChords (std::vector<Song::ChordMark> chords);            // saved to song.json

    // --- Audio (vocal) tracks -------------------------------------------------------------------
    int addAudioTrack (const juce::String& name);                   // returns its index
    int addMidiTrack (const juce::String& name, Instrument, bool drums);
    void removeTrack (int track);                                   // not undoable (clears the undo history)
    bool renameTrack (int track, const juce::String& name);
    void flattenTrack (int track);   // bakes CUT / DUPLICATE edits into a new take file, so it can be tuned
    void setStemsAudible (bool stems);   // A/B: only the original stems, or only the MIDI version
    std::atomic<double> recordLatency { 0 };   // seconds a recorded take arrives late (set by the standalone app)
    bool importTake (int track, const juce::File&, double startSeconds, juce::String& error);
    // Replace the clips of an audio track (original / pitch-corrected / pre-voice-conversion).
    void setTrackClips (int track, ClipPtr clip, ClipPtr tuned, ClipPtr voiceSource);
    juce::File takesFolder() const;
    // Record the input onto a track from the playhead; the take lands on the track when stopped.
    bool startTakeRecording (int track, juce::String& error);
    void stopTakeRecording();
    std::atomic<bool> takeRecording { false }, monitorInput { false };
    std::atomic<float> inputLevel { 0 };   // input peak for the UI meter

    // --- AI voice conversion (engine, separate process) ----------------------------------------
    // Converts the track's current take to the voice in `reference` (a voice you have the rights to).
    void convertVoice (int track, const juce::File& reference, int semitones, int quality);
    std::atomic<bool> voiceBusy { false };
    std::atomic<float> voiceProgress { 0 };
    juce::String voiceStatus;   // message thread only

    // --- Preview player (Tempo Match): plays one buffer on its own, outside the song ------------
    void playPreview (std::shared_ptr<const juce::AudioBuffer<float>> audio, double audioSampleRate);   // message thread
    void stopPreview();
    bool isPreviewPlaying() const { return previewPlaying.load(); }
    const juce::AudioBuffer<float>* currentPreview() const { return previewRaw; }   // identity check only
    float previewProgress() const { return previewFraction.load(); }

    // --- Analysis ---------------------------------------------------------------------------
    void analyse (const juce::File& audioFile, const EngineRunner::Options&);
    void cancelAnalysis() { engine.cancel(); engineBusy = false; engineStatus = TRANS ("Cancelled"); }
    // Rebuild the current (analysed) song as a new arrangement in another style; opens the result.
    void restyle (const juce::String& style, const juce::String& styleTitle, double bpm);
    bool canRestyle() const;   // needs an analysed song (stems on disk)
    std::atomic<bool> engineBusy { false };
    std::atomic<float> engineProgress { 0 };
    juce::String engineStatus;   // message thread only
    juce::String engineError;    // message thread only; set when analysis fails

    // --- Export -----------------------------------------------------------------------------
    struct ExportState { std::atomic<float> progress { 0 }; std::atomic<bool> running { false }, cancel { false }; };
    std::shared_ptr<ExportState> exportState = std::make_shared<ExportState>();
    // stems == false: dest is a .wav file (full mix). stems == true: dest is a folder that gets the
    // full mix plus one WAV per unmuted track, all sample-aligned from bar 0.
    enum class ExportWhat { fullMix, coverStems, originalStems };   // originalStems: the separated recording
    void exportAudio (const juce::File& dest, ExportWhat, std::function<void (bool ok, juce::String msg)> done);
    bool mixHasOriginalAudio() const;   // an audible track plays the original recording
    // bakePerformance: apply the Key knob and per-track octave (for export); false for project saves.
    bool writeMidi (const juce::File& dest, juce::String& error, bool bakePerformance) const;

    juce::AudioProcessorValueTreeState params;
    std::atomic<int> songVersion { 0 };   // bumps when a new song is loaded (UI rebuilds)
    std::atomic<int> editVersion { 0 };   // bumps when notes change (UI redraws lanes)

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    CoverPlayer::Settings currentSettings() const;

    struct Snapshot
    {
        std::vector<std::vector<NoteEvent>> notes;
        struct Audio { ClipPtr clip, tuned, source; std::vector<AudioRegion> regions; };
        std::vector<Audio> audio;
        std::vector<double> beats;
        std::vector<Song::ChordMark> chords;
        int downbeat = 0;
        size_t numTracks = 0;
        double duration = 0;
        bool referenceAligned = true, guideAligned = false;
    };
    void pushUndo();
    void editSong (std::function<void (Song&)> fn, bool undoable, bool save = true);
    void applyFullMixerState (Song&, const juce::ValueTree&);   // song not yet visible to the audio thread
    juce::File importIntoProject (const juce::File&) const;     // copies a sample into <song>/samples
    std::unique_ptr<PluginSlot>* slotRef (Song&, int track, int slot);
    void installSong (std::shared_ptr<Song>);
    std::atomic<bool> exporting { false };

    void renderPreview (juce::AudioBuffer<float>&);   // audio thread: adds the preview into the buffer
    void captureInput (const juce::AudioBuffer<float>&);   // audio thread: take recording + monitor copy
    void mixMonitor (juce::AudioBuffer<float>&);           // audio thread
    juce::TimeSliceThread writerThread { "AlienCovers take writer" };
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> takeWriter;
    juce::SpinLock writerLock;
    juce::AudioFormatWriter::ThreadedWriter* liveWriter = nullptr;   // guarded by writerLock
    juce::AudioBuffer<float> monitorBuf;
    int monitorSamples = 0, takeTrack = -1;
    double takeStart = 0;
    juce::File takeFile;
    EngineRunner voiceEngine;
    int voiceTrack = -1;
    juce::File voiceOut;
    juce::SpinLock previewLock;
    std::shared_ptr<const juce::AudioBuffer<float>> previewOwner;   // message thread keeps it alive
    const juce::AudioBuffer<float>* previewRaw = nullptr;           // audio thread reads under previewLock
    double previewRate = 44100, previewPos = 0;
    std::atomic<bool> previewPlaying { false };
    std::atomic<float> previewFraction { 0 };

    std::shared_ptr<Song> song;
    juce::CriticalSection songLock;
    CoverPlayer player;
    int maxBlock = 512;
    double sampleRate = 44100;

    std::atomic<bool> playing { false }, hostPlaying { false };
    std::atomic<double> seekRequest { -1.0 }, position { 0.0 };
    bool wasPlaying = false;

    // pads -> audio thread
    struct PadEvent { int track, note; float velocity; bool record = false; };
    juce::SpinLock padLock;
    juce::Array<PadEvent> pendingPads;

    // recorded keys: audio thread -> message thread
    struct RecEvent { int track, note; float velocity; double time; };
    juce::AbstractFifo recFifo { 4096 };
    std::vector<RecEvent> recEvents { 4096 };
    void pushRecEvent (int track, int note, float velocity, double time);
    std::map<std::pair<int, int>, RecEvent> heldNotes;   // message thread

    // metronome
    juce::int64 lastBeat = -1;
    int clickRemaining = 0;
    float clickFreq = 1000, clickPhase = 0;

    std::vector<Snapshot> undoStack;
    EngineRunner engine;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AlienCoversProcessor)
};
