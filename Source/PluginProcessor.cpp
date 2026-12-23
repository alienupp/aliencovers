#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "GenrePresets.h"
#include "TempoTools.h"

namespace
{
// Drum pads record into one track per drum group, like the transcription does.
struct PadGroup { const char* name; Instrument kit; };
const PadGroup padGroups[] = {
    { "Pad Kick",   Instrument::DrumKit },
    { "Pad Snare",  Instrument::DrumKit },
    { "Pad Hi-Hat", Instrument::DrumKit },
    { "Pad Perc",   Instrument::DrumKit },
};

int padGroupForNote (int note)
{
    switch (note)
    {
        case 35: case 36:                     return 0;
        case 37: case 38: case 39: case 40:   return 1;
        case 42: case 44: case 46: case 49: case 51: case 52: case 53: case 55: case 57: case 59: return 2;
        default:                              return 3;
    }
}

void sortNotes (std::vector<NoteEvent>& v)
{
    std::sort (v.begin(), v.end(), [] (const NoteEvent& a, const NoteEvent& b) { return a.start < b.start; });
}

double lastNoteEnd (const Song& s)
{
    double d = 0;
    for (auto& t : s.tracks)
    {
        for (auto& n : t->notes) d = juce::jmax (d, n.end);
        d = juce::jmax (d, t->audioEnd());
    }
    return d;
}

// The beat grid and the chords follow CUT (ripple delete) and DUPLICATE.
void spliceTimeline (Song& s, double a, double b, bool duplicate)
{
    const double len = b - a;
    if (s.beats.size() >= 4)
    {
        std::vector<std::pair<double, int>> old, out;   // time, position in the bar
        for (size_t i = 0; i < s.beats.size(); ++i) old.push_back ({ s.beats[i], (int) ((i + 4 - (size_t) s.downbeat) % 4) });
        constexpr double tol = 0.02;   // a cut on the beat keeps that beat
        for (auto& [t, bar] : old)
        {
            const bool inside = t >= a - tol && t < b - tol;
            if (! inside && t >= b - tol) out.push_back ({ duplicate ? t + len : t - len, bar });
            else if (! inside) out.push_back ({ t, bar });
            else if (duplicate) { out.push_back ({ t, bar }); out.push_back ({ t + len, bar }); }
        }
        std::sort (out.begin(), out.end());
        s.beats.clear();
        for (auto& [t, bar] : out)
            if (s.beats.empty() || t > s.beats.back() + 0.05) s.beats.push_back (t);
        s.downbeat = 0;
        for (size_t i = 0; i < out.size() && i < 4; ++i)
            if (out[i].second == 0) { s.downbeat = (int) i; break; }
    }
    std::vector<Song::ChordMark> chords;
    juce::String before;   // the chord sounding where the cut closes
    for (auto& c : s.chords)
    {
        if (c.time < a - 0.02) chords.push_back (c);
        else if (c.time < b - 0.02)
        {
            if (duplicate) { chords.push_back (c); chords.push_back ({ c.time + len, c.name }); }
            else before = c.name;
        }
        else chords.push_back ({ duplicate ? c.time + len : c.time - len, c.name });
    }
    if (before.isNotEmpty())
    {
        bool taken = false;
        for (auto& c : chords) taken |= std::abs (c.time - a) < 0.05;
        if (! taken) chords.push_back ({ a, before });
    }
    std::sort (chords.begin(), chords.end(), [] (const Song::ChordMark& x, const Song::ChordMark& y) { return x.time < y.time; });
    s.chords = std::move (chords);
}
} // namespace

AlienCoversProcessor::AlienCoversProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)   // vocal takes
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      params (*this, nullptr, "PARAMS", createLayout())
{
    ac::lang::initialise();
    pendingPads.ensureStorageAllocated (256);

    engine.onProgress = [this] (float f, const juce::String& msg)
    {
        engineProgress = f;
        engineStatus = ac::lang::engineMessage (msg);
    };
    engine.onFinished = [this] (const juce::File& folder)
    {
        engineBusy = false;
        juce::String err;
        if (loadSongFolder (folder, err))
        {
            engineStatus = ac::trf ("Ready: %1", song->title);
            if (importQuantize > 0)
            {
                quantizeRange (-1, 0, song->duration + 1.0, song->gridDivision == 3 ? 1.0 / 3.0 : 0.25, (float) importQuantize);
                undoStack.clear();
            }
            importQuantize = 0;
        }
        else { engineStatus = TRANS ("Load failed"); engineError = err; }
    };
    engine.onFailed = [this] (const juce::String& err)
    {
        engineBusy = false;
        engineStatus = TRANS ("Analysis failed");
        engineError = ac::lang::engineMessage (err);
    };
}

AlienCoversProcessor::~AlienCoversProcessor()
{
    exportState->cancel = true;
    for (int i = 0; i < 500 && exportState->running.load(); ++i) juce::Thread::sleep (10);   // the export thread uses `this`
    stopTakeRecording();
    voiceEngine.cancel();
    writerThread.stopThread (2000);
    saveProject();
    pluginHost.closeAll();
}

juce::AudioProcessorValueTreeState::ParameterLayout AlienCoversProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "master", 1 }, TRANS ("Master"), NormalisableRange<float> (0.0f, 1.5f), 0.8f));
    l.add (std::make_unique<AudioParameterInt>   (ParameterID { "transpose", 1 }, "Transpose", -12, 12, 0));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "speed", 1 }, "Speed", NormalisableRange<float> (0.5f, 2.0f, 0.0f), 1.0f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "reference", 1 }, "Original Mix", NormalisableRange<float> (0.0f, 1.0f), 0.0f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "guide", 1 }, "Guide Vocal", NormalisableRange<float> (0.0f, 1.0f), 0.0f));
    l.add (std::make_unique<AudioParameterBool>  (ParameterID { "hostsync", 1 }, "Follow Host", true));
    // plugin only: off = MIDI channel N plays track N (multi-channel sequences from the DAW)
    l.add (std::make_unique<AudioParameterBool>  (ParameterID { "midisel", 1 }, "Keyboard Plays Selected Track", true));
    return l;
}

CoverPlayer::Settings AlienCoversProcessor::currentSettings() const
{
    CoverPlayer::Settings s;
    s.masterGain     = params.getRawParameterValue ("master")->load();
    s.transpose      = (int) params.getRawParameterValue ("transpose")->load();
    s.speed          = params.getRawParameterValue ("speed")->load();
    s.referenceGain  = params.getRawParameterValue ("reference")->load();
    s.guideVocalGain = params.getRawParameterValue ("guide")->load();
    if (auto sg = song; sg != nullptr && ! sg->referenceAligned)
    {
        s.referenceGain = 0;   // the arrangement was spliced or restyled; the original no longer lines up
        if (! sg->guideAligned) s.guideVocalGain = 0;   // ...except a restyled song's re-timed guide vocal
    }
    return s;
}

bool AlienCoversProcessor::followsHost() const
{
    return wrapperType != wrapperType_Standalone && params.getRawParameterValue ("hostsync")->load() > 0.5f;
}

void AlienCoversProcessor::prepareToPlay (double sr, int samplesPerBlock)
{
    sampleRate = sr;
    maxBlock = juce::jmax (64, samplesPerBlock);
    monitorBuf.setSize (2, juce::jmax (maxBlock, 8192));
    const juce::ScopedLock sl (songLock);
    player.prepare (sr, maxBlock);
    player.setSong (song.get());
    player.seek (position.load());
}

bool AlienCoversProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    return (layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
            || layouts.getMainOutputChannelSet() == juce::AudioChannelSet::mono())
        && (in.isDisabled() || in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono());
}

void AlienCoversProcessor::stop()
{
    playing = false;
    if (recording.load()) setRecording (false);
}

void AlienCoversProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    captureInput (buffer);   // vocal take recording / monitoring (before the buffer is overwritten)
    if (exporting.load())   // the export thread is rendering through the same mixer
    {
        buffer.clear();
        midi.clear();
        return;
    }
    const juce::ScopedTryLock sl (songLock);
    if (! sl.isLocked() || song == nullptr)
    {
        buffer.clear();
        renderPreview (buffer);
        return;
    }

    const auto settings = currentSettings();
    const bool hostMode = followsHost();

    // --- transport ------------------------------------------------------------------------
    bool run = playing.load();
    if (hostMode)
    {
        bool hp = false;
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
            {
                hp = pos->getIsPlaying();
                if (hp)
                    if (auto t = pos->getTimeInSeconds())
                    {
                        const double target = juce::jmax (0.0, *t * settings.speed);
                        if (std::abs (player.getPosition() - target) > 0.05) player.seek (target);
                    }
            }
        hostPlaying = hp;
        run = hp || playing.load();
    }

    const double req = seekRequest.exchange (-1.0);
    if (req >= 0.0) { player.seek (req); lastBeat = -1; }

    if (wasPlaying && ! run) player.allNotesOff();
    wasPlaying = run;

    // --- live input: MIDI keyboard -> selected track (or channel N -> track N), and drum pads --------
    const bool toSelected = wrapperType == wrapperType_Standalone || params.getRawParameterValue ("midisel")->load() > 0.5f;
    const bool capture = recording.load() && run;
    const double recStep = settings.speed / sampleRate;
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        const int track = toSelected ? liveTrack.load() : m.getChannel() - 1;
        const double when = player.getPosition() + meta.samplePosition * recStep;
        if (m.isNoteOn())
        {
            player.liveNoteOn (track, m.getNoteNumber(), m.getFloatVelocity(), settings);
            if (capture) pushRecEvent (track, m.getNoteNumber(), m.getFloatVelocity(), when);
        }
        else if (m.isNoteOff())
        {
            player.liveNoteOff (track, m.getNoteNumber(), settings);
            if (capture) pushRecEvent (track, m.getNoteNumber(), 0.0f, when);
        }
        else if (m.isAllNotesOff() || m.isAllSoundOff()) player.allNotesOff();
    }
    midi.clear();
    {
        const juce::SpinLock::ScopedTryLockType pl (padLock);
        if (pl.isLocked())
        {
            for (auto& p : pendingPads)
            {
                if (p.velocity > 0) player.liveNoteOn (p.track, p.note, p.velocity, settings);
                else player.liveNoteOff (p.track, p.note, settings);
                if (p.record && capture) pushRecEvent (p.track, p.note, p.velocity, player.getPosition());
            }
            pendingPads.clearQuick();
        }
    }

    // --- render, splitting at loop boundaries and at the prepared block size --------------------
    // Internal transport = standalone, or a plugin played with its own PLAY while the host is stopped.
    const bool internalTransport = ! hostMode || ! hostPlaying.load();
    const bool looping = run && internalTransport && loopEnabled.load() && loopEnd.load() > loopStart.load() + 0.05;
    const double secPerSample = settings.speed / sampleRate;
    const int numCh = buffer.getNumChannels();

    int done = 0;
    while (done < buffer.getNumSamples())
    {
        int n = juce::jmin (maxBlock, buffer.getNumSamples() - done);
        if (looping)
        {
            if (player.getPosition() >= loopEnd.load() - 1.0e-6 || player.getPosition() < loopStart.load() - 0.25)
            {
                player.seek (loopStart.load());
                lastBeat = -1;
            }
            const int toEnd = (int) std::ceil ((loopEnd.load() - player.getPosition()) / secPerSample);
            n = juce::jlimit (1, n, toEnd);
        }

        const double startPos = player.getPosition();
        juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), numCh, done, n);
        player.process (view, n, run, settings);

        if (run && metronome.load())
        {
            for (int i = 0; i < n; ++i)
            {
                const auto beat = (juce::int64) std::floor (song->beatAt (startPos + i * secPerSample) + 1.0e-6);
                if (beat != lastBeat)
                {
                    lastBeat = beat;
                    clickRemaining = (int) (0.03 * sampleRate);
                    clickFreq = (((beat % 4) + 4) % 4 == 0) ? 1700.0f : 1100.0f;
                    clickPhase = 0;
                }
                if (clickRemaining > 0)
                {
                    const float env = (float) clickRemaining / (float) (0.03 * sampleRate);
                    const float v = std::sin (clickPhase) * env * env * 0.35f;
                    clickPhase += juce::MathConstants<float>::twoPi * clickFreq / (float) sampleRate;
                    --clickRemaining;
                    for (int c = 0; c < numCh; ++c) view.addSample (c, i, v);
                }
            }
        }
        done += n;
    }

    position = player.getPosition();
    if (internalTransport && run && ! looping && ! recording.load() && position.load() > song->duration + 2.0)
    {
        playing = false;
        seekRequest = 0.0;
    }
    renderPreview (buffer);
    mixMonitor (buffer);
}

void AlienCoversProcessor::renderPreview (juce::AudioBuffer<float>& buffer)
{
    if (! previewPlaying.load()) return;
    const juce::SpinLock::ScopedTryLockType pl (previewLock);
    if (! pl.isLocked() || previewRaw == nullptr) return;

    const auto& src = *previewRaw;
    const int len = src.getNumSamples();
    const double step = previewRate / sampleRate;
    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        const int i0 = (int) previewPos;
        if (i0 + 1 >= len) { previewPlaying = false; break; }
        const float f = (float) (previewPos - i0);
        for (int c = 0; c < buffer.getNumChannels(); ++c)
        {
            const float* s = src.getReadPointer (juce::jmin (c, src.getNumChannels() - 1));
            buffer.addSample (c, i, s[i0] + f * (s[i0 + 1] - s[i0]));
        }
        previewPos += step;
    }
    previewFraction = (float) (previewPos / juce::jmax (1, len));
}

void AlienCoversProcessor::playPreview (std::shared_ptr<const juce::AudioBuffer<float>> audio, double audioSampleRate)
{
    stop();   // the song and the preview don't play together
    std::shared_ptr<const juce::AudioBuffer<float>> old;
    {
        const juce::SpinLock::ScopedLockType pl (previewLock);
        old = std::move (previewOwner);
        previewOwner = std::move (audio);
        previewRaw = previewOwner.get();
        previewRate = audioSampleRate;
        previewPos = 0;
        previewFraction = 0;
        previewPlaying = previewRaw != nullptr;
    }
}

void AlienCoversProcessor::stopPreview()
{
    previewPlaying = false;
    std::shared_ptr<const juce::AudioBuffer<float>> old;
    const juce::SpinLock::ScopedLockType pl (previewLock);
    old = std::move (previewOwner);
    previewRaw = nullptr;
}

// =============================================================================================
// Song loading / saving
// =============================================================================================
bool AlienCoversProcessor::loadSongFolder (const juce::File& folder, juce::String& error, const juce::ValueTree* mixerOverride)
{
    auto loaded = Song::loadFromFolder (folder, error);
    if (loaded == nullptr) return false;

    juce::ValueTree mix;
    if (mixerOverride != nullptr) mix = *mixerOverride;
    else if (auto xml = juce::parseXML (loaded->mixerFile())) mix = juce::ValueTree::fromXml (*xml);
    if (mix.isValid()) applyFullMixerState (*loaded, mix);

    installSong (std::move (loaded));
    loopEnabled = false;
    return true;
}

void AlienCoversProcessor::installSong (std::shared_ptr<Song> s)
{
    saveProject();   // keep the outgoing project's mixer / plugin settings
    std::shared_ptr<Song> old;
    {
        const juce::ScopedLock sl (songLock);
        old = std::move (song);
        song = std::move (s);
        player.setSong (song.get());
        position = 0.0;
        playing = false;
    }
    if (old != nullptr) pluginHost.closeEditorsFor (*old);
    recording = false;
    undoStack.clear();
    ++songVersion;
    // `old` (and its plugins) is released here, on the message thread
}

std::unique_ptr<PluginSlot>* AlienCoversProcessor::slotRef (Song& s, int track, int slot)
{
    if (slot < 0 || slot >= numInserts) return nullptr;
    if (track < 0) return &s.masterInserts[(size_t) slot];
    if (track >= (int) s.tracks.size()) return nullptr;
    return &s.tracks[(size_t) track]->inserts[(size_t) slot];
}

void AlienCoversProcessor::applyFullMixerState (Song& s, const juce::ValueTree& mix)
{
    s.applyMixerState (mix);
    juce::StringArray failed;
    auto restore = [&] (const juce::ValueTree& node, bool instrument) -> std::unique_ptr<PluginSlot>
    {
        juce::String err;
        auto slot = pluginHost.restoreSlot (node, sampleRate, maxBlock, instrument, err);
        if (slot == nullptr) { failed.add (node["name"].toString() + ": " + err); return nullptr; }
        player.preparePlugin (*slot->instance);
        return slot;
    };

    for (auto v : mix)
    {
        if (v.hasType ("TRACK"))
        {
            const int ti = s.trackIndex (v["name"].toString());
            if (ti < 0) continue;
            auto& t = *s.tracks[(size_t) ti];
            for (auto p : v)
            {
                if (! p.hasType ("PLUGIN")) continue;
                if (p["kind"].toString() == "instrument") t.instrumentPlugin = restore (p, true);
                else if (auto* ref = slotRef (s, ti, (int) p["slot"])) *ref = restore (p, false);
            }
        }
        else if (v.hasType (TRANS ("MASTER")))
        {
            for (auto p : v)
                if (p.hasType ("PLUGIN"))
                    if (auto* ref = slotRef (s, -1, (int) p["slot"])) *ref = restore (p, false);
        }
    }
    if (! failed.isEmpty())
        engineError = TRANS ("Some plugins in this project could not be loaded:") + "\n" + failed.joinIntoString ("\n");
}

juce::ValueTree AlienCoversProcessor::fullMixerState() const
{
    auto s = song;
    if (s == nullptr) return {};
    auto mix = s->mixerState();
    for (int i = 0; i < (int) s->tracks.size() && i < mix.getNumChildren(); ++i)
    {
        auto& t = *s->tracks[(size_t) i];
        auto node = mix.getChild (i);
        if (t.instrumentPlugin != nullptr && t.instrumentPlugin->instance != nullptr)
        {
            auto p = pluginHost.saveSlot (*t.instrumentPlugin);
            p.setProperty ("kind", "instrument", nullptr);
            node.appendChild (p, nullptr);
        }
        for (int k = 0; k < numInserts; ++k)
            if (auto& slot = t.inserts[(size_t) k]; slot != nullptr && slot->instance != nullptr)
            {
                auto p = pluginHost.saveSlot (*slot);
                p.setProperty ("kind", "insert", nullptr);
                p.setProperty ("slot", k, nullptr);
                node.appendChild (p, nullptr);
            }
    }
    juce::ValueTree master (TRANS ("MASTER"));
    for (int k = 0; k < numInserts; ++k)
        if (auto& slot = s->masterInserts[(size_t) k]; slot != nullptr && slot->instance != nullptr)
        {
            auto p = pluginHost.saveSlot (*slot);
            p.setProperty ("slot", k, nullptr);
            master.appendChild (p, nullptr);
        }
    mix.appendChild (master, nullptr);
    return mix;
}

