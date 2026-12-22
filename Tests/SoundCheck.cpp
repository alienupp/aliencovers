// Renders every built-in instrument (and every pad sound on every kit) through CoverPlayer and
// reports peak / RMS / NaN, writing one WAV per instrument for listening.
//   AlienCoversSoundCheck <outputFolder>
#include "../Source/CoverPlayer.h"
#include "../Source/PluginProcessor.h"
#include "../Source/GenrePresets.h"
#include "../Source/TempoTools.h"
#include "../Source/VocalTuner.h"
#include <iostream>

// A short decaying sine "pluck" as a test sample (stereo, 44.1 kHz, root C4).
static SamplePtr makeTestSample (float freq = 261.63f, double seconds = 0.6)
{
    auto s = std::make_shared<SampleData>();
    const int n = (int) (44100 * seconds);
    s->buffer.setSize (2, n + 1);
    s->buffer.clear();
    for (int i = 0; i < n; ++i)
    {
        const float v = 0.7f * std::sin (juce::MathConstants<float>::twoPi * freq * (float) i / 44100.0f) * std::exp (-4.0f * (float) i / 44100.0f);
        s->buffer.setSample (0, i, v);
        s->buffer.setSample (1, i, v * 0.8f);
    }
    s->sampleRate = 44100;
    s->file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ac_test_sample.wav");
    return s;
}

static bool writeWav (const juce::File& f, const juce::AudioBuffer<float>& b, double sr)
{
    f.deleteFile();
    juce::WavAudioFormat wav;
    if (auto* stream = f.createOutputStream().release())
        if (std::unique_ptr<juce::AudioFormatWriter> w { wav.createWriterFor (stream, sr, (unsigned) b.getNumChannels(), 24, {}, 0) })
            return w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    return false;
}

struct RenderStats { float peak = 0; double rms = 0; bool nan = false; };

static RenderStats render (CoverPlayer& player, double seconds, const CoverPlayer::Settings& settings, int fromSample = 0)
{
    RenderStats st;
    const int total = (int) (seconds * 44100);
    juce::AudioBuffer<float> buf (2, 512);
    double sum = 0;
    int counted = 0;
    for (int pos = 0; pos < total; pos += 512)
    {
        const int n = juce::jmin (512, total - pos);
        player.process (buf, n, true, settings);
        if (pos < fromSample) continue;
        for (int c = 0; c < 2; ++c)
            for (int k = 0; k < n; ++k)
            {
                const float v = buf.getSample (c, k);
                st.nan |= ! std::isfinite (v);
                st.peak = juce::jmax (st.peak, std::abs (v));
                sum += v * v;
                ++counted;
            }
    }
    st.rms = std::sqrt (sum / juce::jmax (1, counted));
    return st;
}

