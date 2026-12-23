// Checks what AlienCovers promises, through the real processor, on a COPY of an analysed project.
//   AlienCoversClaimCheck stems|edit|record|export|vst|lang <projectCopy> <workDir>
//   AlienCoversClaimCheck truth <workDir> [drum kit name]     writes a test song with a known tempo, key and notes
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include "../Source/TempoTools.h"
#include "../Source/VocalTuner.h"
#include <iostream>

static int failures = 0;
static void check (bool ok, const juce::String& what, const juce::String& detail = {})
{
    std::cout << (ok ? "PASS  " : "FAIL  ") << what << (detail.isNotEmpty() ? "   [" + detail + "]" : juce::String()) << std::endl;
    if (! ok) ++failures;
}
using Vec = std::vector<float>;
constexpr double SR = 44100;

static void setParam (AlienCoversProcessor& p, const char* id, float v)
{
    auto* q = p.params.getParameter (id);
    q->setValueNotifyingHost (q->convertTo0to1 (v));
}
static void prepare (AlienCoversProcessor& p)
{
    p.enableAllBuses();
    p.setRateAndBufferSizeDetails (SR, 512);
    p.prepareToPlay (SR, 512);
}
// Plays from songTime and returns the mono output.
static Vec play (AlienCoversProcessor& p, double songTime, double seconds, bool stopAfter = true)
{
    juce::AudioBuffer<float> b (juce::jmax (2, p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()), 512);
    juce::MidiBuffer m;
    p.seek (songTime);
    p.play();
    Vec out;
    for (int n = (int) (seconds * SR / 512); --n >= 0;)
    {
        b.clear(); m.clear();
        p.processBlock (b, m);
        for (int i = 0; i < 512; ++i) out.push_back (0.5f * (b.getSample (0, i) + b.getSample (1, i)));
    }
    if (stopAfter) { p.stop(); b.clear(); m.clear(); for (int i = 0; i < 100; ++i) { p.processBlock (b, m); b.clear(); } }
    return out;
}
static double rms (const Vec& v, size_t from = 0, size_t to = (size_t) -1)
{
    double s = 0; to = juce::jmin (to, v.size());
    for (size_t i = from; i < to; ++i) s += v[i] * v[i];
    return std::sqrt (s / (double) juce::jmax ((size_t) 1, to - from));
}
// onset strength every 5 ms, read at `rate` x real time
static std::vector<double> onsets (const Vec& v, double rate, size_t frames)
{
    std::vector<double> e, o;
    for (size_t f = 0; f < frames + 1; ++f)
    {
        const size_t a = (size_t) (f * 0.005 * rate * SR), w = (size_t) (0.012 * rate * SR);
        e.push_back (std::log10 (1.0e-4 + rms (v, juce::jmin (a, v.size()), juce::jmin (a + w, v.size()))));
    }
    for (size_t f = 0; f < frames; ++f) o.push_back (juce::jmax (0.0, e[f + 1] - e[f]));
    return o;
}
static double corr (const std::vector<double>& a, const std::vector<double>& b, int lag)
{
    double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0; int n = 0;
    for (int i = 0; i < (int) a.size(); ++i)
        if (i + lag >= 0 && i + lag < (int) b.size()) { const double x = a[(size_t) i], y = b[(size_t) (i + lag)]; sa += x; sb += y; saa += x * x; sbb += y * y; sab += x * y; ++n; }
    const double d = std::sqrt ((saa - sa * sa / n) * (sbb - sb * sb / n));
    return d > 0 ? (sab - sa * sb / n) / d : 0;
}
struct Align { double ms, c; };
static Align align (const std::vector<double>& ref, const std::vector<double>& x)
{
    Align best { 0, -1 };
    for (int lag = -60; lag <= 60; ++lag) if (const double c = corr (ref, x, lag); c > best.c) best = { lag * 5.0, c };
    return best;
}
static std::array<double, 12> chroma (const Vec& v)
{
    juce::dsp::FFT fft (14);
    const int N = 1 << 14;
    std::array<double, 12> c {};
    Vec buf ((size_t) N * 2);
    for (size_t p = 0; p + N <= v.size(); p += N / 2)
    {
        std::fill (buf.begin(), buf.end(), 0.0f);
        for (int i = 0; i < N; ++i) buf[(size_t) i] = v[p + (size_t) i] * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / N));
        fft.performFrequencyOnlyForwardTransform (buf.data());
        for (int k = 1; k < N / 2; ++k)
        {
            const double f = k * SR / N;
            if (f < 110 || f > 1800) continue;
            const double midi = 69 + 12 * std::log2 (f / 440.0);
            if (std::abs (midi - std::round (midi)) < 0.3) c[(size_t) (((int) std::round (midi) % 12 + 12) % 12)] += buf[(size_t) k];
        }
    }
    return c;
}
static int rotation (const std::array<double, 12>& a, const std::array<double, 12>& b)   // semitones from a to b
{
    double best = -1; int r = 0;
    double ma = 0, mb = 0; for (int i = 0; i < 12; ++i) { ma += a[(size_t) i] / 12; mb += b[(size_t) i] / 12; }
    for (int s = 0; s < 12; ++s)
    {
        double d = 0;
        for (int i = 0; i < 12; ++i) d += (a[(size_t) i] - ma) * (b[(size_t) ((i + s) % 12)] - mb);
        if (s == 0 || d > best) { best = d; r = s; }
    }
    return r > 6 ? r - 12 : r;
}
static juce::String num (double v, int dp = 2) { return dp == 0 ? juce::String (juce::roundToInt (v)) : juce::String (v, dp); }

