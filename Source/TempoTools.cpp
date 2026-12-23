#include "TempoTools.h"
#include "Language.h"
#include <juce_dsp/juce_dsp.h>
#include <signalsmith-stretch/signalsmith-stretch.h>

namespace tempo
{
bool loadAudio (const juce::File& f, juce::AudioBuffer<float>& dest, double& sr, juce::String& error)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr) { error = ac::trf ("Can't read %1 (use WAV, MP3, FLAC, OGG or AIFF)", f.getFileName()); return false; }
    if (r->lengthInSamples > (juce::int64) (r->sampleRate * 60 * 20)) { error = ac::trf ("%1 is longer than 20 minutes", f.getFileName()); return false; }
    const int ch = juce::jlimit (1, 2, (int) r->numChannels);
    dest.setSize (ch, (int) r->lengthInSamples);
    r->read (&dest, 0, (int) r->lengthInSamples, 0, true, ch > 1);
    sr = r->sampleRate;
    return dest.getNumSamples() > 0;
}

Analysis detectBpm (const juce::AudioBuffer<float>& in, double sr)
{
    Analysis a;
    const int n = in.getNumSamples();
    a.duration = n / sr;
    if (n < (int) (sr * 2.0)) { a.method = "too short to analyse"; return a; }

    // --- onset strength: log-magnitude spectral flux, ~200 frames per second ----------------------
    std::vector<float> mono ((size_t) n, 0.0f);
    for (int c = 0; c < in.getNumChannels(); ++c)
        juce::FloatVectorOperations::addWithMultiply (mono.data(), in.getReadPointer (c), 1.0f / (float) in.getNumChannels(), n);

    constexpr int order = 11, N = 1 << order;
    const int hop = juce::jmax (64, (int) std::round (sr / 200.0));
    const double fps = sr / hop;
    const int frames = (n - N) / hop + 1;
    if (frames < 200) { a.method = "too short to analyse"; return a; }

    juce::dsp::FFT fft (order);
    std::vector<float> window ((size_t) N), buf ((size_t) N * 2), prev ((size_t) N / 2 + 1, 0.0f), env ((size_t) frames);
    for (int i = 0; i < N; ++i) window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) N);
    const int maxBin = juce::jmin (N / 2, (int) (11000.0 * N / sr));

    for (int f = 0; f < frames; ++f)
    {
        const float* src = mono.data() + (size_t) f * (size_t) hop;
        for (int i = 0; i < N; ++i) buf[(size_t) i] = src[i] * window[(size_t) i];
        std::fill (buf.begin() + N, buf.end(), 0.0f);
        fft.performFrequencyOnlyForwardTransform (buf.data(), true);
        float flux = 0;
        for (int k = 1; k <= maxBin; ++k)
        {
            const float lm = std::log1p (100.0f * buf[(size_t) k]);
            flux += juce::jmax (0.0f, lm - prev[(size_t) k]);
            prev[(size_t) k] = lm;
        }
        env[(size_t) f] = f == 0 ? 0.0f : flux;
    }

    // remove the slowly varying part (keeps the beat pulses)
    {
        const int w = juce::jmax (2, (int) (fps * 0.4));
        std::vector<double> prefix ((size_t) frames + 1, 0.0);
        for (int i = 0; i < frames; ++i) prefix[(size_t) i + 1] = prefix[(size_t) i] + env[(size_t) i];
        std::vector<float> hp ((size_t) frames);
        for (int i = 0; i < frames; ++i)
        {
            const int lo = juce::jmax (0, i - w), hi = juce::jmin (frames, i + w + 1);
            const double mean = (prefix[(size_t) hi] - prefix[(size_t) lo]) / (hi - lo);
            // square root: evens out loud kicks vs quieter snares/hats, so the beat (not the bar) wins
            hp[(size_t) i] = (float) std::sqrt (juce::jmax (0.0, env[(size_t) i] - mean));
        }
        env.swap (hp);
    }

    // --- autocorrelation + harmonic comb over 55..215 BPM, preferring 80..150 BPM --------------------
    // (lags up to 16 beats at 55 BPM, used by the precision pass below)
    const int lagMax = juce::jmin (frames - 2, (int) std::ceil (16.0 * 60.0 * fps / 55.0) + 2);   // 8 beats at 55 BPM for the comb, 16 for precision
    std::vector<double> ac ((size_t) lagMax + 1, 0.0);
    for (int lag = 0; lag <= lagMax; ++lag)
    {
        double s = 0;
        for (int i = 0; i + lag < frames; ++i) s += (double) env[(size_t) i] * env[(size_t) (i + lag)];
        ac[(size_t) lag] = s / (frames - lag);
    }
    if (ac[0] <= 0) { a.method = "no beat found"; return a; }
    for (auto& v : ac) v /= ac[0];

    auto acAt = [&] (double lag)
    {
        if (lag >= lagMax - 1) return 0.0;
        const int i = (int) lag;
        const double f = lag - i;
        return ac[(size_t) i] + (ac[(size_t) i + 1] - ac[(size_t) i]) * f;
    };
    auto score = [&] (double bpm)
    {
        const double lag = 60.0 * fps / bpm;
        // binary metre (1, 2, 4, 8 beats): a 3-beat term lets 8th-note hats fake a 2/3-speed tempo
        const double comb = acAt (lag) + 0.8 * acAt (2 * lag) + 0.6 * acAt (4 * lag) + 0.5 * acAt (8 * lag);
        // tempo prior: flat over 80..150 BPM (the rhythm decides), falling off outside it
        const double oct = bpm < 80.0 ? std::log2 (80.0 / bpm) / 0.5 : bpm > 150.0 ? std::log2 (bpm / 150.0) / 0.5 : 0.0;
        return comb * std::exp (-0.5 * oct * oct);
    };

    double best = 0, bestScore = -1;
    for (double bpm = 55.0; bpm <= 215.0; bpm += 0.01)
        if (const double s = score (bpm); s > bestScore) { bestScore = s; best = bpm; }
    if (bestScore <= 0) { a.method = "no beat found"; return a; }

    // Precision pass: the tempo is now known to ~1%. Peaks many beats apart pin the period down far
    // more exactly (a 0.3% error drifts audibly against a DAW grid over a few bars).
    {
        auto fine = [&] (double bpm)
        {
            const double lag = 60.0 * fps / bpm;
            double s = 0;
            for (int k = 1; k <= 16 && k * lag < lagMax - 1; ++k) s += acAt (k * lag) * (1.0 + 0.1 * k);
            return s;
        };
        double fb = best, fs = -1;
        for (double bpm = best * 0.985; bpm <= best * 1.015; bpm += 0.002)
            if (const double s = fine (bpm); s > fs) { fs = s; fb = bpm; }
        best = fb;
    }
    a.rawBpm = best;
    a.bpm = best;
    a.method = "beat analysis";

    // --- loops: a clip that is a whole number of bars pins the tempo down exactly ----------------------
    if (a.duration < 120.0)
    {
        int end = n;   // also try without a silent tail
        while (end > 0 && std::abs (mono[(size_t) end - 1]) < 0.001f) --end;
        double bestLoop = 0, bestDiff = 1;
        for (double dur : { a.duration, end / sr })
            for (int bars : { 1, 2, 4, 8, 16, 32, 64 })
            {
                const double b = bars * 4 * 60.0 / dur;
                const double diff = std::abs (b - best) / best;
                if (diff < 0.004 && diff < bestDiff) { bestDiff = diff; bestLoop = b; }
            }
        if (bestLoop > 0)
        {
            a.bpm = bestLoop;
            a.method = "loop length";
        }
    }
    // producers use whole BPMs: snap only when it's really that close (else keep 2 decimals)
    if (std::abs (a.bpm - std::round (a.bpm)) < 0.06)
    {
        a.bpm = std::round (a.bpm);
        if (a.method == "beat analysis") a.method = "beat analysis, rounded";
    }
    return a;
}

