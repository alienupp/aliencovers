#include "Song.h"
#include "TempoTools.h"
#include "Language.h"

const juce::StringArray& instrumentNames()
{
    static const juce::StringArray names {
        "Piano", "Electric Piano", "Organ", "Guitar", "Finger Bass", "Synth Bass",
        "Strings", "Pad", "Lead", "Brass", "Mallets",
        "808 Bass", "Reese Bass", "Supersaw", "EDM Pluck",
        "Drum Kit", "808 Kit", "Dembow Kit", "EDM Kit",
        "Sampler"
    };
    return names;
}

Instrument instrumentFromName (const juce::String& name, Instrument fallback)
{
    const int i = instrumentNames().indexOf (name, true);
    return i >= 0 ? (Instrument) i : fallback;
}

Instrument instrumentFromGMProgram (int p, bool isDrum)
{
    if (isDrum)  return Instrument::DrumKit;
    if (p < 4)   return Instrument::Piano;
    if (p < 8)   return Instrument::ElectricPiano;
    if (p < 16)  return Instrument::Mallets;
    if (p < 24)  return Instrument::Organ;
    if (p < 32)  return Instrument::Guitar;
    if (p < 36)  return Instrument::FingerBass;
    if (p < 40)  return Instrument::SynthBass;
    if (p < 56)  return Instrument::Strings;
    if (p < 64)  return Instrument::Brass;
    if (p < 80)  return Instrument::Lead;
    if (p < 88)  return Instrument::Lead;
    if (p < 96)  return Instrument::Pad;
    return Instrument::Pad;
}

// =============================================================================================
const std::vector<float>& AudioClip::peaks() const
{
    if (peakCache.empty() && audio.getNumSamples() > 0)
    {
        const int n = audio.getNumSamples();
        peakCache.reserve ((size_t) n / 256 + 1);
        for (int i = 0; i < n; i += 256) peakCache.push_back (audio.getMagnitude (i, juce::jmin (256, n - i)));
    }
    return peakCache;
}

double Track::audioEnd() const
{
    const auto* c = activeClip();
    if (c == nullptr) return 0;
    if (regions.empty()) return c->start + c->length();
    double e = 0;
    for (auto& r : regions) e = juce::jmax (e, juce::jmin (r.at + r.len, r.at + (c->start + c->length() - r.from)));
    return e;
}

void cutRegions (std::vector<AudioRegion>& rs, double a, double b)
{
    if (rs.empty()) rs.push_back ({ 0, 0, 1.0e6 });
    std::vector<AudioRegion> out;
    for (auto& r : rs)
    {
        const double end = r.at + r.len;
        if (r.at < a) out.push_back ({ r.at, r.from, juce::jmin (end, a) - r.at });
        if (end > b)
        {
            const double s = juce::jmax (r.at, b);
            out.push_back ({ s - (b - a), r.from + (s - r.at), end - s });
        }
    }
    rs = std::move (out);
}

void duplicateRegions (std::vector<AudioRegion>& rs, double a, double b)
{
    if (rs.empty()) rs.push_back ({ 0, 0, 1.0e6 });
    std::vector<AudioRegion> out;
    for (auto& r : rs)
    {
        const double end = r.at + r.len;
        if (r.at < b) out.push_back ({ r.at, r.from, juce::jmin (end, b) - r.at });
        const double s = juce::jmax (r.at, a), e = juce::jmin (end, b);   // the copy
        if (e > s) out.push_back ({ s + (b - a), r.from + (s - r.at), e - s });
        if (end > b)
        {
            const double s2 = juce::jmax (r.at, b);
            out.push_back ({ s2 + (b - a), r.from + (s2 - r.at), end - s2 });
        }
    }
    std::sort (out.begin(), out.end(), [] (const AudioRegion& x, const AudioRegion& y) { return x.at < y.at; });
    rs = std::move (out);
}

