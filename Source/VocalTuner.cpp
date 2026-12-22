#include "VocalTuner.h"
#include <juce_dsp/juce_dsp.h>
#include <signalsmith-stretch/signalsmith-stretch.h>

namespace tuner
{
PitchTrack analysePitch (const AudioClip& clip)
{
    PitchTrack pt;
    pt.clipStart = clip.start;
    const double sr = clip.sampleRate;
    const int n = clip.audio.getNumSamples();
    std::vector<float> x ((size_t) n, 0.0f);
    for (int c = 0; c < clip.audio.getNumChannels(); ++c)
        juce::FloatVectorOperations::addWithMultiply (x.data(), clip.audio.getReadPointer (c), 1.0f / (float) clip.audio.getNumChannels(), n);

    // YIN: cumulative-mean-normalised difference, computed with an FFT autocorrelation
    const int W = sr > 60000 ? 4096 : 2048;          // window (>= 2 periods of 60 Hz)
    const int hop = (int) std::round (sr * 0.01);
    pt.hop = hop / sr;
    const int tauMin = (int) (sr / 1100.0), tauMax = juce::jmin (W / 2, (int) (sr / 60.0));
    const int order = (int) std::ceil (std::log2 (2.0 * W));
    juce::dsp::FFT fft (order);
    const int N = 1 << order;
    std::vector<float> buf ((size_t) N * 2), d ((size_t) tauMax + 1), cmnd ((size_t) tauMax + 1);
    std::vector<double> sq ((size_t) n + 1, 0.0);
    for (int i = 0; i < n; ++i) sq[(size_t) i + 1] = sq[(size_t) i] + (double) x[(size_t) i] * x[(size_t) i];

    std::vector<float> rmsDb;
    for (int start = 0; start + W <= n; start += hop)
    {
        // autocorrelation r(tau) of the window
        std::fill (buf.begin(), buf.end(), 0.0f);
        for (int i = 0; i < W; ++i) buf[(size_t) i] = x[(size_t) (start + i)];
        fft.performRealOnlyForwardTransform (buf.data());
        for (int k = 0; k <= N / 2; ++k)
        {
            const float re = buf[(size_t) 2 * k], im = buf[(size_t) 2 * k + 1];
            buf[(size_t) 2 * k] = re * re + im * im;
            buf[(size_t) 2 * k + 1] = 0.0f;
        }
        fft.performRealOnlyInverseTransform (buf.data());
        const int L = W - tauMax;   // compare the first L samples with the window shifted by tau
        const double e0 = sq[(size_t) (start + L)] - sq[(size_t) start];
        d[0] = 0;
        double running = 0;
        int best = -1;
        float bestVal = 1.0f;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            const double e1 = sq[(size_t) (start + tau + L)] - sq[(size_t) (start + tau)];
            // approximate: r over the full window stands in for the L-sample cross term
            const double r = buf[(size_t) tau] * (double) L / (double) W;
            d[(size_t) tau] = (float) juce::jmax (0.0, e0 + e1 - 2.0 * r);
            running += d[(size_t) tau];
            cmnd[(size_t) tau] = running > 0 ? (float) (d[(size_t) tau] * tau / running) : 1.0f;
        }
        for (int tau = tauMin; tau < tauMax; ++tau)
            if (cmnd[(size_t) tau] < 0.15f)
            {
                while (tau + 1 < tauMax && cmnd[(size_t) tau + 1] < cmnd[(size_t) tau]) ++tau;
                best = tau;
                bestVal = cmnd[(size_t) tau];
                break;
            }
        const double energy = (sq[(size_t) (start + W)] - sq[(size_t) start]) / W;
        rmsDb.push_back ((float) (10.0 * std::log10 (energy + 1.0e-12)));
        float midi = 0;
        if (best > 0)
        {
            // parabolic interpolation around the dip
            const float a = cmnd[(size_t) best - 1], b = cmnd[(size_t) best], c = cmnd[(size_t) juce::jmin (best + 1, tauMax)];
            const float den = a - 2 * b + c;
            const float tauF = best + (std::abs (den) > 1.0e-9f ? 0.5f * (a - c) / den : 0.0f);
            const double f0 = sr / tauF;
            if (f0 > 60 && f0 < 1100 && bestVal < 0.2f) midi = (float) (69.0 + 12.0 * std::log2 (f0 / 440.0));
        }
        pt.midi.push_back (midi);
    }

