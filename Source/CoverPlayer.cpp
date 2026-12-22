#include "CoverPlayer.h"
#include "DrumSamples.h"
#include <signalsmith-stretch/signalsmith-stretch.h>

struct CoverPlayer::Stretcher
{
    Stretcher (double rate, int maxBlock)
    {
        s.presetDefault (2, (float) rate, true);   // computation is spread over the blocks
        in.setSize (2, s.outputSeekLength (2.5f) + maxBlock * 4 + 64);
    }
    signalsmith::stretch::SignalsmithStretch<float> s;
    juce::AudioBuffer<float> in;
    double expected = -1;       // song time the next output block should start at (-1 = start afresh)
    juce::int64 inPos = 0;      // song sample (at the engine rate) the next input starts at
};

CoverPlayer::CoverPlayer() = default;
CoverPlayer::~CoverPlayer() = default;

namespace
{
// Adds n samples of a buffer, linearly interpolated. pos / step are in source samples.
void addInterpolated (const juce::AudioBuffer<float>& src, double pos, double step, int n, float* L, float* R, float gain = 1.0f)
{
    const int len = src.getNumSamples();
    const float* cl = src.getReadPointer (0);
    const float* cr = src.getReadPointer (src.getNumChannels() > 1 ? 1 : 0);
    for (int i = 0; i < n; ++i)
    {
        const double p = pos + i * step;
        if (p < 0) continue;
        const int i0 = (int) p;
        if (i0 + 1 >= len) break;
        const float f = (float) (p - i0);
        L[i] += gain * (cl[i0] + f * (cl[i0 + 1] - cl[i0]));
        R[i] += gain * (cr[i0] + f * (cr[i0 + 1] - cr[i0]));
    }
}

// A track's clip at arrangement time t, through its CUT / DUPLICATE regions.
void addTrackAudio (const Track& tr, const AudioClip& c, double t, double dt, int n, float* L, float* R)
{
    if (tr.regions.empty())
    {
        addInterpolated (c.audio, (t - c.start) * c.sampleRate, dt * c.sampleRate, n, L, R);
        return;
    }
    for (auto& r : tr.regions)
    {
        const int i0 = juce::jmax (0, (int) std::ceil ((r.at - t) / dt - 1.0e-9));
        const int i1 = (int) juce::jmin ((double) n, std::ceil ((r.at + r.len - t) / dt - 1.0e-9));
        if (i1 <= i0) continue;
        addInterpolated (c.audio, (r.from + (t + i0 * dt - r.at) - c.start) * c.sampleRate, dt * c.sampleRate, i1 - i0, L + i0, R + i0);
    }
}
} // namespace

void CoverPlayer::renderAudio (Stretcher* st, const Fetch& fetch, float* L, float* R, int n, double speed, int semitones, bool voice)
{
    const double t = blockStartPos;
    if (st == nullptr || (semitones == 0 && std::abs (speed - 1.0) < 1.0e-4))
    {
        fetch (t, speed / sr, n, L, R);   // untouched audio
        if (st != nullptr) st->expected = -1;
        return;
    }

    auto& s = st->s;
    s.setTransposeSemitones ((float) semitones, (float) (8000.0 / sr));
    s.setFormantFactor (1.0f, voice);     // voices keep their natural tone when the key moves
    const int lookahead = s.outputSeekLength ((float) speed);
    const int room = st->in.getNumSamples();
    auto read = [&] (juce::int64 from, int count)
    {
        st->in.clear (0, count);
        fetch ((double) from / sr, 1.0 / sr, count, st->in.getWritePointer (0), st->in.getWritePointer (1));
    };

    if (std::abs (t - st->expected) > 1.0e-4)   // started, seeked or looped: line the output up with t
    {
        const auto from = (juce::int64) std::llround (t * sr);
        const int count = juce::jmin (lookahead, room);
        read (from, count);
        s.outputSeek (st->in.getArrayOfReadPointers(), count);
        st->inPos = from + count;
    }
    const auto target = (juce::int64) std::llround ((t + n * speed / sr) * sr) + lookahead;
    const int count = (int) juce::jlimit ((juce::int64) 0, (juce::int64) room, target - st->inPos);
    read (st->inPos, count);
    float* outs[] = { L, R };
    s.process (st->in.getArrayOfReadPointers(), count, outs, n);
    st->inPos += count;
    st->expected = t + n * speed / sr;
}

