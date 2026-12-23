#pragma once

#include "Song.h"
#include <juce_audio_basics/juce_audio_basics.h>

// Recipe for one drum/percussion hit. Built per note and per kit by makeDrumPatch().
struct DrumPatch
{
    float pitchStart = 200, pitchEnd = 200, pitchTau = 0.02f, toneTau = 0.1f, toneLevel = 0;
    float tone2Freq = 0, tone2Level = 0, tone2Tau = 0.1f;
    float noiseLevel = 0, noiseTau = 0.05f, noiseHP = 0.5f, noiseAttack = 0;
    float metalLevel = 0, metalTau = 0.1f, metalScale = 1.0f;
    float clickLevel = 0, drive = 1.0f;
    bool clap = false, scrape = false;
};

DrumPatch makeDrumPatch (Instrument kit, int note);

struct SynthShape { float tone = 1.0f, attackMul = 1.0f, releaseMul = 1.0f; };   // (outside the class: clang needs it complete)

// One playing note of any built-in instrument. All synthesis is done here, per sample, with
// no allocation after prepare(). The CoverPlayer owns a fixed pool of these.
class SynthVoice
{
public:
    using Shape = SynthShape;

    void prepare (double sampleRate);

    // sample != nullptr: play that sample instead of synthesising (oneShot = unpitched, ignores note-off).
    void start (int track, Instrument inst, int note, float velocity, double endTime, bool live,
                juce::uint64 order, Shape shape = {}, const SampleData* sample = nullptr, bool oneShot = false);
    void glideTo (int newNote, float velocity, double newEndTime);   // 808 legato slide
    void release();          // normal note-off
    void quickRelease();     // fade out within a few ms (seek / voice steal)

    // Adds output into left/right. Returns false once the voice has finished.
    bool render (float* left, float* right, int numSamples);

    Instrument getInstrument() const { return inst; }

    bool active = false;
    bool released = false;
    bool live = false;        // started by incoming MIDI / pads rather than the song
    int track = -1, note = 0;
    double endTime = 0;       // song time of the note-off
    juce::uint64 order = 0;   // start order, for voice stealing

private:
    static constexpr int maxOsc = 8;

    float tick();
    float drumTick();

    double sr = 44100;
    Instrument inst = Instrument::Piano;
    float vel = 0.8f, freq = 440.0f, t = 0, dt = 0;
    juce::ADSR amp;

    // oscillators
    float phase[maxOsc] {}, inc[maxOsc] {}, oscGain[maxOsc] {}, oscDecay[maxOsc] {}, oscLevel[maxOsc] {};
    int numOsc = 0;
    float modPhase = 0, modInc = 0, mod2Phase = 0, mod2Inc = 0;

    // 808 glide
    float glideTarget = 440, glideCoef = 0, pitchEnv = 0, pitchEnvDecay = 1;

    // state-variable low-pass filter (TPT)
    float ic1 = 0, ic2 = 0, cutoff = 2000, resonance = 0.2f, filterEnv = 0;
    float svf (float x, float fc);

    // Karplus-Strong
    std::vector<float> ks;
    float ksDelay = 100, ksDamp = 0.996f, ksLast = 0;
    int ksWrite = 0;

    // noise + drum state
    juce::uint32 rng = 22222;
    float noise() { rng = rng * 1664525u + 1013904223u; return (float) (rng >> 8) * (2.0f / 16777216.0f) - 1.0f; }
    float hp1 = 0, hpPrev = 0, lp1 = 0;
    DrumPatch dp;
    float toneEnv = 0, toneMul = 1, tone2Env = 0, tone2Mul = 1, noiseEnv = 0, noiseMul = 1,
          metalEnv = 0, metalMul = 1, pEnv = 1, pMul = 1, clickEnv = 0, drumLife = 0.2f;
    float tone2Phase = 0, metalPhase[6] {}, mhp1 = 0, mhpPrev = 0, mhp2 = 0, mhp2Prev = 0;

    float fadeGain = 1, fadeStep = 0;
    float toneCoef = 1, toneState = 0, toneStateR = 0;   // post-voice one-pole low-pass ("Tone" macro)

    // sample playback
    const SampleData* smp = nullptr;
    double smpPos = 0, smpInc = 1;
    bool smpOneShot = false;
};