static void testStems (AlienCoversProcessor& p)
{
    auto s = p.getSong();
    int stems = 0, midi = 0; juce::StringArray names;
    for (auto& t : s->tracks) { names.add (t->name + (t->isAudio ? "(audio)" : "(" + juce::String ((int) t->notes.size()) + " notes)")); stems += t->isStem() && t->clip != nullptr; midi += ! t->isAudio && ! t->notes.empty(); }
    std::cout << names.joinIntoString (", ") << std::endl;
    check (s->bpm > 40 && s->key.isNotEmpty(), "BPM and key were read", num (s->bpm, 1) + " BPM, " + s->key);
    check (stems >= 4, "stems are loaded as tracks", juce::String (stems));
    check (midi >= 4, "MIDI version exists", juce::String (midi) + " MIDI tracks");
    bool allMuted = true; for (auto& t : s->tracks) if (t->isStem()) allMuted = allMuted && t->mute.load();
    check (allMuted, "stems start muted under the MIDI version");

    const double at = s->timeAtBeat (200), len = 16;   // the whole band plays here
    p.setStemsAudible (true);
    const auto base = play (p, at, len);
    // the stems add up to the original recording
    juce::AudioBuffer<float> mix; double msr = SR; juce::String err;
    tempo::loadAudio (s->folder.getChildFile ("mix.wav"), mix, msr, err);
    Vec orig; for (int i = 0; i < (int) (len * SR); ++i) { const int k = (int) (at * SR) + i; orig.push_back (k < mix.getNumSamples() ? 0.5f * (mix.getSample (0, k) + mix.getSample (mix.getNumChannels() - 1, k)) : 0.0f); }
    const auto a0 = align (onsets (orig, 1, 3000), onsets (base, 1, 3000));
    check (std::abs (a0.ms) <= 5 && a0.c > 0.8, "stems play in time with the original", num (a0.ms, 0) + " ms, corr " + num (a0.c));

    const auto c0 = chroma (base);
    for (auto [speed, key] : { std::pair<double, int> { 0.8, 0 }, { 1.25, 0 }, { 1.0, 3 }, { 0.9, -4 } })
    {
        setParam (p, "speed", (float) speed); setParam (p, "transpose", (float) key);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const auto v = play (p, at, len / speed * 0.95);
        const double cpu = (juce::Time::getMillisecondCounterHiRes() - t0) / 10.0 / (len / speed * 0.95);
        const auto al = align (onsets (base, 1, 2900), onsets (v, 1.0 / speed, 2900));
        const int rot = rotation (c0, chroma (v));
        const auto label = "stems at " + num (speed * s->bpm, 0) + " BPM, key " + juce::String (key);
        check (std::abs (al.ms) <= 20 && al.c > 0.4, label + ": in time", num (al.ms, 0) + " ms, corr " + num (al.c));
        check (rot == key, label + ": right pitch", juce::String (rot) + " st, CPU " + num (cpu, 0) + "% of one core");
        check (rms (v) > rms (base) * 0.6 && rms (v) < rms (base) * 1.5, label + ": level kept", num (rms (v) / rms (base)));
    }
    setParam (p, "speed", 1); setParam (p, "transpose", 0);

    // drums are not transposed
    int d = -1; for (int i = 0; i < (int) s->tracks.size(); ++i) if (s->tracks[(size_t) i]->stem == "drums") d = i;
    if (d >= 0)
    {
        s->tracks[(size_t) d]->solo = true;
        const auto d0 = play (p, at, 4); setParam (p, "transpose", 5); const auto d1 = play (p, at, 4); setParam (p, "transpose", 0);
        s->tracks[(size_t) d]->solo = false;
        double diff = 0; for (size_t i = 0; i < d0.size(); ++i) diff = juce::jmax (diff, (double) std::abs (d0[i] - d1[i]));
        check (diff < 0.02 && rms (d0) > 0.001, "drums stem keeps its pitch", "max diff " + num (diff, 4));
    }

    // the MIDI version follows too, and lines up with the stems
    // (drums only: onsets of the full dense mix say little about timing)
    auto soloDrums = [&] (bool stem) { for (auto& t : s->tracks) t->solo = stem ? t->stem == "drums" : (t->isDrums && ! t->isAudio); };
    soloDrums (true);
    const auto ds = play (p, at, len);
    for (auto& t : s->tracks) t->solo = false;
    p.setStemsAudible (false);
    const auto m0 = play (p, at, len);
    check (rms (m0) > 0.01, "MIDI version is audible");
    soloDrums (false);
    const auto md = play (p, at, len);
    const auto am = align (onsets (ds, 1, 3000), onsets (md, 1, 3000));
    check (std::abs (am.ms) <= 25 && am.c > 0.2, "MIDI version lines up with the stems", num (am.ms, 0) + " ms, corr " + num (am.c));
    setParam (p, "speed", 0.8f); setParam (p, "transpose", 3);
    const auto mds = play (p, at, len / 0.8 * 0.95);
    for (auto& t : s->tracks) t->solo = false;
    const auto m1 = play (p, at, len / 0.8 * 0.95);
    std::vector<double> slow;   // read at 0.8 of real time
    slow = onsets (mds, 1.25, 2900);
    const auto a1 = align (onsets (md, 1, 2900), slow);
    check (std::abs (a1.ms) <= 15 && a1.c > 0.5, "MIDI follows TEMPO", num (a1.ms, 0) + " ms, corr " + num (a1.c));
    auto pitched = [&] { for (auto& t : s->tracks) t->solo = ! t->isDrums && ! t->isAudio && t->name != "Vocal Melody"; };
    juce::ignoreUnused (m1);
    pitched();
    const auto k3 = play (p, at, len);
    setParam (p, "speed", 1); setParam (p, "transpose", 0);
    const auto k0 = play (p, at, len);
    for (auto& t : s->tracks) t->solo = false;
    check (rotation (chroma (k0), chroma (k3)) == 3, "MIDI follows KEY", juce::String (rotation (chroma (k0), chroma (k3))) + " st");
}

static int melodic (Song& s) { int best = 0; size_t n = 0; for (int i = 0; i < (int) s.tracks.size(); ++i) { auto& t = *s.tracks[(size_t) i]; if (! t.isAudio && ! t.isDrums && ! t.mute.load() && t.notes.size() > n) { best = i; n = t.notes.size(); } } return best; }