void CoverPlayer::prepare (double sampleRate, int maxBlockSize)
{
    drums::load();
    sr = sampleRate;
    maxBlock = juce::jmax (chunk, maxBlockSize);
    playHead.owner = this;
    for (auto& v : voices) v.prepare (sr);
    reverbSend.setSize (2, maxBlock);
    liveBuf.setSize (2, maxBlock);
    refBuf.setSize (2, maxBlock);
    pluginBuf.setSize (16, maxBlock);
    emptyMidi.ensureSize (64);
    reverb.setSampleRate (sr);
    juce::Reverb::Parameters p;
    p.roomSize = 0.62f; p.damping = 0.45f; p.wetLevel = 1.0f; p.dryLevel = 0.0f; p.width = 1.0f;
    reverb.setParameters (p);
    reverb.reset();
    limiterGain = 1.0f;
    limiterRelease = std::exp (-1.0f / (0.08f * (float) sr));
    for (auto& b : buses) { b.audio.setSize (2, maxBlock); b.stretch.reset(); }   // (rate / block size may have changed)
    refStretch.reset();
    guideStretch.reset();
    ensureBuses();
    prepareAllPlugins();
}

void CoverPlayer::ensureBuses()
{
    if (song == nullptr) { buses.clear(); return; }
    const size_t n = song->tracks.size();
    if (buses.size() != n) buses.resize (n);
    for (auto& b : buses)
    {
        if (b.audio.getNumChannels() != 2 || b.audio.getNumSamples() < maxBlock) b.audio.setSize (2, maxBlock);
        b.midi.ensureSize (8192);
        if (b.offs.capacity() < 512) b.offs.reserve (512);
    }
    for (size_t i = 0; i < n; ++i)
        if (song->tracks[i]->isAudio && buses[i].stretch == nullptr) buses[i].stretch = std::make_unique<Stretcher> (sr, maxBlock);
    if (song->referenceMix.getNumSamples() > 0 && refStretch == nullptr) refStretch = std::make_unique<Stretcher> (sr, maxBlock);
    if (song->guideVocal.getNumSamples() > 0 && guideStretch == nullptr) guideStretch = std::make_unique<Stretcher> (sr, maxBlock);
    if (order.capacity() < n + 8) order.reserve (n + 64);
}

void CoverPlayer::setSong (Song* s)
{
    for (auto& v : voices) v.active = false;   // hard stop: voices index the old song's tracks
    song = s;
    buses.clear();
    nextNote.assign (song != nullptr ? song->tracks.size() : 0, 0);
    ensureBuses();
    seek (0);
}

void CoverPlayer::resync (bool hardStopVoices)
{
    if (song == nullptr) return;
    if (hardStopVoices)
        for (auto& v : voices) v.active = false;
    ensureBuses();
    nextNote.assign (song->tracks.size(), 0);
    seek (position);
}

void CoverPlayer::seek (double seconds)
{
    position = juce::jmax (0.0, seconds);
    curOffset = 0;
    for (auto& v : voices)
        if (v.active && ! v.live) v.quickRelease();
    for (auto& b : buses)
    {
        for (auto& o : b.offs) b.midi.addEvent (juce::MidiMessage::noteOff (1, o.note), 0);
        b.offs.clear();
    }

    if (song == nullptr) return;
    if (nextNote.size() != song->tracks.size()) nextNote.assign (song->tracks.size(), 0);
    for (size_t ti = 0; ti < song->tracks.size(); ++ti)
    {
        auto& notes = song->tracks[ti]->notes;
        nextNote[ti] = (size_t) (std::lower_bound (notes.begin(), notes.end(), position,
                                                  [] (const NoteEvent& n, double t) { return n.start < t; })
                                 - notes.begin());
    }
}