void AlienCoversProcessor::newBeat (double bpm)
{
    auto s = std::make_shared<Song>();
    s->title = "Beat " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S");
    s->folder = EngineRunner::songsFolder().getChildFile (s->title);
    s->folder.createDirectory();
    s->bpm = bpm;
    s->duration = 16 * 4 * 60.0 / bpm;   // 16 bars to start; grows as you record
    s->referenceAligned = false;

    installSong (std::move (s));
    ensurePadTrack();
    saveProject();
    ++songVersion;
}

bool AlienCoversProcessor::writeMidi (const juce::File& dest, juce::String& error, bool bake) const
{
    auto s = song;
    if (s == nullptr) { error = TRANS ("No song loaded"); return false; }

    const int ppq = 960;
    const int transpose = bake ? (int) params.getRawParameterValue ("transpose")->load() : 0;
    const double ticksPerSecond = s->bpm / 60.0 * ppq;

    juce::MidiFile mf;
    mf.setTicksPerQuarterNote (ppq);

    juce::MidiMessageSequence tempo;
    tempo.addEvent (juce::MidiMessage::tempoMetaEvent ((int) (60000000.0 / (s->bpm * (bake ? (double) params.getRawParameterValue ("speed")->load() : 1.0)))), 0);
    tempo.addEvent (juce::MidiMessage::timeSignatureMetaEvent (4, 4), 0);
    mf.addTrack (tempo);

    int melodicChannel = 1;
    for (auto& t : s->tracks)
    {
        if (bake && t->notes.empty()) continue;   // (audio and empty tracks have nothing to export)
        int ch = 10;
        if (! t->isDrums)
        {
            ch = melodicChannel++;
            if (ch == 10) ch = melodicChannel++;
            if (melodicChannel > 16) melodicChannel = 1;
        }
        juce::MidiMessageSequence seq;
        seq.addEvent (juce::MidiMessage::textMetaEvent (3, t->name), 0);
        const int shift = t->isDrums ? 0 : transpose + (bake ? 12 * t->octave.load() : 0);
        for (auto& n : t->notes)
        {
            const int note = juce::jlimit (0, 127, n.note + shift);
            seq.addEvent (juce::MidiMessage::noteOn (ch, note, n.velocity), n.start * ticksPerSecond);
            seq.addEvent (juce::MidiMessage::noteOff (ch, note), n.end * ticksPerSecond);
        }
        seq.updateMatchedPairs();
        mf.addTrack (seq);
    }

    dest.deleteFile();
    juce::FileOutputStream out (dest);
    if (! out.openedOk() || ! mf.writeTo (out)) { error = ac::trf ("Could not write %1", dest.getFullPathName()); return false; }
    return true;
}

void AlienCoversProcessor::saveProject()
{
    auto s = song;
    if (s == nullptr || ! s->folder.isDirectory()) return;

    juce::String err;
    writeMidi (s->midiFile(), err, false);

    // Keep whatever the engine wrote (source, stems...) and update the parts we own.
    auto jsonFile = s->folder.getChildFile ("song.json");
    juce::var meta = juce::JSON::parse (jsonFile);
    auto* obj = meta.getDynamicObject();
    juce::DynamicObject::Ptr fresh;
    if (obj == nullptr) { fresh = new juce::DynamicObject(); obj = fresh.get(); meta = juce::var (fresh.get()); }

    obj->setProperty ("version", 1);
    obj->setProperty ("title", s->title);
    obj->setProperty ("bpm", s->bpm);
    obj->setProperty ("key", s->key);
    obj->setProperty ("duration", s->duration);
    obj->setProperty ("midi", "song.mid");
    obj->setProperty ("quantize", s->quantize);
    obj->setProperty ("reference_aligned", s->referenceAligned);
    if (! s->guideAligned) obj->removeProperty ("guide");   // an edit broke the re-timed guide's alignment
    juce::Array<juce::var> tracks;
    for (auto& t : s->tracks)
    {
        juce::DynamicObject::Ptr o = new juce::DynamicObject();
        o->setProperty ("name", t->name);
        o->setProperty ("instrument", instrumentNames()[t->instrument.load()]);
        o->setProperty ("is_drum", t->isDrums);
        o->setProperty ("muted", t->mute.load());
        o->setProperty ("notes", (int) t->notes.size());
        if (std::any_of (t->notes.begin(), t->notes.end(), [] (const NoteEvent& n) { return n.nudge != 0; }))
        {
            // in the order the notes come back from song.mid
            auto v = t->notes;
            const double ticks = s->bpm / 60.0 * 960;
            auto tick = [ticks] (const NoteEvent& n) { return std::llround (n.start * ticks); };
            std::stable_sort (v.begin(), v.end(), [&] (const NoteEvent& x, const NoteEvent& y) { return tick (x) != tick (y) ? tick (x) < tick (y) : x.note < y.note; });
            juce::Array<juce::var> played;
            for (auto& n : v) played.add (std::round (n.nudge * 1.0e5) / 1.0e5);
            o->setProperty ("nudge", played);
        }
        if (t->isAudio)
        {
            auto rel = [&s] (const ClipPtr& c) -> juce::String
            {
                if (c == nullptr) return {};
                return c->file.isAChildOf (s->folder) ? c->file.getRelativePathFrom (s->folder) : c->file.getFullPathName();
            };
            o->setProperty ("audio_file", rel (t->clip));
            o->setProperty ("audio_start", t->clip != nullptr ? t->clip->start : 0.0);
            if (t->isStem()) o->setProperty ("stem", t->stem);
            if (! t->regions.empty())
            {
                juce::Array<juce::var> rs;
                for (auto& r : t->regions) rs.add (juce::Array<juce::var> { r.at, r.from, r.len });
                o->setProperty ("regions", rs);
            }
            if (t->tunedClip != nullptr) o->setProperty ("tuned_file", rel (t->tunedClip));
            if (t->voiceSource != nullptr) o->setProperty ("voice_source_file", rel (t->voiceSource));
            o->setProperty ("use_tuned", t->useTuned.load());
            juce::DynamicObject::Ptr tune = new juce::DynamicObject();
            tune->setProperty ("mode", t->tune.mode);
            tune->setProperty ("guide", t->tune.guideTrack);
            tune->setProperty ("amount", t->tune.amount);
            tune->setProperty ("speed", t->tune.speed);
            tune->setProperty ("flatten", t->tune.flatten);
            tune->setProperty ("formants", t->tune.formants);
            juce::DynamicObject::Ptr ov = new juce::DynamicObject();
            for (auto& [k, v] : t->tune.overrides) ov->setProperty (juce::String (k), v);
            tune->setProperty ("overrides", juce::var (ov.get()));
            o->setProperty ("tune", juce::var (tune.get()));
        }
        tracks.add (juce::var (o.get()));
    }
    obj->setProperty ("tracks", tracks);
    obj->setProperty ("stems_loaded", true);   // from now on the track list above decides which stems are in the project
    if (! s->referenceAligned && s->beats.size() >= 4)
    {
        juce::Array<juce::var> beats;
        for (double b : s->beats) beats.add (b);
        obj->setProperty ("edited_beats", beats);
        obj->setProperty ("edited_downbeat", s->downbeat);
    }
    else { obj->removeProperty ("edited_beats"); obj->removeProperty ("edited_downbeat"); }

    // Chords edited in the piano roll replace the detected ones. Each entry keeps its time, and for an
    // analysed song also the nearest beat, so Restyle uses the corrected harmony.
    if (s->chordsEdited || (! s->referenceAligned && ! s->chords.empty()))
    {
        juce::Array<juce::var> chords;
        for (auto& c : s->chords)
        {
            juce::DynamicObject::Ptr o = new juce::DynamicObject();
            int root = -1;
            juce::String quality;
            const bool ok = parseChordName (c.name, root, quality);
            o->setProperty ("time", c.time);
            o->setProperty ("name", ok ? c.name : juce::String ("N"));
            o->setProperty ("root", ok ? root : -1);
            o->setProperty ("quality", quality);
            if (! s->beats.empty())
            {
                const auto it = std::lower_bound (s->beats.begin(), s->beats.end(), c.time);
                int b = (int) (it - s->beats.begin());
                if (b > 0 && (b == (int) s->beats.size() || c.time - s->beats[(size_t) b - 1] < s->beats[(size_t) b] - c.time)) --b;
                o->setProperty ("beat", b);
                o->setProperty ("beats", 2);
            }
            chords.add (juce::var (o.get()));
        }
        obj->setProperty ("chords", chords);
        obj->setProperty ("chords_edited", true);
    }
    jsonFile.replaceWithText (juce::JSON::toString (meta));

    if (auto xml = fullMixerState().createXml()) xml->writeTo (s->mixerFile());
    mixerDirty = false;
}

// =============================================================================================
// Editing
// =============================================================================================
void AlienCoversProcessor::pushUndo()
{
    auto s = song;
    if (s == nullptr) return;
    Snapshot snap;
    snap.numTracks = s->tracks.size();
    snap.duration = s->duration;
    snap.referenceAligned = s->referenceAligned;
    snap.guideAligned = s->guideAligned;
    snap.beats = s->beats;
    snap.downbeat = s->downbeat;
    snap.chords = s->chords;
    for (auto& t : s->tracks)
    {
        snap.notes.push_back (t->notes);
        snap.audio.push_back ({ t->clip, t->tunedClip, t->voiceSource, t->regions });   // shared, not copied
    }
    undoStack.push_back (std::move (snap));
    if (undoStack.size() > 40) undoStack.erase (undoStack.begin());
}

void AlienCoversProcessor::editSong (std::function<void (Song&)> fn, bool undoable, bool save)
{
    if (song == nullptr) return;
    if (undoable) pushUndo();
    {
        const juce::ScopedLock sl (songLock);
        fn (*song);
        for (auto& t : song->tracks) sortNotes (t->notes);
        player.resync (false);
    }
    ++editVersion;
    if (save) saveProject();
}