static void testEdit (AlienCoversProcessor& p)
{
    auto s = p.getSong();
    const int k = melodic (*s);
    auto& t = *s->tracks[(size_t) k];
    const double at = s->timeAtBeat (64);
    t.solo = true;
    t.instrument = (int) Instrument::Piano; const auto v0 = play (p, at, 6);
    t.instrument = (int) Instrument::Supersaw; const auto v1 = play (p, at, 6);
    double dot = 0; for (size_t i = 0; i < v0.size(); ++i) dot += v0[i] * v1[i];
    check (rms (v0) > 0.001 && rms (v1) > 0.001 && std::abs (dot) / (rms (v0) * rms (v1) * v0.size()) < 0.8, "swapping the instrument changes the sound");
    t.instrument = (int) Instrument::Piano; t.reverb = 0; const float g = t.gain.load();
    const auto f0 = play (p, at, 4); t.gain = g * 0.5f; const auto f1 = play (p, at, 4); t.gain = g;
    check (std::abs (rms (f1) / rms (f0) - 0.5) < 0.06, "mixer fader", "half gain -> " + num (rms (f1) / rms (f0)));
    t.solo = false; t.mute = true;
    for (auto& o : s->tracks) if (o.get() != &t) o->mute = true;
    check (rms (play (p, at, 2)) < 1.0e-4, "mute silences a track");
    t.mute = false;

    // quantize to the song's own beats
    { auto& v = s->tracks[(size_t) k]->notes; auto twin = v[v.size() / 2]; twin.start += 0.004; twin.velocity = 1.0f; v.insert (v.begin() + (long) (v.size() / 2) + 1, twin); }
    p.quantizeRange (k, 0, s->duration, 0.25, 1.0f);
    {
        bool twins = false; auto& v = s->tracks[(size_t) k]->notes;
        for (size_t i = 1; i < v.size(); ++i) twins |= v[i].note == v[i - 1].note && v[i].start - v[i - 1].start < 0.005;
        check (! twins && ! v.empty(), "QUANTIZE leaves no doubled hits");
    }
    double worst = 0;
    for (auto& n : t.notes) worst = juce::jmax (worst, std::abs (s->beatAt (n.start) * 4 - std::round (s->beatAt (n.start) * 4)));
    check (worst < 0.02, "QUANTIZE snaps to 1/16 of the real beats", "worst " + num (worst, 4) + " of a 16th");
    p.undo();

    // the strength can be turned up and down again, also after saving; CANCEL brings everything back
    {
        auto sorted = [&] { std::vector<std::pair<int, double>> v; for (auto& n : s->tracks[(size_t) k]->notes) v.push_back ({ n.note, n.start }); std::sort (v.begin(), v.end()); return v; };
        auto apart = [] (const auto& x, const auto& y) { double d = x.size() == y.size() ? 0.0 : 99.0; for (size_t i = 0; i < juce::jmin (x.size(), y.size()); ++i) d = juce::jmax (d, std::abs (x[i].second - y[i].second)); return d; };
        { auto v = s->tracks[(size_t) k]->notes; juce::Random r (5); for (auto& n : v) { n.nudge = 0; n.start += 0.02 * r.nextDouble(); } std::sort (v.begin(), v.end(), [] (auto& x, auto& y) { return x.start < y.start; });
          // (repeats of a pitch within one step would be merged, which is right but can't be turned back)
          std::map<int, double> last; std::vector<NoteEvent> far; for (auto& n : v) if (! last.count (n.note) || n.start - last[n.note] > 0.5) { last[n.note] = n.start; far.push_back (n); }
          p.setTrackNotes (k, far); }
        const auto played = sorted();
        p.beginQuantize();
        for (float f : { 0.3f, 1.0f, 0.6f }) p.previewQuantize (k, 0, s->duration + 1, 0.25, f);
        p.endQuantize (false);
        check (apart (played, sorted()) < 1.0e-9, "quantize slider: CANCEL restores every note");
        p.beginQuantize(); p.previewQuantize (k, 0, s->duration + 1, 0.25, 0.8f); p.endQuantize (true);
        const double moved = apart (played, sorted());
        AlienCoversProcessor q; prepare (q); juce::String err;
        const bool loaded = q.loadSongFolder (s->folder, err);
        double back = 99;
        if (loaded)
        {
            q.quantizeRange (k, 0, s->duration + 1, 0.25, 0.0f);
            std::vector<std::pair<int, double>> v; for (auto& n : q.getSong()->tracks[(size_t) k]->notes) v.push_back ({ n.note, n.start }); std::sort (v.begin(), v.end());
            back = v.size() == played.size() ? 0.0 : 99.0;
            for (size_t i = 0; i < juce::jmin (v.size(), played.size()); ++i) back = juce::jmax (back, std::abs (v[i].second - played[i].second));
        }
        check (moved > 0.001 && back < 0.002, "quantize can be turned back down after reopening", "moved " + num (moved * 1000, 1) + " ms, back within " + num (back * 1000, 2) + " ms");
        p.undo(); p.undo();
    }

    // CUT / DUPLICATE keep stems and MIDI together
    p.setStemsAudible (true);
    const double a = s->timeAtBeat (32), b = s->timeAtBeat (48), after = b + 1.0;
    const auto before = play (p, after, 5);
    const size_t notes0 = t.notes.size(); const double dur0 = s->duration;
    p.cutRange (a, b);
    const auto cut = play (p, after - (b - a), 5);
    double diff = 0; for (size_t i = 2000; i < before.size(); ++i) diff = juce::jmax (diff, (double) std::abs (before[i] - cut[i]));
    check (diff < 0.05 && rms (before) > 0.005, "CUT moves the stems with the notes", "max diff " + num (diff, 4));
    check (std::abs (s->duration - (dur0 - (b - a))) < 0.05, "CUT shortens the song");
    p.undo();
    check (t.notes.size() == notes0 && std::abs (s->duration - dur0) < 1.0e-6, "UNDO restores notes and length");
    const auto un = play (p, after, 5); diff = 0; for (size_t i = 2000; i < before.size(); ++i) diff = juce::jmax (diff, (double) std::abs (before[i] - un[i]));
    check (diff < 0.05, "UNDO restores the audio", "max diff " + num (diff, 4));
    const auto src = play (p, a + 0.5, 4);
    p.duplicateRange (a, b);
    const auto dup = play (p, b + 0.5, 4), later = play (p, after + (b - a), 5);
    double d1 = 0, d2 = 0;
    for (size_t i = 2000; i < src.size(); ++i) d1 = juce::jmax (d1, (double) std::abs (src[i] - dup[i]));
    for (size_t i = 2000; i < before.size(); ++i) d2 = juce::jmax (d2, (double) std::abs (before[i] - later[i]));
    check (d1 < 0.05 && d2 < 0.05, "DUPLICATE repeats the audio too", num (d1, 4) + ", " + num (d2, 4));

    // save, reopen, same project
    const int extra = p.addMidiTrack ("My Synth", Instrument::Lead, false);
    p.setTrackNotes (extra, { { 1.0, 1.5, 60, 0.8f }, { 2.0, 2.5, 64, 0.8f } });
    check (p.renameTrack (extra, "Renamed Synth"), "rename a track");
    const double dur1 = s->duration; const auto nTracks = s->tracks.size(); const double beat80 = s->timeAtBeat (80);
    p.saveProject();
    const auto ref = play (p, b + 0.5, 4);
    AlienCoversProcessor q; prepare (q); juce::String err;
    check (q.loadSongFolder (s->folder, err), "project reopens", err);
    auto s2 = q.getSong();
    check (s2->tracks.size() == nTracks && s2->trackIndex ("Renamed Synth") >= 0 && std::abs (s2->duration - dur1) < 1.1, "reopened project has the same tracks and length",
           juce::String ((int) s2->tracks.size()) + "/" + juce::String ((int) nTracks) + ", " + num (s2->duration) + "/" + num (dur1));
    check (std::abs (s2->timeAtBeat (80) - beat80) < 0.01, "reopened project keeps the edited beat grid");
    const auto re = play (q, b + 0.5, 4); diff = 0; for (size_t i = 2000; i < re.size(); ++i) diff = juce::jmax (diff, (double) std::abs (re[i] - ref[i]));
    check (diff < 0.05, "reopened project sounds the same", "max diff " + num (diff, 4));
    q.removeTrack (s2->trackIndex ("Renamed Synth"));
    check (q.getSong()->tracks.size() == nTracks - 1, "delete a track");
}