void CoverPlayer::allNotesOff()
{
    for (auto& v : voices)
        if (v.active) v.quickRelease();
    for (auto& b : buses)
    {
        for (auto& o : b.offs) b.midi.addEvent (juce::MidiMessage::noteOff (1, o.note), 0);
        b.offs.clear();
        b.midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);
    }
}

void CoverPlayer::stopTrackVoices (int trackIndex)
{
    for (auto& v : voices)
        if (v.track == trackIndex) v.active = false;
}

void CoverPlayer::startVoice (int trackIndex, int note, float velocity, double endTime, bool live)
{
    if (song == nullptr || trackIndex < 0 || trackIndex >= (int) song->tracks.size()) return;
    auto& tr = *song->tracks[(size_t) trackIndex];
    if (tr.isAudio) return;
    const auto inst = (Instrument) tr.instrument.load();
    if (! tr.isDrums) note = juce::jlimit (0, 127, note + 12 * tr.octave.load());

    // VST instrument: send MIDI instead of starting a built-in voice
    if (tr.instrumentPlugin != nullptr && tr.instrumentPlugin->instance != nullptr)
    {
        if ((size_t) trackIndex >= buses.size()) return;
        auto& b = buses[(size_t) trackIndex];
        b.midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) juce::jlimit (1, 127, juce::roundToInt (velocity * 127.0f))), curOffset);
        if (! live && b.offs.size() < b.offs.capacity()) b.offs.push_back ({ note, endTime });
        return;
    }

    // Samples: per-note pad samples on drum tracks, or the track's Sampler instrument
    const SampleData* smp = nullptr;
    bool oneShot = false;
    if (tr.isDrums && tr.noteSamples[(size_t) note] != nullptr) { smp = tr.noteSamples[(size_t) note].get(); oneShot = true; }
    else if (inst == Instrument::Sampler)
    {
        if (tr.sample == nullptr) return;
        smp = tr.sample.get();
        oneShot = tr.isDrums;
    }
    else if (auto* d = drums::sample (inst, note)) { smp = d; oneShot = true; }

    // a closed hi-hat stops the ringing open one
    if (isDrumKit (inst) && (note == 42 || note == 44))
        for (auto& v : voices)
            if (v.active && v.track == trackIndex && v.note == 46) v.quickRelease();

    auto macroToMul = [] (float v) { return std::pow (4.0f, (juce::jlimit (0.0f, 1.0f, v) - 0.5f) * 2.0f); };
    SynthVoice::Shape shape { tr.tone.load(), macroToMul (tr.attack.load()), macroToMul (tr.release.load()) };

    // 808: mono legato - a new note on the same track slides the held one
    if (inst == Instrument::Bass808 && smp == nullptr)
        for (auto& v : voices)
            if (v.active && ! v.released && v.track == trackIndex && v.getInstrument() == Instrument::Bass808)
            {
                v.glideTo (note, velocity, endTime);
                return;
            }

    SynthVoice* target = nullptr;
    for (auto& v : voices)
        if (! v.active) { target = &v; break; }

    if (target == nullptr)   // steal: oldest released voice, else oldest voice
    {
        for (auto& v : voices)
            if (v.released && (target == nullptr || v.order < target->order)) target = &v;
        if (target == nullptr)
            for (auto& v : voices)
                if (target == nullptr || v.order < target->order) target = &v;
    }
    target->start (trackIndex, inst, note, velocity, endTime, live, ++voiceCounter, shape, smp, oneShot);
}

void CoverPlayer::liveNoteOn (int trackIndex, int note, float velocity, const Settings& s)
{
    if (song == nullptr || trackIndex < 0 || trackIndex >= (int) song->tracks.size()) return;
    curOffset = 0;
    const bool drums = song->tracks[(size_t) trackIndex]->isDrums;
    startVoice (trackIndex, drums ? note : juce::jlimit (0, 127, note + s.transpose), velocity, 1.0e12, true);
}

