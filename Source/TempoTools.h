#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

// Tempo Match: detect the BPM of any audio file and render it at a new BPM (pitch kept by
// time-stretching, or "turntable" style where the pitch follows the speed). Pure functions,
// safe to call from a background thread.
namespace tempo
{
struct Analysis
{
    double bpm = 0;          // best estimate (snapped to the loop length / a whole BPM when that fits)
    double rawBpm = 0;       // straight from the onset autocorrelation
    double duration = 0;     // seconds
    juce::String method;     // how bpm was settled, for display ("beat analysis", "loop length", ...)
};

bool loadAudio (const juce::File&, juce::AudioBuffer<float>& dest, double& sampleRate, juce::String& error);
Analysis detectBpm (const juce::AudioBuffer<float>&, double sampleRate);

// --- Key ---------------------------------------------------------------------------------------
struct Key
{
    int root = -1;        // 0 = C .. 11 = B; -1 = unknown
    bool minor = false;
    bool valid() const { return root >= 0; }
    juce::String name() const;                 // "F# minor"
    bool operator== (const Key& o) const { return root == o.root && minor == o.minor; }
    bool operator!= (const Key& o) const { return ! (*this == o); }
};
struct KeyAnalysis
{
    Key key;
    double confidence = 0;   // correlation with the best key profile (0..1)
    Key runnerUp;            // second-best key, often the relative major/minor
};
KeyAnalysis detectKey (const juce::AudioBuffer<float>&, double sampleRate);
Key parseKey (const juce::String&);   // "A minor", "Am", "F#", "Bb maj", "c#m" ...
const juce::StringArray& allKeyNames(); // 24 keys: C major, C minor, C# major ...
// Smallest shift (-6..+5) from one key to another. A mode change (major <-> minor) moves to the
// relative key of the source's mode, because a pitch shift can't change the mode.
int semitonesBetween (const Key& from, const Key& to);
Key transposed (const Key&, int semitones);

// Output length = input length * fromBpm / toBpm (pass equal BPMs to keep the tempo).
// semitones: pitch shift on top (keepPitch only); keepFormants keeps voices natural when shifting.
juce::AudioBuffer<float> changeTempo (const juce::AudioBuffer<float>&, double sampleRate,
                                      double fromBpm, double toBpm, bool keepPitch,
                                      double semitones = 0, bool keepFormants = true);

bool writeWav (const juce::File&, const juce::AudioBuffer<float>&, double sampleRate, juce::String& error);   // 24-bit
// "<name> (96 BPM).wav", "<name> (A minor).wav", "<name> (96 BPM, A minor).wav". bpm <= 0 / invalid key: left out.
juce::File outputFileFor (const juce::File& source, double bpm, const juce::File& folder, const Key& key = {},
                          const juce::String& extraTag = {});   // extraTag e.g. "+2 st" when the key is unknown
juce::String formatSemitones (double semitones);   // "+2 st", "-1 st"
constexpr double unsureKeyConfidence = 0.45;      // below this, show the detected key as a guess
juce::String formatBpm (double bpm);   // "96" or "93.5"
} // namespace tempo