static void testRecord (AlienCoversProcessor& p)
{
    auto s = p.getSong();
    const int k = p.addMidiTrack ("Keys Take", Instrument::Piano, false);
    auto& t = *s->tracks[(size_t) k];
    p.liveTrack = k;
    p.quantizeRecording = false;
    juce::AudioBuffer<float> b (juce::jmax (2, p.getTotalNumInputChannels()), 512); juce::MidiBuffer m;
    auto run = [&] (double sec, std::function<void (int)> onBlock) { for (int i = 0; i < (int) (sec * SR / 512); ++i) { m.clear(); b.clear(); onBlock (i); p.processBlock (b, m); } };
    p.seek (10.0); p.setRecording (true); p.play();
    // a note every 40 blocks, 20 blocks long, starting 100 samples into its block
    run (3.0, [&] (int i) { if (i % 40 == 10) m.addEvent (juce::MidiMessage::noteOn (1, 60 + i / 40, 0.8f), 100); if (i % 40 == 30) m.addEvent (juce::MidiMessage::noteOff (1, 60 + i / 40), 100); });
    p.setRecording (false); p.stop();
    double err = 0, lerr = 0; int n = 0;
    for (auto& ev : t.notes) { const int i = (ev.note - 60) * 40 + 10; err = juce::jmax (err, std::abs (ev.start - (10.0 + (i * 512 + 100) / SR))); if (i < 240) lerr = juce::jmax (lerr, std::abs (ev.end - ev.start - 20 * 512 / SR)); ++n; }
    check (n == 6 || n == 7, "MIDI keyboard records onto the selected track", juce::String (n) + " notes");
    check (n > 0 && err < 0.003 && lerr < 0.003, "recorded notes land where they were played", num (err * 1000, 2) + " ms, length " + num (lerr * 1000, 2) + " ms");
    p.undo();
    check (t.notes.empty(), "UNDO removes the recording");

    // slowed down to practise: positions are still song positions
    setParam (p, "speed", 0.5f);
    p.seek (10.0); p.setRecording (true); p.play();
    run (1.0, [&] (int i) { if (i == 40) m.addEvent (juce::MidiMessage::noteOn (1, 70, 0.8f), 0); if (i == 60) m.addEvent (juce::MidiMessage::noteOff (1, 70), 0); });
    p.setRecording (false); p.stop();
    check (t.notes.size() == 1 && std::abs (t.notes[0].start - (10.0 + 40 * 512 / SR * 0.5)) < 0.003, "recording at half tempo lands right");
    setParam (p, "speed", 1);

    // on-screen keys, with quantize; pads
    p.setTrackNotes (k, {});
    p.quantizeRecording = true;
    p.seek (s->timeAtBeat (40)); p.setRecording (true); p.play();
    run (1.5, [&] (int i) { if (i == 30) p.playKey (65, 0.7f); if (i == 50) p.playKey (65, 0); if (i == 60) p.padHit (36, 0.9f); if (i % 8 == 0) p.drainRecordedNotes(); });
    p.setRecording (false); p.stop();
    check (p.recordedNotes.load() == 2, "the note counter counts keys and pads", juce::String (p.recordedNotes.load()));
    const bool one = t.notes.size() == 1;
    const double q = one ? s->beatAt (t.notes[0].start) * 4 : 0.5;
    check (one && std::abs (q - std::round (q)) < 0.02, "on-screen keys record, quantized", juce::String ((int) t.notes.size()) + " notes");
    const int pad = p.padTrackForNote (36);
    check (pad >= 0 && ! s->tracks[(size_t) pad]->notes.empty(), "drum pads record");

    // every pad of every kit makes a sound: stopped, in HEAR: STEMS, next to a soloed track, and after its track was deleted
    {
        auto hit = [&] (int note)
        {
            juce::AudioBuffer<float> b (juce::jmax (2, p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()), 512); juce::MidiBuffer mm; double top = 0;
            for (int i = 0; i < 260; ++i) { b.clear(); p.processBlock (b, mm); }
            p.padHit (note, 0.9f);
            for (int i = 0; i < 40; ++i) { b.clear(); p.processBlock (b, mm); top = juce::jmax (top, (double) b.getMagnitude (0, 0, 512)); }
            return top;
        };
        const int notes[] = { 65, 66, 45, 49, 63, 64, 60, 56, 42, 46, 74, 82, 36, 38, 39, 37 };
        double quietest = 9; juce::String which;
        for (auto kit : { Instrument::DrumKit, Instrument::Kit808, Instrument::KitDembow, Instrument::KitEdm })
        {
            for (auto& tr : s->tracks) if (tr->name.startsWith ("Pad ")) tr->instrument = (int) kit;
            for (int n : notes) if (const double v = hit (n); v < quietest) { quietest = v; which = instrumentNames()[(int) kit] + " " + juce::String (n); }
        }
        check (quietest > 0.02, "all 16 pads sound on all 4 kits", "quietest " + num (quietest, 3) + " (" + which + ")");
        for (auto& tr : s->tracks) if (tr->name.startsWith ("Pad ")) tr->instrument = (int) Instrument::DrumKit;
        const double normal = hit (38);
        p.setStemsAudible (true);
        const double stems = hit (38);
        p.setStemsAudible (false);
        s->tracks[(size_t) k]->solo = true;
        const double soloed = hit (38);
        s->tracks[(size_t) k]->solo = false;
        p.removeTrack (s->trackIndex ("Pad Snare"));
        const double again = hit (38);
        check (stems > normal * 0.6 && stems < normal * 1.6 && soloed > normal * 0.6 && again > normal * 0.6, "pads are heard when muted by HEAR: STEMS, next to a solo, and after a deleted pad track",
               num (normal, 3) + " / " + num (stems, 3) + " / " + num (soloed, 3) + " / " + num (again, 3));
    }

    // loop: a note held over the loop end stays inside it
    p.setTrackNotes (k, {});
    p.quantizeRecording = false;
    p.loopStart = 20.0; p.loopEnd = 21.0; p.loopEnabled = true;
    p.seek (20.0); p.setRecording (true); p.play();
    run (1.6, [&] (int i) { if (i == 70) m.addEvent (juce::MidiMessage::noteOn (1, 62, 0.8f), 0); if (i == 100) m.addEvent (juce::MidiMessage::noteOff (1, 62), 0); });
    p.setRecording (false); p.stop(); p.loopEnabled = false;
    check (t.notes.size() == 1 && t.notes[0].end <= 21.01 && t.notes[0].start < 21.0, "recording across a loop end", t.notes.empty() ? "no note" : num (t.notes[0].start) + "-" + num (t.notes[0].end));

    // a vocal take, sung with the song slowed and transposed, fits the original tempo and key
    if (p.getTotalNumInputChannels() == 0) { check (false, "audio input available"); return; }
    auto tone = [] (double f, juce::int64 n) { double x = 0; for (int h = 1; h <= 8; ++h) x += std::sin (juce::MathConstants<double>::twoPi * f * h * n / SR) / h; return (float) (0.25 * x); };   // voice-like
    const int v = p.addAudioTrack ("Take");
    for (auto [speed, key] : { std::pair<double, int> { 1.0, 0 }, { 0.8, -2 } })
    {
        setParam (p, "speed", (float) speed); setParam (p, "transpose", (float) key);
        p.stop(); run (0.1, [] (int) {});
        p.seek (30.0); run (0.05, [] (int) {});
        juce::String e;
        check (p.startTakeRecording (v, e), "take recording starts", e);
        juce::int64 n0 = 0;
        const double f = 440 * std::pow (2.0, key / 12.0);   // what a singer following the shifted song would sing
        for (int i = 0; i < (int) (4.0 * SR / 512); ++i)
        {
            m.clear();
            for (int j = 0; j < 512; ++j, ++n0) for (int c = 0; c < b.getNumChannels(); ++c) b.setSample (c, j, n0 > SR ? tone (f, n0) : 0.0f);
            p.processBlock (b, m);
            if (i % 40 == 0) juce::Thread::sleep (5);
        }
        p.stopTakeRecording();
        auto c = s->tracks[(size_t) v]->clip;
        if (c == nullptr) { check (false, "take landed on its track"); continue; }
        int on = 0; while (on < c->audio.getNumSamples() && std::abs (c->audio.getSample (0, on)) < 0.1f) ++on;
        const double onset = c->start + on / c->sampleRate, want = 30.0 + 1.0 * speed;
        const auto pt = tuner::analysePitch (*c);
        double hz = 0, longest = 0;
        for (auto& sn : pt.notes) if (sn.end - sn.start > longest) { longest = sn.end - sn.start; hz = 440 * std::pow (2.0, (sn.pitch - 69) / 12.0); }

        check (std::abs (onset - want) < 0.03, "take lands in time at " + num (speed * 100, 0) + "% tempo", num ((onset - want) * 1000, 1) + " ms");
        check (std::abs (1200 * std::log2 (hz / 440.0)) < 15, "take is in the song's key", num (hz, 1) + " Hz, want 440");
    }
}