double Song::beatAt (double t) const
{
    const auto& B = beats;
    if (B.size() < 4) return t * juce::jmax (1.0, bpm) / 60.0;
    const double spb = (B.back() - B.front()) / (double) (B.size() - 1);
    double b;
    if (t <= B.front()) b = (t - B.front()) / spb;
    else if (t >= B.back()) b = (double) (B.size() - 1) + (t - B.back()) / spb;
    else
    {
        const size_t i = (size_t) (std::upper_bound (B.begin(), B.end(), t) - B.begin()) - 1;
        b = (double) i + (t - B[i]) / (B[i + 1] - B[i]);
    }
    return b - downbeat;
}

double Song::timeAtBeat (double b) const
{
    const auto& B = beats;
    if (B.size() < 4) return b * 60.0 / juce::jmax (1.0, bpm);
    const double spb = (B.back() - B.front()) / (double) (B.size() - 1);
    b += downbeat;
    if (b <= 0) return B.front() + b * spb;
    if (b >= (double) B.size() - 1) return B.back() + (b - (double) (B.size() - 1)) * spb;
    const size_t i = (size_t) b;
    return B[i] + (b - (double) i) * (B[i + 1] - B[i]);
}

const juce::StringArray& Song::stemNames()
{
    static const juce::StringArray n { "vocals", "drums", "bass", "guitar", "piano", "other" };
    return n;
}

juce::String Song::stemTitle (const juce::String& s)
{
    return s.substring (0, 1).toUpperCase() + s.substring (1) + " (stem)";
}

int Song::trackIndex (const juce::String& name) const
{
    for (int i = 0; i < (int) tracks.size(); ++i)
        if (tracks[(size_t) i]->name == name) return i;
    return -1;
}

SamplePtr loadSampleFile (const juce::File& file, juce::String& error)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (file));
    if (r == nullptr) { error = ac::trf ("Can't read %1 (use WAV, AIFF, FLAC, OGG or MP3)", file.getFileName()); return nullptr; }
    if (r->lengthInSamples > (juce::int64) (r->sampleRate * 60.0)) { error = ac::trf ("%1 is longer than 60 seconds", file.getFileName()); return nullptr; }
    auto s = std::make_shared<SampleData>();
    const int ch = juce::jlimit (1, 2, (int) r->numChannels);
    s->buffer.setSize (ch, (int) r->lengthInSamples + 1);
    s->buffer.clear();
    r->read (&s->buffer, 0, (int) r->lengthInSamples, 0, true, ch > 1);
    s->sampleRate = r->sampleRate;
    s->file = file;
    return s;
}

bool Song::anySolo() const
{
    for (auto& t : tracks)
        if (t->solo.load()) return true;
    return false;
}

static bool readAudio (const juce::File& f, juce::AudioBuffer<float>& dest, double& sr, int maxChannels)
{
    if (! f.existsAsFile()) return false;
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr) return false;

    const int ch = juce::jmin ((int) r->numChannels, maxChannels);
    dest.setSize (ch, (int) r->lengthInSamples);
    r->read (&dest, 0, (int) r->lengthInSamples, 0, true, ch > 1);
    sr = r->sampleRate;
    return true;
}

const juce::StringArray& chordQualities()
{
    static const juce::StringArray q { "", "m", "7", "m7", "maj7", "dim", "sus4" };
    return q;
}

bool parseChordName (const juce::String& name, int& root, juce::String& quality)
{
    static const juce::String letters ("CDEFGAB");
    static const int base[7] = { 0, 2, 4, 5, 7, 9, 11 };
    const auto s = name.trim();
    if (s.isEmpty()) return false;
    const int li = letters.indexOfChar (juce::CharacterFunctions::toUpperCase (s[0]));
    if (li < 0) return false;
    int r = base[li], i = 1;
    if (s.length() > 1 && s[1] == '#') { ++r; ++i; }
    else if (s.length() > 1 && s[1] == 'b') { --r; ++i; }
    root = (r + 12) % 12;
    quality = s.substring (i);
    if (! chordQualities().contains (quality)) quality = quality.startsWith ("m") && ! quality.startsWith ("maj") ? "m" : "";
    return true;
}

