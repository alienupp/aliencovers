#include "SynthVoice.h"

namespace
{
constexpr float twoPi = juce::MathConstants<float>::twoPi;

struct SineTable
{
    float v[2049];
    SineTable() { for (int i = 0; i <= 2048; ++i) v[i] = std::sin (twoPi * (float) i / 2048.0f); }
};

inline float sinT (float cycles)
{
    static const SineTable table;
    float p = cycles - std::floor (cycles);
    float x = p * 2048.0f;
    int i = (int) x;
    float f = x - (float) i;
    return table.v[i] + f * (table.v[i + 1] - table.v[i]);
}

inline float polyBlep (float t, float dt)
{
    if (t < dt)        { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}

inline float saw (float& ph, float inc)
{
    float v = 2.0f * ph - 1.0f - polyBlep (ph, inc);
    ph += inc;
    if (ph >= 1.0f) ph -= 1.0f;
    return v;
}

inline float advance (float& ph, float inc)
{
    float p = ph;
    ph += inc;
    if (ph >= 1.0f) ph -= std::floor (ph);
    return p;
}

inline float decayPerSample (float seconds, double sr) { return std::exp (-1.0f / (seconds * (float) sr)); }
inline float cents (float c) { return std::pow (2.0f, c / 1200.0f); }
inline float midiToHz (int n) { return 440.0f * std::pow (2.0f, (float) (n - 69) / 12.0f); }
} // namespace

void SynthVoice::prepare (double sampleRate)
{
    sr = sampleRate;
    dt = (float) (1.0 / sr);
    amp.setSampleRate (sr);
    ks.assign ((size_t) (sr / 15.0) + 4, 0.0f);   // lowest KS pitch ~15 Hz
}

void SynthVoice::start (int trackIndex, Instrument instrument, int midiNote, float velocity,
                        double end, bool isLive, juce::uint64 startOrder, Shape shape,
                        const SampleData* sample, bool oneShot)
{
    {
        // Tone 0..1 maps to a 300 Hz .. 20 kHz post filter (exponential); 1.0 = bypass.
        if (sample != nullptr && sample->builtInDrum) shape.tone *= 0.72f + 0.30f * juce::jlimit (0.0f, 1.0f, velocity);   // softer = darker
        const float fc = 300.0f * std::pow (20000.0f / 300.0f, juce::jlimit (0.0f, 1.0f, shape.tone));
        toneCoef = shape.tone >= 0.999f ? 1.0f : 1.0f - std::exp (-twoPi * fc / (float) sr);
        toneState = toneStateR = 0;
    }
    active = true; released = false; live = isLive;
    track = trackIndex; note = midiNote; endTime = end; order = startOrder;
    inst = instrument;
    vel = juce::jlimit (0.05f, 1.0f, velocity);
    freq = midiToHz (midiNote);
    t = 0; fadeGain = 1; fadeStep = 0;

    smp = sample;
    if (smp != nullptr)
    {
        smpOneShot = oneShot;
        smpPos = 0;
        smpInc = smp->sampleRate / sr * (oneShot ? 1.0 : std::pow (2.0, (midiNote - smp->rootNote) / 12.0));
        if (smp->builtInDrum)   // tiny changes from hit to hit, so rolls and hats do not sound like a machine gun
        {
            rng = 0x9E3779B9u ^ (juce::uint32) (startOrder * 2654435761u);
            noise();
            smpInc *= 1.0 + 0.010 * noise();
            vel *= 1.0f + 0.05f * noise();
        }
        juce::ADSR::Parameters sp { smp->builtInDrum ? 0.0002f : 0.001f, 0.0f, 1.0f, 0.03f };
        if (! oneShot)
        {
            sp.attack  = juce::jlimit (0.0005f, 4.0f, 0.002f * shape.attackMul);
            sp.release = juce::jlimit (0.01f, 6.0f, 0.15f * shape.releaseMul);
        }
        amp.setParameters (sp);
        amp.reset();
        amp.noteOn();
        return;
    }
    ic1 = ic2 = 0; filterEnv = 1; resonance = 0.15f; cutoff = 20000;
    hp1 = hpPrev = lp1 = 0;
    numOsc = 0;
    rng = 0x9E3779B9u ^ (juce::uint32) (startOrder * 2654435761u);
    for (int i = 0; i < maxOsc; ++i) { phase[i] = 0; inc[i] = 0; oscGain[i] = 0; oscDecay[i] = 1; oscLevel[i] = 0; }

    auto setOscs = [this] (std::initializer_list<float> detuneCents, float baseHz)
    {
        numOsc = 0;
        for (float c : detuneCents)
        {
            inc[numOsc] = baseHz * cents (c) / (float) sr;
            phase[numOsc] = (noise() + 1.0f) * 0.5f;   // free-running phases for a wide, natural sound
            oscGain[numOsc] = 1.0f;
            ++numOsc;
        }
    };

    juce::ADSR::Parameters p { 0.002f, 0.0f, 1.0f, 0.2f };

    switch (inst)
    {
        case Instrument::Piano:
        {
            const float B = 0.00035f;
            const float tau1 = juce::jlimit (0.7f, 9.0f, 7.0f * std::pow (2.0f, -(float) (midiNote - 48) / 16.0f));
            numOsc = 7;
            for (int k = 1; k <= numOsc; ++k)
            {
                const float ratio = (float) k * std::sqrt (1.0f + B * (float) (k * k));
                const int i = k - 1;
                inc[i] = freq * ratio / (float) sr;
                if (inc[i] > 0.45f) { numOsc = i; break; }
                oscGain[i] = std::pow ((float) k, -1.2f) * (k == 1 ? 1.0f : std::pow (vel, 0.35f * (float) (k - 1)));
                oscDecay[i] = decayPerSample (tau1 / (1.0f + 0.7f * (float) (k - 1)), sr);
            }
            oscLevel[0] = 0.25f * vel;                       // hammer noise
            oscLevel[1] = decayPerSample (0.004f, sr);
            p = { 0.001f, 0.0f, 1.0f, 0.35f };
            break;
        }
        case Instrument::ElectricPiano:
            numOsc = 1; inc[0] = freq / (float) sr;
            modInc = inc[0]; mod2Inc = inc[0] * 14.0f; modPhase = mod2Phase = 0;
            oscGain[1] = 0.6f + 2.2f * vel;  oscDecay[1] = decayPerSample (0.7f, sr);   // FM index
            oscGain[2] = 0.9f * vel;         oscDecay[2] = decayPerSample (0.025f, sr); // tine
            p = { 0.002f, 2.2f, 0.25f, 0.4f };
            break;

        case Instrument::Organ:
        {
            static const float ratios[] = { 0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f };
            static const float levels[] = { 0.5f, 1.0f, 0.35f, 0.5f, 0.3f, 0.22f, 0.12f };
            numOsc = 7;
            for (int i = 0; i < 7; ++i) { inc[i] = juce::jmin (0.45f, freq * ratios[i] / (float) sr); oscGain[i] = levels[i]; }
            oscLevel[0] = 0.15f; oscLevel[1] = decayPerSample (0.003f, sr);   // key click
            p = { 0.006f, 0.0f, 1.0f, 0.07f };
            break;
        }
        case Instrument::Guitar:
        case Instrument::FingerBass:
        {
            const bool bass = inst == Instrument::FingerBass;
            ksDelay = juce::jlimit (2.0f, (float) ks.size() - 3.0f, (float) sr / freq - 0.5f);
            const float t60 = bass ? 2.5f : juce::jlimit (1.0f, 6.0f, 4.0f * std::pow (110.0f / freq, 0.3f));
            ksDamp = std::pow (0.001f, 1.0f / (freq * t60));
            const float bright = bass ? 0.12f + 0.2f * vel : 0.3f + 0.6f * vel;
            std::fill (ks.begin(), ks.end(), 0.0f);
            const int len = (int) std::ceil (ksDelay) + 2;
            float lp = 0;
            for (int i = 0; i < len; ++i) { lp += bright * (noise() - lp); ks[(size_t) i] = lp; }
            ksWrite = len % (int) ks.size();
            ksLast = 0;
            if (bass)
            {
                numOsc = 1; inc[0] = freq / (float) sr; oscGain[0] = 0.6f; oscDecay[0] = decayPerSample (1.2f, sr);
                cutoff = 1400.0f;
            }
            else cutoff = 5500.0f;
            p = { 0.001f, 0.0f, 1.0f, bass ? 0.08f : 0.12f };
            break;
        }
        case Instrument::SynthBass:
            numOsc = 2; inc[0] = freq / (float) sr; inc[1] = freq * 0.5f / (float) sr;
            oscDecay[0] = decayPerSample (0.18f, sr);   // filter env
            resonance = 0.35f;
            p = { 0.003f, 0.4f, 0.65f, 0.06f };
            break;

        case Instrument::Strings: setOscs ({ -8.0f, 0.0f, 7.0f }, freq);              resonance = 0.1f;  p = { 0.22f, 0.4f, 0.85f, 0.5f }; break;
        case Instrument::Pad:     setOscs ({ -14.0f, -6.0f, 0.0f, 5.0f, 13.0f }, freq); resonance = 0.2f;  p = { 0.6f, 1.0f, 0.9f, 1.4f }; break;
        case Instrument::Lead:    setOscs ({ 0.0f, 6.0f }, freq);                     resonance = 0.25f; p = { 0.008f, 0.2f, 0.8f, 0.15f }; break;
        case Instrument::Brass:   setOscs ({ -5.0f, 5.0f }, freq);                    resonance = 0.15f; p = { 0.03f, 0.3f, 0.8f, 0.15f }; break;

        case Instrument::Mallets:
            numOsc = 3;
            inc[0] = freq / (float) sr;                         oscGain[0] = 1.0f;         oscDecay[0] = decayPerSample (juce::jlimit (0.2f, 1.5f, 1.2f * 262.0f / freq), sr);
            inc[1] = juce::jmin (0.45f, freq * 4.0f / (float) sr);  oscGain[1] = 0.35f * vel;  oscDecay[1] = decayPerSample (0.08f, sr);
            inc[2] = juce::jmin (0.45f, freq * 10.0f / (float) sr); oscGain[2] = 0.15f * vel;  oscDecay[2] = decayPerSample (0.02f, sr);
            p = { 0.001f, 0.0f, 1.0f, 0.25f };
            break;

        case Instrument::Bass808:
            numOsc = 1; phase[0] = 0;
            glideTarget = freq; glideCoef = 1.0f - std::exp (-1.0f / (0.06f * (float) sr));   // ~60 ms slide
            pitchEnv = 1.0f; pitchEnvDecay = decayPerSample (0.025f, sr);                     // punchy attack
            p = { 0.002f, 3.0f, 0.55f, 0.2f };
            break;

        case Instrument::ReeseBass:
            setOscs ({ -14.0f, 14.0f }, freq);
            inc[2] = freq * 0.5f / (float) sr; phase[2] = 0; numOsc = 2;   // sub lives in slot 2
            resonance = 0.3f;
            p = { 0.01f, 0.3f, 0.9f, 0.15f };
            break;

        case Instrument::Supersaw:
            setOscs ({ -25.0f, -15.0f, -7.0f, 0.0f, 7.0f, 15.0f, 25.0f }, freq);
            resonance = 0.1f;
            p = { 0.005f, 0.4f, 0.8f, 0.35f };
            break;

        case Instrument::EdmPluck:
            setOscs ({ -10.0f, 0.0f, 10.0f }, freq);
            oscDecay[7] = decayPerSample (0.12f, sr);   // filter env
            resonance = 0.3f;
            p = { 0.001f, 0.4f, 0.0f, 0.25f };
            break;

        case Instrument::DrumKit:
        case Instrument::Kit808:
        case Instrument::KitDembow:
        case Instrument::KitEdm:
        {
            dp = makeDrumPatch (inst, midiNote);
            toneEnv  = dp.toneLevel;  toneMul  = decayPerSample (dp.toneTau, sr);
            tone2Env = dp.tone2Level; tone2Mul = decayPerSample (dp.tone2Tau, sr);
            noiseEnv = dp.noiseLevel; noiseMul = decayPerSample (dp.noiseTau, sr);
            metalEnv = dp.metalLevel; metalMul = decayPerSample (dp.metalTau, sr);
            pEnv = 1.0f;              pMul = decayPerSample (dp.pitchTau, sr);
            clickEnv = dp.clickLevel;
            phase[0] = tone2Phase = 0;
            for (auto& mp : metalPhase) mp = (noise() + 1.0f) * 0.5f;
            mhp1 = mhpPrev = mhp2 = mhp2Prev = 0;
            drumLife = 7.0f * juce::jmax (juce::jmax (dp.toneTau, dp.tone2Tau), juce::jmax (dp.noiseTau, dp.metalTau))
                     + (dp.clap ? 0.035f : 0.0f) + dp.noiseAttack;
            p = { 0.0005f, 0.0f, 1.0f, 0.05f };
            break;
        }
        case Instrument::Sampler: case Instrument::NumInstruments: break;
    }

    if (! isDrumKit (inst))
    {
        p.attack  = juce::jlimit (0.0005f, 4.0f, p.attack  * shape.attackMul);
        p.release = juce::jlimit (0.01f,   6.0f, p.release * shape.releaseMul);
    }
    amp.setParameters (p);
    amp.reset();
    amp.noteOn();
}

void SynthVoice::glideTo (int newNote, float velocity, double newEndTime)
{
    note = newNote;
    endTime = newEndTime;
    glideTarget = midiToHz (newNote);
    vel = juce::jmax (vel, juce::jlimit (0.05f, 1.0f, velocity));
}

void SynthVoice::release()
{
    if (smp != nullptr && smpOneShot) return;   // one-shot samples play to the end
    if (! released && (smp != nullptr || ! isDrumKit (inst)))
    {
        released = true;
        amp.noteOff();
    }
}

void SynthVoice::quickRelease()
{
    released = true;
    fadeStep = 1.0f / (0.006f * (float) sr);
}

float SynthVoice::svf (float x, float fc)
{
    const float g = std::tan (juce::MathConstants<float>::pi * juce::jlimit (20.0f, 0.45f * (float) sr, fc) / (float) sr);
    const float k = 2.0f - 2.0f * resonance;
    const float a1 = 1.0f / (1.0f + g * (g + k));
    const float a2 = g * a1, a3 = g * a2;
    const float v3 = x - ic2;
    const float v1 = a1 * ic1 + a2 * v3;
    const float v2 = ic2 + a2 * ic1 + a3 * v3;
    ic1 = 2.0f * v1 - ic1;
    ic2 = 2.0f * v2 - ic2;
    return v2;
}

float SynthVoice::drumTick()
{
    float out = 0.0f;

    // pitched body (kick / tom / conga / snare body ...)
    if (toneEnv > 1.0e-5f)
    {
        pEnv *= pMul;
        const float pitch = dp.pitchEnd + (dp.pitchStart - dp.pitchEnd) * pEnv;
        out += sinT (advance (phase[0], pitch / (float) sr)) * toneEnv;
        toneEnv *= toneMul;
    }
    if (tone2Env > 1.0e-5f)
    {
        out += sinT (advance (tone2Phase, dp.tone2Freq / (float) sr)) * tone2Env;
        tone2Env *= tone2Mul;
    }

    // noise (snare wires, shakers, claps, güira)
    if (noiseEnv > 1.0e-5f)
    {
        const float n = noise();
        hp1 = dp.noiseHP * (hp1 + n - hpPrev);   // one-pole high-pass, brighter as noiseHP -> 1
        hpPrev = n;
        float env = noiseEnv;
        if (dp.noiseAttack > 0 && t < dp.noiseAttack) env *= t / dp.noiseAttack;
        if (dp.clap)
        {
            if (t < 0.033f) env = dp.noiseLevel * (1.0f - std::fmod (t, 0.011f) / 0.011f);   // three quick bursts
            else noiseEnv *= noiseMul;
        }
        else if (t >= dp.noiseAttack) noiseEnv *= noiseMul;
        if (dp.scrape) env *= 0.35f + 0.65f * std::abs (sinT (28.0f * t));                     // güira / guiro ridges
        out += hp1 * env;
    }

    // 808-style metallic cluster: six detuned squares, high-passed twice
    if (metalEnv > 1.0e-5f)
    {
        static const float ratios[6] = { 205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f };
        float m = 0;
        for (int i = 0; i < 6; ++i)
            m += advance (metalPhase[i], ratios[i] * dp.metalScale / (float) sr) < 0.5f ? 1.0f : -1.0f;
        m *= (1.0f / 6.0f);
        mhp1 = 0.85f * (mhp1 + m - mhpPrev);     mhpPrev = m;
        mhp2 = 0.85f * (mhp2 + mhp1 - mhp2Prev); mhp2Prev = mhp1;
        out += mhp2 * metalEnv;
        metalEnv *= metalMul;
    }

    // transient click
    if (clickEnv > 1.0e-4f)
    {
        out += noise() * clickEnv;
        clickEnv *= 0.992f;
    }

    if (dp.drive > 1.0f) out = std::tanh (out * dp.drive) / std::tanh (dp.drive);
    return 0.9f * out;
}

// ---------------------------------------------------------------------------------------------
// Drum kits. All kits share the GM layout, including Latin percussion, so any MIDI drum part
// (and the pads) plays on any kit.
// ---------------------------------------------------------------------------------------------
DrumPatch makeDrumPatch (Instrument kit, int n)
{
    const bool k808 = kit == Instrument::Kit808, dem = kit == Instrument::KitDembow, edm = kit == Instrument::KitEdm;
    DrumPatch d;

    switch (n)
    {
        case 35: case 36:   // kick
            if (k808)      { d.pitchStart = 110; d.pitchEnd = 45; d.pitchTau = 0.05f;  d.toneTau = 0.9f;  d.toneLevel = 1.0f; d.clickLevel = 0.05f; d.drive = 1.6f; }
            else if (dem)  { d.pitchStart = 190; d.pitchEnd = 55; d.pitchTau = 0.025f; d.toneTau = 0.22f; d.toneLevel = 1.0f; d.clickLevel = 0.45f; d.drive = 1.4f; }
            else if (edm)  { d.pitchStart = 230; d.pitchEnd = 50; d.pitchTau = 0.03f;  d.toneTau = 0.45f; d.toneLevel = 1.0f; d.clickLevel = 0.6f;  d.drive = 2.6f; }
            else           { d.pitchStart = 160; d.pitchEnd = 48; d.pitchTau = 0.035f; d.toneTau = 0.28f; d.toneLevel = 1.0f; d.clickLevel = 0.25f; }
            break;

        case 37:            // rim / side stick
            d.pitchStart = d.pitchEnd = dem ? 1900.0f : 1700.0f; d.toneTau = 0.02f; d.toneLevel = 0.5f;
            d.noiseLevel = 0.35f; d.noiseTau = 0.012f; d.noiseHP = 0.6f;
            break;

        case 38: case 40:   // snare
            if (k808)      { d.pitchStart = d.pitchEnd = 238; d.toneTau = 0.12f; d.toneLevel = 0.6f; d.tone2Freq = 476; d.tone2Level = 0.35f; d.tone2Tau = 0.08f;
                             d.noiseLevel = 0.6f; d.noiseTau = 0.18f; d.noiseHP = 0.7f; }
            else if (dem)  { d.pitchStart = 340; d.pitchEnd = 285; d.pitchTau = 0.015f; d.toneTau = 0.06f; d.toneLevel = 0.6f;
                             d.noiseLevel = 0.95f; d.noiseTau = 0.11f; d.noiseHP = 0.78f; d.drive = 1.3f; }
            else if (edm)  { d.pitchStart = 220; d.pitchEnd = 180; d.toneTau = 0.1f; d.toneLevel = 0.5f;
                             d.noiseLevel = 1.0f; d.noiseTau = 0.25f; d.noiseHP = 0.6f; d.drive = 1.6f; }
            else           { d.pitchStart = 260; d.pitchEnd = 185; d.toneTau = 0.09f; d.toneLevel = 0.55f;
                             d.noiseLevel = 0.8f; d.noiseTau = 0.16f; d.noiseHP = 0.55f; }
            break;

        case 39:            // clap
            d.clap = true; d.noiseLevel = 0.9f; d.noiseTau = (k808 || edm) ? 0.3f : 0.18f; d.noiseHP = 0.7f;
            break;

        case 42: case 44:   // closed hat
            if (k808 || dem) { d.metalLevel = 0.6f; d.metalTau = dem ? 0.035f : 0.05f; d.metalScale = 2.0f; d.noiseLevel = 0.2f; d.noiseTau = 0.03f; d.noiseHP = 0.95f; }
            else             { d.noiseLevel = 0.55f; d.noiseTau = edm ? 0.06f : 0.045f; d.noiseHP = 0.93f; }
            break;

        case 46:            // open hat
            if (k808 || dem) { d.metalLevel = 0.55f; d.metalTau = 0.35f; d.metalScale = 2.0f; d.noiseLevel = 0.2f; d.noiseTau = 0.3f; d.noiseHP = 0.95f; }
            else             { d.noiseLevel = 0.5f; d.noiseTau = 0.35f; d.noiseHP = 0.93f; }
            break;

        case 49: case 52: case 55: case 57:   // crash
            d.noiseLevel = 0.5f; d.noiseTau = 1.3f; d.noiseHP = 0.88f; d.metalLevel = 0.2f; d.metalTau = 1.0f; d.metalScale = 3.0f;
            break;

        case 51: case 59:   // ride
            d.metalLevel = 0.3f; d.metalTau = 0.8f; d.metalScale = 3.2f; d.noiseLevel = 0.2f; d.noiseTau = 0.6f; d.noiseHP = 0.9f;
            break;

        case 53:            // ride bell
            d.pitchStart = d.pitchEnd = 3100; d.toneTau = 0.5f; d.toneLevel = 0.3f; d.metalLevel = 0.25f; d.metalTau = 0.6f; d.metalScale = 3.5f;
            break;

        case 41: case 43: case 45: case 47: case 48: case 50:   // toms
        {
            const float base = 70.0f + (float) (n - 41) * 15.0f;
            d.pitchStart = base * (k808 ? 1.3f : 1.6f); d.pitchEnd = base; d.pitchTau = 0.05f;
            d.toneTau = k808 ? 0.5f : 0.32f; d.toneLevel = 0.9f; d.noiseLevel = 0.15f; d.noiseTau = 0.02f; d.noiseHP = 0.4f;
            break;
        }

        case 54:            // tambourine
            d.metalLevel = 0.3f; d.metalTau = 0.15f; d.metalScale = 4.0f; d.noiseLevel = 0.5f; d.noiseTau = 0.15f; d.noiseHP = 0.9f; d.noiseAttack = 0.004f;
            break;

        case 56:            // cowbell (two detuned tones, squared up)
            d.pitchStart = d.pitchEnd = 540; d.toneTau = 0.25f; d.toneLevel = 0.5f;
            d.tone2Freq = 800; d.tone2Level = 0.5f; d.tone2Tau = 0.25f; d.drive = 3.0f;
            break;

        case 60: case 61:   // bongos hi / lo
            d.pitchStart = n == 60 ? 420.0f : 310.0f; d.pitchEnd = d.pitchStart * 0.88f; d.pitchTau = 0.012f;
            d.toneTau = n == 60 ? 0.11f : 0.14f; d.toneLevel = 0.85f; d.noiseLevel = 0.15f; d.noiseTau = 0.01f; d.noiseHP = 0.5f;
            break;

        case 62: case 63: case 64:   // congas: mute hi, open hi, low
            d.pitchStart = n == 64 ? 225.0f : 335.0f; d.pitchEnd = d.pitchStart * 0.93f; d.pitchTau = 0.015f;
            d.toneTau = n == 62 ? 0.05f : (n == 63 ? 0.25f : 0.3f); d.toneLevel = 0.9f;
            d.noiseLevel = n == 62 ? 0.3f : 0.12f; d.noiseTau = 0.012f; d.noiseHP = 0.5f;
            break;

        case 65: case 66:   // timbales hi / lo (dembow staple): bright shell ring + stick noise
            d.pitchStart = n == 65 ? 620.0f : 460.0f; d.pitchEnd = d.pitchStart * 0.97f; d.pitchTau = 0.01f;
            d.toneTau = 0.22f; d.toneLevel = 0.75f; d.tone2Freq = d.pitchStart * 1.47f; d.tone2Level = 0.3f; d.tone2Tau = 0.28f;
            d.noiseLevel = 0.45f; d.noiseTau = 0.05f; d.noiseHP = 0.55f; d.metalLevel = 0.08f; d.metalTau = 0.2f; d.metalScale = 2.5f;
            d.drive = 1.4f;
            break;

        case 69: case 70: case 82:   // cabasa / maracas / shaker
            d.noiseLevel = 0.45f; d.noiseTau = n == 82 ? 0.09f : 0.06f; d.noiseHP = 0.95f; d.noiseAttack = 0.015f;
            break;

        case 73: case 74:   // güira / guiro scrape (short / long)
            d.scrape = true; d.noiseLevel = 0.55f; d.noiseTau = n == 73 ? 0.06f : 0.18f; d.noiseHP = 0.9f; d.noiseAttack = 0.02f;
            break;

        case 75:            // claves
            d.pitchStart = d.pitchEnd = 2500; d.toneTau = 0.03f; d.toneLevel = 0.7f;
            break;

        case 76: case 77:   // wood blocks
            d.pitchStart = d.pitchEnd = n == 76 ? 1050.0f : 800.0f; d.toneTau = 0.04f; d.toneLevel = 0.6f;
            d.tone2Freq = d.pitchStart * 2.1f; d.tone2Level = 0.2f; d.tone2Tau = 0.02f;
            break;

        default:
            d.noiseLevel = 0.4f; d.noiseTau = 0.03f; d.noiseHP = 0.7f;
            break;
    }
    return d;
}

float SynthVoice::tick()
{
    float out = 0.0f;
    const float vibDepth = juce::jlimit (0.0f, 1.0f, (t - 0.3f) * 2.0f);

    switch (inst)
    {
        case Instrument::Piano:
        {
            for (int i = 0; i < numOsc; ++i) { out += sinT (advance (phase[i], inc[i])) * oscGain[i]; oscGain[i] *= oscDecay[i]; }
            lp1 += 0.3f * (noise() - lp1);
            out += lp1 * oscLevel[0];
            oscLevel[0] *= oscLevel[1];
            out *= 0.32f;
            break;
        }
        case Instrument::ElectricPiano:
        {
            const float m1 = sinT (advance (modPhase, modInc)) * oscGain[1];
            const float m2 = sinT (advance (mod2Phase, mod2Inc)) * oscGain[2];
            oscGain[1] *= oscDecay[1]; oscGain[2] *= oscDecay[2];
            out = sinT (advance (phase[0], inc[0]) + (m1 + m2) / twoPi) * 0.45f;
            break;
        }
        case Instrument::Organ:
        {
            for (int i = 0; i < numOsc; ++i) out += sinT (advance (phase[i], inc[i])) * oscGain[i];
            out += noise() * oscLevel[0]; oscLevel[0] *= oscLevel[1];
            out *= 0.16f * (1.0f + 0.08f * sinT (6.2f * t));
            break;
        }
        case Instrument::Guitar:
        case Instrument::FingerBass:
        {
            const int N = (int) ks.size();
            float rp = (float) ksWrite - ksDelay;
            while (rp < 0) rp += (float) N;
            const int i0 = (int) rp;
            const float f = rp - (float) i0;
            const float r = ks[(size_t) i0] + f * (ks[(size_t) ((i0 + 1) % N)] - ks[(size_t) i0]);
            const float y = ksDamp * 0.5f * (r + ksLast);
            ksLast = r;
            ks[(size_t) ksWrite] = y;
            ksWrite = (ksWrite + 1) % N;
            out = r;
            if (inst == Instrument::FingerBass)
            {
                out = 0.8f * out + sinT (advance (phase[0], inc[0])) * oscGain[0];
                oscGain[0] *= oscDecay[0];
            }
            out = svf (out, cutoff) * 0.8f;
            break;
        }
        case Instrument::SynthBass:
        {
            const float s = saw (phase[0], inc[0]) * 0.7f + sinT (advance (phase[1], inc[1])) * 0.6f;
            filterEnv *= oscDecay[0];
            out = svf (s, freq * 1.5f + (300.0f + 2800.0f * vel) * filterEnv) * 0.42f;
            break;
        }
        case Instrument::Strings:
        case Instrument::Pad:
        case Instrument::Lead:
        case Instrument::Brass:
        {
            const float vib = 1.0f + (inst == Instrument::Pad ? 0.0f : 0.0035f * vibDepth * sinT (5.3f * t));
            for (int i = 0; i < numOsc; ++i) out += saw (phase[i], inc[i] * vib);
            out /= std::sqrt ((float) numOsc);

            float fc = 2000.0f, g = 0.25f;
            if (inst == Instrument::Strings)    { fc = 1800.0f + 2500.0f * vel; g = 0.24f; }
            else if (inst == Instrument::Pad)   { fc = 900.0f + 600.0f * vel + 500.0f * sinT (0.2f * t); g = 0.2f; }
            else if (inst == Instrument::Lead)  { fc = 3200.0f + 1800.0f * vel; g = 0.24f; }
            else
            {
                const float fe = (1.0f - std::exp (-t / 0.04f)) * (0.55f + 0.45f * std::exp (-t / 0.4f));
                fc = 300.0f + 4200.0f * vel * fe; g = 0.3f;
            }
            out = svf (out, fc) * g;
            break;
        }
        case Instrument::Mallets:
            for (int i = 0; i < numOsc; ++i) { out += sinT (advance (phase[i], inc[i])) * oscGain[i]; oscGain[i] *= oscDecay[i]; }
            out *= 0.45f;
            break;

        case Instrument::Bass808:
        {
            freq += (glideTarget - freq) * glideCoef;
            pitchEnv *= pitchEnvDecay;
            const float f = freq * (1.0f + 0.6f * pitchEnv);
            const float ph = advance (phase[0], f / (float) sr);
            const float s = sinT (ph) + 0.22f * sinT (2.0f * ph);
            out = std::tanh (s * 2.2f) * 0.55f;   // saturation: harmonics so the 808 reads on small speakers
            break;
        }
        case Instrument::ReeseBass:
        {
            float s = (saw (phase[0], inc[0]) + saw (phase[1], inc[1])) * 0.5f;
            s += 0.6f * sinT (advance (phase[2], inc[2]));
            out = std::tanh (1.8f * svf (s, 650.0f + 900.0f * vel + 250.0f * sinT (0.3f * t))) * 0.32f;
            break;
        }
        case Instrument::Supersaw:
        {
            for (int i = 0; i < numOsc; ++i) out += saw (phase[i], inc[i]);
            out = svf (out / std::sqrt ((float) numOsc), 7000.0f) * 0.17f;
            break;
        }
        case Instrument::EdmPluck:
        {
            for (int i = 0; i < numOsc; ++i) out += saw (phase[i], inc[i]);
            filterEnv *= oscDecay[7];
            out = svf (out / std::sqrt ((float) numOsc), 250.0f + 7000.0f * vel * filterEnv) * 0.3f;
            break;
        }

        case Instrument::DrumKit:
        case Instrument::Kit808:
        case Instrument::KitDembow:
        case Instrument::KitEdm:
            out = drumTick();
            break;

        case Instrument::Sampler: case Instrument::NumInstruments: break;
    }

    t += dt;
    return out;
}

bool SynthVoice::render (float* left, float* right, int numSamples)
{
    if (! active) return false;

    if (smp != nullptr)
    {
        const int len = smp->buffer.getNumSamples() - 1;
        const float* sl = smp->buffer.getReadPointer (0);
        const float* sr2 = smp->buffer.getReadPointer (smp->buffer.getNumChannels() > 1 ? 1 : 0);
        for (int i = 0; i < numSamples; ++i)
        {
            const int i0 = (int) smpPos;
            if (i0 >= len) { active = false; return false; }
            float env = amp.getNextSample();
            if (fadeStep > 0)
            {
                fadeGain -= fadeStep;
                if (fadeGain <= 0) { active = false; return false; }
                env *= fadeGain;
            }
            const float f = (float) (smpPos - i0);
            float l = sl[i0] + f * (sl[i0 + 1] - sl[i0]);
            float r = sr2[i0] + f * (sr2[i0 + 1] - sr2[i0]);
            if (toneCoef < 1.0f)
            {
                toneState  += toneCoef * (l - toneState);  l = toneState;
                toneStateR += toneCoef * (r - toneStateR); r = toneStateR;
            }
            const float g = env * vel;
            left[i] += l * g;
            right[i] += r * g;
            smpPos += smpInc;
        }
        if (! amp.isActive()) active = false;
        return active;
    }

    for (int i = 0; i < numSamples; ++i)
    {
        float env = amp.getNextSample();
        if (fadeStep > 0)
        {
            fadeGain -= fadeStep;
            if (fadeGain <= 0) { active = false; return false; }
            env *= fadeGain;
        }
        float x = tick();
        if (toneCoef < 1.0f) { toneState += toneCoef * (x - toneState); x = toneState; }
        x *= env * vel;
        left[i] += x;
        right[i] += x;
    }

    const bool finished = ! amp.isActive()
                       || (isDrumKit (inst) && t > drumLife)
                       || ((inst == Instrument::Piano || inst == Instrument::Mallets) && oscGain[0] < 1.0e-4f);
    if (finished) active = false;
    return active;
}