static void testExport (AlienCoversProcessor& p, const juce::File& out)
{
    auto s = p.getSong();
    out.deleteRecursively(); out.createDirectory();
    auto wait = [&] { while (p.exportState->running.load()) juce::Thread::sleep (20); };
    using W = AlienCoversProcessor::ExportWhat;
    setParam (p, "speed", 1.25f); setParam (p, "transpose", 2);
    // (one minute is enough to check the files)
    p.cutRange (0, s->timeAtBeat (200));
    p.cutRange (s->timeAtBeat (96), s->duration - 1.0);
    const double want = s->duration / 1.25 + 3.0;
    int stems = 0, cover = 0;
    for (auto& t : s->tracks) { stems += t->isStem() && t->clip != nullptr; cover += ! t->mute.load() && ! t->notes.empty(); }
    check (! p.mixHasOriginalAudio(), "a new cover contains no original audio");
    p.exportAudio (out.getChildFile ("mix.wav"), W::fullMix, [] (bool, juce::String) {}); wait();
    p.exportAudio (out.getChildFile ("tracks"), W::coverStems, [] (bool, juce::String) {}); wait();
    p.exportAudio (out.getChildFile ("stems"), W::originalStems, [] (bool, juce::String) {}); wait();
    juce::String err;
    auto stat = [&] (const juce::File& f) { juce::AudioBuffer<float> b; double r = SR; tempo::loadAudio (f, b, r, err); return std::pair<double, double> { b.getNumSamples() / r, b.getMagnitude (0, b.getNumSamples()) }; };
    const auto m = stat (out.getChildFile ("mix.wav"));
    check (std::abs (m.first - want) < 0.1 && m.second > 0.05 && m.second <= 1.0, "EXPORT SONG", num (m.first) + " s, peak " + num (m.second));
    const auto tr = out.getChildFile ("tracks").findChildFiles (juce::File::findFiles, false, "*.wav"), st = out.getChildFile ("stems").findChildFiles (juce::File::findFiles, false, "*.wav");
    check (tr.size() == cover + 1, "EXPORT STEMS: my tracks", juce::String (tr.size()) + " files for " + juce::String (cover) + " tracks + mix");
    int loud = 0; for (auto& f : st) loud += stat (f).second > 0.01;
    check (st.size() == stems && loud >= stems - 1, "EXPORT STEMS: original stems, although muted", juce::String (st.size()) + " files, " + juce::String (loud) + " with sound");
    check (p.writeMidi (out.getChildFile ("song.mid"), err, true), "EXPORT MIDI", err);
    juce::MidiFile mf; juce::FileInputStream in (out.getChildFile ("song.mid"));
    const bool read = mf.readFrom (in);
    check (read && mf.getNumTracks() >= cover, "MIDI file has the parts", juce::String (mf.getNumTracks()) + " tracks");
    double bpm = 0; for (int i = 0; i < mf.getNumTracks(); ++i) for (auto* e : *mf.getTrack (i)) if (e->message.isTempoMetaEvent()) bpm = 60.0 / e->message.getTempoSecondsPerQuarterNote();
    check (std::abs (bpm - s->bpm * 1.25) < 0.2, "MIDI file carries the new tempo", num (bpm, 1) + " BPM");
}