// Audio (vocal take) track from the project's song.json entry.
static void loadAudioTrack (Track& t, const juce::var& m, const juce::File& folder, double& duration)
{
    t.isAudio = true;
    auto load = [&] (const juce::String& rel, double start) -> ClipPtr
    {
        if (rel.isEmpty()) return nullptr;
        auto c = std::make_shared<AudioClip>();
        c->file = juce::File::isAbsolutePath (rel) ? juce::File (rel) : folder.getChildFile (rel);
        if (! readAudio (c->file, c->audio, c->sampleRate, 2)) return nullptr;
        c->start = start;
        return c;
    };
    const double start = (double) m.getProperty ("audio_start", 0.0);
    t.clip = load (m["audio_file"].toString(), start);
    t.tunedClip = load (m["tuned_file"].toString(), start);
    t.voiceSource = load (m["voice_source_file"].toString(), start);
    t.stem = m.getProperty ("stem", "").toString();
    if (auto* rs = m["regions"].getArray())
        for (auto& r : *rs)
            if (auto* a = r.getArray(); a != nullptr && a->size() == 3)
                t.regions.push_back ({ (double) (*a)[0], (double) (*a)[1], (double) (*a)[2] });
    t.useTuned = (bool) m.getProperty ("use_tuned", true);
    if (auto* tune = m["tune"].getDynamicObject())
    {
        t.tune.mode = (int) tune->getProperty ("mode");
        t.tune.guideTrack = tune->getProperty ("guide").toString();
        t.tune.amount = (float) (double) tune->getProperty ("amount");
        t.tune.speed = (float) (double) tune->getProperty ("speed");
        t.tune.flatten = (float) (double) tune->getProperty ("flatten");
        t.tune.formants = (bool) tune->getProperty ("formants");
        if (auto* ov = tune->getProperty ("overrides").getDynamicObject())
            for (auto& p : ov->getProperties())
                t.tune.overrides[p.name.toString().getIntValue()] = (int) p.value;
    }
    duration = juce::jmax (duration, t.audioEnd());
}