static std::shared_ptr<Song> makeSong (Instrument inst)
{
    auto s = std::make_shared<Song>();
    s->bpm = 100;
    auto t = std::make_unique<Track>();
    t->name = instrumentNames()[(int) inst];
    t->isDrums = isDrumKit (inst);
    t->instrument = (int) inst;
    const double beat = 0.6;
    if (t->isDrums)
    {
        const int notes[] = { 36, 38, 39, 37, 42, 46, 49, 51, 45, 54, 56, 60, 63, 64, 65, 66, 74, 82, 75 };
        double time = 0;
        for (int n : notes) { t->notes.push_back ({ time, time + 0.1, n, 0.9f }); time += beat / 2; }
    }
    else
    {
        // a little line with an overlap (exercises the 808 glide) and a chord
        t->notes = { { 0.0, 0.5, 36, 0.9f }, { 0.4, 1.0, 43, 0.9f }, { 1.2, 1.8, 40, 0.7f },
                     { 2.0, 3.5, 60, 0.8f }, { 2.0, 3.5, 64, 0.8f }, { 2.0, 3.5, 67, 0.8f } };
    }
    if (inst == Instrument::Sampler) t->sample = makeTestSample();
    s->duration = t->notes.back().end + 1.5;
    s->tracks.push_back (std::move (t));
    return s;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    juce::File out (argc > 1 ? juce::String (argv[1]) : juce::File::getCurrentWorkingDirectory().getFullPathName());
    out.createDirectory();

    constexpr double sr = 44100;
    constexpr int block = 512;
    int failures = 0;

    for (int i = 0; i < (int) Instrument::NumInstruments; ++i)
    {
        auto song = makeSong ((Instrument) i);
        CoverPlayer player;
        player.prepare (sr, block);
        player.setSong (song.get());
        CoverPlayer::Settings settings;

        const int total = (int) (song->duration * sr);
        juce::AudioBuffer<float> all (2, total), buf (2, block);
        for (int pos = 0; pos < total; pos += block)
        {
            const int n = juce::jmin (block, total - pos);
            player.process (buf, n, true, settings);
            for (int c = 0; c < 2; ++c) all.copyFrom (c, pos, buf, c, 0, n);
        }

        bool nan = false;
        double sum = 0;
        float peak = 0;
        for (int c = 0; c < 2; ++c)
            for (int k = 0; k < total; ++k)
            {
                const float v = all.getSample (c, k);
                if (! std::isfinite (v)) nan = true;
                peak = juce::jmax (peak, std::abs (v));
                sum += v * v;
            }
        const double rmsDb = juce::Decibels::gainToDecibels (std::sqrt (sum / (2.0 * total)));
        const bool ok = ! nan && peak > 0.01f && peak < 1.0f;
        failures += ok ? 0 : 1;
        std::cout << (ok ? "OK   " : "FAIL ") << juce::String (instrumentNames()[i]).paddedRight (' ', 16)
                  << " peak " << juce::String (peak, 3) << "  rms " << juce::String (rmsDb, 1) << " dB"
                  << (nan ? "  NaN!" : "") << std::endl;

        auto f = out.getChildFile (juce::String (i).paddedLeft ('0', 2) + " " + instrumentNames()[i] + ".wav");
        f.deleteFile();
        juce::WavAudioFormat wav;
        if (auto* stream = f.createOutputStream().release())
            if (std::unique_ptr<juce::AudioFormatWriter> w { wav.createWriterFor (stream, sr, 2, 24, {}, 0) })
                w->writeFromAudioSampleBuffer (all, 0, total);
    }
    auto report = [&failures] (bool ok, const juce::String& what)
    {
        failures += ok ? 0 : 1;
        std::cout << (ok ? "OK   " : "FAIL ") << what << std::endl;
    };

    // --- pad samples: a drum track with a per-note sample plays it instead of the kit ---------
    {
        auto song = std::make_shared<Song>();
        song->bpm = 100;
        auto t = std::make_unique<Track>();
        t->name = "Pad Kick"; t->isDrums = true; t->instrument = (int) Instrument::Sampler;   // Sampler, no track sample
        t->notes = { { 0.0, 0.1, 36, 1.0f }, { 0.5, 0.6, 36, 1.0f } };
        song->duration = 1.5;
        song->tracks.push_back (std::move (t));
        CoverPlayer player; player.prepare (44100, 512); player.setSong (song.get());
        CoverPlayer::Settings st;
        const auto silent = render (player, 1.2, st);
        song->tracks[0]->noteSamples[36] = makeTestSample (80.0f);
        player.seek (0);
        const auto loud = render (player, 1.2, st);
        report (silent.peak < 1.0e-4f && loud.peak > 0.05f && ! loud.nan,
                "pad sample plays (empty " + juce::String (silent.peak, 4) + ", with sample " + juce::String (loud.peak, 3) + ")");
    }

    // --- sidechain: a pad ducked by a kick gets quieter; meters move ----------------------------
    {
        auto song = std::make_shared<Song>();
        song->bpm = 120;
        auto kick = std::make_unique<Track>();
        kick->name = "Kick"; kick->isDrums = true; kick->instrument = (int) Instrument::Kit808;
        for (int b = 0; b < 8; ++b) kick->notes.push_back ({ b * 0.5, b * 0.5 + 0.1, 36, 1.0f });
        auto pad = std::make_unique<Track>();
        pad->name = "Pad"; pad->instrument = (int) Instrument::Pad;
        pad->notes = { { 0.0, 4.0, 60, 0.9f }, { 0.0, 4.0, 64, 0.9f }, { 0.0, 4.0, 67, 0.9f } };
        song->duration = 4.5;
        song->tracks.push_back (std::move (kick));
        song->tracks.push_back (std::move (pad));

        CoverPlayer player; player.prepare (44100, 512); player.setSong (song.get());
        CoverPlayer::Settings st; st.onlyTrack = 1;   // listen to the pad only; the kick still drives the ducker
        const auto dry = render (player, 4.0, st, 44100);
        song->tracks[1]->sidechainSource = 0;
        song->tracks[1]->sidechainAmount = 1.0f;
        player.resync (true); player.resetAllPlugins(); player.seek (0);
        const auto ducked = render (player, 4.0, st, 44100);
        const float duckDb = juce::Decibels::gainToDecibels ((float) (ducked.rms / juce::jmax (1.0e-9, dry.rms)));
        report (duckDb < -2.0f && ! ducked.nan, "sidechain ducking (" + juce::String (duckDb, 1) + " dB on the pad)");
        report (song->tracks[1]->meterL.load() > 0.0f && player.masterMeterL.load() > 0.0f, "track + master meters");
    }

    // --- a real VST3 effect as an insert (skipped if none is installed) -------------------------
    {
        PluginHost host;
        const juce::StringArray preferred { "SPAN", "Pro-Q", "Pro-C", "Pro-R", "ShaperBox", "Metamorph" };
        juce::File chosen;
        for (auto& name : preferred)
            for (auto& f : host.installedPlugins())
                if (chosen == juce::File() && f.getFileNameWithoutExtension().containsIgnoreCase (name)) chosen = f;
        if (chosen == juce::File())
            std::cout << "SKIP VST3 insert test (no known effect installed)" << std::endl;
        else
        {
            auto types = host.typesIn (chosen);
            juce::String err;
            std::unique_ptr<juce::AudioPluginInstance> inst;
            juce::PluginDescription desc;
            for (auto& d : types)
                if (! d.isInstrument && inst == nullptr) { desc = d; inst = host.create (d, 44100, 512, false, err); }
            if (inst == nullptr)
                std::cout << "SKIP VST3 insert test (" << chosen.getFileName() << ": " << err << ")" << std::endl;
            else
            {
                auto song = makeSong (Instrument::Piano);
                CoverPlayer player; player.prepare (44100, 512); player.setSong (song.get());
                auto slot = std::make_unique<PluginSlot>();
                slot->name = desc.name;
                slot->instance = std::move (inst);
                player.preparePlugin (*slot->instance);
                song->tracks[0]->inserts[0] = std::move (slot);
                CoverPlayer::Settings st;
                const auto r = render (player, 3.0, st);

                // state round trip (what a project save / reopen does)
                auto saved = host.saveSlot (*song->tracks[0]->inserts[0]);
                saved.setProperty ("kind", "insert", nullptr);
                juce::String err2;
                auto restored = host.restoreSlot (saved, 44100, 512, false, err2);
                report (! r.nan && r.peak > 0.01f && restored != nullptr,
                        "VST3 insert '" + desc.name + "' (in " + juce::String (song->tracks[0]->inserts[0]->instance->getTotalNumInputChannels())
                            + " ch, sidechain bus " + (song->tracks[0]->inserts[0]->instance->getBusCount (true) > 1 ? "yes" : "no")
                            + ", peak " + juce::String (r.peak, 3) + ", state restore " + (restored != nullptr ? "ok" : err2) + ")");
                song->tracks[0]->inserts[0].reset();
            }
        }
    }

    // --- Tempo Match: detection on rendered beats at known tempos, stretch length, pitch ------------
    {
        // style 0: kick 1+3, snare 2+4, 8th hats.  1: trap half-time (kick 1, snare 3, 16th hats).  2: dembow.  3: four-on-the-floor
        auto renderBeat = [] (double bpm, int bars, double sr, int style = 0)
        {
            auto song = std::make_shared<Song>();
            song->bpm = bpm;
            auto t = std::make_unique<Track>();
            t->name = "Drums"; t->isDrums = true; t->instrument = (int) Instrument::KitDembow;
            const double beat = 60.0 / bpm;
            const double six = beat / 4;
            for (int b = 0; b < bars * 4; ++b)
            {
                const double s = b * beat;
                switch (style)
                {
                    case 0:
                        t->notes.push_back ({ s, s + 0.1, b % 2 == 0 ? 36 : 38, 1.0f });
                        t->notes.push_back ({ s + beat / 2, s + beat / 2 + 0.05, 42, 0.6f });
                        break;
                    case 1:
                        if (b % 4 == 0) t->notes.push_back ({ s, s + 0.1, 36, 1.0f });
                        if (b % 4 == 2) t->notes.push_back ({ s, s + 0.1, 38, 1.0f });
                        for (int k = 0; k < 4; ++k) t->notes.push_back ({ s + k * six, s + k * six + 0.04, 42, k == 0 ? 0.7f : 0.45f });
                        break;
                    case 2:
                        t->notes.push_back ({ s, s + 0.1, 36, 1.0f });
                        t->notes.push_back ({ s + 3 * six, s + 3 * six + 0.08, 38, 0.9f });
                        if (b % 2 == 1) t->notes.push_back ({ s + 2 * six, s + 2 * six + 0.08, 38, 0.8f });
                        t->notes.push_back ({ s + 2 * six, s + 2 * six + 0.04, 42, 0.5f });
                        break;
                    default:
                        t->notes.push_back ({ s, s + 0.1, 36, 1.0f });
                        if (b % 2 == 1) t->notes.push_back ({ s, s + 0.1, 39, 0.8f });
                        t->notes.push_back ({ s + beat / 2, s + beat / 2 + 0.05, 46, 0.6f });
                        break;
                }
            }
            song->duration = bars * 4 * beat;
            song->tracks.push_back (std::move (t));
            CoverPlayer player; player.prepare (sr, 512); player.setSong (song.get());
            CoverPlayer::Settings st;
            const int total = (int) (song->duration * sr);
            juce::AudioBuffer<float> all (2, total), buf (2, 512);
            for (int pos = 0; pos < total; pos += 512)
            {
                const int n = juce::jmin (512, total - pos);
                player.process (buf, n, true, st);
                for (int c = 0; c < 2; ++c) all.copyFrom (c, pos, buf, c, 0, n);
            }
            return all;
        };
        auto dominantHz = [] (const juce::AudioBuffer<float>& b, double sr)
        {
            int crossings = 0;
            const float* d = b.getReadPointer (0);
            const int from = b.getNumSamples() / 4, to = b.getNumSamples() * 3 / 4;
            for (int i = from + 1; i < to; ++i) crossings += (d[i - 1] < 0) != (d[i] < 0) ? 1 : 0;
            return crossings / 2.0 / ((to - from) / sr);
        };

        // exact, or a clean half/double reading (one click on /2 or x2 in the app); never 2/3 or 3/2
        int exact = 0, cases = 0;
        const char* styleNames[] = { "backbeat", "trap", "dembow", "house" };
        for (auto [bpm, bars, sr, style] : { std::tuple<double, int, double, int> { 120.0, 8, 44100.0, 0 }, { 92.5, 8, 48000.0, 0 }, { 140.0, 6, 44100.0, 0 },
                                             { 88.24, 8, 48000.0, 0 }, { 140.0, 8, 44100.0, 1 }, { 70.0, 8, 44100.0, 1 }, { 100.0, 8, 48000.0, 2 },
                                             { 118.0, 8, 44100.0, 2 }, { 124.0, 8, 44100.0, 3 }, { 172.0, 16, 44100.0, 0 }, { 96.3, 7, 44100.0, 0 } })
        {
            const auto audio = renderBeat (bpm, bars, sr, style);
            const auto an = tempo::detectBpm (audio, sr);
            const bool same = std::abs (an.bpm - bpm) < 0.15;
            const bool octave = std::abs (an.bpm * 2 - bpm) < 0.3 || std::abs (an.bpm / 2 - bpm) < 0.1;
            exact += same ? 1 : 0;
            ++cases;
            report (same || octave, juce::String ("tempo detect ") + styleNames[style] + " " + juce::String (bpm, 2) + " BPM -> " + tempo::formatBpm (an.bpm)
                                        + (same ? "" : "  (octave: fix with /2 or x2)") + " (" + an.method + ")");
        }
        std::cout << "     " << exact << " / " << cases << " exact" << std::endl;

        const auto beat = renderBeat (120.0, 8, 44100.0);
        const auto slower = tempo::changeTempo (beat, 44100.0, 120.0, 96.0, true);
        const auto an96 = tempo::detectBpm (slower, 44100.0);
        report (slower.getNumSamples() == (int) std::llround (beat.getNumSamples() * 1.25) && std::abs (an96.bpm - 96.0) < 0.2,
                "stretch 120 -> 96 BPM: length x" + juce::String ((double) slower.getNumSamples() / beat.getNumSamples(), 4)
                    + ", re-detected " + tempo::formatBpm (an96.bpm));

        juce::AudioBuffer<float> tone (2, 44100 * 4);
        for (int i = 0; i < tone.getNumSamples(); ++i)
            for (int c = 0; c < 2; ++c) tone.setSample (c, i, 0.5f * std::sin (juce::MathConstants<float>::twoPi * 440.0f * (float) i / 44100.0f));
        const double kept = dominantHz (tempo::changeTempo (tone, 44100.0, 120.0, 96.0, true), 44100.0);
        const double turned = dominantHz (tempo::changeTempo (tone, 44100.0, 120.0, 96.0, false), 44100.0);
        report (std::abs (kept - 440.0) < 3.0 && std::abs (turned - 352.0) < 3.0,
                "pitch: keep-pitch " + juce::String (kept, 1) + " Hz (want 440), turntable " + juce::String (turned, 1) + " Hz (want 352)");

        // preview player through the processor, with no song loaded
        AlienCoversProcessor previewProc;
        previewProc.setRateAndBufferSizeDetails (44100.0, 512);
        previewProc.prepareToPlay (44100.0, 512);
        previewProc.playPreview (std::make_shared<const juce::AudioBuffer<float>> (tone), 44100.0);
        juce::AudioBuffer<float> pb (2, 512);
        juce::MidiBuffer pm;
        previewProc.processBlock (pb, pm);
        const float pk = pb.getMagnitude (0, 512);
        previewProc.stopPreview();
        pb.clear();
        previewProc.processBlock (pb, pm);
        report (pk > 0.4f && pb.getMagnitude (0, 512) < 1.0e-6f, "preview plays and stops (peak " + juce::String (pk, 2) + ")");
    }

    // --- Key detection: chord progressions + bass + drums in all 24 keys ---------------------------
    {
        auto renderKey = [] (int root, bool minor, int variant)
        {
            const double sr = 44100, bar = 2.4;   // 100 BPM
            auto song = std::make_shared<Song>();
            song->bpm = 100;
            // major: I-V-vi-IV / I-IV-V-I ; minor: i-VI-III-VII / i-iv-v-i  (scale degrees in semitones + quality)
            struct Chord { int deg; bool min; };
            const Chord majA[] = { { 0, false }, { 7, false }, { 9, true }, { 5, false } }, majB[] = { { 0, false }, { 5, false }, { 7, false }, { 0, false } };
            const Chord minA[] = { { 0, true }, { 8, false }, { 3, false }, { 10, false } }, minB[] = { { 0, true }, { 5, true }, { 7, true }, { 0, true } };
            const Chord* prog = minor ? (variant == 0 ? minA : minB) : (variant == 0 ? majA : majB);
            auto keys = std::make_unique<Track>(); keys->name = "Keys"; keys->instrument = (int) (variant == 0 ? Instrument::Piano : Instrument::Pad);
            auto bass = std::make_unique<Track>(); bass->name = "Bass"; bass->instrument = (int) Instrument::FingerBass;
            auto drums = std::make_unique<Track>(); drums->name = "Drums"; drums->isDrums = true; drums->instrument = (int) Instrument::KitDembow;
            for (int b = 0; b < 8; ++b)
            {
                const auto& c = prog[b % 4];
                const double s = b * bar;
                const int r = 48 + ((root + c.deg) % 12);   // chord root around C3..B3
                for (int iv : { 0, c.min ? 3 : 4, 7 }) keys->notes.push_back ({ s, s + bar * 0.95, r + 12 + iv, 0.7f });
                bass->notes.push_back ({ s, s + bar * 0.45, r - 12, 0.9f });
                bass->notes.push_back ({ s + bar * 0.5, s + bar * 0.95, r - 12 + (variant == 0 ? 7 : 0), 0.8f });
                for (int k = 0; k < 4; ++k) drums->notes.push_back ({ s + k * bar / 4, s + k * bar / 4 + 0.1, k % 2 == 0 ? 36 : 38, 0.9f });
            }
            song->duration = 8 * bar;
            song->tracks.push_back (std::move (keys));
            song->tracks.push_back (std::move (bass));
            song->tracks.push_back (std::move (drums));
            CoverPlayer player; player.prepare (sr, 512); player.setSong (song.get());
            CoverPlayer::Settings st;
            const int total = (int) (song->duration * sr);
            juce::AudioBuffer<float> all (2, total), buf (2, 512);
            for (int pos = 0; pos < total; pos += 512)
            {
                const int n = juce::jmin (512, total - pos);
                player.process (buf, n, true, st);
                for (int c = 0; c < 2; ++c) all.copyFrom (c, pos, buf, c, 0, n);
            }
            return all;
        };

        int exact = 0, relative = 0, fifth = 0, other = 0, total = 0;
        juce::StringArray misses;
        for (int variant = 0; variant < 2; ++variant)
            for (int root = 0; root < 12; ++root)
                for (bool minor : { false, true })
                {
                    const tempo::Key truth { root, minor };
                    const auto audioK = renderKey (root, minor, variant);
                    const auto ka = tempo::detectKey (audioK, 44100);
                    ++total;
                    if (ka.key == truth) { ++exact; continue; }
                    const bool rel = ka.key.valid() && ka.key.minor != truth.minor && tempo::semitonesBetween (truth, ka.key) == 0;
                    const int d = ka.key.valid() ? ((ka.key.root - root) % 12 + 12) % 12 : -1;
                    if (rel) ++relative; else if (ka.key.minor == truth.minor && (d == 7 || d == 5)) ++fifth; else ++other;
                    misses.add (truth.name() + "->" + ka.key.name());
                }
        std::cout << "     key detect: " << exact << "/" << total << " exact, " << relative << " relative major/minor, "
                  << fifth << " a fifth off, " << other << " other" << std::endl;
        if (! misses.isEmpty()) std::cout << "     misses: " << misses.joinIntoString (", ") << std::endl;
        // relative major/minor needs no pitch change, so it's harmless for key matching
        // A relative major/minor answer shifts the audio exactly like the right one. A parallel one (D minor read as
        // D major) or a fifth off would shift to the wrong key, so those must stay rare.
        report (exact + relative >= total * 9 / 10 && other + fifth <= total / 12, "key detection (exact or relative >= 90%, wrong-shift errors <= 8%)");

        // transposition: a C major progression shifted +3 is detected as Eb major and keeps its length
        const auto cMajor = renderKey (0, false, 0);
        const auto shifted = tempo::changeTempo (cMajor, 44100, 100, 100, true, 3.0);
        const auto ks = tempo::detectKey (shifted, 44100);
        report (shifted.getNumSamples() == cMajor.getNumSamples() && tempo::semitonesBetween (ks.key, { 3, false }) == 0 && ks.key.valid(),
                "key shift C major +3 -> " + ks.key.name() + " (want Eb major), same length");
        report (tempo::semitonesBetween ({ 0, false }, { 9, true }) == 0 && tempo::semitonesBetween ({ 9, true }, { 7, true }) == -2
                    && tempo::semitonesBetween ({ 0, false }, { 6, false }) == -6 && tempo::parseKey ("F#m") == tempo::Key { 6, true }
                    && tempo::parseKey ("Bb major") == tempo::Key { 10, false } && tempo::parseKey ("bbm") == tempo::Key { 10, true },
                "key maths (relative keys, shortest shift, parsing)");
    }

    // --- vocal tuner: a synthetic singer, sung off-pitch with vibrato -----------------------------
    {
        // a voice-like tone: harmonics shaped by two formants, 5.5 Hz vibrato, each note sung off by some cents
        const double vsr = 44100;
        const int sungNotes[] = { 60, 62, 64, 65, 67, 64 };
        const float offCents[] = { 35, -40, 25, -30, 45, -20 };
        const double noteLen = 0.55, gap = 0.08;
        const int total = (int) ((noteLen + gap) * 6 * vsr) + 4410;
        auto take = std::make_shared<AudioClip>();
        take->sampleRate = vsr;
        take->start = 1.0;
        take->audio.setSize (1, total);
        take->audio.clear();
        double phase = 0;
        for (int k = 0; k < 6; ++k)
        {
            const int a = (int) (k * (noteLen + gap) * vsr), len = (int) (noteLen * vsr);
            for (int i = 0; i < len; ++i)
            {
                const double t = i / vsr;
                const double midi = sungNotes[k] + offCents[k] / 100.0 + 0.25 * std::sin (2 * juce::MathConstants<double>::pi * 5.5 * t);
                const double f0 = 440.0 * std::pow (2.0, (midi - 69) / 12.0);
                phase += f0 / vsr;
                double s = 0;
                for (int h = 1; h <= 20; ++h)
                {
                    const double fh = f0 * h;
                    const double env = std::exp (-std::pow ((fh - 700) / 300, 2)) + 0.6 * std::exp (-std::pow ((fh - 1200) / 400, 2)) + 0.15 / h;
                    s += env * std::sin (2 * juce::MathConstants<double>::pi * h * phase);
                }
                const double amp = juce::jmin (1.0, juce::jmin (t / 0.03, (noteLen - t) / 0.05));
                take->audio.setSample (0, a + i, (float) (0.25 * s * amp));
            }
        }
        auto pt = tuner::analysePitch (*take);
        int found = 0;
        double maxErr = 0;
        for (int k = 0; k < 6; ++k)
        {
            const double mid = take->start + k * (noteLen + gap) + noteLen / 2;
            for (auto& n : pt.notes)
                if (n.start <= mid && n.end >= mid)
                {
                    ++found;
                    maxErr = juce::jmax (maxErr, std::abs (n.pitch - (sungNotes[k] + offCents[k] / 100.0)) * 100.0);
                }
        }
        report (found == 6 && pt.notes.size() <= 8 && maxErr < 12.0,
                "pitch tracking: " + juce::String ((int) pt.notes.size()) + " notes found (6 sung), worst error " + juce::String (maxErr, 1) + " cents");

        TuneSettings ts;
        ts.mode = TuneSettings::chromatic;
        ts.amount = 1.0f; ts.speed = 0.02f; ts.flatten = 0.0f;
        auto curve = tuner::correctionCurve (pt, ts, [] (size_t, const tuner::SungNote& s) { return (int) std::round (s.pitch); });
        auto tuned = tuner::renderTuned (*take, pt, curve, true);
        auto pt2 = tuner::analysePitch (*tuned);
        double worst = 0;
        int matched = 0;
        for (int k = 0; k < 6; ++k)
        {
            const double mid = take->start + k * (noteLen + gap) + noteLen / 2;
            for (auto& n : pt2.notes)
                if (n.start <= mid && n.end >= mid) { ++matched; worst = juce::jmax (worst, std::abs (n.pitch - sungNotes[k]) * 100.0); }
        }
        // timing: the tuned take must line up with the original (no latency offset)
        auto env = [] (const juce::AudioBuffer<float>& b) { std::vector<float> e; for (int i = 0; i + 441 <= b.getNumSamples(); i += 441) e.push_back (b.getMagnitude (0, i, 441)); return e; };
        const auto e1 = env (take->audio), e2 = env (tuned->audio);
        int bestLag = 0; double bestC = -1;
        for (int lag = -10; lag <= 10; ++lag)
        {
            double c = 0;
            for (int i = 10; i + 10 < (int) e1.size(); ++i) c += e1[(size_t) i] * e2[(size_t) (i + lag)];
            if (c > bestC) { bestC = c; bestLag = lag; }
        }
        report (matched == 6 && worst < 15.0 && tuned->audio.getNumSamples() == take->audio.getNumSamples() && std::abs (bestLag) <= 1,
                "pitch correction: " + juce::String (matched) + "/6 notes now within " + juce::String (worst, 1) + " cents of the semitone (were 20-45 off), timing offset "
                    + juce::String (bestLag * 10) + " ms, length " + juce::String (tuned->audio.getNumSamples()) + "/" + juce::String (take->audio.getNumSamples()));

        // follow-the-melody: the singer is an octave above the guide -> targets stay in the singer's octave
        std::vector<NoteEvent> guide;
        for (int k = 0; k < 6; ++k) guide.push_back ({ take->start + k * (noteLen + gap), take->start + k * (noteLen + gap) + noteLen, sungNotes[k] - 12, 0.8f });
        int octaveOk = 0;
        for (auto& n : pt.notes) octaveOk += std::abs (tuner::melodyTarget (n, guide) - std::round (n.pitch)) == 0 ? 1 : 0;
        report (octaveOk >= 6, "melody targets keep the singer's octave (" + juce::String (octaveOk) + "/" + juce::String ((int) pt.notes.size()) + ")");

        // an audio track plays through the mixer
        auto song = std::make_shared<Song>();
        song->bpm = 120;
        auto t = std::make_unique<Track>();
        t->name = "Vocal Take"; t->isAudio = true; t->clip = take; t->tunedClip = tuned;
        song->duration = 6.0;
        song->tracks.push_back (std::move (t));
        CoverPlayer player; player.prepare (44100, 512); player.setSong (song.get());
        CoverPlayer::Settings st;
        const auto r = render (player, 4.0, st);
        report (r.peak > 0.05f && ! r.nan, "audio take plays through the mixer (peak " + juce::String (r.peak, 2) + ")");

        // project round trip: audio track + tuned take + tune settings + edited chords; note edit + undo
        AlienCoversProcessor tp;
        tp.setRateAndBufferSizeDetails (44100, 512);
        tp.prepareToPlay (44100, 512);
        tp.newBeat (100.0);
        const auto folder = tp.getSong()->folder;
        auto takeFile = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ac_test_take.wav");
        writeWav (takeFile, take->audio, 44100);
        const int vt = tp.addAudioTrack ("Vocal Take");
        juce::String err;
        const bool imported = tp.importTake (vt, takeFile, 1.0, err);
        auto tunedWithFile = std::make_shared<AudioClip> (*tuned);
        tunedWithFile->file = tp.takesFolder().getChildFile ("test (tuned).wav");
        tempo::writeWav (tunedWithFile->file, tunedWithFile->audio, 44100, err);
        tp.getSong()->tracks[(size_t) vt]->tune.mode = TuneSettings::snapToKey;
        tp.getSong()->tracks[(size_t) vt]->tune.overrides[2] = 66;
        tp.setTrackClips (vt, tp.getSong()->tracks[(size_t) vt]->clip, tunedWithFile, nullptr);
        tp.setChords ({ { 0.0, "Am" }, { 2.4, "F" }, { 4.8, "C" }, { 7.2, "G7" } });
        const int kickTrack = tp.getSong()->trackIndex ("Pad Kick");
        tp.setTrackNotes (kickTrack, { { 0.0, 0.1, 36, 0.9f }, { 0.6, 0.7, 36, 0.9f } });
        const size_t edited = tp.getSong()->tracks[(size_t) kickTrack]->notes.size();
        tp.undo();
        const size_t undone = tp.getSong()->tracks[(size_t) kickTrack]->notes.size();
        tp.saveProject();
        auto re = Song::loadFromFolder (folder, err);
        bool roundTrip = false;
        if (re != nullptr)
        {
            const int i = re->trackIndex ("Vocal Take");
            roundTrip = i >= 0 && re->tracks[(size_t) i]->isAudio && re->tracks[(size_t) i]->clip != nullptr
                     && re->tracks[(size_t) i]->tunedClip != nullptr && std::abs (re->tracks[(size_t) i]->clip->start - 1.0) < 1.0e-6
                     && re->tracks[(size_t) i]->tune.mode == TuneSettings::snapToKey && re->tracks[(size_t) i]->tune.overrides.count (2) == 1
                     && re->chords.size() == 4 && re->chords[3].name == "G7";
        }
        report (imported && edited == 2 && undone == 0 && roundTrip,
                "project keeps the vocal take, its tuning, tune settings and edited chords; note edits undo (" + juce::String ((int) edited) + " -> " + juce::String ((int) undone) + ")");
        takeFile.deleteFile();
        folder.deleteRecursively();
        int r0 = -1; juce::String q;
        report (parseChordName ("F#m7", r0, q) && r0 == 6 && q == "m7" && parseChordName ("Bb", r0, q) && r0 == 10 && q.isEmpty(), "chord name parsing");
    }

    // --- optional: a restyled project (SoundCheck <out> <projectFolder>) loads, has its guide, plays --
    if (argc > 2)
    {
        juce::String err;
        const juce::File folder { juce::String (argv[2]) };
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        auto song = Song::loadFromFolder (folder, err);
        const double loadSec = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
        if (song == nullptr) report (false, "restyled project load: " + err);
        else
        {
            if (auto xml = juce::parseXML (song->mixerFile())) song->applyMixerState (juce::ValueTree::fromXml (*xml));
            juce::StringArray names;
            int muted = 0;
            for (auto& t : song->tracks) { names.add (t->name + "/" + instrumentNames()[t->instrument.load()]); muted += t->mute.load() ? 1 : 0; }
            CoverPlayer player; player.prepare (44100, 512); player.setSong (song.get());
            CoverPlayer::Settings st;
            st.guideVocalGain = 0;
            const auto r = render (player, 20.0, st);
            const double guideSec = song->guideVocal.getNumSamples() / song->referenceSampleRate;
            // SoundCheck <out> <project> <render.wav>: full instrumental + a version with the guide vocal
            if (argc > 3)
            {
                for (int withGuide = 0; withGuide < 2; ++withGuide)
                {
                    CoverPlayer rp; rp.prepare (44100, 512); rp.setSong (song.get());
                    CoverPlayer::Settings rs;
                    rs.guideVocalGain = withGuide ? 0.9f : 0.0f;
                    const int total = (int) ((song->duration + 2.0) * 44100);
                    juce::AudioBuffer<float> all (2, total), buf (2, 512);
                    for (int pos = 0; pos < total; pos += 512)
                    {
                        const int n = juce::jmin (512, total - pos);
                        rp.process (buf, n, true, rs);
                        for (int c = 0; c < 2; ++c) all.copyFrom (c, pos, buf, c, 0, n);
                    }
                    const juce::File base { juce::String (argv[3]) };
                    const auto f = withGuide ? base.getSiblingFile (base.getFileNameWithoutExtension() + " + guide vocal.wav") : base;
                    writeWav (f, all, 44100);
                    std::cout << "     rendered " << f.getFullPathName() << std::endl;
                }
            }
            report (song->tracks.size() >= 5 && song->guideAligned && ! song->chords.empty() && r.peak > 0.05f && ! r.nan,
                    "restyled project: " + juce::String ((int) song->tracks.size()) + " tracks (" + names.joinIntoString (", ") + "), "
                    + juce::String (muted) + " muted, " + juce::String ((int) song->chords.size()) + " chord marks, "
                    + juce::String (song->bpm, 1) + " BPM, " + juce::String (song->duration, 1) + " s, guide vocal " + juce::String (guideSec, 1)
                    + " s, loaded in " + juce::String (loadSec, 1) + " s, first 20 s peak " + juce::String (r.peak, 2));
        }
    }

    // --- engine lookup ---------------------------------------------------------------------
    {
        juce::String desc;
        const auto cmd = EngineRunner::findEngineCommand (desc);
        std::cout << (cmd.isEmpty() ? "FAIL " : "OK   ") << "engine lookup: " << desc << std::endl;
        failures += cmd.isEmpty() ? 1 : 0;
    }

    // --- genre presets through the real processor (new beat, loop on, processBlock) -------------
    {
        AlienCoversProcessor proc;
        proc.setRateAndBufferSizeDetails (sr, block);
        proc.prepareToPlay (sr, block);
        proc.newBeat (100.0);
        juce::AudioBuffer<float> buf (2, block);
        juce::MidiBuffer midi;
        for (int i = 0; i < (int) genrePresets().size(); ++i)
        {
            proc.loadGenrePreset (i, 4, true, true);
            proc.prepareToPlay (sr, block);   // re-sync the player with the edited song
            proc.play();
            auto s = proc.getSong();
            int notes = 0;
            for (auto& t : s->tracks) notes += (int) t->notes.size();

            // play 1.5x the loop length: must wrap back inside the loop
            const double loopLen = proc.loopEnd.load() - proc.loopStart.load();
            const int blocks = (int) (loopLen * 1.5 * sr / block);
            float peak = 0;
            bool nan = false;
            for (int b = 0; b < blocks; ++b)
            {
                proc.processBlock (buf, midi);
                for (int c = 0; c < 2; ++c)
                    for (int k = 0; k < block; ++k)
                    {
                        const float v = buf.getSample (c, k);
                        nan |= ! std::isfinite (v);
                        peak = juce::jmax (peak, std::abs (v));
                    }
            }
            const double pos = proc.getPosition();
            const bool looped = pos >= proc.loopStart.load() - 1.0e-3 && pos <= proc.loopEnd.load() + 1.0e-3
                             && pos < proc.loopStart.load() + loopLen * 0.9;
            const bool ok = ! nan && peak > 0.05f && peak < 1.0f && looped && notes > 0;
            failures += ok ? 0 : 1;
            std::cout << (ok ? "OK   " : "FAIL ") << juce::String (genrePresets()[(size_t) i].name).paddedRight (' ', 20)
                      << juce::String (s->bpm, 0) << " bpm  " << notes << " notes  " << (int) s->tracks.size() << " tracks  peak "
                      << juce::String (peak, 2) << (looped ? "  looped" : "  NOT LOOPED") << std::endl;
            proc.stop();
        }
        // undo restores the previous take
        const bool undone = proc.undo();
        std::cout << (undone ? "OK   " : "FAIL ") << "undo after preset" << std::endl;
        failures += undone ? 0 : 1;

        // --- mixer settings + samples survive a save / reopen ---------------------------------------
        auto s = proc.getSong();
        const auto folder = s->folder;
        auto sampleFile = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ac_test_kick.wav");
        writeWav (sampleFile, makeTestSample (70.0f)->buffer, 44100);
        juce::String err;
        const bool padOk = proc.loadPadSample (36, sampleFile, err);
        const int bassIdx = s->trackIndex ("Pad Bass"), kickIdx = s->trackIndex ("Pad Kick");
        if (bassIdx >= 0 && kickIdx >= 0)
        {
            s->tracks[(size_t) bassIdx]->sidechainSource = kickIdx;
            s->tracks[(size_t) bassIdx]->sidechainAmount = 0.7f;
            s->tracks[(size_t) bassIdx]->gain = 0.55f;
        }
        s->masterLimiter = false;
        proc.saveProject();
        const bool copied = folder.getChildFile ("samples").getChildFile ("ac_test_kick.wav").existsAsFile();

        AlienCoversProcessor proc2;
        proc2.setRateAndBufferSizeDetails (sr, block);
        proc2.prepareToPlay (sr, block);
        const bool loaded = proc2.loadSongFolder (folder, err);
        auto s2 = proc2.getSong();
        bool restored = loaded && s2 != nullptr && bassIdx >= 0;
        if (restored)
        {
            auto& b = *s2->tracks[(size_t) s2->trackIndex ("Pad Bass")];
            restored = b.sidechainSource.load() == s2->trackIndex ("Pad Kick") && std::abs (b.sidechainAmount.load() - 0.7f) < 1.0e-4f
                    && std::abs (b.gain.load() - 0.55f) < 1.0e-4f && ! s2->masterLimiter.load() && proc2.getPadSample (36) != nullptr;
        }
        report (padOk && copied && restored, "project reopen keeps sidechain, levels, limiter and pad sample (copied into the project)");

        // --- stem export renders through the mixer (offline bounce) ---------------------------------
        auto outDir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ac_test_stems");
        outDir.deleteRecursively();
        proc2.exportAudio (outDir, AlienCoversProcessor::ExportWhat::coverStems, [] (bool, juce::String) {});
        for (int i = 0; i < 6000 && proc2.exportState->running.load(); ++i) juce::Thread::sleep (10);
        auto wavs = outDir.findChildFiles (juce::File::findFiles, false, "*.wav");
        float mixPeak = 0;
        for (auto& w : wavs)
            if (w.getFileName().contains ("Full Mix"))
            {
                juce::AudioFormatManager fm; fm.registerBasicFormats();
                if (std::unique_ptr<juce::AudioFormatReader> r { fm.createReaderFor (w) })
                {
                    juce::Range<float> ranges[2];
                    r->readMaxLevels (0, r->lengthInSamples, ranges, 2);
                    mixPeak = juce::jmax (std::abs (ranges[0].getStart()), ranges[0].getEnd());
                }
            }
        report (! proc2.exportState->running.load() && wavs.size() >= 2 && mixPeak > 0.05f,
                "stem export: " + juce::String (wavs.size()) + " files, mix peak " + juce::String (mixPeak, 2));
        outDir.deleteRecursively();
        sampleFile.deleteFile();

        folder.deleteRecursively();   // don't leave test beats in Documents
    }

    std::cout << (failures == 0 ? "ALL PASSED" : juce::String (failures) + " FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
