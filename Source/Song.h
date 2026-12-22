#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_data_structures/juce_data_structures.h>
#include <array>
#include <map>
#include <atomic>
#include <memory>
#include <vector>

// Built-in instruments. State is saved by name, so new entries can go anywhere before NumInstruments.
enum class Instrument
{
    Piano, ElectricPiano, Organ, Guitar, FingerBass, SynthBass,
    Strings, Pad, Lead, Brass, Mallets,
    Bass808, ReeseBass, Supersaw, EdmPluck,   // urban / EDM melodic
    DrumKit, Kit808, KitDembow, KitEdm,       // drum kits (all include the Latin percussion notes)
    Sampler,                                  // plays the track's loaded sample (pitched; one-shot on drum tracks)
    NumInstruments
};

inline bool isDrumKit (Instrument i)
{
    return i == Instrument::DrumKit || i == Instrument::Kit808 || i == Instrument::KitDembow || i == Instrument::KitEdm;
}

const juce::StringArray& instrumentNames();
Instrument instrumentFromName (const juce::String& name, Instrument fallback);
Instrument instrumentFromGMProgram (int program, bool isDrum);

struct NoteEvent
{
    double start = 0, end = 0;   // seconds
    int note = 60;
    float velocity = 0.8f;       // 0..1
    double nudge = 0;            // seconds from here to where it was played: lets QUANTIZE be turned up or down later
};

// A user sample (one-shot or pitched). Immutable once loaded.
struct SampleData
{
    juce::AudioBuffer<float> buffer;   // 1 or 2 channels
    double sampleRate = 44100;
    juce::File file;
    int rootNote = 60;                 // pitched playback: this MIDI note plays the sample as recorded
    bool builtInDrum = false;          // a kit sound: softer hits are darker, and no two hits are identical
};
using SamplePtr = std::shared_ptr<const SampleData>;
SamplePtr loadSampleFile (const juce::File& file, juce::String& error);   // max 60 s

// A hosted VST3 plugin (insert effect or instrument). Created / destroyed on the message thread
// under the song lock; processed on the audio thread.
struct PluginSlot
{
    std::unique_ptr<juce::AudioPluginInstance> instance;
    std::atomic<bool> bypass { false };
    juce::String name;
};
constexpr int numInserts = 4;
using InsertArray = std::array<std::unique_ptr<PluginSlot>, numInserts>;

// A recorded or imported audio take (a vocal) placed on the song timeline. Immutable once made.
struct AudioClip
{
    juce::AudioBuffer<float> audio;   // 1 or 2 channels
    double sampleRate = 44100;
    double start = 0;                 // song seconds where the take begins
    juce::File file;
    double length() const { return audio.getNumSamples() / sampleRate; }
    // Peak of every 256 samples, for drawing. Built on first use (message thread only).
    const std::vector<float>& peaks() const;
private:
    mutable std::vector<float> peakCache;
};
using ClipPtr = std::shared_ptr<const AudioClip>;

// Pitch correction settings of an audio track (message thread only).
struct TuneSettings
{
    enum Mode { followMelody = 0, snapToKey = 1, chromatic = 2 };
    int mode = followMelody;
    juce::String guideTrack = "Vocal Melody";   // melody track the take is tuned to (followMelody)
    float amount = 1.0f;     // 0..1: how far each note moves to its target
    float speed = 0.04f;     // seconds to glide into the corrected pitch (0 = hard / robotic)
    float flatten = 0.15f;   // 0..1: how much drift and vibrato inside a note is evened out
    bool formants = true;    // keep the voice's natural tone when shifting
    std::map<int, int> overrides;   // detected note index -> MIDI note chosen by hand
};

// Chord names ("F#m7"): root pitch class and quality. Returns false for "-" / unknown.
bool parseChordName (const juce::String& name, int& root, juce::String& quality);
const juce::StringArray& chordQualities();   // "", "m", "7", "m7", "maj7", "dim", "sus4"

// CUT / DUPLICATE on audio tracks: the arrangement plays these pieces of the clip's own timeline
// (no regions = the whole clip where it was placed). Nothing is rendered or lost.
struct AudioRegion { double at, from, len; };   // arrangement second, clip-timeline second, seconds
void cutRegions (std::vector<AudioRegion>&, double a, double b);
void duplicateRegions (std::vector<AudioRegion>&, double a, double b);

// Mixer settings are atomics: written by the UI, read by the audio and export threads.
struct Track
{
    juce::String name;
    bool isDrums = false;
    std::vector<NoteEvent> notes;   // sorted by start