std::shared_ptr<Song> Song::loadFromFolder (const juce::File& folder, juce::String& error)
{
    auto song = std::make_shared<Song>();
    song->folder = folder;
    song->title = folder.getFileName();

    // --- metadata -------------------------------------------------------------------------------
    juce::var meta = juce::JSON::parse (folder.getChildFile ("song.json"));
    if (meta.isObject())
    {
        song->title    = meta.getProperty ("title", song->title).toString();
        song->key      = meta.getProperty ("key", "").toString();
        song->bpm      = (double) meta.getProperty ("bpm", 120.0);
        song->duration = (double) meta.getProperty ("duration", 0.0);
        song->referenceAligned = (bool) meta.getProperty ("reference_aligned", true);
    }

    // --- MIDI -----------------------------------------------------------------------------------
    juce::FileInputStream in (song->midiFile());
    juce::MidiFile mf;
    if (! in.openedOk() || ! mf.readFrom (in))
    {
        error = ac::trf ("Could not read %1", song->midiFile().getFullPathName());
        return nullptr;
    }
    mf.convertTimestampTicksToSeconds();

    juce::Array<juce::var>* metaTracks = meta.isObject() ? meta["tracks"].getArray() : nullptr;

    for (int ti = 0; ti < mf.getNumTracks(); ++ti)
    {
        juce::MidiMessageSequence seq (*mf.getTrack (ti));
        seq.updateMatchedPairs();

        auto track = std::make_unique<Track>();
        int program = 0;
        bool isDrum = false;

        for (auto* e : seq)
        {
            const auto& m = e->message;
            if (m.isTrackNameEvent())        track->name = m.getTextFromTextMetaEvent();
            else if (m.isProgramChange())    program = m.getProgramChangeNumber();
            else if (m.isNoteOn())
            {
                if (m.getChannel() == 10) isDrum = true;
                const double end = e->noteOffObject != nullptr ? e->noteOffObject->message.getTimeStamp()
                                                               : m.getTimeStamp() + 0.25;
                track->notes.push_back ({ m.getTimeStamp(), juce::jmax (end, m.getTimeStamp() + 0.02),
                                          m.getNoteNumber(), m.getFloatVelocity() });
            }
        }
        // Empty tracks are kept only if the project lists them (e.g. pad tracks with samples but no hits yet).
        const juce::var* listed = nullptr;
        if (metaTracks != nullptr && track->name.isNotEmpty())
            for (auto& mt : *metaTracks)
                if (mt["name"].toString() == track->name) listed = &mt;
        if (track->notes.empty() && listed == nullptr) continue;

        std::sort (track->notes.begin(), track->notes.end(),
                   [] (const NoteEvent& a, const NoteEvent& b) { return a.start != b.start ? a.start < b.start : a.note < b.note; });
        if (listed != nullptr)
            if (auto* played = (*listed)["nudge"].getArray(); played != nullptr && played->size() == (int) track->notes.size())
                for (size_t k = 0; k < track->notes.size(); ++k) track->notes[k].nudge = (double) (*played)[(int) k];

        if (listed != nullptr && track->notes.empty()) isDrum = (bool) listed->getProperty ("is_drum", false);
        track->isDrums = isDrum;
        if (track->name.isEmpty()) track->name = "Track " + juce::String (song->tracks.size() + 1);
        auto inst = instrumentFromGMProgram (program, isDrum);

        if (listed != nullptr)
        {
            inst = instrumentFromName ((*listed)["instrument"].toString(), inst);
            track->mute = (bool) listed->getProperty ("muted", false);
            if (listed->hasProperty ("audio_file"))
                loadAudioTrack (*track, *listed, folder, song->duration);
        }

        track->instrument = (int) inst;
        if (isDrum) track->reverb = 0.08f;
        if (! track->notes.empty()) song->duration = juce::jmax (song->duration, track->notes.back().end);
        song->tracks.push_back (std::move (track));
    }

    if (song->tracks.empty() && ! meta.isObject())
    {
        error = TRANS ("The MIDI file has no notes.");
        return nullptr;
    }
    if (song->duration <= 0) song->duration = 16 * 4 * 60.0 / juce::jmax (1.0, song->bpm);   // empty beat project

    // --- chords for the ruler: by beat index (analysed songs) or by bar / half bar (restyled) ------
    if (meta.isObject())
        if (auto* beats = meta["beats"].getArray())
            for (auto& b : *beats) song->beats.push_back ((double) b);
    if (meta.isObject()) song->downbeat = juce::jlimit (0, 3, (int) meta.getProperty ("downbeat", 0));
    if (meta.isObject()) song->quantize = juce::jlimit (0.0f, 1.0f, (float) (double) meta.getProperty ("quantize", 0.0));
    if (meta.isObject()) song->gridDivision = (int) meta.getProperty ("grid", 4) == 3 ? 3 : 4;
    // after CUT / DUPLICATE the edited grid is kept apart from the analysis (RESTYLE uses the original)
    if (meta.isObject())
        if (auto* beats = meta["edited_beats"].getArray())
        {
            song->beats.clear();
            for (auto& b : *beats) song->beats.push_back ((double) b);
            song->downbeat = juce::jlimit (0, 3, (int) meta.getProperty ("edited_downbeat", 0));
        }
    if (meta.isObject())
        if (auto* chords = meta["chords"].getArray())
        {
            auto* beats = meta["beats"].getArray();
            const double bar = 4.0 * 60.0 / juce::jmax (1.0, song->bpm);
            juce::String last;
            for (auto& c : *chords)
            {
                const auto name = c["name"].toString();
                double t = -1;
                if (c.hasProperty ("time")) t = (double) c["time"];   // edited in the piano roll
                else if (c.hasProperty ("bar")) t = ((double) c["bar"] + 0.5 * (double) c.getProperty ("half", 0)) * bar;
                else if (beats != nullptr && (int) c["beat"] >= 0 && (int) c["beat"] < beats->size()) t = (double) (*beats)[(int) c["beat"]];
                if (t < 0 || name.isEmpty() || name == last) continue;
                song->chords.push_back ({ t, name == "N" ? juce::String ("-") : name });
                last = name;
            }
        }

    // --- the separated stems, as (muted) audio tracks: added the first time an analysed song is opened --
    if (meta.isObject() && song->referenceAligned && ! (bool) meta.getProperty ("stems_loaded", false))
        for (auto& name : stemNames())
        {
            const auto f = folder.getChildFile ("stems").getChildFile (name + ".wav");
            auto c = std::make_shared<AudioClip>();
            if (! readAudio (f, c->audio, c->sampleRate, 2)) continue;
            if (c->audio.getMagnitude (0, c->audio.getNumSamples()) < 0.003f) continue;   // the song has no such part
            c->file = f;
            auto t = std::make_unique<Track>();
            t->name = stemTitle (name);
            t->isAudio = true;
            t->stem = name;
            t->clip = c;
            t->mute = true;
            t->gain = 1.0f;
            t->reverb = 0.0f;
            song->tracks.push_back (std::move (t));
        }

    // --- restyled song: the original vocal, re-timed to the new tempo, as a practice guide ---------
    if (meta.isObject() && meta["guide"].isObject())
    {
        const auto& g = meta["guide"];
        const double fromBpm = g["from_bpm"], toBpm = g["to_bpm"], srcStart = g["src_start"];
        const auto cache = folder.getChildFile ("guide_vocal_" + juce::String (toBpm, 2) + "bpm.wav");
        double gsr = 44100;
        if (! readAudio (cache, song->guideVocal, gsr, 2))
        {
            juce::AudioBuffer<float> orig;
            if (fromBpm > 0 && toBpm > 0 && readAudio (folder.getChildFile (g["file"].toString()), orig, gsr, 2))
            {
                // the arrangement's t = 0 is the original's srcStart (may be before the audio starts)
                const int offset = (int) std::llround (srcStart * gsr);
                juce::AudioBuffer<float> trimmed (orig.getNumChannels(), juce::jmax (1, orig.getNumSamples() - juce::jmax (0, offset) + juce::jmax (0, -offset)));
                trimmed.clear();
                for (int c = 0; c < orig.getNumChannels(); ++c)
                    if (offset >= 0) trimmed.copyFrom (c, 0, orig, c, offset, juce::jmax (0, orig.getNumSamples() - offset));
                    else trimmed.copyFrom (c, -offset, orig, c, 0, orig.getNumSamples());
                song->guideVocal = tempo::changeTempo (trimmed, gsr, fromBpm, toBpm, true);
                juce::String err;
                tempo::writeWav (cache, song->guideVocal, gsr, err);   // next load is instant
            }
        }
        song->guideAligned = song->guideVocal.getNumSamples() > 0;
        song->referenceSampleRate = gsr;
        return song;
    }

    // --- reference audio (optional; skipped once the arrangement has been spliced) ----------------
    if (! song->referenceAligned) return song;
    double sr = 44100, sr2 = 44100;
    readAudio (folder.getChildFile ("mix.wav"), song->referenceMix, sr, 2);
    readAudio (folder.getChildFile ("stems").getChildFile ("vocals.wav"), song->guideVocal, sr2, 2);
    song->referenceSampleRate = sr;
    return song;
}