void CoverPlayer::liveNoteOff (int trackIndex, int note, const Settings& s)
{
    if (song == nullptr || trackIndex < 0 || trackIndex >= (int) song->tracks.size()) return;
    auto& tr = *song->tracks[(size_t) trackIndex];
    if (! tr.isDrums) note = juce::jlimit (0, 127, juce::jlimit (0, 127, note + s.transpose) + 12 * tr.octave.load());
    if (tr.instrumentPlugin != nullptr && (size_t) trackIndex < buses.size())
        buses[(size_t) trackIndex].midi.addEvent (juce::MidiMessage::noteOff (1, note), 0);
    for (auto& v : voices)
        if (v.active && v.live && v.track == trackIndex && v.note == note) v.release();
}

// =============================================================================================
void CoverPlayer::runPlugin (PluginSlot& slot, juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi, int n,
                             const juce::AudioBuffer<float>* sidechain, bool isInstrument)
{
    auto& p = *slot.instance;
    const int nch = juce::jmax (p.getTotalNumInputChannels(), p.getTotalNumOutputChannels());
    if (nch <= 0 || nch > pluginBuf.getNumChannels() || n > pluginBuf.getNumSamples()) return;

    juce::AudioBuffer<float> buf (pluginBuf.getArrayOfWritePointers(), nch, n);
    buf.clear();
    const int ach = audio.getNumChannels();
    if (! isInstrument)
    {
        const int mainIn = p.getBusCount (true) > 0 ? p.getChannelCountOfBus (true, 0) : 0;
        for (int c = 0; c < mainIn && c < nch; ++c) buf.copyFrom (c, 0, audio, juce::jmin (c, ach - 1), 0, n);

        if (sidechain != nullptr && p.getBusCount (true) > 1 && p.getBus (true, 1)->isEnabled())
            for (int c = 0; c < p.getChannelCountOfBus (true, 1); ++c)
            {
                const int idx = p.getChannelIndexInProcessBlockBuffer (true, 1, c);
                if (idx >= 0 && idx < nch)
                    buf.copyFrom (idx, 0, *sidechain, juce::jmin (c, sidechain->getNumChannels() - 1), 0, n);
            }
    }

    {
        const juce::ScopedLock pl (p.getCallbackLock());
        if (p.isSuspended()) return;
        p.processBlock (buf, midi);
    }

    const int mainOut = p.getBusCount (false) > 0 ? p.getChannelCountOfBus (false, 0) : 0;
    if (mainOut <= 0) return;
    for (int c = 0; c < ach; ++c) audio.copyFrom (c, 0, buf, juce::jmin (c, mainOut - 1), 0, n);
}