bool AlienCoversProcessor::undo()
{
    if (undoStack.empty() || song == nullptr) return false;
    auto snap = std::move (undoStack.back());
    undoStack.pop_back();
    for (size_t i = snap.numTracks; i < song->tracks.size(); ++i) pluginHost.closeEditorsFor (*song->tracks[i]);
    std::vector<std::unique_ptr<Track>> removed;   // destroyed after the lock is released
    {
        const juce::ScopedLock sl (songLock);
        const bool removeTracks = song->tracks.size() > snap.numTracks;
        if (removeTracks)
        {
            for (size_t i = snap.numTracks; i < song->tracks.size(); ++i) removed.push_back (std::move (song->tracks[i]));
            song->tracks.resize (snap.numTracks);
            for (auto& t : song->tracks)
                if (t->sidechainSource.load() >= (int) snap.numTracks) t->sidechainSource = -1;
        }
        for (size_t i = 0; i < song->tracks.size() && i < snap.notes.size(); ++i)
        {
            auto& t = *song->tracks[i];
            t.notes = std::move (snap.notes[i]);
            std::swap (t.clip, snap.audio[i].clip);   // (swapped: the old clips are released after the lock)
            std::swap (t.tunedClip, snap.audio[i].tuned);
            std::swap (t.voiceSource, snap.audio[i].source);
            t.regions = std::move (snap.audio[i].regions);
        }
        song->beats = std::move (snap.beats);
        song->downbeat = snap.downbeat;
        song->chords = std::move (snap.chords);
        song->duration = snap.duration;
        song->referenceAligned = snap.referenceAligned;
        song->guideAligned = snap.guideAligned;
        player.resync (removeTracks);
    }
    ++editVersion;
    ++songVersion;   // the track list may have changed; rebuild the UI
    saveProject();
    return true;
}

void AlienCoversProcessor::cutRange (double a, double b)
{
    if (b <= a) return;
    const double len = b - a;
    editSong ([a, b, len] (Song& s)
    {
        for (auto& t : s.tracks)
        {
            std::vector<NoteEvent> out;
            for (auto n : t->notes)
            {
                if (n.start >= a && n.start < b) continue;            // inside the cut
                if (n.start < a && n.end > a) n.end = a;              // overlapping into the cut: trim
                if (n.start >= b) { n.start -= len; n.end -= len; }   // after: ripple left
                out.push_back (n);
            }
            t->notes = std::move (out);
            if (t->isAudio) cutRegions (t->regions, a, b);
        }
        spliceTimeline (s, a, b, false);
        s.duration = juce::jmax (1.0, s.duration - len);
        s.referenceAligned = false;
        s.guideAligned = false;
    }, true);
}

void AlienCoversProcessor::duplicateRange (double a, double b)
{
    if (b <= a) return;
    const double len = b - a;
    editSong ([a, b, len] (Song& s)
    {
        for (auto& t : s.tracks)
        {
            std::vector<NoteEvent> out;
            for (auto n : t->notes)
            {
                if (n.start >= a && n.start < b)
                {
                    out.push_back (n);
                    NoteEvent copy = n;
                    copy.end = juce::jmin (copy.end, b);
                    copy.start += len; copy.end += len;
                    out.push_back (copy);
                }
                else
                {
                    if (n.start >= b) { n.start += len; n.end += len; }
                    out.push_back (n);
                }
            }
            t->notes = std::move (out);
            if (t->isAudio) duplicateRegions (t->regions, a, b);
        }
        spliceTimeline (s, a, b, true);
        s.duration += len;
        s.referenceAligned = false;
        s.guideAligned = false;
    }, true);
}

void AlienCoversProcessor::clearRange (int track, double a, double b)
{
    editSong ([track, a, b] (Song& s)
    {
        for (int i = 0; i < (int) s.tracks.size(); ++i)
        {
            if (track >= 0 && i != track) continue;
            auto& v = s.tracks[(size_t) i]->notes;
            v.erase (std::remove_if (v.begin(), v.end(), [a, b] (const NoteEvent& n) { return n.start >= a && n.start < b; }), v.end());
        }
    }, true);
}

// Strength is measured from where each note was played, so it can be turned up and down again.
static void applyQuantize (Song& s, int track, double a, double b, double gridBeats, float strength)
{
    for (int i = 0; i < (int) s.tracks.size(); ++i)
    {
        if (track >= 0 && i != track) continue;
        auto& v = s.tracks[(size_t) i]->notes;
        for (auto& n : v)
        {
            if (n.start < a || n.start >= b) continue;
            const double len = n.end - n.start, played = juce::jmax (0.0, n.start + n.nudge);
            n.start = played + (s.snapToBeats (played, gridBeats) - played) * strength;   // the song's own beats, even if the tempo drifts
            n.end = n.start + len;
            n.nudge = std::abs (played - n.start) < 1.0e-6 ? 0.0 : played - n.start;
        }
        // two hits that landed on the same line would only double each other: keep the louder one
        std::stable_sort (v.begin(), v.end(), [] (const NoteEvent& x, const NoteEvent& y) { return x.note != y.note ? x.note < y.note : x.start < y.start; });
        std::vector<NoteEvent> out;
        for (auto& n : v)
        {
            const bool same = ! out.empty() && out.back().note == n.note && n.start >= a && n.start < b;
            if (same && n.start - out.back().start < 0.005)
            {
                out.back().velocity = juce::jmax (out.back().velocity, n.velocity);
                out.back().end = juce::jmax (out.back().end, n.end);
                continue;
            }
            if (same && out.back().end > n.start) out.back().end = n.start;   // a string can't ring over its own next note
            out.push_back (n);
        }
        std::sort (out.begin(), out.end(), [] (const NoteEvent& x, const NoteEvent& y) { return x.start < y.start; });
        v = std::move (out);
    }
    if (track < 0) s.quantize = strength;
}

void AlienCoversProcessor::quantizeRange (int track, double a, double b, double gridBeats, float strength)
{
    editSong ([=] (Song& s) { applyQuantize (s, track, a, b, gridBeats, strength); }, true);
}

void AlienCoversProcessor::beginQuantize()
{
    quantizeBase.clear();
    if (song == nullptr) return;
    pushUndo();
    quantizeWas = song->quantize;
    for (auto& t : song->tracks) quantizeBase.push_back (t->notes);
}

void AlienCoversProcessor::previewQuantize (int track, double a, double b, double gridBeats, float strength)
{
    if (song == nullptr || quantizeBase.size() != song->tracks.size()) return;
    editSong ([=] (Song& s)
    {
        for (size_t i = 0; i < s.tracks.size(); ++i) s.tracks[i]->notes = quantizeBase[i];
        s.quantize = quantizeWas;
        applyQuantize (s, track, a, b, gridBeats, strength);
    }, false, false);
}

void AlienCoversProcessor::endQuantize (bool keep)
{
    if (song == nullptr || quantizeBase.size() != song->tracks.size()) { quantizeBase.clear(); return; }
    if (! keep) { undo(); song->quantize = quantizeWas; }
    quantizeBase.clear();
    saveProject();
}
// =============================================================================================
// Drum pads
// =============================================================================================
int AlienCoversProcessor::padTrackIndex() const
{
    auto s = song;
    if (s == nullptr) return -1;
    for (int i = 0; i < (int) s->tracks.size(); ++i)
        if (s->tracks[(size_t) i]->name.startsWith ("Pad ")) return i;
    return -1;
}

int AlienCoversProcessor::ensurePadTrack()
{
    if (song == nullptr) newBeat (100.0);
    int first = -1;
    editSong ([&first] (Song& s)
    {
        // new pads sound like the drums the song already has
        int songKit = -1;
        for (auto& t : s.tracks)
            if (songKit < 0 && t->isDrums && isDrumKit ((Instrument) t->instrument.load())) songKit = t->instrument.load();
        for (auto& g : padGroups)
        {
            bool exists = false;
            for (auto& t : s.tracks) exists |= t->name == g.name;
            if (exists) continue;
            auto t = std::make_unique<Track>();
            t->name = g.name;
            t->isDrums = true;
            t->instrument = songKit >= 0 ? songKit : (int) g.kit;
            t->reverb = 0.06f;
            s.tracks.push_back (std::move (t));
        }
    }, false, false);
    first = padTrackIndex();
    ++songVersion;
    return first;
}

void AlienCoversProcessor::setRecording (bool shouldRecord)
{
    if (shouldRecord && ! recording.load())
    {
        if (song == nullptr) ensurePadTrack();
        pushUndo();   // one undo step per recording take
        recFifo.reset();
        heldNotes.clear();
        recordedNotes = 0;
    }
    if (! shouldRecord && recording.load())
    {
        recording = false;
        drainRecordedNotes();
        // keys still held when recording stopped end here
        const double now = position.load();
        std::vector<RecEvent> open;
        for (auto& [k, ev] : heldNotes) open.push_back ({ ev.track, ev.note, 0.0f, juce::jmax (now, ev.time + 0.05) });
        for (auto& ev : open) pushRecEvent (ev.track, ev.note, 0.0f, ev.time);
        drainRecordedNotes();
        saveProject();
    }
    recording = shouldRecord;
}

void AlienCoversProcessor::pushRecEvent (int track, int note, float velocity, double time)
{
    const auto w = recFifo.write (1);
    if (w.blockSize1 > 0) recEvents[(size_t) w.startIndex1] = { track, note, velocity, time };
}

void AlienCoversProcessor::playKey (int note, float velocity)
{
    const juce::SpinLock::ScopedLockType pl (padLock);
    if (pendingPads.size() < 256) pendingPads.add ({ liveTrack.load(), juce::jlimit (0, 127, note), velocity, true });
}