static void testVst (AlienCoversProcessor& p)
{
    auto s = p.getSong();
    const auto& files = p.pluginHost.installedPlugins (true);
    check (files.size() > 0, "finds the installed VST3 plugins", juce::String (files.size()));
    juce::File span; for (auto& f : files) if (f.getFileName() == "SPAN.vst3") span = f;
    if (span == juce::File()) for (auto& f : files) if (f.getFileName() == "TestGain.vst3") span = f;   // (a plain effect, for computers without SPAN)
    if (span == juce::File()) { std::cout << "SKIP  SPAN isn't installed" << std::endl; return; }
    auto types = p.pluginHost.typesIn (span);
    juce::String err;
    const int k = melodic (*s);
    check (! types.isEmpty() && p.setInsertPlugin (k, 0, types[0], err) && p.setInsertPlugin (-1, 0, types[0], err), "loads a VST3 on a track and on the master", err);
    check (rms (play (p, s->timeAtBeat (64), 3)) > 0.005, "audio passes through it");
    p.saveProject();
    AlienCoversProcessor q; prepare (q);
    q.loadSongFolder (s->folder, err);
    check (q.getInsert (k, 0) != nullptr && q.getInsert (-1, 0) != nullptr, "plugins come back with the project");
}

// A song whose every note is known: 104 BPM, F minor, drums + bass + chords + melody, 24 bars.
static void writeTruth (const juce::File& out, Instrument kit)
{
    AlienCoversProcessor p; prepare (p);
    p.newBeat (104);
    const double beat = 60.0 / 104;
    auto add = [&] (const char* n, Instrument i, bool dr, std::vector<NoteEvent> v, float gain) { const int t = p.addMidiTrack (n, i, dr); p.setTrackNotes (t, std::move (v)); p.getSong()->tracks[(size_t) t]->gain = gain; };
    std::vector<NoteEvent> drums, bass, keys, lead;
    const int roots[] = { 41, 37, 44, 39 };                          // Fm Db Ab Eb
    const int chords[4][3] = { { 60, 65, 68 }, { 61, 65, 68 }, { 60, 63, 68 }, { 58, 63, 67 } };
    const int tune[] = { 72, 75, 77, 75, 73, 72, 68, 70 };
    for (int bar = 0; bar < 24; ++bar)
        for (int q = 0; q < 4; ++q)
        {
            const double t = (bar * 4 + q) * beat;
            drums.push_back ({ t, t + 0.1, q % 2 == 0 ? 36 : 38, 0.95f });
            drums.push_back ({ t, t + 0.05, 42, 0.5f }); drums.push_back ({ t + beat / 2, t + beat / 2 + 0.05, 42, 0.4f });
            bass.push_back ({ t, t + beat * 0.9, roots[bar % 4], 0.85f });
            if (q == 0) for (int c : chords[bar % 4]) keys.push_back ({ t, t + beat * 3.8, c, 0.7f });
            if (bar >= 4) lead.push_back ({ t + (q == 3 ? beat / 2 : 0), t + beat * 0.95, tune[(bar * 4 + q) % 8], 0.8f });
        }
    add ("Drums", kit, true, drums, 0.9f); add ("Bass", Instrument::FingerBass, false, bass, 0.8f);
    add ("Keys", Instrument::Piano, false, keys, 0.6f); add ("Lead", Instrument::Lead, false, lead, 0.5f);
    out.createDirectory();
    p.exportAudio (out.getChildFile ("truth.wav"), AlienCoversProcessor::ExportWhat::fullMix, [] (bool, juce::String) {});
    while (p.exportState->running.load()) juce::Thread::sleep (20);
    p.exportAudio (out.getChildFile ("tracks"), AlienCoversProcessor::ExportWhat::coverStems, [] (bool, juce::String) {});
    while (p.exportState->running.load()) juce::Thread::sleep (20);
    juce::String err; p.writeMidi (out.getChildFile ("truth.mid"), err, true);
    std::cout << "wrote " << out.getFullPathName() << std::endl;
    p.getSong()->folder.deleteRecursively();   // the beat project this test created
}

// Every restyled project in a folder: opens, every part can be heard, nothing clips, all styles about equally loud.
static void testStyles (const juce::File& folder)
{
    for (auto& f : folder.findChildFiles (juce::File::findDirectories, false))
    {
        AlienCoversProcessor p; prepare (p);
        juce::String err;
        if (! p.loadSongFolder (f, err)) { check (false, "style " + f.getFileName(), err); continue; }
        auto s = p.getSong();
        const double from = s->duration * 0.4;
        auto db = [] (double v) { return 20.0 * std::log10 (v + 1.0e-9); };
        const auto mix = play (p, from, 12);
        double peak = 0; for (auto v : mix) peak = juce::jmax (peak, std::abs ((double) v));
        juce::String parts; bool silent = false;
        for (auto& t : s->tracks) if (! t->mute.load())
        {
            t->solo = true;
            const double level = db (rms (play (p, from, 12)));
            t->solo = false;
            const bool plays = std::any_of (t->notes.begin(), t->notes.end(), [&] (const NoteEvent& n) { return n.start > from && n.start < from + 10; });
            silent |= plays && level < -52;
            parts << t->name << " " << (plays ? juce::String (juce::roundToInt (level)) : juce::String ("-")) << ", ";
        }
        const double level = db (rms (mix));
        check (! silent && peak < 1.0 && level > -26 && level < -9, "style " + f.getFileName(), num (level, 1) + " dB, peak " + num (peak, 2) + " | " + parts);
    }
}