void CoverPlayer::process (juce::AudioBuffer<float>& out, int numSamples, bool playing, const Settings& s)
{
    if (numSamples > maxBlock)   // callers normally split; be safe
    {
        for (int done = 0; done < numSamples;)
        {
            const int n = juce::jmin (maxBlock, numSamples - done);
            juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), out.getNumChannels(), done, n);
            process (view, n, playing, s);
            done += n;
        }
        return;
    }

    out.clear (0, numSamples);
    if (song == nullptr) return;
    const int numTracks = (int) song->tracks.size();
    if ((int) buses.size() != numTracks) return;   // resync pending

    blockStartPos = position;
    currentlyPlaying = playing;
    songBpm = song->bpm;
    currentBpm = song->bpm * s.speed;

    const bool solo = song->anySolo();
    const double secPerSample = s.speed / sr;
    for (auto& b : buses) b.audio.clear (0, numSamples);
    reverbSend.clear (0, numSamples);
    refBuf.clear (0, numSamples);
    liveBuf.clear (0, numSamples);

    // --- note scheduling + voice rendering into the track buses ---------------------------------
    for (int offset = 0; offset < numSamples; offset += chunk)
    {
        const int n = juce::jmin (chunk, numSamples - offset);
        const double chunkEnd = position + n * secPerSample;
        curOffset = offset;

        if (playing)
        {
            for (int ti = 0; ti < numTracks; ++ti)
            {
                auto& tr = *song->tracks[(size_t) ti];
                auto& idx = nextNote[(size_t) ti];
                while (idx < tr.notes.size() && tr.notes[idx].start < chunkEnd)
                {
                    const auto& ev = tr.notes[idx++];
                    if (ev.end <= position) continue;   // already over (e.g. after a seek)
                    startVoice (ti, tr.isDrums ? ev.note : juce::jlimit (0, 127, ev.note + s.transpose),
                                ev.velocity, ev.end, false);
                }
            }
            for (auto& v : voices)
                if (v.active && ! v.live && ! v.released && v.endTime <= position) v.release();
            for (auto& b : buses)
                for (size_t k = 0; k < b.offs.size();)
                {
                    if (b.offs[k].end <= position)
                    {
                        b.midi.addEvent (juce::MidiMessage::noteOff (1, b.offs[k].note), offset);
                        b.offs[k] = b.offs.back();
                        b.offs.pop_back();
                    }
                    else ++k;
                }
        }

        for (auto& v : voices)
        {
            if (! v.active || v.track < 0 || v.track >= numTracks) continue;
            // What you play yourself (pads, keys) is always heard, also on a muted track.
            auto& tr = *song->tracks[(size_t) v.track];
            if (v.live && s.onlyTrack < 0 && (tr.mute.load() || (solo && ! tr.solo.load())))
            {
                v.render (liveBuf.getWritePointer (0, offset), liveBuf.getWritePointer (1, offset), n);
                continue;
            }
            auto& b = buses[(size_t) v.track];
            v.render (b.audio.getWritePointer (0, offset), b.audio.getWritePointer (1, offset), n);
        }

        if (playing) position = chunkEnd;
    }

    // --- audio tracks (stems, vocal takes) and the original for A/B: at the song's tempo and key -------
    if (playing)
    {
        for (int ti = 0; ti < numTracks; ++ti)
        {
            auto& tr = *song->tracks[(size_t) ti];
            const auto* c = tr.isAudio ? tr.activeClip() : nullptr;
            if (c == nullptr) continue;
            bool needed = s.onlyTrack >= 0 ? ti == s.onlyTrack : (! tr.mute.load() && (! solo || tr.solo.load()));
            for (auto& o : song->tracks) needed |= o->sidechainSource.load() == ti;
            if (! needed) continue;   // muted stems cost nothing
            auto& b = buses[(size_t) ti];
            renderAudio (b.stretch.get(), [&tr, c] (double t, double dt, int n, float* l, float* r) { addTrackAudio (tr, *c, t, dt, n, l, r); },
                         b.audio.getWritePointer (0), b.audio.getWritePointer (1), numSamples, s.speed,
                         tr.stem == "drums" ? 0 : s.transpose, ! tr.isStem() || tr.stem == "vocals");
        }
        auto addRef = [&] (Stretcher* st, const juce::AudioBuffer<float>& buf, float gain, bool voice)
        {
            if (gain <= 0.0f || buf.getNumSamples() == 0) return;
            pluginBuf.clear (0, 0, numSamples);   // (scratch: plugins run later)
            pluginBuf.clear (1, 0, numSamples);
            renderAudio (st, [&] (double t, double dt, int n, float* l, float* r)
                         { addInterpolated (buf, t * song->referenceSampleRate, dt * song->referenceSampleRate, n, l, r); },
                         pluginBuf.getWritePointer (0), pluginBuf.getWritePointer (1), numSamples, s.speed, s.transpose, voice);
            for (int c = 0; c < 2; ++c) refBuf.addFrom (c, 0, pluginBuf, c, 0, numSamples, gain);
        };
        addRef (refStretch.get(), song->referenceMix, s.referenceGain, false);
        addRef (guideStretch.get(), song->guideVocal, s.guideVocalGain, true);
    }
    // --- per-track plugins (sidechain sources first, so their signal is final) ---------------------
    order.clear();
    for (int pass = 0; pass < 2; ++pass)
        for (int ti = 0; ti < numTracks; ++ti)
        {
            bool isSource = false;
            for (auto& t : song->tracks) isSource |= t->sidechainSource.load() == ti;
            if (isSource == (pass == 0)) order.push_back (ti);
        }

    for (int ti : order)
    {
        auto& tr = *song->tracks[(size_t) ti];
        auto& b = buses[(size_t) ti];
        if (tr.instrumentPlugin != nullptr && tr.instrumentPlugin->instance != nullptr && ! tr.instrumentPlugin->bypass.load())
            runPlugin (*tr.instrumentPlugin, b.audio, b.midi, numSamples, nullptr, true);

        const int src = tr.sidechainSource.load();
        const juce::AudioBuffer<float>* sc = (src >= 0 && src < numTracks && src != ti) ? &buses[(size_t) src].audio : nullptr;
        for (auto& slot : tr.inserts)
            if (slot != nullptr && slot->instance != nullptr && ! slot->bypass.load())
                runPlugin (*slot, b.audio, emptyMidi, numSamples, sc, false);
        b.midi.clear();
    }
    emptyMidi.clear();

    // --- sidechain ducking, fader, pan, sends, sum -------------------------------------------------
    float* L = out.getWritePointer (0);
    float* R = out.getNumChannels() > 1 ? out.getWritePointer (1) : nullptr;
    for (int i = 0; i < numSamples; ++i)   // 0.57: a centred track at the default fader
    {
        const float l = liveBuf.getSample (0, i) * 0.57f, r = liveBuf.getSample (1, i) * 0.57f;
        if (R != nullptr) { L[i] += l; R[i] += r; } else L[i] += 0.5f * (l + r);
    }
    for (int ti = 0; ti < numTracks; ++ti)
    {
        auto& tr = *song->tracks[(size_t) ti];
        auto& b = buses[(size_t) ti];
        float* l = b.audio.getWritePointer (0);
        float* r = b.audio.getWritePointer (1);

        const int src = tr.sidechainSource.load();
        const float amount = juce::jlimit (0.0f, 1.0f, tr.sidechainAmount.load());
        float minGain = 1.0f;
        if (src >= 0 && src < numTracks && src != ti && amount > 0.0f)
        {
            const float* sl = buses[(size_t) src].audio.getReadPointer (0);
            const float* sr2 = buses[(size_t) src].audio.getReadPointer (1);
            const float rel = std::exp (-1.0f / (juce::jmax (0.01f, tr.sidechainRelease.load()) * (float) sr));
            float env = b.duckEnv;
            for (int i = 0; i < numSamples; ++i)
            {
                const float x = juce::jmax (std::abs (sl[i]), std::abs (sr2[i]));
                env = juce::jmax (x, env * rel);
                const float g = 1.0f - amount * juce::jmin (1.0f, env * 2.5f);
                minGain = juce::jmin (minGain, g);
                l[i] *= g;
                r[i] *= g;
            }
            b.duckEnv = env;
        }
        else b.duckEnv = 0;
        tr.duckGain = minGain;

        const bool audible = s.onlyTrack >= 0 ? ti == s.onlyTrack
                                              : (! tr.mute.load() && (! solo || tr.solo.load()));
        if (! audible) continue;

        const float g = tr.gain.load();
        const float pan = tr.pan.load();
        const float gl = g * std::cos ((pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f);
        const float gr = g * std::sin ((pan + 1.0f) * juce::MathConstants<float>::pi * 0.25f);
        const float send = tr.reverb.load();
        float* sl = reverbSend.getWritePointer (0);
        float* sr2 = reverbSend.getWritePointer (1);
        float pkL = 0, pkR = 0;
        for (int i = 0; i < numSamples; ++i)
        {
            const float ol = l[i] * gl, orr = r[i] * gr;
            if (R != nullptr) { L[i] += ol; R[i] += orr; }
            else L[i] += 0.5f * (ol + orr);
            sl[i] += ol * send;
            sr2[i] += orr * send;
            pkL = juce::jmax (pkL, std::abs (ol));
            pkR = juce::jmax (pkR, std::abs (orr));
        }
        if (pkL > tr.meterL.load()) tr.meterL = pkL;
        if (pkR > tr.meterR.load()) tr.meterR = pkR;
    }

    reverb.processStereo (reverbSend.getWritePointer (0), reverbSend.getWritePointer (1), numSamples);
    out.addFrom (0, 0, reverbSend, 0, 0, numSamples);
    if (R != nullptr) out.addFrom (1, 0, reverbSend, 1, 0, numSamples);

    // --- master channel ---------------------------------------------------------------------------
    const bool fullMix = s.onlyTrack < 0;
    if (fullMix && R != nullptr)
    {
        juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), 2, numSamples);
        for (auto& slot : song->masterInserts)
            if (slot != nullptr && slot->instance != nullptr && ! slot->bypass.load())
                runPlugin (*slot, view, emptyMidi, numSamples, nullptr, false);
        emptyMidi.clear();
    }

    for (int c = 0; c < out.getNumChannels(); ++c)
        out.applyGain (c, 0, numSamples, s.masterGain);

    if (fullMix && R != nullptr && song->masterLimiter.load())
    {
        // Stereo-linked peak limiter: instant attack, 80 ms release, output never above the -0.3 dB ceiling.
        constexpr float ceiling = 0.966f;
        for (int i = 0; i < numSamples; ++i)
        {
            const float peak = juce::jmax (std::abs (L[i]), std::abs (R[i]));
            const float target = peak > ceiling ? ceiling / peak : 1.0f;
            limiterGain = target < limiterGain ? target : target + (limiterGain - target) * limiterRelease;
            L[i] *= limiterGain;
            R[i] *= limiterGain;
        }
    }
    else
    {
        for (int c = 0; c < out.getNumChannels(); ++c)
        {
            float* d = out.getWritePointer (c);
            for (int i = 0; i < numSamples; ++i) d[i] = juce::jlimit (-1.0f, 1.0f, d[i]);
        }
    }

    // Original audio (A/B / guide) bypasses the cover's mix processing.
    out.addFrom (0, 0, refBuf, 0, 0, numSamples);
    if (R != nullptr) out.addFrom (1, 0, refBuf, 1, 0, numSamples);

    const float mL = out.getMagnitude (0, 0, numSamples);
    const float mR = R != nullptr ? out.getMagnitude (1, 0, numSamples) : mL;
    if (mL > masterMeterL.load()) masterMeterL = mL;
    if (mR > masterMeterR.load()) masterMeterR = mR;
}