// =============================================================================================
// Key detection: chromagram (pitch-class energy) correlated with the Krumhansl-Kessler key profiles
// =============================================================================================
static const char* const pitchNames[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };

juce::String Key::name() const
{
    if (! valid()) return "?";
    return juce::String (pitchNames[root]) + (minor ? " minor" : " major");
}

const juce::StringArray& allKeyNames()
{
    static const juce::StringArray names = []
    {
        juce::StringArray s;
        for (int r = 0; r < 12; ++r) { s.add (Key { r, false }.name()); s.add (Key { r, true }.name()); }
        return s;
    }();
    return names;
}

Key parseKey (const juce::String& text)
{
    auto t = text.trim().toLowerCase().replace ("sharp", "#").replace ("flat", "b").replace (" ", "");
    if (t.isEmpty()) return {};
    static const int letterRoot[7] = { 9, 11, 0, 2, 4, 5, 7 };   // a b c d e f g
    const auto c = t[0];
    if (c < 'a' || c > 'g') return {};
    int root = letterRoot[c - 'a'];
    int i = 1;
    if (t.length() > 1 && (t[1] == '#' || t[1] == L'♯')) { ++root; ++i; }
    else if (t.length() > 1 && (t[1] == 'b' || t[1] == L'♭')) { --root; ++i; }   // "bb" = B flat, "eb" = E flat
    const auto rest = t.substring (i);
    const bool minor = rest.startsWith ("min") || rest == "m" || rest.startsWith ("m ") || (rest.startsWith ("m") && ! rest.startsWith ("ma"));
    return { (root + 12) % 12, minor };
}