    // silence gate, then a 5-frame median to remove single-frame octave slips
    const float top = rmsDb.empty() ? 0.0f : *std::max_element (rmsDb.begin(), rmsDb.end());
    for (size_t i = 0; i < pt.midi.size(); ++i)
        if (rmsDb[i] < top - 45.0f) pt.midi[i] = 0;
    auto raw = pt.midi;
    for (size_t i = 2; i + 2 < raw.size(); ++i)
    {
        if (raw[i] <= 0) continue;
        float w[5];
        int k = 0;
        for (size_t j = i - 2; j <= i + 2; ++j) if (raw[j] > 0) w[k++] = raw[j];
        std::sort (w, w + k);
        pt.midi[i] = w[k / 2];
    }

    // sung notes: a note ends at silence or when the pitch moves > 0.7 semitone for 30 ms
    const size_t F = pt.midi.size();
    size_t i = 0;
    while (i < F)
    {
        if (pt.midi[i] <= 0) { ++i; continue; }
        size_t j = i;
        std::vector<float> cur { pt.midi[i] };
        while (j + 1 < F && pt.midi[j + 1] > 0)
        {
            std::vector<float> tail (cur.end() - (long) juce::jmin<size_t> (6, cur.size()), cur.end());
            std::sort (tail.begin(), tail.end());
            const float ref = tail[tail.size() / 2];
            bool jump = std::abs (pt.midi[j + 1] - ref) > 0.7f;
            for (size_t k = 2; jump && k <= 3; ++k) jump = j + k < F && std::abs (pt.midi[j + k] - ref) > 0.7f;
            if (jump) break;
            cur.push_back (pt.midi[++j]);
        }
        if ((j - i + 1) * pt.hop >= 0.06)
        {
            std::vector<float> body (cur.begin() + (cur.size() > 8 ? 3 : 0), cur.end());
            std::sort (body.begin(), body.end());
            pt.notes.push_back ({ pt.timeOf (i), pt.timeOf (j + 1), body[body.size() / 2] });
        }
        i = j + 1;
    }
    return pt;
}

int melodyTarget (const SungNote& s, const std::vector<NoteEvent>& melody)
{
    const double mid = 0.5 * (s.start + s.end);
    int best = -1;
    double bestOverlap = 0;
    for (auto& m : melody)
    {
        if (m.start > s.end) break;
        const double ov = juce::jmin (m.end, s.end) - juce::jmax (m.start, s.start);
        if (ov > bestOverlap || (best < 0 && m.start <= mid && m.end >= mid)) { bestOverlap = ov; best = m.note; }
    }
    if (best < 0) return -1;
    // the singer may sing the line an octave up or down from the guide: aim within their octave
    return best + 12 * (int) std::round ((s.pitch - best) / 12.0f);
}

int scaleTarget (float pitch, int keyRoot, bool minor)
{
    if (keyRoot < 0) return (int) std::round (pitch);
    static const int maj[7] = { 0, 2, 4, 5, 7, 9, 11 }, mnr[7] = { 0, 2, 3, 5, 7, 8, 10 };
    const int* sc = minor ? mnr : maj;
    int best = (int) std::round (pitch);
    float bestD = 99;
    for (int n = (int) std::floor (pitch) - 2; n <= (int) std::ceil (pitch) + 2; ++n)
    {
        const int pc = ((n - keyRoot) % 12 + 12) % 12;
        bool in = false;
        for (int k = 0; k < 7; ++k) in |= sc[k] == pc;
        if (in && std::abs (pitch - n) < bestD) { bestD = std::abs (pitch - n); best = n; }
    }
    return best;
}

