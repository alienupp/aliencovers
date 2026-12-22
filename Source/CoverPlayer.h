#pragma once

#include "Song.h"
#include "SynthVoice.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <functional>

// Plays a Song's MIDI tracks and mixes them like a small DAW:
//   per track:  built-in synth / sampler voices or a VST instrument -> insert FX (VST3, with optional
//               sidechain input) -> sidechain ducker -> fader / pan / mute / solo -> reverb send
//   master:     sum + reverb return -> master inserts -> master fader -> limiter
// Used by the real-time processor (and its offline export). The SoundCheck test also uses it directly.
class CoverPlayer
{
public:
    CoverPlayer();
    ~CoverPlayer();

    struct Settings
    {
        int transpose = 0;           // semitones, non-drum tracks
        double speed = 1.0;          // playback rate
        float masterGain = 0.8f;
        float referenceGain = 0.0f;  // original mix (A/B only)
        float guideVocalGain = 0.0f; // separated original vocal (practice guide only)
        int onlyTrack = -1;          // >= 0: render just this track, ignoring mute/solo (stem export)
    };

    void prepare (double sampleRate, int maxBlockSize);   // message thread, audio not running this player
    void setSong (Song* s);   // not owning; call while audio is not rendering this player
    void seek (double seconds);
    // Call (under the song lock) after notes/tracks were edited. Hard-stops voices if tracks were removed.
    void resync (bool hardStopVoices);
    double getPosition() const { return position; }

    // Renders numSamples into out (overwrites). If playing, advances the song position.
    void process (juce::AudioBuffer<float>& out, int numSamples, bool playing, const Settings&);

    void liveNoteOn (int trackIndex, int note, float velocity, const Settings&);
    void liveNoteOff (int trackIndex, int note, const Settings&);
    void allNotesOff();
    void stopTrackVoices (int trackIndex);   // under the song lock (before swapping a sample)

    // Hosted plugins: prepare at this player's rate / block size and attach the song play head.
    void preparePlugin (juce::AudioPluginInstance&);
    void prepareAllPlugins();
    void resetAllPlugins();
    void setPluginsNonRealtime (bool);

    std::atomic<float> masterMeterL { 0 }, masterMeterR { 0 };

private:
    struct SongPlayHead : juce::AudioPlayHead
    {
        const CoverPlayer* owner = nullptr;
        juce::Optional<PositionInfo> getPosition() const override;
    };
    SongPlayHead playHead;

    // Streams audio at any tempo and key, sample-aligned with the MIDI. Fetch (songSeconds, step, n, L, R)
    // adds n samples starting at that song time.
    struct Stretcher;
    using Fetch = std::function<void (double, double, int, float*, float*)>;
    void renderAudio (Stretcher*, const Fetch&, float* L, float* R, int n, double speed, int semitones, bool voice);
    std::unique_ptr<Stretcher> refStretch, guideStretch;

    struct PendingOff { int note; double end; };
    struct Bus
    {
        juce::AudioBuffer<float> audio;
        juce::MidiBuffer midi;            // events for a VST instrument
        std::vector<PendingOff> offs;     // scheduled note-offs for a VST instrument
        float duckEnv = 0;
        std::unique_ptr<Stretcher> stretch;   // audio tracks: tempo / key changes in real time
    };

    void startVoice (int trackIndex, int note, float velocity, double endTime, bool live);
    void ensureBuses();
    void runPlugin (PluginSlot&, juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi, int n,
                    const juce::AudioBuffer<float>* sidechain, bool isInstrument);
    template <typename Fn> void forEachPlugin (Fn&&);

    static constexpr int numVoices = 128;
    static constexpr int chunk = 32;   // scheduling granularity in samples

    Song* song = nullptr;
    double sr = 44100, position = 0, blockStartPos = 0, currentBpm = 120, songBpm = 120;
    bool currentlyPlaying = false;
    int maxBlock = 512, curOffset = 0;
    std::vector<size_t> nextNote;      // per track: index of next note to start
    std::array<SynthVoice, numVoices> voices;
    juce::uint64 voiceCounter = 0;

    std::vector<Bus> buses;
    std::vector<int> order;
    juce::AudioBuffer<float> reverbSend, pluginBuf, refBuf, liveBuf;
    juce::MidiBuffer emptyMidi;
    juce::Reverb reverb;
    float limiterGain = 1.0f, limiterRelease = 0.9999f;
};