int semitonesBetween (const Key& from, const Key& to)
{
    if (! from.valid() || ! to.valid()) return 0;
    Key t = to;
    if (to.minor != from.minor) t = from.minor ? Key { (to.root + 9) % 12, true } : Key { (to.root + 3) % 12, false };
    int d = ((t.root - from.root) % 12 + 12) % 12;
    return d > 5 ? d - 12 : d;
}

Key transposed (const Key& k, int semitones)
{
    if (! k.valid()) return k;
    return { ((k.root + semitones) % 12 + 12) % 12, k.minor };
}

KeyAnalysis detectKey (const juce::AudioBuffer<float>& in, double sr)
{
    KeyAnalysis result;
    const int n = in.getNumSamples();
    constexpr int order = 14, N = 1 << order;   // ~2.7 Hz bins: resolves bass notes
    const int hop = N / 2;
    if (n < N + hop) return result;

    std::vector<float> mono ((size_t) n, 0.0f);
    for (int c = 0; c < in.getNumChannels(); ++c)
        juce::FloatVectorOperations::addWithMultiply (mono.data(), in.getReadPointer (c), 1.0f / (float) in.getNumChannels(), n);

    // Spectrogram over C2..B5 (MIDI 36..83), ~2.7 Hz bins
    const int firstNote = 36, numNotes = 48;
    auto hzOf = [] (double midi) { return 440.0 * std::pow (2.0, (midi - 69.0) / 12.0); };
    const int lo = juce::jmax (1, (int) std::floor (hzOf (firstNote - 0.5) * N / sr));
    const int hi = juce::jmin (N / 2, (int) std::ceil (hzOf (firstNote + numNotes - 0.5) * N / sr));
    std::vector<int> binNote ((size_t) hi + 1, -1);
    for (int k = lo; k <= hi; ++k)
    {
        const double midi = 69.0 + 12.0 * std::log2 ((k * sr / N) / 440.0);
        const int note = (int) std::floor (midi + 0.5) - firstNote;
        binNote[(size_t) k] = note >= 0 && note < numNotes ? note : -1;
    }

    juce::dsp::FFT fft (order);
    std::vector<float> window ((size_t) N), buf ((size_t) N * 2);
    for (int i = 0; i < N; ++i) window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) N);
    const int bins = hi - lo + 1;
    std::vector<std::vector<float>> spec;   // frames x bins
    for (int start = 0; start + N <= n; start += hop)
    {
        for (int i = 0; i < N; ++i) buf[(size_t) i] = mono[(size_t) (start + i)] * window[(size_t) i];
        std::fill (buf.begin() + N, buf.end(), 0.0f);
        fft.performFrequencyOnlyForwardTransform (buf.data(), true);
        spec.emplace_back (buf.begin() + lo, buf.begin() + hi + 1);
    }
    const int frames = (int) spec.size();

    // Keep what is steady over ~1.5 s (sustained notes) and drop what isn't (drum hits): each bin is
    // limited to its median over 9 frames.
    std::vector<float> win9;
    double chroma[12] {}, bass[12] {};
    for (int f = 0; f < frames; ++f)
    {
        double notes[64] {};
        for (int b = 0; b < bins; ++b)
        {
            win9.clear();
            for (int g = juce::jmax (0, f - 4); g <= juce::jmin (frames - 1, f + 4); ++g) win9.push_back (spec[(size_t) g][(size_t) b]);
            std::nth_element (win9.begin(), win9.begin() + (long) win9.size() / 2, win9.end());
            const float m = juce::jmin (spec[(size_t) f][(size_t) b], win9[win9.size() / 2]);
            const int note = binNote[(size_t) (b + lo)];
            if (note >= 0) notes[note] += (double) m * m;
        }
        // semitone magnitudes, normalised per frame; lower octaves (fundamentals) count more than upper
        // ones, where overtones would otherwise pull the result a fifth away
        double total = 0;
        for (int k = 0; k < numNotes; ++k) notes[k] = std::sqrt (notes[k]);
        // Overtones fake notes: the 3rd harmonic sits a fifth (+19 semitones) above a note and the 5th
        // a major third (+28) above it, turning minor chords "major" and keys a fifth off. Remove an
        // estimate of both (bright synths have strong ones).
        double clean[64] {};
        for (int k = 0; k < numNotes; ++k)
        {
            double v = notes[k];
            if (k >= 19) v -= 0.33 * notes[k - 19];
            if (k >= 28) v -= 0.2 * notes[k - 28];
            clean[k] = juce::jmax (0.0, v);
            total += clean[k];
        }
        std::copy (std::begin (clean), std::end (clean), std::begin (notes));
        if (total <= 1.0e-9) continue;
        for (int k = 0; k < numNotes; ++k)
        {
            const int midi = firstNote + k;
            const double w = midi < 48 ? 0.5 : midi < 72 ? 1.0 : 0.6;
            chroma[midi % 12] += w * notes[k] / total;
            if (midi < 55) bass[midi % 12] += notes[k] / total;
        }
    }

    static const double major[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
    static const double minor[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
    auto pearson = [&] (const double* profile, int root)
    {
        double mx = 0, my = 0;
        for (int i = 0; i < 12; ++i) { mx += chroma[(i + root) % 12]; my += profile[i]; }
        mx /= 12; my /= 12;
        double sxy = 0, sxx = 0, syy = 0;
        for (int i = 0; i < 12; ++i)
        {
            const double x = chroma[(i + root) % 12] - mx, y = profile[i] - my;
            sxy += x * y; sxx += x * x; syy += y * y;
        }
        return sxx > 0 && syy > 0 ? sxy / std::sqrt (sxx * syy) : 0.0;
    };

    // The notes say which scale; the bass says which note is home. Relative major/minor (same notes) and
    // keys a fifth apart score almost the same on the profiles, and the bass line settles them.
    double bassSum = 0;
    for (double v : bass) bassSum += v;
    double best = -2, second = -2, bestProfile = 0;
    for (int r = 0; r < 12; ++r)
        for (int m = 0; m < 2; ++m)
        {
            const double profile = pearson (m == 0 ? major : minor, r);
            const double s = profile + (bassSum > 0 ? 0.5 * bass[r] / bassSum : 0.0);
            if (s > best) { second = best; result.runnerUp = result.key; best = s; bestProfile = profile; result.key = { r, m == 1 }; }
            else if (s > second) { second = s; result.runnerUp = { r, m == 1 }; }
        }
    result.confidence = juce::jmax (0.0, bestProfile);
    if (bestProfile < 0.05) result.key = {};   // no tonal content at all (pure drums); below ~0.45 the UI marks it unsure
    return result;
}

juce::AudioBuffer<float> changeTempo (const juce::AudioBuffer<float>& in, double sr, double fromBpm, double toBpm, bool keepPitch,
                                      double semitones, bool keepFormants)
{
    const int ch = in.getNumChannels(), n = in.getNumSamples();
    if (fromBpm <= 0 || toBpm <= 0 || n == 0) return in;
    const double lengthRatio = fromBpm / toBpm;
    const int outLen = juce::jmax (1, (int) std::llround (n * lengthRatio));
    juce::AudioBuffer<float> out (ch, outLen);
    out.clear();
    const bool shift = keepPitch && std::abs (semitones) > 1.0e-6;
    if (std::abs (lengthRatio - 1.0) < 1.0e-6 && ! shift) { out.makeCopyOf (in); return out; }

    if (keepPitch)
    {
        signalsmith::stretch::SignalsmithStretch<float> stretch;
        stretch.presetDefault (ch, (float) sr);
        if (shift)
        {
            stretch.setTransposeSemitones ((float) semitones, (float) (8000.0 / sr));
            if (keepFormants) stretch.setFormantFactor (1.0f, true);   // voices keep their natural tone
        }
        auto inputs = in.getArrayOfReadPointers();
        auto outputs = out.getArrayOfWritePointers();
        if (stretch.exact (inputs, n, outputs, outLen)) return out;
        // too short for the stretcher: fall through to resampling
    }

    // Turntable mode (or a very short clip): resample, so pitch follows the speed.
    const double speed = 1.0 / lengthRatio;
    for (int c = 0; c < ch; ++c)
    {
        std::vector<float> padded ((size_t) n + 64, 0.0f);
        std::copy (in.getReadPointer (c), in.getReadPointer (c) + n, padded.begin());
        juce::WindowedSincInterpolator interp;
        interp.process (speed, padded.data(), out.getWritePointer (c), outLen);
    }
    return out;
}

bool writeWav (const juce::File& f, const juce::AudioBuffer<float>& b, double sr, juce::String& error)
{
    f.getParentDirectory().createDirectory();
    auto tmp = f.getSiblingFile (f.getFileNameWithoutExtension() + ".tmp.wav");
    tmp.deleteFile();
    {
        std::unique_ptr<juce::FileOutputStream> stream (tmp.createOutputStream());
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> w;
        if (stream != nullptr) w.reset (wav.createWriterFor (stream.get(), sr, (unsigned) b.getNumChannels(), 24, {}, 0));
        if (w == nullptr) { error = ac::trf ("Can't write %1", f.getFullPathName()); return false; }
        stream.release();
        if (! w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples())) { error = ac::trf ("Write failed: %1", f.getFullPathName()); return false; }
    }
    if (! tmp.moveFileTo (f)) { error = ac::trf ("Can't replace %1 (is it open in another program?)", f.getFullPathName()); tmp.deleteFile(); return false; }
    return true;
}