// "First Contact": the original track used in the demo video. 100 BPM, A minor, 36 bars, played a little loosely
// so that the QUANTIZE scene has something to tighten.
static void writeDemoSong (const juce::File& out)
{
    AlienCoversProcessor p; prepare (p);
    p.newBeat (100);
    const double st = 60.0 / 100 / 4;   // a 16th
    juce::Random rnd (11);
    const int bars = 36;
    auto add = [&] (const char* n, Instrument i, bool dr, std::vector<NoteEvent> v, float gain, float pan, float space)
    {
        std::sort (v.begin(), v.end(), [] (auto& x, auto& y) { return x.start < y.start; });
        const int t = p.addMidiTrack (n, i, dr); p.setTrackNotes (t, std::move (v));
        auto& tr = *p.getSong()->tracks[(size_t) t]; tr.gain = gain; tr.pan = pan; tr.reverb = space;
    };
    auto put = [&] (std::vector<NoteEvent>& v, int bar, double step, double len, int note, float vel, double loose)
    {
        const double t = juce::jmax (0.0, (bar * 16 + step) * st + (rnd.nextDouble() * 2 - 1) * loose);
        v.push_back ({ t, t + len * st * 0.95, note, juce::jlimit (0.1f, 1.0f, vel + 0.08f * (rnd.nextFloat() - 0.5f)) });
    };
    auto steps = [&] (std::vector<NoteEvent>& v, int bar, const char* s, int note, float vel)
    {
        for (int i = 0; s[i] != 0; ++i) if (s[i] != 46) put (v, bar, i, 1, note, s[i] == 88 ? vel : vel * 0.75f, 0.009);
    };
    const int roots[] = { 33, 29, 36, 40 };                                                  // Am F C Em
    const int chords[4][3] = { { 57, 60, 64 }, { 57, 60, 65 }, { 55, 60, 64 }, { 55, 59, 64 } };
    struct N { double step; double len; int note; };
    const std::vector<N> tune[4] = { { { 0, 3, 76 }, { 3, 3, 72 }, { 6, 2, 74 }, { 8, 6, 76 } },
                                     { { 0, 3, 77 }, { 3, 3, 76 }, { 6, 2, 72 }, { 8, 4, 69 }, { 12, 3, 72 } },
                                     { { 0, 3, 79 }, { 3, 3, 76 }, { 6, 4, 72 }, { 11, 4, 74 } },
                                     { { 0, 3, 74 }, { 3, 3, 71 }, { 6, 2, 71 }, { 8, 6, 67 } } };
    std::vector<NoteEvent> drums, bass, pad, pluck, lead;
    for (int b = 0; b < bars; ++b)
    {
        const bool intro = b < 4, rest = b >= 20 && b < 24, end = b == bars - 1, fill = b % 8 == 3 || b % 8 == 7;
        const auto& c = chords[b % 4];
        for (int n : c) put (pad, b, 0, 15.5, n, 0.6f, 0);
        if (end) { put (drums, b, 0, 2, 36, 0.95f, 0); put (drums, b, 0, 4, 49, 0.8f, 0); put (bass, b, 0, 12, roots[b % 4], 0.9f, 0); continue; }
        for (int i : { 0, 3, 6, 8, 11, 14 }) put (pluck, b, i, 2, c[(i * 5 + b) % 3] + 12, 0.7f, 0.022);
        if (! intro && ! rest)
        {
            steps (drums, b, "X...X...X...X...", 36, 0.95f);
            steps (drums, b, fill ? "...X..X....X..XX" : "...X..X....X..X.", 38, 0.85f);
            steps (drums, b, "x.x.x.x.x.x.x.x.", 42, 0.6f);
            if (b >= 12) steps (drums, b, "..x...x...x...x.", 82, 0.7f);
            for (int i : { 0, 3, 6, 8, 11, 14 }) put (bass, b, i, i == 6 || i == 14 ? 2 : 3, roots[b % 4], 0.85f, 0.010);
        }
        else steps (drums, b, "x...x...x...x...", 42, 0.5f);
        if (b % 8 == 4 && ! intro) put (drums, b, 0, 4, 49, 0.7f, 0);
        if (b >= 8 && ! rest) for (auto& n : tune[b % 4]) put (lead, b, n.step, n.len, n.note, 0.8f, 0.024);
    }
    add ("Drums", Instrument::KitDembow, true, drums, 0.85f, 0, 0.04f); add ("Bass", Instrument::Bass808, false, bass, 0.62f, 0, 0);
    add ("Pad", Instrument::Pad, false, pad, 0.34f, 0, 0.3f); add ("Pluck", Instrument::EdmPluck, false, pluck, 0.62f, 0.25f, 0.2f);
    add ("Lead", Instrument::Lead, false, lead, 0.40f, -0.1f, 0.18f);
    bool ok = false;
    p.exportAudio (out, AlienCoversProcessor::ExportWhat::fullMix, [] (bool, juce::String) {});
    while (p.exportState->running.load()) juce::Thread::sleep (20);
    ok = out.existsAsFile();
    std::cout << (ok ? "wrote " : "FAILED ") << out.getFullPathName() << std::endl;
    p.getSong()->folder.deleteRecursively();   // the beat project this just created
}