    // Audio track (vocal take): plays clip (or tunedClip when useTuned) instead of an instrument.
    bool isAudio = false;
    juce::String stem;              // "vocals", "drums"...: a stem separated from the original recording
    bool isStem() const { return stem.isNotEmpty(); }
    ClipPtr clip, tunedClip;        // swapped under the song lock
    std::vector<AudioRegion> regions;   // empty = the clip plays whole (under the song lock)
    const AudioClip* activeClip() const { return (useTuned.load() && tunedClip != nullptr) ? tunedClip.get() : clip.get(); }
    double audioEnd() const;        // arrangement time where the audio ends (0 = no audio)
    std::atomic<bool> useTuned { true };
    TuneSettings tune;
    ClipPtr voiceSource;            // the take before AI voice conversion (to undo it)

    std::atomic<int>   instrument { (int) Instrument::Piano };
    std::atomic<float> gain   { 0.8f };   // linear 0..1.5
    std::atomic<float> pan    { 0.0f };   // -1..1
    std::atomic<float> reverb { 0.15f };  // send 0..1
    std::atomic<bool>  mute   { false };
    std::atomic<bool>  solo   { false };
    int muteBeforeAB = -1;          // mute state to return to after HEAR: STEMS (message thread; -1 = none)

    // Synth macros (applied when each note starts)
    std::atomic<float> tone    { 1.0f };  // 0 = dark .. 1 = open
    std::atomic<float> attack  { 0.5f };  // 0.5 = preset; 0 = snappier, 1 = slower (x0.25..x4)
    std::atomic<float> release { 0.5f };  // same mapping
    std::atomic<int>   octave  { 0 };     // -2..+2, melodic tracks only

    // Samples (swapped on the message thread under the song lock)
    SamplePtr sample;                          // Sampler instrument
    std::array<SamplePtr, 128> noteSamples;    // drum tracks: per-note overrides (drum pads)

    // Mixer channel
    InsertArray inserts;
    std::unique_ptr<PluginSlot> instrumentPlugin;   // VST instrument: replaces the built-in synth
    std::atomic<int>   sidechainSource { -1 };      // track index whose signal ducks this one
    std::atomic<float> sidechainAmount { 0.0f };    // 0..1
    std::atomic<float> sidechainRelease { 0.15f };  // seconds

    // Meters (audio thread writes the block peak; the UI reads and decays)
    std::atomic<float> meterL { 0 }, meterR { 0 }, duckGain { 1 };
};

struct Song
{
    juce::File folder;
    juce::String title, key;
    double bpm = 120, duration = 0;
    bool referenceAligned = true;   // false once the arrangement is spliced (original audio no longer lines up)
    bool guideAligned = false;      // a restyled song: guideVocal was re-timed to this arrangement
    struct ChordMark { double time; juce::String name; };
    std::vector<ChordMark> chords;  // detected / arranged harmony, shown in the ruler; sorted by time
    bool chordsEdited = false;      // edited in the piano roll: saveProject writes them back
    std::vector<double> beats;      // analysed beat times (empty for beat projects); under the song lock
    int gridDivision = 4;           // steps per beat found in the drums: 4 = 16ths, 3 = triplets / shuffle
    float quantize = 0;             // last QUANTIZE strength used on the whole song, 0..1
    int downbeat = 0;               // index of the first beat that starts a bar
    // The song's real beat grid (0 = first bar line). Follows tempo drift when beats were analysed.
    double beatAt (double seconds) const;
    double timeAtBeat (double beat) const;
    double snapToBeats (double seconds, double gridBeats) const { return juce::jmax (0.0, timeAtBeat (std::round (beatAt (seconds) / gridBeats) * gridBeats)); }
    std::vector<std::unique_ptr<Track>> tracks;

    InsertArray masterInserts;
    std::atomic<bool> masterLimiter { true };

    // Original audio, for A/B reference and as a vocal guide. Never part of the exported cover.
    juce::AudioBuffer<float> referenceMix, guideVocal;
    double referenceSampleRate = 44100;

    static const juce::StringArray& stemNames();   // file names (without .wav) in <song>/stems
    static juce::String stemTitle (const juce::String& stem);   // "Vocals (stem)"
    bool anySolo() const;
    int trackIndex (const juce::String& name) const;
    juce::File midiFile() const { return folder.getChildFile ("song.mid"); }
    juce::File mixerFile() const { return folder.getChildFile ("mixer.xml"); }

    // Loads song.json + song.mid (+ mix.wav / stems/vocals.wav if present). Returns null and sets
    // error on failure.
    static std::shared_ptr<Song> loadFromFolder (const juce::File& folder, juce::String& error);

    // Channel settings and samples (not plugins - the processor adds / restores those).
    juce::ValueTree mixerState() const;
    void applyMixerState (const juce::ValueTree&);   // only on a song the audio thread isn't using yet, or under the lock
};