juce::String formatBpm (double bpm)
{
    return std::abs (bpm - std::round (bpm)) < 0.005 ? juce::String ((int) std::round (bpm)) : juce::String (bpm, 2).trimCharactersAtEnd ("0");
}

juce::File outputFileFor (const juce::File& source, double bpm, const juce::File& folder, const Key& key, const juce::String& extraTag)
{
    auto name = source.getFileNameWithoutExtension();
    // Re-exporting an export: replace the old "(96 BPM, A minor)" tag instead of stacking them, but keep
    // what this export doesn't change (re-keying a "(96 BPM)" file gives "(96 BPM, F# minor)").
    juce::String oldBpmTag;
    if (name.endsWith (")") && name.containsChar ('('))
    {
        const auto old = name.fromLastOccurrenceOf (" (", false, false).dropLastCharacters (1);
        bool ours = false;
        juce::StringArray parts;
        parts.addTokens (old, ",", {});
        parts.trim();
        for (auto& p : parts)
        {
            if (p.endsWith (" BPM")) { oldBpmTag = p; ours = true; }
            else if (p.endsWith (" major") || p.endsWith (" minor") || p.endsWith (" st") || p == "copy") ours = true;
        }
        if (ours) name = name.upToLastOccurrenceOf (" (", false, false);
        else oldBpmTag = {};
    }
    juce::StringArray tags;
    if (bpm > 0) tags.add (formatBpm (bpm) + " BPM");
    else if (oldBpmTag.isNotEmpty()) tags.add (oldBpmTag);
    if (key.valid()) tags.add (key.name());
    if (extraTag.isNotEmpty()) tags.add (extraTag);
    if (tags.isEmpty()) tags.add ("copy");
    // only drop what Windows forbids (JUCE's createLegalFileName would also eat the # of "C# minor")
    auto fileName = (name + " (" + tags.joinIntoString (", ") + ").wav").removeCharacters ("<>:\"/\\|?*");
    return folder.getChildFile (fileName.trim());
}
} // namespace tempo

namespace tempo
{
juce::String formatSemitones (double s)
{
    const bool whole = std::abs (s - std::round (s)) < 1.0e-6;
    return (s > 0 ? "+" : "") + (whole ? juce::String ((int) std::round (s)) : juce::String (s, 1)) + " st";
}
}