// =============================================================================================
template <typename Fn>
void CoverPlayer::forEachPlugin (Fn&& fn)
{
    if (song == nullptr) return;
    for (auto& t : song->tracks)
    {
        if (t->instrumentPlugin != nullptr && t->instrumentPlugin->instance != nullptr) fn (*t->instrumentPlugin->instance);
        for (auto& s : t->inserts)
            if (s != nullptr && s->instance != nullptr) fn (*s->instance);
    }
    for (auto& s : song->masterInserts)
        if (s != nullptr && s->instance != nullptr) fn (*s->instance);
}

void CoverPlayer::preparePlugin (juce::AudioPluginInstance& p)
{
    playHead.owner = this;
    p.setPlayHead (&playHead);
    p.setRateAndBufferSizeDetails (sr, maxBlock);
    p.prepareToPlay (sr, maxBlock);
}

void CoverPlayer::prepareAllPlugins() { forEachPlugin ([this] (juce::AudioPluginInstance& p) { preparePlugin (p); }); }
void CoverPlayer::resetAllPlugins()
{
    forEachPlugin ([] (juce::AudioPluginInstance& p) { p.reset(); });
    reverb.reset();
    limiterGain = 1.0f;
    for (auto& b : buses) b.duckEnv = 0;
}
void CoverPlayer::setPluginsNonRealtime (bool b) { forEachPlugin ([b] (juce::AudioPluginInstance& p) { p.setNonRealtime (b); }); }

juce::Optional<juce::AudioPlayHead::PositionInfo> CoverPlayer::SongPlayHead::getPosition() const
{
    PositionInfo info;
    if (owner == nullptr) return info;
    const double t = owner->blockStartPos;
    const double ppq = t * owner->songBpm / 60.0;
    info.setTimeInSeconds (t);
    info.setTimeInSamples ((juce::int64) (t * owner->sr));
    info.setBpm (owner->currentBpm);
    info.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
    info.setPpqPosition (ppq);
    info.setPpqPositionOfLastBarStart (std::floor (ppq / 4.0) * 4.0);
    info.setIsPlaying (owner->currentlyPlaying);
    return info;
}