// Run with ALIENCOVERS_LANG=fr, as on a French computer.
static void testLanguages (AlienCoversProcessor& p)
{
    namespace lang = ac::lang;
    const auto wait = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
    check (lang::preference() == "auto" && lang::current() == "fr", "follows the computer's language", lang::current());
    check (TRANS ("Drop a song here") == juce::String::fromUTF8 ("D\xc3\xa9posez une chanson ici"), "accents come through", TRANS ("Drop a song here"));

    ac::EditorShell shell (p);
    shell.addToDesktop (0); shell.setVisible (true); wait (300);
    std::function<void (juce::Component&, std::function<void (juce::Component&)>)> each = [&each] (juce::Component& c, std::function<void (juce::Component&)> fn)
    { fn (c); for (auto* k : c.getChildren()) each (*k, fn); };
    // Text that still has another translation was not translated.
    const auto leftovers = [&]
    {
        juce::StringArray left; int seen = 0;
        each (shell, [&] (juce::Component& c)
        {
            juce::StringArray texts;
            if (auto* b = dynamic_cast<juce::Button*> (&c)) texts.add (b->getButtonText());
            if (auto* l = dynamic_cast<juce::Label*> (&c)) texts.add (l->getText());
            if (auto* t = dynamic_cast<juce::TooltipClient*> (&c)) texts.add (t->getTooltip());
            if (auto* b = dynamic_cast<juce::ComboBox*> (&c)) for (int i = 0; i < b->getNumItems(); ++i) texts.add (b->getItemText (i));
            for (auto& t : texts) if (t.isNotEmpty()) { ++seen; if (juce::translate (t) != t) left.addIfNotAlreadyThere (t); }
        });
        return juce::String (left.size()) + " of " + juce::String (seen) + (left.isEmpty() ? "" : ": " + left.joinIntoString (" / "));
    };
    const auto has = [&] (const juce::String& text) { bool yes = false; each (shell, [&] (juce::Component& c) { if (auto* b = dynamic_cast<juce::Button*> (&c)) yes = yes || b->getButtonText() == text; }); return yes; };
    check (has ("FICHIER"), "French buttons"); check (leftovers().startsWith ("0 of"), "nothing left in English (French)", leftovers());

    shell.inner().selectTrack (3);
    shell.inner().openInEditor (3);
    auto* before = &shell.inner();
    lang::setPreference ("es"); wait (400);
    check (&shell.inner() != before && has ("ARCHIVO") && ! has ("FICHIER"), "switches to Spanish while running");
    check (leftovers().startsWith ("0 of"), "nothing left in English (Spanish)", leftovers());
    check (shell.inner().getSelectedTrack() == 3 && shell.inner().viewState().view == 2, "keeps the track and the view");
    check (shell.inner().getWidth() == shell.getWidth() && shell.getWidth() == 1280, "keeps the size");

    p.setRecording (true); before = &shell.inner();
    lang::setPreference ("en"); wait (400);
    check (&shell.inner() == before, "waits while recording");
    p.setRecording (false); p.stop(); wait (400);
    check (&shell.inner() != before && has ("FILE"), "then switches to English");
    for (int i = 0; i < 12; ++i) { lang::setPreference (i % 3 == 0 ? "es" : i % 3 == 1 ? "fr" : "en"); wait (150); }
    check (has ("FILE"), "12 quick changes");

    lang::setPreference ("es");
    check (lang::engineMessage ("Transcribing bass") == "Transcribiendo bass" || lang::engineMessage ("Transcribing Bass") == "Transcribiendo Bajo", "engine progress", lang::engineMessage ("Transcribing Bass"));
    check (lang::engineMessage ("Done: 9 tracks, 120.0 BPM, A minor") == "Listo: 9 pistas, 120.0 BPM, A menor", "engine result", lang::engineMessage ("Done: 9 tracks, 120.0 BPM, A minor"));
    check (lang::engineMessage ("RuntimeError: This project has no stems to read.") == "Este proyecto no tiene stems para leer.", "engine error");
    check (lang::engineMessage ("Something else 100%") == "Something else 100%", "unknown messages stay as they are");
    check (lang::trackLabel ("Bass 2") == "Bajo 2" && lang::trackLabel ("My song 2") == "My song 2", "track names");
    check (ac::trf ("Saved %1", "a %2 %1.wav") == "Guardado: a %2 %1.wav", "a % in a file name");
    for (auto* k : { "C mayor", "C majeur", "C major", "C" }) check (tempo::parseKey (k).valid() && ! tempo::parseKey (k).minor, k);
    for (auto* k : { "A menor", "A mineur", "A minor", "Am" }) check (tempo::parseKey (k).minor, k);
    bool english = false; for (auto& t : p.getSong()->tracks) english = english || t->name == "Bass";
    p.saveProject();
    check (english && p.getSong()->folder.getChildFile ("song.json").loadFileAsString().contains ("\"Bass\""), "projects keep the same names in every language");
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 3) return 2;
    const juce::String part (argv[1]);
    if (part == "language")   // saves a choice, or (without one) shows what the app would use
    {
        ac::lang::initialise();
        if (argc > 2 && juce::String (argv[2]) != "-") ac::lang::setPreference (argv[2]);
        std::cout << ac::lang::preference() << " " << ac::lang::current() << " (computer: " << juce::SystemStats::getDisplayLanguage() << ")" << std::endl;
        return 0;
    }
    if (part == "truth") { writeTruth (juce::File (juce::String (argv[2])), argc > 3 ? instrumentFromName (argv[3], Instrument::DrumKit) : Instrument::DrumKit); return 0; }
    if (part == "demosong") { writeDemoSong (juce::File (juce::String (argv[2]))); return 0; }
    if (part == "render")   // every project in a folder to <name>.wav and <name>.drums.wav: songs of known tempo
    {
        for (auto& f : juce::File (juce::String (argv[2])).findChildFiles (juce::File::findDirectories, false))
        {
            AlienCoversProcessor q; prepare (q); juce::String e;
            if (! q.loadSongFolder (f, e)) continue;
            for (int drums = 0; drums < 2; ++drums)
            {
                if (drums) for (auto& t : q.getSong()->tracks) if (! t->isDrums) t->mute = true;
                q.exportAudio (f.getSiblingFile (f.getFileName() + (drums ? ".drums.wav" : ".wav")), AlienCoversProcessor::ExportWhat::fullMix, [] (bool, juce::String) {});
                while (q.exportState->running.load()) juce::Thread::sleep (10);
            }
        }
        return 0;
    }
    if (part == "styles")
    {
        testStyles (juce::File (juce::String (argv[2])));
        std::cout << (failures == 0 ? "ALL PASSED: styles" : "FAILURES: styles") << std::endl;
        return failures == 0 ? 0 : 1;
    }
    const juce::File project { juce::String (argv[2]) };
    AlienCoversProcessor p; prepare (p);
    juce::String err;
    if (! p.loadSongFolder (project, err)) { std::cout << "FAIL  load: " << err << std::endl; return 1; }
    if (part == "stems") testStems (p);
    if (part == "edit") testEdit (p);
    if (part == "record") testRecord (p);
    if (part == "export") testExport (p, juce::File (juce::String (argv[3])));
    if (part == "vst") testVst (p);
    if (part == "lang") testLanguages (p);
    std::cout << (failures == 0 ? "ALL PASSED: " : "FAILURES: ") << part << " " << failures << std::endl;
    return failures == 0 ? 0 : 1;
}