void AlienCoversProcessor::drainRecordedNotes()
{
    std::vector<RecEvent> evs;
    {
        const auto r = recFifo.read (recFifo.getNumReady());
        r.forEach ([&] (int i) { evs.push_back (recEvents[(size_t) i]); });
    }
    auto s = song;
    if (evs.empty() || s == nullptr) return;

    std::vector<std::pair<int, NoteEvent>> finished;
    for (auto& e : evs)
    {
        const auto key = std::make_pair (e.track, e.note);
        auto held = heldNotes.find (key);
        if (held != heldNotes.end())   // note off (or a re-strike): close the held note
        {
            auto on = held->second;
            double end = e.time;
            if (end <= on.time) end = loopEnabled.load() ? juce::jmax (on.time + 0.05, loopEnd.load()) : on.time + 0.05;   // the loop wrapped
            const double len = juce::jmax (0.03, end - on.time);
            double start = on.time;
            if (quantizeRecording.load()) start = s->snapToBeats (start, 0.25);
            if (loopEnabled.load() && start >= loopEnd.load() - 1.0e-3) start = loopStart.load();   // snapped onto the loop end = its first beat
            finished.push_back ({ on.track, { start, start + len, on.note, on.velocity } });
            heldNotes.erase (held);
        }
        if (e.velocity > 0) heldNotes[key] = e;
    }
    if (finished.empty()) return;
    editSong ([&] (Song& sg)
    {
        for (auto& [ti, n] : finished)
        {
            if (ti < 0 || ti >= (int) sg.tracks.size() || sg.tracks[(size_t) ti]->isAudio) continue;
            sg.tracks[(size_t) ti]->notes.push_back (n);
            sg.duration = juce::jmax (sg.duration, n.end + 1.0);
            ++recordedNotes;
        }
    }, false, false);
}

void AlienCoversProcessor::padHit (int note, float velocity)
{
    if (song == nullptr || padTrackIndex() < 0) ensurePadTrack();
    auto s = song;
    const juce::String wanted = padGroups[padGroupForNote (note)].name;
    int track = -1;
    for (int i = 0; i < (int) s->tracks.size(); ++i)
        if (s->tracks[(size_t) i]->name == wanted) track = i;
    if (track < 0)   // this pad's track was deleted: make it again
    {
        ensurePadTrack();
        track = s->trackIndex (wanted);
        if (track < 0) return;
    }

    bool playLive = true;
    if (recording.load() && isPlaying()) s->tracks[(size_t) track]->mute = false;   // what you record, you hear back
    if (recording.load() && isPlaying())
    {
        double t = position.load();
        if (quantizeRecording.load())
        {
            t = s->snapToBeats (t, 0.25);   // 1/16 notes
            if (t > position.load() + 0.005 && (! s->anySolo() || s->tracks[(size_t) track]->solo.load())) playLive = false;          // snapped ahead: the sequencer will play it
        }
        editSong ([track, note, velocity, t] (Song& sg)
        {
            sg.tracks[(size_t) track]->notes.push_back ({ t, t + 0.1, note, velocity });
            sg.duration = juce::jmax (sg.duration, t + 1.0);
        }, false, false);
        ++recordedNotes;
    }

    if (playLive)
    {
        const juce::SpinLock::ScopedLockType pl (padLock);
        if (pendingPads.size() < 256) pendingPads.add ({ track, note, velocity });
    }
}