juce::ValueTree Song::mixerState() const
{
    juce::ValueTree mix ("MIXER");
    for (auto& t : tracks)
    {
        juce::ValueTree v ("TRACK");
        v.setProperty ("name", t->name, nullptr);
        v.setProperty ("instrument", instrumentNames()[t->instrument.load()], nullptr);
        v.setProperty ("gain", t->gain.load(), nullptr);
        v.setProperty ("pan", t->pan.load(), nullptr);
        v.setProperty ("reverb", t->reverb.load(), nullptr);
        v.setProperty ("mute", t->mute.load(), nullptr);
        v.setProperty ("solo", t->solo.load(), nullptr);
        v.setProperty ("tone", t->tone.load(), nullptr);
        v.setProperty ("attack", t->attack.load(), nullptr);
        v.setProperty ("release", t->release.load(), nullptr);
        v.setProperty ("octave", t->octave.load(), nullptr);
        const int src = t->sidechainSource.load();
        v.setProperty ("sidechain", src >= 0 && src < (int) tracks.size() ? tracks[(size_t) src]->name : juce::String(), nullptr);
        v.setProperty ("sidechainAmount", t->sidechainAmount.load(), nullptr);
        v.setProperty ("sidechainRelease", t->sidechainRelease.load(), nullptr);

        // Sample paths are stored relative to the project folder when the file lives inside it.
        auto pathOf = [this] (const juce::File& f)
        {
            return f.isAChildOf (folder) ? f.getRelativePathFrom (folder) : f.getFullPathName();
        };
        if (t->sample != nullptr)
        {
            v.setProperty ("sample", pathOf (t->sample->file), nullptr);
            v.setProperty ("sampleRoot", t->sample->rootNote, nullptr);
        }
        for (int n = 0; n < 128; ++n)
            if (auto& s = t->noteSamples[(size_t) n])
            {
                juce::ValueTree ns ("NOTESAMPLE");
                ns.setProperty ("note", n, nullptr);
                ns.setProperty ("file", pathOf (s->file), nullptr);
                v.appendChild (ns, nullptr);
            }
        mix.appendChild (v, nullptr);
    }
    mix.setProperty ("masterLimiter", masterLimiter.load(), nullptr);
    return mix;
}