std::vector<float> correctionCurve (const PitchTrack& pt, const TuneSettings& ts, const std::function<int (size_t, const SungNote&)>& target)
{
    const size_t F = pt.midi.size();
    std::vector<float> want (F, 0.0f);
    for (size_t k = 0; k < pt.notes.size(); ++k)
    {
        const auto& s = pt.notes[k];
        const auto ov = ts.overrides.find ((int) k);
        const int t = ov != ts.overrides.end() ? ov->second : target (k, s);
        if (t < 0) continue;
        const float centre = (float) t - s.pitch;   // move the note's centre onto the target...
        const size_t a = (size_t) juce::jmax (0.0, (s.start - pt.clipStart) / pt.hop);
        const size_t b = juce::jmin (F, (size_t) ((s.end - pt.clipStart) / pt.hop));
        for (size_t f = a; f < b; ++f)
        {
            // ...and even out drift / vibrato inside it by `flatten` (at most a semitone either way)
            const float inner = pt.midi[f] > 0 ? juce::jlimit (-1.0f, 1.0f, s.pitch - pt.midi[f]) : 0.0f;
            want[f] = ts.amount * centre + ts.flatten * inner;
        }
    }
    // retune speed: glide into each correction instead of jumping (0 = hard, robotic)
    std::vector<float> out (F, 0.0f);
    const float coef = ts.speed <= 0.002f ? 1.0f : 1.0f - std::exp (-(float) pt.hop / ts.speed);
    float y = 0;
    for (size_t f = 0; f < F; ++f)
    {
        // hold the shift through short unvoiced gaps (consonants), so they aren't pitch-jumped
        const float w = pt.midi[f] > 0 ? want[f] : y;
        y += coef * (w - y);
        out[f] = y;
    }
    return out;
}

float correctedPitch (const PitchTrack& pt, const std::vector<float>& curve, const SungNote& s)
{
    const size_t a = (size_t) juce::jmax (0.0, (s.start - pt.clipStart) / pt.hop);
    const size_t b = juce::jmin (curve.size(), (size_t) ((s.end - pt.clipStart) / pt.hop));
    if (b <= a) return s.pitch;
    std::vector<float> v;
    for (size_t f = a; f < b; ++f) if (pt.midi[f] > 0) v.push_back (pt.midi[f] + curve[f]);
    if (v.empty()) return s.pitch;
    std::sort (v.begin(), v.end());
    return v[v.size() / 2];
}

ClipPtr renderTuned (const AudioClip& clip, const PitchTrack& pt, const std::vector<float>& curve, bool formants, std::atomic<float>* progress)
{
    const int ch = clip.audio.getNumChannels(), n = clip.audio.getNumSamples();
    const double sr = clip.sampleRate;
    signalsmith::stretch::SignalsmithStretch<float> st;
    st.presetDefault (ch, (float) sr);
    const int latency = st.inputLatency() + st.outputLatency();
    const int block = juce::jmax (64, (int) std::round (pt.hop * sr));
    const int total = n + latency;

    auto out = std::make_shared<AudioClip>();
    out->sampleRate = sr;
    out->start = clip.start;
    out->audio.setSize (ch, n);
    out->audio.clear();

    juce::AudioBuffer<float> inBlock (ch, block), outBlock (ch, block);
    float lastShift = 1.0e9f;
    for (int pos = 0; pos < total; pos += block)
    {
        const int len = juce::jmin (block, total - pos);
        inBlock.clear();
        for (int c = 0; c < ch; ++c)
            if (pos < n) inBlock.copyFrom (c, 0, clip.audio, c, pos, juce::jmin (len, n - pos));
        // the shift for the audio entering now (the stretcher delays it by `latency`)
        const size_t f = juce::jmin (curve.empty() ? 0 : curve.size() - 1, (size_t) (pos / sr / pt.hop));
        const float shift = curve.empty() ? 0.0f : curve[f];
        if (std::abs (shift - lastShift) > 0.002f)
        {
            st.setTransposeSemitones (shift, (float) (8000.0 / sr));
            if (formants) st.setFormantFactor (1.0f, true);
            lastShift = shift;
        }
        // Formant preservation needs the voice's fundamental. Its own guess can lock onto a harmonic
        // (then the note isn't corrected); the pitch track already knows it, so pass it in.
        if (formants && f < pt.midi.size() && pt.midi[f] > 0)
            st.setFormantBase ((float) (440.0 * std::pow (2.0, (pt.midi[f] - 69.0) / 12.0) / sr));
        auto ins = inBlock.getArrayOfReadPointers();
        auto outs = outBlock.getArrayOfWritePointers();
        st.process (ins, len, outs, len);
        const int dst = pos - latency;
        for (int c = 0; c < ch; ++c)
        {
            const int from = juce::jmax (0, -dst), to = juce::jmin (len, n - dst);
            if (to > from) out->audio.copyFrom (c, dst + from, outBlock, c, from, to - from);
        }
        if (progress != nullptr) *progress = (float) pos / (float) total;
    }
    if (progress != nullptr) *progress = 1.0f;
    return out;
}
} // namespace tuner