void AlienCoversProcessor::loadGenrePreset (int presetIndex, int bars, bool withBass, bool replaceExisting)
{
    const auto& presets = genrePresets();
    if (presetIndex < 0 || presetIndex >= (int) presets.size()) return;
    const auto& pr = presets[(size_t) presetIndex];
    bars = juce::jlimit (1, 16, bars);

    ensurePadTrack();
    auto s = song;
    if (s == nullptr) return;

    // A "beat project" only has pad tracks: it can adopt the preset's tempo. A cover keeps its tempo.
    bool beatProject = true;
    for (auto& t : s->tracks) beatProject &= t->name.startsWith ("Pad ");

    // Root note for the bass from the song key ("Eb minor" -> Eb), else C.
    static const juce::StringArray keys { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    const int keyIdx = juce::jmax (0, keys.indexOf (s->key.upToFirstOccurrenceOf (" ", false, false)));
    int root = 29 + ((keyIdx - 5 + 12) % 12);                    // F1..E2: 808 register
    if (pr.bassInstrument != Instrument::Bass808) root += 12;    // other basses an octave up

    const double newBpm = beatProject ? pr.bpm : s->bpm;
    const double oldBpm = s->bpm;
    double start = 0;
    {
        if (loopEnabled.load() && loopEnd.load() > loopStart.load()) start = s->snapToBeats (loopStart.load(), 1.0);
        else start = juce::jmax (0.0, s->timeAtBeat (std::floor (s->beatAt (position.load()) / 4.0 + 1.0e-6) * 4.0));
        if (beatProject) start *= oldBpm / newBpm;
    }
    const double step = 60.0 / newBpm / 4.0;
    // On a song with analysed beats the loop follows them (real songs drift); otherwise a fixed tempo.
    const bool followBeats = ! beatProject && s->beats.size() >= 4;
    const double startBeat = followBeats ? s->beatAt (start) : 0.0;
    auto stepTime = [&, sp = s.get()] (double s16) { return followBeats ? sp->timeAtBeat (startBeat + s16 / 4.0) : start + s16 * step; };
    const double end = stepTime (bars * 16);

    editSong ([&] (Song& sg)
    {
        if (beatProject && std::abs (newBpm - oldBpm) > 1.0e-6)
        {
            const double f = oldBpm / newBpm;   // keep existing beats on the same bar/step
            for (auto& t : sg.tracks)
                for (auto& n : t->notes) { n.start *= f; n.end *= f; }
            sg.duration *= f;
            sg.bpm = newBpm;
        }

        auto findTrack = [&sg] (const juce::String& name) -> Track*
        {
            for (auto& t : sg.tracks) if (t->name == name) return t.get();
            return nullptr;
        };

        Track* bassTrack = nullptr;
        if (withBass && ! pr.bass.empty())
        {
            bassTrack = findTrack ("Pad Bass");
            if (bassTrack == nullptr)
            {
                auto t = std::make_unique<Track>();
                t->name = "Pad Bass";
                t->reverb = 0.04f;
                bassTrack = t.get();
                sg.tracks.push_back (std::move (t));
            }
            bassTrack->instrument = (int) pr.bassInstrument;
        }

        for (auto& t : sg.tracks)
        {
            if (! t->name.startsWith ("Pad ")) continue;
            if (t->isDrums) t->instrument = (int) pr.kit;
            if (replaceExisting && (t->isDrums || t.get() == bassTrack))
            {
                auto& v = t->notes;
                v.erase (std::remove_if (v.begin(), v.end(), [&] (const NoteEvent& n) { return n.start >= start - 1.0e-6 && n.start < end - 1.0e-6; }), v.end());
            }
        }

        auto timeOf = [&] (int s16)
        {
            return stepTime (s16 % 2 == 1 ? s16 + (double) pr.swing : (double) s16);
        };

        for (auto& line : pr.drums)
        {
            Track* tr = findTrack (padGroups[padGroupForNote (line.note)].name);
            if (tr == nullptr) continue;
            const int len = (int) std::strlen (line.steps);
            for (int s16 = 0; s16 < bars * 16; ++s16)
            {
                const char c = line.steps[s16 % len];
                const double t = timeOf (s16);
                switch (c)
                {
                    case 'X': tr->notes.push_back ({ t, t + 0.1, line.note, 1.0f });  break;
                    case 'x': tr->notes.push_back ({ t, t + 0.1, line.note, 0.82f }); break;
                    case 'o': tr->notes.push_back ({ t, t + 0.1, line.note, 0.5f });  break;
                    case 'r':
                        tr->notes.push_back ({ t, t + 0.05, line.note, 0.7f });
                        tr->notes.push_back ({ t + step * 0.5, t + step * 0.5 + 0.05, line.note, 0.55f });
                        break;
                    default: break;
                }
            }
        }

        if (bassTrack != nullptr)
        {
            const int phrase = 16 * juce::jmax (1, pr.bassBars);
            for (int rep = 0; rep * phrase < bars * 16; ++rep)
                for (auto& b : pr.bass)
                {
                    const int s16 = rep * phrase + b.step;
                    if (s16 >= bars * 16) continue;
                    const double t = timeOf (s16);
                    bassTrack->notes.push_back ({ t, t + b.length * step * 0.95, juce::jlimit (0, 127, root + b.semis), 0.9f });
                }
        }

        sg.duration = juce::jmax (sg.duration, end + 0.5);
    }, true);

    loopStart = start;
    loopEnd = end;
    loopEnabled = true;
    seek (start);
    ++loopVersion;
    ++songVersion;   // tempo / tracks / kits changed
}

// =============================================================================================
void AlienCoversProcessor::analyse (const juce::File& audioFile, const EngineRunner::Options& o)
{
    auto name = juce::File::createLegalFileName (audioFile.getFileNameWithoutExtension());
    auto out = EngineRunner::songsFolder().getChildFile (name);
    engineBusy = true;
    engineProgress = 0;
    engineError = {};
    engineStatus = TRANS ("Starting analysis engine...");
    // the engine writes the notes as played; they are quantized here, so the strength can be changed later
    importQuantize = o.quantize;
    auto raw = o;
    raw.quantize = 0;
    if (o.stemsFrom != juce::File()) out = o.stemsFrom.getSiblingFile (o.stemsFrom.getFileName() + " (new MIDI)").getNonexistentSibling();
    engine.start (audioFile, out, raw);
}

// =============================================================================================
// Piano roll
// =============================================================================================
void AlienCoversProcessor::setTrackNotes (int track, std::vector<NoteEvent> notes)
{
    auto s = song;
    if (s == nullptr || track < 0 || track >= (int) s->tracks.size()) return;
    editSong ([track, &notes] (Song& sg)
    {
        double end = 0;
        for (auto& n : notes) { n.end = juce::jmax (n.end, n.start + 0.02); end = juce::jmax (end, n.end); }
        sg.tracks[(size_t) track]->notes = std::move (notes);
        sg.duration = juce::jmax (sg.duration, end + 1.0);
    }, true);
}

void AlienCoversProcessor::previewNote (int track, int note, float velocity)
{
    const juce::SpinLock::ScopedLockType pl (padLock);
    if (pendingPads.size() < 256) pendingPads.add ({ track, juce::jlimit (0, 127, note), velocity });
}

void AlienCoversProcessor::setChords (std::vector<Song::ChordMark> chords)
{
    auto s = song;
    if (s == nullptr) return;
    std::sort (chords.begin(), chords.end(), [] (const Song::ChordMark& a, const Song::ChordMark& b) { return a.time < b.time; });
    s->chords = std::move (chords);   // message thread only: the audio thread never reads chords
    s->chordsEdited = true;
    ++editVersion;
    saveProject();
}

// =============================================================================================
// Audio (vocal) tracks
// =============================================================================================
juce::File AlienCoversProcessor::takesFolder() const
{
    auto s = song;
    return s != nullptr ? s->folder.getChildFile ("takes") : juce::File();
}

int AlienCoversProcessor::addAudioTrack (const juce::String& name)
{
    if (song == nullptr) return -1;
    int index = -1;
    editSong ([&] (Song& s)
    {
        juce::String n = name;
        for (int k = 2; s.trackIndex (n) >= 0; ++k) n = name + " " + juce::String (k);
        auto t = std::make_unique<Track>();
        t->name = n;
        t->isAudio = true;
        t->gain = 0.9f;
        t->reverb = 0.12f;
        s.tracks.push_back (std::move (t));
        index = (int) s.tracks.size() - 1;
    }, false);
    ++songVersion;
    return index;
}

int AlienCoversProcessor::addMidiTrack (const juce::String& name, Instrument inst, bool drums)
{
    if (song == nullptr) return -1;
    int index = -1;
    editSong ([&] (Song& s)
    {
        juce::String n = name;
        for (int k = 2; s.trackIndex (n) >= 0; ++k) n = name + " " + juce::String (k);
        auto t = std::make_unique<Track>();
        t->name = n;
        t->isDrums = drums;
        t->instrument = (int) inst;
        t->reverb = drums ? 0.08f : 0.15f;
        s.tracks.push_back (std::move (t));
        index = (int) s.tracks.size() - 1;
    }, true);
    ++songVersion;
    return index;
}

void AlienCoversProcessor::removeTrack (int track)
{
    auto s = song;
    if (s == nullptr || track < 0 || track >= (int) s->tracks.size()) return;
    if (takeRecording.load()) stopTakeRecording();
    if (recording.load()) setRecording (false);
    pluginHost.closeEditorsFor (*s->tracks[(size_t) track]);
    std::unique_ptr<Track> removed;   // destroyed after the lock is released
    {
        const juce::ScopedLock sl (songLock);
        removed = std::move (s->tracks[(size_t) track]);
        s->tracks.erase (s->tracks.begin() + track);
        for (auto& t : s->tracks)
        {
            const int sc = t->sidechainSource.load();
            if (sc == track) t->sidechainSource = -1;
            else if (sc > track) t->sidechainSource = sc - 1;
        }
        player.resync (true);
    }
    undoStack.clear();   // its steps refer to tracks by position
    if (liveTrack.load() >= (int) s->tracks.size()) liveTrack = juce::jmax (0, (int) s->tracks.size() - 1);
    ++editVersion;
    ++songVersion;
    saveProject();
}

bool AlienCoversProcessor::renameTrack (int track, const juce::String& wanted)
{
    auto s = song;
    const auto name = wanted.trim();
    if (s == nullptr || track < 0 || track >= (int) s->tracks.size() || name.isEmpty()) return false;
    const int other = s->trackIndex (name);
    if (other >= 0 && other != track) return false;   // projects store tracks by name
    const auto old = s->tracks[(size_t) track]->name;
    {
        const juce::ScopedLock sl (songLock);
        s->tracks[(size_t) track]->name = name;
    }
    for (auto& t : s->tracks) if (t->tune.guideTrack == old) t->tune.guideTrack = name;
    ++editVersion;
    ++songVersion;
    saveProject();
    return true;
}

void AlienCoversProcessor::setStemsAudible (bool stems)
{
    auto s = song;
    if (s == nullptr) return;
    bool stemsOn = false, midiOn = false;
    for (auto& t : s->tracks)
        if (! t->mute.load()) { stemsOn = stemsOn || t->isStem(); midiOn = midiOn || ! t->isAudio; }
    for (auto& t : s->tracks)
    {
        t->solo = false;
        if (t->isStem()) t->mute = ! stems;
        else if (t->isAudio) continue;
        else if (stems)
        {
            if (midiOn) t->muteBeforeAB = t->mute.load() ? 1 : 0;
            t->mute = true;
        }
        else if (stemsOn && ! midiOn)   // back to the MIDI version, with the mutes it had
            t->mute = t->muteBeforeAB >= 0 ? t->muteBeforeAB == 1 : t->name == "Vocal Melody";
    }
    mixerDirty = true;
}

bool AlienCoversProcessor::mixHasOriginalAudio() const
{
    auto s = song;
    if (s == nullptr) return false;
    const bool solo = s->anySolo();
    for (auto& t : s->tracks)
        if (t->isStem() && ! t->mute.load() && (! solo || t->solo.load())) return true;
    return false;
}

void AlienCoversProcessor::flattenTrack (int track)
{
    auto s = song;
    if (s == nullptr || track < 0 || track >= (int) s->tracks.size()) return;
    auto& t = *s->tracks[(size_t) track];
    if (! t.isAudio || t.regions.empty() || t.clip == nullptr) return;
    auto bake = [&] (const ClipPtr& c, const juce::String& tag) -> ClipPtr
    {
        if (c == nullptr) return nullptr;
        double end = 0;
        for (auto& r : t.regions) end = juce::jmax (end, juce::jmin (r.at + r.len, r.at + c->start + c->length() - r.from));
        const int n = juce::jmax (1, (int) std::ceil (end * c->sampleRate));
        auto out = std::make_shared<AudioClip>();
        out->sampleRate = c->sampleRate;
        out->audio.setSize (c->audio.getNumChannels(), n);
        out->audio.clear();
        for (auto& r : t.regions)
        {
            juce::int64 dst = std::llround (r.at * c->sampleRate), src = std::llround ((r.from - c->start) * c->sampleRate);
            juce::int64 len = std::llround (juce::jmin (r.len, end) * c->sampleRate);
            if (src < 0) { dst -= src; len += src; src = 0; }
            len = juce::jmin (len, (juce::int64) c->audio.getNumSamples() - src, (juce::int64) n - dst);
            if (len <= 0 || dst < 0) continue;
            for (int ch = 0; ch < out->audio.getNumChannels(); ++ch) out->audio.copyFrom (ch, (int) dst, c->audio, ch, (int) src, (int) len);
        }
        auto dir = takesFolder();
        dir.createDirectory();
        out->file = dir.getChildFile (juce::File::createLegalFileName (t.name) + " (edited" + tag + ").wav").getNonexistentSibling();
        juce::String err;
        return tempo::writeWav (out->file, out->audio, out->sampleRate, err) ? ClipPtr (out) : nullptr;
    };
    auto clip = bake (t.clip, {}), tuned = bake (t.tunedClip, " tuned");
    if (clip == nullptr) return;
    t.tune.overrides.clear();   // hand-set notes were numbered in the old take
    setTrackClips (track, clip, tuned, nullptr);
}

void AlienCoversProcessor::setTrackClips (int track, ClipPtr clip, ClipPtr tuned, ClipPtr voiceSrc)
{
    auto s = song;
    if (s == nullptr || track < 0 || track >= (int) s->tracks.size()) return;
    ClipPtr o1, o2, o3;   // released after the lock
    {
        const juce::ScopedLock sl (songLock);
        auto& t = *s->tracks[(size_t) track];
        o1 = std::move (t.clip); o2 = std::move (t.tunedClip); o3 = std::move (t.voiceSource);
        t.clip = std::move (clip);
        t.tunedClip = std::move (tuned);
        t.voiceSource = std::move (voiceSrc);
        t.isAudio = true;
        t.regions.clear();
        s->duration = juce::jmax (s->duration, t.audioEnd());
        player.resync (false);
    }
    ++editVersion;
    saveProject();
}

bool AlienCoversProcessor::importTake (int track, const juce::File& file, double start, juce::String& error)
{
    auto s = song;
    if (s == nullptr || track < 0 || track >= (int) s->tracks.size()) { error = TRANS ("Pick an audio track first"); return false; }
    auto c = std::make_shared<AudioClip>();
    tempo::loadAudio (file, c->audio, c->sampleRate, error);
    if (c->audio.getNumSamples() == 0) return false;
    // keep the project self-contained: the take is copied into <song>/takes
    auto dir = takesFolder();
    dir.createDirectory();
    c->file = file.isAChildOf (s->folder) ? file : dir.getChildFile (file.getFileName()).getNonexistentSibling();
    if (c->file != file && ! file.copyFileTo (c->file)) c->file = file;
    c->start = juce::jmax (0.0, start);
    setTrackClips (track, c, nullptr, nullptr);
    return true;
}

bool AlienCoversProcessor::startTakeRecording (int track, juce::String& error)
{
    auto s = song;
    if (s == nullptr || track < 0 || track >= (int) s->tracks.size()) { error = TRANS ("Pick an audio track first"); return false; }
    if (getTotalNumInputChannels() == 0)
    {
        error = TRANS ("No audio input is active. In the standalone app open AUDIO > Record from and choose your microphone; in a DAW, route audio into the AlienCovers track.");
        return false;
    }
    stopTakeRecording();
    auto dir = takesFolder();
    dir.createDirectory();
    takeFile = dir.getChildFile ("Take " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S") + ".wav").getNonexistentSibling();
    std::unique_ptr<juce::FileOutputStream> stream (takeFile.createOutputStream());
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer;
    if (stream != nullptr)
        writer.reset (wav.createWriterFor (stream.get(), sampleRate, (unsigned) juce::jlimit (1, 2, getTotalNumInputChannels()), 24, {}, 0));
    if (writer == nullptr) { error = ac::trf ("Can't write %1", takeFile.getFullPathName()); return false; }
    stream.release();
    writerThread.startThread();
    auto threaded = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (writer.release(), writerThread, 1 << 17);
    takeTrack = track;
    takeStart = position.load();
    {
        const juce::SpinLock::ScopedLockType wl (writerLock);
        takeWriter = std::move (threaded);
        liveWriter = takeWriter.get();
    }
    takeRecording = true;
    play();
    return true;
}

void AlienCoversProcessor::stopTakeRecording()
{
    if (! takeRecording.exchange (false)) return;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> done;
    {
        const juce::SpinLock::ScopedLockType wl (writerLock);
        liveWriter = nullptr;
        done = std::move (takeWriter);
    }
    done.reset();   // flushes and closes the file
    stop();
    juce::String err;
    if (takeTrack < 0 || ! takeFile.existsAsFile() || takeFile.getSize() <= 1000) return;

    // The song stores takes at its own tempo and key. A take sung with the TEMPO / KEY knobs moved is
    // converted back, so it still fits when the knobs change (the raw recording stays in the folder).
    const auto now = currentSettings();
    auto file = takeFile;
    if (now.transpose != 0 || std::abs (now.speed - 1.0) > 1.0e-4)
    {
        juce::AudioBuffer<float> raw;
        double rate = 44100;
        if (tempo::loadAudio (takeFile, raw, rate, err))
        {
            const auto fitted = tempo::changeTempo (raw, rate, now.speed, 1.0, true, -now.transpose, true);
            const auto f = takeFile.getSiblingFile (takeFile.getFileNameWithoutExtension() + " (song tempo).wav");
            if (tempo::writeWav (f, fitted, rate, err)) file = f;
        }
    }
    importTake (takeTrack, file, juce::jmax (0.0, takeStart - recordLatency.load() * now.speed), err);
}

void AlienCoversProcessor::captureInput (const juce::AudioBuffer<float>& buffer)
{
    const int inCh = juce::jmin (getTotalNumInputChannels(), buffer.getNumChannels());
    const int n = buffer.getNumSamples();
    monitorSamples = 0;
    if (inCh <= 0) return;
    float peak = 0;
    for (int c = 0; c < inCh; ++c) peak = juce::jmax (peak, buffer.getMagnitude (c, 0, n));
    if (peak > inputLevel.load()) inputLevel = peak;
    if (! takeRecording.load()) return;

    if (playing.load() || hostPlaying.load())
    {
        const juce::SpinLock::ScopedTryLockType wl (writerLock);
        if (wl.isLocked() && liveWriter != nullptr) liveWriter->write (buffer.getArrayOfReadPointers(), n);
    }
    if (monitorInput.load() && n <= monitorBuf.getNumSamples())
    {
        for (int c = 0; c < 2; ++c) monitorBuf.copyFrom (c, 0, buffer, juce::jmin (c, inCh - 1), 0, n);
        monitorSamples = n;
    }
}

void AlienCoversProcessor::mixMonitor (juce::AudioBuffer<float>& buffer)
{
    const int n = juce::jmin (monitorSamples, buffer.getNumSamples());
    for (int c = 0; c < buffer.getNumChannels() && n > 0; ++c)
        buffer.addFrom (c, 0, monitorBuf, juce::jmin (c, 1), 0, n, 0.8f);
}

// =============================================================================================
// AI voice conversion
// =============================================================================================
void AlienCoversProcessor::convertVoice (int track, const juce::File& reference, int semitones, int quality)
{
    auto s = song;
    if (s == nullptr || track < 0 || track >= (int) s->tracks.size() || voiceBusy.load()) return;
    auto& t = *s->tracks[(size_t) track];
    const auto src = (t.useTuned.load() && t.tunedClip != nullptr) ? t.tunedClip : t.clip;
    if (src == nullptr) { voiceStatus = TRANS ("This track has no take to convert"); return; }

    // the engine reads a file: write the version being converted (tuned or not), trimmed to the take
    auto dir = takesFolder();
    dir.createDirectory();
    const auto stamp = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S");
    const auto in = dir.getChildFile ("voice-in " + stamp + ".wav");
    juce::String err;
    if (! tempo::writeWav (in, src->audio, src->sampleRate, err)) { voiceStatus = err; return; }
    voiceOut = dir.getChildFile ("AI voice " + stamp + ".wav");
    voiceTrack = track;
    voiceBusy = true;
    voiceProgress = 0;
    voiceStatus = TRANS ("Starting the AI voice engine...");

    voiceEngine.onProgress = [this] (float f, const juce::String& msg) { voiceProgress = f; voiceStatus = ac::lang::engineMessage (msg); };
    voiceEngine.onFailed = [this] (const juce::String& e) { voiceBusy = false; voiceStatus = ac::trf ("AI voice failed: %1", ac::lang::engineMessage (e)); };
    voiceEngine.onFinished = [this, srcStart = src->start] (const juce::File&)
    {
        voiceBusy = false;
        auto sg = song;
        if (sg == nullptr || voiceTrack < 0 || voiceTrack >= (int) sg->tracks.size()) return;
        auto c = std::make_shared<AudioClip>();
        juce::String e;
        if (! tempo::loadAudio (voiceOut, c->audio, c->sampleRate, e)) { voiceStatus = ac::trf ("AI voice: %1", e); return; }
        c->file = voiceOut;
        c->start = srcStart;
        auto& tr = *sg->tracks[(size_t) voiceTrack];
        // keep the take it came from, so the conversion can be undone
        auto original = tr.voiceSource != nullptr ? tr.voiceSource : tr.clip;
        setTrackClips (voiceTrack, c, nullptr, original);
        voiceStatus = TRANS ("AI voice ready");
    };
    voiceEngine.startScript ("aliencovers_voice.py",
                             { "--source", in.getFullPathName(), "--reference", reference.getFullPathName(),
                               "--out", voiceOut.getFullPathName(), "--semitones", juce::String (semitones),
                               "--steps", juce::String (juce::jlimit (10, 100, quality)) },
                             voiceOut.getParentDirectory());
}

bool AlienCoversProcessor::canRestyle() const
{
    auto s = song;
    return s != nullptr && s->referenceAligned   // (after CUT / DUPLICATE the analysis no longer matches the form)
        && s->folder.getChildFile ("stems").getChildFile ("vocals.wav").existsAsFile()
        && s->folder.getChildFile ("mix.wav").existsAsFile();
}

void AlienCoversProcessor::restyle (const juce::String& style, const juce::String& styleTitle, double bpm)
{
    auto s = song;
    if (s == nullptr || engineBusy.load()) return;
    stop();
    saveProject();
    const auto out = EngineRunner::songsFolder().getChildFile (juce::File::createLegalFileName (s->title + " (" + styleTitle + ")")).getNonexistentSibling();
    engineBusy = true;
    engineProgress = 0;
    engineError = {};
    engineStatus = ac::trf ("Restyling as %1...", styleTitle);
    engine.startArrange (s->folder, out, style, bpm);
}

// =============================================================================================
void AlienCoversProcessor::exportAudio (const juce::File& dest, ExportWhat what, std::function<void (bool, juce::String)> done)
{
    auto s = song;
    if (s == nullptr || exportState->running) return;

    stop();
    auto state = exportState;
    state->running = true;
    state->cancel = false;
    state->progress = 0;
    auto settings = currentSettings();
    settings.referenceGain = 0;   // exports are the cover only - never the original recording
    settings.guideVocalGain = 0;

    // Jobs: (file, track to isolate or -1 for the full mix)
    std::vector<std::pair<juce::File, int>> jobs;
    if (what != ExportWhat::fullMix)
    {
        const bool originals = what == ExportWhat::originalStems;
        dest.createDirectory();
        if (! originals) jobs.push_back ({ dest.getChildFile (juce::File::createLegalFileName (s->title) + " - Full Mix.wav"), -1 });
        for (int i = 0; i < (int) s->tracks.size(); ++i)
            if (originals ? s->tracks[(size_t) i]->isStem() && s->tracks[(size_t) i]->clip != nullptr
                          : ! s->tracks[(size_t) i]->mute.load() && (! s->tracks[(size_t) i]->notes.empty() || s->tracks[(size_t) i]->clip != nullptr))
                jobs.push_back ({ dest.getChildFile (juce::String (i + 1).paddedLeft ('0', 2) + " "
                                                     + juce::File::createLegalFileName (s->tracks[(size_t) i]->name) + ".wav"), i });
    }
    else jobs.push_back ({ dest, -1 });

    if (jobs.empty())
    {
        state->running = false;
        done (false, TRANS ("This project has no original stems to export"));
        return;
    }

    // Offline bounce through the live mixer (same plugins, samples and sidechains). The audio
    // callback outputs silence meanwhile; each block is rendered under the song lock.
    const double duration = juce::jmax (s->duration, lastNoteEnd (*s));
    exporting = true;
    juce::Thread::launch ([this, state, settings, jobs, dest, done, duration]
    {
        const double sr = sampleRate;
        const int block = maxBlock;
        const juce::int64 total = (juce::int64) ((duration / settings.speed + 3.0) * sr);
        const double savedPos = position.load();
        bool ok = true;
        {
            const juce::ScopedLock sl (songLock);
            player.setPluginsNonRealtime (true);
        }

        for (size_t j = 0; j < jobs.size() && ok; ++j)
        {
            auto jobSettings = settings;
            jobSettings.onlyTrack = jobs[j].second;
            {
                const juce::ScopedLock sl (songLock);
                player.resync (true);
                player.resetAllPlugins();
                player.seek (0.0);
            }

            const auto& file = jobs[j].first;
            file.deleteFile();
            std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> writer;
            if (stream != nullptr)
                writer.reset (wav.createWriterFor (stream.get(), sr, 2, 24, {}, 0));
            if (writer == nullptr) { ok = false; break; }
            stream.release();   // writer owns it now

            juce::AudioBuffer<float> buf (2, block);
            for (juce::int64 pos = 0; pos < total && ! state->cancel; pos += block)
            {
                const int n = (int) juce::jmin ((juce::int64) block, total - pos);
                {
                    const juce::ScopedLock sl (songLock);
                    player.process (buf, n, true, jobSettings);
                }
                writer->writeFromAudioSampleBuffer (buf, 0, n);
                state->progress = ((float) j + (float) pos / (float) total) / (float) jobs.size();
            }
            ok = ! state->cancel;
        }

        {
            const juce::ScopedLock sl (songLock);
            player.resync (true);
            player.allNotesOff();
            player.setPluginsNonRealtime (false);
            player.resetAllPlugins();
            player.seek (savedPos);
        }
        exporting = false;
        state->progress = 1;
        state->running = false;
        const auto n = jobs.size();
        juce::MessageManager::callAsync ([done, ok, dest, n]
        {
            done (ok, ok ? ac::trf ("Exported %1 file(s) to %2", (int) n, dest.getFullPathName())
                         : TRANS ("Export failed or cancelled"));
        });
    });
}

// =============================================================================================
// Mixer: plugins and samples
// =============================================================================================
PluginSlot* AlienCoversProcessor::getInsert (int track, int slot) const
{
    auto s = song;
    if (s == nullptr) return nullptr;
    auto* ref = const_cast<AlienCoversProcessor*> (this)->slotRef (*s, track, slot);
    return ref != nullptr ? ref->get() : nullptr;
}

bool AlienCoversProcessor::setInsertPlugin (int track, int slot, const juce::PluginDescription& desc, juce::String& error)
{
    auto s = song;
    if (s == nullptr || slotRef (*s, track, slot) == nullptr) return false;
    auto inst = pluginHost.create (desc, sampleRate, maxBlock, false, error);
    if (inst == nullptr) return false;
    auto fresh = std::make_unique<PluginSlot>();
    fresh->name = desc.name;
    fresh->instance = std::move (inst);
    player.preparePlugin (*fresh->instance);

    std::unique_ptr<PluginSlot> old;
    {
        const juce::ScopedLock sl (songLock);
        auto* ref = slotRef (*s, track, slot);
        old = std::move (*ref);
        *ref = std::move (fresh);
    }
    if (old != nullptr) pluginHost.closeEditor (old->instance.get());
    saveProject();
    return true;
}

void AlienCoversProcessor::removeInsertPlugin (int track, int slot)
{
    auto s = song;
    if (s == nullptr || slotRef (*s, track, slot) == nullptr) return;
    std::unique_ptr<PluginSlot> old;
    if (auto* p = getInsert (track, slot)) pluginHost.closeEditor (p->instance.get());
    {
        const juce::ScopedLock sl (songLock);
        old = std::move (*slotRef (*s, track, slot));
    }
    saveProject();
}

bool AlienCoversProcessor::setInstrumentPlugin (int track, const juce::PluginDescription& desc, juce::String& error)
{
    auto s = song;
    if (s == nullptr || track < 0 || track >= (int) s->tracks.size()) return false;
    auto inst = pluginHost.create (desc, sampleRate, maxBlock, true, error);
    if (inst == nullptr) return false;
    auto fresh = std::make_unique<PluginSlot>();
    fresh->name = desc.name;
    fresh->instance = std::move (inst);
    player.preparePlugin (*fresh->instance);

    auto& t = *s->tracks[(size_t) track];
    if (t.instrumentPlugin != nullptr) pluginHost.closeEditor (t.instrumentPlugin->instance.get());
    std::unique_ptr<PluginSlot> old;
    {
        const juce::ScopedLock sl (songLock);
        player.stopTrackVoices (track);
        old = std::move (t.instrumentPlugin);
        t.instrumentPlugin = std::move (fresh);
    }
    saveProject();
    return true;
}

void AlienCoversProcessor::removeInstrumentPlugin (int track)
{
    auto s = song;
    if (s == nullptr || track < 0 || track >= (int) s->tracks.size()) return;
    auto& t = *s->tracks[(size_t) track];
    if (t.instrumentPlugin == nullptr) return;
    pluginHost.closeEditor (t.instrumentPlugin->instance.get());
    std::unique_ptr<PluginSlot> old;
    {
        const juce::ScopedLock sl (songLock);
        old = std::move (t.instrumentPlugin);
    }
    saveProject();
}

juce::File AlienCoversProcessor::importIntoProject (const juce::File& f) const
{
    auto s = song;
    if (s == nullptr || ! s->folder.isDirectory() || f.isAChildOf (s->folder)) return f;
    auto dir = s->folder.getChildFile ("samples");
    dir.createDirectory();
    auto dest = dir.getChildFile (f.getFileName());
    if (dest.existsAsFile() && dest.getSize() == f.getSize()) return dest;
    if (dest.existsAsFile()) dest = dest.getNonexistentSibling();
    return f.copyFileTo (dest) ? dest : f;
}

bool AlienCoversProcessor::loadTrackSample (int track, const juce::File& file, juce::String& error)
{
    auto s = song;
    if (s == nullptr || track < 0 || track >= (int) s->tracks.size()) { error = TRANS ("Select a track first"); return false; }
    auto smp = loadSampleFile (importIntoProject (file), error);
    if (smp == nullptr) return false;

    auto& t = *s->tracks[(size_t) track];
    if (t.instrumentPlugin != nullptr) pluginHost.closeEditor (t.instrumentPlugin->instance.get());
    SamplePtr oldSample;
    std::unique_ptr<PluginSlot> oldPlugin;
    {
        const juce::ScopedLock sl (songLock);
        player.stopTrackVoices (track);
        oldSample = std::move (t.sample);
        oldPlugin = std::move (t.instrumentPlugin);
        t.sample = std::move (smp);
        t.instrument = (int) Instrument::Sampler;
    }
    saveProject();
    ++editVersion;
    return true;
}

int AlienCoversProcessor::padTrackForNote (int note)
{
    if (song == nullptr || padTrackIndex() < 0) ensurePadTrack();
    auto s = song;
    return s != nullptr ? s->trackIndex (padGroups[padGroupForNote (note)].name) : -1;
}

bool AlienCoversProcessor::loadPadSample (int note, const juce::File& file, juce::String& error)
{
    const int track = padTrackForNote (note);
    auto s = song;
    if (s == nullptr || track < 0) return false;
    auto smp = loadSampleFile (importIntoProject (file), error);
    if (smp == nullptr) return false;
    SamplePtr old;
    {
        const juce::ScopedLock sl (songLock);
        player.stopTrackVoices (track);
        old = std::move (s->tracks[(size_t) track]->noteSamples[(size_t) (note & 127)]);
        s->tracks[(size_t) track]->noteSamples[(size_t) (note & 127)] = std::move (smp);
    }
    saveProject();
    return true;
}

void AlienCoversProcessor::clearPadSample (int note)
{
    const int track = padTrackForNote (note);
    auto s = song;
    if (s == nullptr || track < 0) return;
    SamplePtr old;
    {
        const juce::ScopedLock sl (songLock);
        player.stopTrackVoices (track);
        old = std::move (s->tracks[(size_t) track]->noteSamples[(size_t) (note & 127)]);
    }
    saveProject();
}

SamplePtr AlienCoversProcessor::getPadSample (int note) const
{
    auto s = song;
    if (s == nullptr) return nullptr;
    const int track = s->trackIndex (padGroups[padGroupForNote (note)].name);
    return track >= 0 ? s->tracks[(size_t) track]->noteSamples[(size_t) (note & 127)] : nullptr;
}

// =============================================================================================
void AlienCoversProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = params.copyState();
    if (auto s = song)
    {
        state.setProperty ("songFolder", s->folder.getFullPathName(), nullptr);
        state.removeChild (state.getChildWithName (TRANS ("MIXER")), nullptr);
        state.appendChild (fullMixerState(), nullptr);
    }
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, dest);
}

void AlienCoversProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr) return;
    auto state = juce::ValueTree::fromXml (*xml);
    if (! state.isValid()) return;

    const juce::File folder (state["songFolder"].toString());
    const auto mixer = state.getChildWithName (TRANS ("MIXER")).createCopy();
    state.removeChild (state.getChildWithName (TRANS ("MIXER")), nullptr);
    params.replaceState (state);

    if (folder.isDirectory())
    {
        juce::String err;
        loadSongFolder (folder, err, mixer.isValid() ? &mixer : nullptr);
    }
}

juce::AudioProcessorEditor* AlienCoversProcessor::createEditor() { return new ac::EditorShell (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new AlienCoversProcessor(); }