void Song::applyMixerState (const juce::ValueTree& mix)
{
    masterLimiter = (bool) mix.getProperty ("masterLimiter", masterLimiter.load());
    auto resolve = [this] (const juce::String& p)
    {
        return juce::File::isAbsolutePath (p) ? juce::File (p) : folder.getChildFile (p);
    };

    for (auto v : mix)
        for (auto& t : tracks)
            if (t->name == v["name"].toString())
            {
                t->sidechainSource  = trackIndex (v["sidechain"].toString());
                t->sidechainAmount  = (float) v.getProperty ("sidechainAmount", t->sidechainAmount.load());
                t->sidechainRelease = (float) v.getProperty ("sidechainRelease", t->sidechainRelease.load());
                juce::String err;
                if (v.hasProperty ("sample"))
                    if (auto s = loadSampleFile (resolve (v["sample"].toString()), err))
                    {
                        std::const_pointer_cast<SampleData> (s)->rootNote = (int) v.getProperty ("sampleRoot", 60);
                        t->sample = s;
                    }
                for (auto ns : v)
                    if (ns.hasType ("NOTESAMPLE"))
                        if (auto s = loadSampleFile (resolve (ns["file"].toString()), err))
                            t->noteSamples[(size_t) juce::jlimit (0, 127, (int) ns["note"])] = s;

                t->instrument = (int) instrumentFromName (v["instrument"].toString(), (Instrument) t->instrument.load());
                t->gain   = (float) v.getProperty ("gain", t->gain.load());
                t->pan    = (float) v.getProperty ("pan", t->pan.load());
                t->reverb = (float) v.getProperty ("reverb", t->reverb.load());
                t->mute   = (bool)  v.getProperty ("mute", t->mute.load());
                t->solo   = (bool)  v.getProperty ("solo", t->solo.load());
                t->tone    = (float) v.getProperty ("tone", t->tone.load());
                t->attack  = (float) v.getProperty ("attack", t->attack.load());
                t->release = (float) v.getProperty ("release", t->release.load());
                t->octave  = (int)   v.getProperty ("octave", t->octave.load());
            }
}
