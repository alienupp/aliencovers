#pragma once

#include "Song.h"
#include <functional>

// Pitch correction for vocal takes (non-destructive: renders a corrected copy of a clip).
//   1. analysePitch: YIN pitch tracking every ~10 ms, then the take is split into sung notes.
//   2. correctionCurve: how many semitones to move each moment, from the target of each note
//      (the melody track, the song's key, or the nearest semitone; or a note chosen by hand).
//   3. renderTuned: time-varying pitch shift (formant-preserving) that follows that curve.
namespace tuner
{
struct SungNote
{
    double start = 0, end = 0;   // song seconds
    float pitch = 0;             // median sung pitch (MIDI, fractional)
};

struct PitchTrack
{
    double hop = 0.01;            // seconds per frame
    double clipStart = 0;         // song time of frame 0
    std::vector<float> midi;      // sung pitch per frame (fractional MIDI); 0 = unvoiced
    std::vector<SungNote> notes;
    double timeOf (size_t frame) const { return clipStart + frame * hop; }
};

PitchTrack analysePitch (const AudioClip&);

// target(note) -> MIDI note to aim for, or -1 to leave the note alone
std::vector<float> correctionCurve (const PitchTrack&, const TuneSettings&, const std::function<int (size_t, const SungNote&)>& target);

// The pitch each note will end up at (for drawing): sung pitch + its correction.
float correctedPitch (const PitchTrack&, const std::vector<float>& curve, const SungNote&);

ClipPtr renderTuned (const AudioClip&, const PitchTrack&, const std::vector<float>& curve, bool formants,
                     std::atomic<float>* progress = nullptr);

// Default targets: the melody note under the sung note (octave chosen to match the singer), else the
// nearest note of the key (keyRoot < 0: chromatic).
int melodyTarget (const SungNote&, const std::vector<NoteEvent>& melody);
int scaleTarget (float pitch, int keyRoot, bool minor);
} // namespace tuner
