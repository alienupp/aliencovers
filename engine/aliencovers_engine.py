"""
AlienCovers analysis engine.

  audio file (mp3/wav/flac) -> stems (Demucs) -> per-stem MIDI (Basic Pitch + drum onset
  transcription) -> one multitrack song.mid + song.json that the AlienCovers plugin loads.

Usage:
  python aliencovers_engine.py INPUT --out DIR [--model htdemucs_6s|htdemucs] [--quantize 0..1]
                               [--device auto|cuda|mps|cpu]

Progress protocol (stdout, one per line, parsed by the plugin):
  PROGRESS <0..1> <message>
  DONE <path to song.json>
  ERROR <message>
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import tempfile
import time
import traceback
from pathlib import Path

import numpy as np

try:
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
except Exception:
    pass

SR = 44100


def emit(kind: str, *parts) -> None:
    print(kind, *parts, flush=True)


def progress(frac: float, msg: str) -> None:
    emit("PROGRESS", f"{max(0.0, min(1.0, frac)):.3f}", msg)


# ---------------------------------------------------------------------------------------------
# Audio I/O
# ---------------------------------------------------------------------------------------------
def load_audio(path: Path) -> np.ndarray:
    """Returns float32 array shaped (2, n) at 44.1 kHz."""
    import soundfile as sf

    try:
        data, sr = sf.read(str(path), dtype="float32", always_2d=True)
        data = data.T
    except Exception:
        # Fall back to ffmpeg for formats libsndfile can't read.
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td) / "decoded.wav"
            if sys.platform == "darwin":   # every Mac can already read M4A, AAC and the like
                subprocess.run(["afconvert", "-f", "WAVE", "-d", f"LEF32@{SR}", "-c", "2", str(path), str(tmp)], check=True)
            else:
                subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", str(path),
                                "-ac", "2", "-ar", str(SR), str(tmp)], check=True)
            data, sr = sf.read(str(tmp), dtype="float32", always_2d=True)
            data = data.T

    if data.shape[0] == 1:
        data = np.repeat(data, 2, axis=0)
    elif data.shape[0] > 2:
        data = data[:2]

    if sr != SR:
        import librosa
        data = librosa.resample(data, orig_sr=sr, target_sr=SR, res_type="soxr_hq")
    return np.ascontiguousarray(data, dtype=np.float32)


def write_wav(path: Path, audio: np.ndarray) -> None:
    import soundfile as sf
    path.parent.mkdir(parents=True, exist_ok=True)
    sf.write(str(path), np.clip(audio.T, -1, 1), SR, subtype="PCM_16")


def rms_db(audio: np.ndarray) -> float:
    r = float(np.sqrt(np.mean(np.square(audio)) + 1e-12))
    return 20 * np.log10(r + 1e-12)


# ---------------------------------------------------------------------------------------------
# Stem separation
# ---------------------------------------------------------------------------------------------
def full_speed() -> None:
    """Windows runs programs without a window in efficiency mode, which halves our speed. Opt out."""
    if sys.platform != "win32":
        return
    import ctypes

    class State(ctypes.Structure):
        _fields_ = [("version", ctypes.c_ulong), ("control", ctypes.c_ulong), ("state", ctypes.c_ulong)]
    try:
        k = ctypes.WinDLL("kernel32")
        k.GetCurrentProcess.restype = ctypes.c_void_p
        s = State(1, 1, 0)   # EXECUTION_SPEED throttling: controlled by us, off
        k.SetProcessInformation(ctypes.c_void_p(k.GetCurrentProcess()), 4, ctypes.byref(s), ctypes.sizeof(s))
    except (OSError, AttributeError):
        pass   # older Windows 10: no such mode


def resolve_device(device: str) -> str:
    import torch
    if device != "auto":
        return device
    try:   # an NVIDIA card too old for this PyTorch is "available" but fails on first use
        if torch.cuda.is_available():
            torch.zeros(8, device="cuda").add_(1).cpu()
            return "cuda"
        if sys.platform == "darwin" and torch.backends.mps.is_available():   # the graphics part of an Apple chip
            torch.zeros(8, device="mps").add_(1).cpu()
            return "mps"
    except Exception:
        pass
    return "cpu"


def with_cpu_fallback(run, device: str, frac: float):
    """run(device), and once more on the processor if the graphics card fails (usually: too little memory)."""
    import torch
    try:
        return run(device)
    except RuntimeError as e:
        if device == "cpu":
            raise
        print(f"Graphics card failed: {e}", flush=True)
    if torch.cuda.is_available():
        torch.cuda.empty_cache()
    progress(frac, "The graphics card can't do this one, so the processor takes over (slower)")
    return run("cpu")


def separate(mix: np.ndarray, model_name: str, device: str, frac=(0.06, 0.10)) -> dict[str, np.ndarray]:
    import torch
    from demucs.apply import apply_model
    from demucs.pretrained import get_model

    device = resolve_device(device)
    progress(frac[0], f"Loading separation model ({model_name}, {device})")
    model = get_model(model_name)
    model.eval()

    wav = torch.from_numpy(mix)
    ref = wav.mean(0)
    mean, std = ref.mean(), ref.std() + 1e-8
    wav = (wav - mean) / std

    progress(frac[1], f"Separating stems with {model_name} (this is the slow part)")
    with torch.no_grad():
        def run(dev):
            model.to("cpu")   # after a failure it is half on the card, and apply_model would move it back there
            out = apply_model(model, wav[None], device=dev, shifts=1, split=True, overlap=0.25, progress=False)[0]
            if dev == "mps":   # the stems must add up to the song; a graphics bug would give silence or noise, not an error
                out = out.cpu()
                left = float((out.sum(0) - wav).pow(2).mean() / wav.pow(2).mean())
                if not left < 0.25:
                    raise RuntimeError(f"the stems don't add up to the song ({left:.2f})")
            return out
        sources = with_cpu_fallback(run, device, frac[1])
    sources = sources * std + mean
    return {name: sources[i].cpu().numpy() for i, name in enumerate(model.sources)}


def split_other(other: np.ndarray, guides: dict[str, np.ndarray]) -> dict[str, np.ndarray]:
    """Divide the leftover stem into guitar, piano and other, in the proportions the 6-stem model hears
    at every moment and pitch. The parts add up to exactly the stem they came from."""
    from scipy.signal import istft, stft
    n = other.shape[1]
    opt = dict(fs=SR, nperseg=4096, noverlap=3072)
    power = {k: np.abs(stft(g[:, :n], **opt)[2]) ** 2 for k, g in guides.items()}
    total = sum(power.values()) + 1e-12
    spec = stft(other, **opt)[2]
    out = {}
    for k, p in power.items():
        y = istft(spec * (p / total), **opt)[1][:, :n]
        out[k] = np.pad(y, ((0, 0), (0, n - y.shape[1]))).astype(np.float32)
    return out


# ---------------------------------------------------------------------------------------------
# Tempo / key
# ---------------------------------------------------------------------------------------------
KEYS = ["C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"]
MAJOR = np.array([6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88])
MINOR = np.array([6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17])


def _pulse_fit(beats: np.ndarray, hits: np.ndarray) -> float:
    """How well kick and snare hits agree with a beat grid, 0..2: the share on a beat plus the share on a 16th,
    each corrected for what random hits would score."""
    hits = hits[(hits > beats[0]) & (hits < beats[-1])]
    if len(hits) < 16:
        return 0.0
    i = np.clip(np.searchsorted(beats, hits, side="right") - 1, 0, len(beats) - 2)
    length = beats[i + 1] - beats[i]
    pos, tol = (hits - beats[i]) / length, 0.03 / length
    near = lambda x: np.abs(x - np.round(x))
    on_beat = max(float(np.mean(near(pos + shift) < tol)) for shift in (0, 0.25, 0.5, 0.75))
    # the grid may sit a little early or late as a whole
    on_16th = max(float(np.mean(near((pos + s) * 4) / 4 < tol)) for s in (-0.04, 0, 0.04))
    chance_beat, chance_16th = float(np.mean(2 * tol)), float(np.mean(np.minimum(0.95, 8 * tol)))
    return max(0.0, (on_beat - chance_beat) / (1 - chance_beat)) + max(0.0, (on_16th - chance_16th) / (1 - chance_16th))


def _steady_grid(bpm: float, beats: np.ndarray, hits: np.ndarray, duration: float) -> tuple[float, np.ndarray] | None:
    """One exact tempo for the whole song, fitted to the kick and snare, or None when the band drifts.

    A beat tracker can settle on the off-beat snares of a reggaeton; here the beat is the 16th that carries
    the most kick and snare hits, and the grid also covers intros without drums."""
    tempos = bpm * np.linspace(0.985, 1.015, 3001)
    turns = np.array([np.abs(np.mean(np.exp(2j * np.pi * 4 * hits * b / 60))) for b in tempos])
    best = float(tempos[int(np.argmax(turns))])
    whole = round(best)
    if abs(best / whole - 1) * np.ptp(hits) < 0.03 and np.abs(np.mean(np.exp(2j * np.pi * 4 * hits * whole / 60))) > turns.max() - 0.03:
        best = float(whole)                       # nearly every produced song uses a whole number
    beat = 60.0 / best
    phase = np.angle(np.mean(np.exp(2j * np.pi * 4 * hits / beat))) / (2 * np.pi) * beat / 4
    steps = (hits - phase) / (beat / 4)
    if np.mean(np.abs(steps - np.round(steps)) * beat / 4 < 0.028) < 0.85 or np.ptp(hits) < 0.4 * duration:
        return None
    late = (steps - np.round(steps)) * beat / 4      # a band that drifts is late here and early there
    for part in np.array_split(np.argsort(hits), 6):
        if len(part) >= 8 and abs(float(np.median(late[part]))) > 0.015:
            return None
    which = np.round(steps).astype(int) % 4
    share = np.bincount(which, minlength=4) / len(hits)
    tracked = np.round((beats - phase) / (beat / 4)).astype(int) % 4
    share += 0.12 * np.bincount(tracked, minlength=4) / max(1, len(beats))    # a near-tie goes to the tracker
    first = (phase + int(np.argmax(share)) * beat / 4) % beat
    if first > beat - 0.03:
        first -= beat                             # the song starts right on a beat: keep that one
    return best, np.maximum(0.0, np.arange(first, duration, beat))


def analyse_tempo(audio_mono: np.ndarray, drums_mono: np.ndarray | None = None) -> tuple[float, np.ndarray]:
    """Tempo + beat times over the WHOLE song.

    Tempo estimators often land on half, double or 2/3 of the real pulse (fast Latin styles such as
    salsa ~170-200 are usually halved). Several candidates (from the mix and the drum stem, and their
    doubles / halves) are each tracked over the full mix; the steadiest beat grid that covers the
    whole song wins."""
    import librosa
    hop = 256
    env = librosa.onset.onset_strength(y=audio_mono, sr=SR, hop_length=hop)
    duration = len(audio_mono) / SR

    seeds = [float(np.atleast_1d(librosa.feature.tempo(onset_envelope=env, sr=SR, hop_length=hop))[0])]
    if drums_mono is not None and rms_db(drums_mono) > -40:
        denv = librosa.onset.onset_strength(y=drums_mono, sr=SR, hop_length=hop)
        seeds.append(float(np.atleast_1d(librosa.feature.tempo(onset_envelope=denv, sr=SR, hop_length=hop))[0]))
    # x1.5 and x2/3 catch the common 2/3-speed misreading (e.g. salsa at 170 estimated as ~113)
    candidates = sorted({round(s * f, 1) for s in seeds for f in (0.5, 2 / 3, 1.0, 1.5, 2.0) if 55 <= s * f <= 210})

    # beat_track(start_bpm=c) would compute this (slow) tempogram again for every candidate
    win = int(librosa.time_to_frames(8.0, sr=SR, hop_length=hop))
    tg = librosa.feature.tempogram(onset_envelope=env, sr=SR, hop_length=hop, win_length=win).mean(axis=-1, keepdims=True)

    results = []
    for c in candidates:
        start = float(np.atleast_1d(librosa.feature.tempo(tg=tg, sr=SR, hop_length=hop, start_bpm=c))[0])
        _, frames = librosa.beat.beat_track(onset_envelope=env, sr=SR, hop_length=hop, bpm=start, tightness=300)
        times = librosa.frames_to_time(frames, sr=SR, hop_length=hop)
        if len(times) < 8:
            continue
        d = np.diff(times)
        bpm = float(60.0 / np.mean(d))
        if not (55 <= bpm <= 215):   # the tracker wandered far from the candidate
            continue
        jitter = float(np.std(d) / np.mean(d))
        coverage = (times[-1] - times[0]) / max(1.0, duration - 2.0)
        score = jitter * (1.0 + 3.0 * max(0.0, 0.85 - coverage))
        if bpm < 72:      # a pulse this slow is rarely the notated beat (usually half of it)
            score *= 1.5
        elif bpm > 195:
            score *= 1.3
        results.append((score, bpm, times))
    if not results:
        return 120.0, np.array([])
    results.sort(key=lambda r: r[0])
    if os.environ.get("AC_DEBUG_TEMPO"):
        for r in results:
            print(f"   cand {r[1]:7.2f} score {r[0]:.4f} beats {len(r[2])}", file=sys.stderr)
    best = results[0]
    # near-ties (within 12 %): prefer the tempo closer to ~110, where most songs are notated
    for r in results[1:]:
        if r[0] < best[0] * 1.12 and abs(np.log2(r[1] / 110.0)) < abs(np.log2(best[1] / 110.0)) - 0.4:
            best = r
    bpm, beats = best[1], best[2]

    # A 3-3-2 rhythm (reggaeton, dembow, pop) has a steady false pulse at 4/3 of the real tempo, and a shuffle
    # one at 3/4 or 3/2. The kick and snare settle it: they sit on the real beats and on their 16ths.
    if drums_mono is not None and rms_db(drums_mono) > -40:
        hits = np.array([n[0] for n in transcribe_drums(np.stack([drums_mono, drums_mono])) if n[2] in (36, 38)])
        if len(hits) >= 24:
            def tracked(target):
                """(fit, bpm, beats) of the grid at this tempo, or None if the song doesn't follow it."""
                if not 60 <= target <= 200:
                    return None
                _, frames = librosa.beat.beat_track(onset_envelope=env, sr=SR, hop_length=hop, bpm=target, tightness=300)
                times = librosa.frames_to_time(frames, sr=SR, hop_length=hop)
                if len(times) < 8:
                    return None
                got = float(60.0 / np.mean(np.diff(times)))
                return (_pulse_fit(times, hits), got, times) if abs(got / target - 1) < 0.03 else None

            pick = (_pulse_fit(beats, hits), bpm, beats)
            rivals = [r for r in (tracked(bpm * f) for f in (3 / 4, 4 / 3, 2 / 3, 3 / 2)) if r]
            if bpm < 72:
                rivals += [r for r in (tracked(bpm * 2),) if r]
            if rivals and max(r[0] for r in rivals) > pick[0] + 0.3:
                pick = max(rivals, key=lambda r: r[0])
            # the same pulse at half or double speed: use the one people would write down
            if pick[1] < 72 or pick[1] > 175:
                octave = tracked(pick[1] * (2 if pick[1] < 72 else 0.5))
                if octave and octave[0] > pick[0] - 0.45:
                    pick = octave
            best = pick
            bpm, beats = best[1], best[2]
            steady = _steady_grid(bpm, beats, hits, duration)
            if steady:
                return steady
    if not (40 <= bpm <= 240):
        bpm = 120.0
    return bpm, np.asarray(beats, dtype=float)


def analyse_key(audio_mono: np.ndarray) -> str:
    import librosa
    chroma = librosa.feature.chroma_cqt(y=audio_mono, sr=SR).mean(axis=1)
    best, best_name = -2.0, "C major"
    for i in range(12):
        for prof, mode in ((MAJOR, "major"), (MINOR, "minor")):
            c = np.corrcoef(np.roll(prof, i), chroma)[0, 1]
            if c > best:
                best, best_name = c, f"{KEYS[i]} {mode}"
    return best_name


# ---------------------------------------------------------------------------------------------
# Transcription
# ---------------------------------------------------------------------------------------------
# name -> (GM program, plugin instrument, basic-pitch settings)
PITCHED_STEMS = {
    "bass":   dict(program=33, instrument="Finger Bass", mono=True,  fmin=28.0, fmax=450.0,
                   onset=0.5, frame=0.3, min_ms=90, min_amp=0.15),
    "piano":  dict(program=0,  instrument="Piano",       mono=False, fmin=27.0, fmax=4200.0,
                   onset=0.5, frame=0.3, min_ms=60, min_amp=0.2),
    "guitar": dict(program=25, instrument="Guitar",      mono=False, fmin=70.0, fmax=1600.0,
                   onset=0.5, frame=0.3, min_ms=70, min_amp=0.2),
    "other":  dict(program=48, instrument="Strings",     mono=False, fmin=50.0, fmax=4000.0,
                   onset=0.55, frame=0.3, min_ms=100, min_amp=0.25),
    "vocals": dict(program=81, instrument="Lead",        mono=True,  fmin=70.0, fmax=1200.0,
                   onset=0.5, frame=0.35, min_ms=100, min_amp=0.2),
}

DISPLAY_NAMES = {"bass": "Bass", "piano": "Piano", "guitar": "Guitar", "other": "Keys & Synths",
                 "vocals": "Vocal Melody", "drums": "Drums"}

Note = tuple  # (start, end, pitch, velocity)


_bp_model = None


def basic_pitch_model():
    global _bp_model
    if _bp_model is None:
        from basic_pitch import ICASSP_2022_MODEL_PATH
        from basic_pitch.inference import Model
        _bp_model = Model(ICASSP_2022_MODEL_PATH)
    return _bp_model


def transcribe_pitched(stem_path: Path, cfg: dict) -> list[Note]:
    from basic_pitch.inference import predict

    _, _, events = predict(
        str(stem_path), basic_pitch_model(),
        onset_threshold=cfg["onset"], frame_threshold=cfg["frame"],
        minimum_note_length=cfg["min_ms"], minimum_frequency=cfg["fmin"],
        maximum_frequency=cfg["fmax"], multiple_pitch_bends=False, melodia_trick=True,
    )
    notes = []
    for ev in events:
        start, end, pitch, amp = float(ev[0]), float(ev[1]), int(ev[2]), float(ev[3])
        if amp < cfg["min_amp"] or end - start < cfg["min_ms"] / 1000.0:
            continue
        vel = int(np.clip(30 + amp * 110, 1, 127))
        notes.append((start, end, pitch, vel))
    notes.sort()
    if cfg["mono"]:
        notes = make_monophonic(notes)
    return notes


def make_monophonic(notes: list[Note]) -> list[Note]:
    """Keep one note at a time: louder note wins overlaps, earlier note gets truncated."""
    out: list[list] = []
    for s, e, p, v in sorted(notes):
        if out and s < out[-1][1]:
            prev = out[-1]
            if s - prev[0] < 0.05:  # near-simultaneous: keep the louder one
                if v > prev[3]:
                    out[-1] = [s, e, p, v]
                continue
            prev[1] = s
        out.append([s, e, p, v])
    return [tuple(n) for n in out if n[1] - n[0] > 0.04]


# Where the overtones of a note show up, in semitones, and how loud (against that note) something there
# may be and still count as its overtone rather than as a note of its own.
OVERTONES = {12: 0.76, 19: 0.82, 24: 0.8, 28: 0.84, 31: 0.84, 34: 0.84, 36: 0.84}


def clean_polyphonic(notes: list[Note], audio: np.ndarray, bass: list[Note] = (), max_voices: int = 4) -> list[Note]:
    """Turn everything the pitch model heard into what a player would play.

    Removed: overtones reported as notes, the bass leaking into the stem, faint blips, and voices beyond
    max_voices. Joined: one held note that was reported in several pieces."""
    import librosa
    if not notes:
        return notes
    hop, low = 512, 24
    cqt = np.abs(librosa.cqt(audio.mean(axis=0), sr=SR, hop_length=hop, fmin=librosa.midi_to_hz(low), n_bins=84))
    fps = SR / hop

    def level(pitch, t0, t1):
        b = int(np.clip(pitch - low, 0, 83))
        a = int(np.clip(t0 * fps, 0, cqt.shape[1] - 1))
        return float(cqt[b, a:max(a + 1, int(t1 * fps))].mean())

    # 1. pieces of one note: joined unless the sound is struck again
    by_pitch: dict = {}
    for s, e, p, v in sorted(notes):
        row = by_pitch.setdefault(p, [])
        if row and s - row[-1][1] < 0.09:
            before, after = level(p, s - 0.06, s - 0.015), level(p, s + 0.02, s + 0.07)
            if after < 1.15 * before:
                row[-1] = [row[-1][0], max(e, row[-1][1]), p, max(v, row[-1][3])]
                continue
        row.append([s, e, p, v])
    pool = sorted(tuple(n) for row in by_pitch.values() for n in row)

    # 2. overtones and bass leakage
    longest = max(n[1] - n[0] for n in pool)
    starts = np.array([n[0] for n in pool])
    bass = sorted(bass)
    kept = []
    for s, e, p, v in pool:
        ghost = False
        for j in range(np.searchsorted(starts, s - longest), np.searchsorted(starts, s + 0.05)):
            os_, oe, op, ov = pool[j]
            limit = OVERTONES.get(p - op)
            if limit is None or min(e, oe) - max(s, os_) < 0.6 * (e - s):
                continue
            if v <= limit * ov and level(p, s, e) < 0.5 * level(op, s, e):
                ghost = True
                break
        if not ghost and p < 55:
            ghost = any(bs < e and be > s and (p - bp) % 12 == 0 and p - bp in (0, 12, 24) for bs, be, bp, _ in bass)
        if not ghost:
            kept.append((s, e, p, v))

    # 3. blips: short, and clearly quieter than the music around them
    mids = np.array([n[0] for n in kept])
    vels = np.array([n[3] for n in kept], dtype=float)
    out = []
    for s, e, p, v in kept:
        near = vels[(mids > s - 1.5) & (mids < s + 1.5)]
        loud = np.percentile(near, 85)
        if v < 0.5 * loud or (e - s < 0.09 and v < 0.7 * loud):
            continue
        out.append((s, e, p, v))

    # 4. voices: the strongest max_voices at the moment a note starts
    sounding: list = []
    final = []
    for n in sorted(out, key=lambda n: (round(n[0], 2), -n[3] * min(1.0, 0.5 + (n[1] - n[0])))):
        sounding = [o for o in sounding if o[1] > n[0] + 0.03]
        if len(sounding) < max_voices:
            sounding.append(n)
            final.append(n)
    return sorted(final)


def split_melody(notes: list[Note]) -> tuple[list[Note], list[Note]]:
    """(chords, melody): the melody is the most singable single line through the loud upper notes.

    Dynamic programming over the notes: loud, high and long notes score, big leaps and gaps cost."""
    top = [n for n in notes if n[2] >= 60]
    if len(top) < 12:
        return notes, []
    vmax = float(np.percentile([n[3] for n in top], 95))
    # height counts against the other notes sounding at the same time, not in absolute terms
    gain = []
    for s, e, p, v in top:
        above = sum(1 for o in top if o[2] > p and o[0] < e - 0.03 and o[1] > s + 0.03)
        gain.append(0.2 + v / vmax + 0.5 * min(e - s, 0.6) - 0.45 * min(above, 2))
    best, prev = list(gain), [-1] * len(top)
    for i, (s, e, p, v) in enumerate(top):
        for j in range(i - 1, max(-1, i - 40), -1):
            os_, oe, op, _ = top[j]
            if s < os_ + 0.07:
                continue
            leap, gap = abs(p - op), max(0.0, s - oe)
            cost = 0.035 * leap + (0.4 if leap > 9 else 0.0) + (0.6 if leap > 14 else 0.0) + 0.15 * min(gap, 1.0)
            cost += 0.5 * max(0.0, min(oe, e) - s) / max(0.1, oe - os_)      # cutting a held note short
            if best[j] + gain[i] - cost > best[i]:
                best[i], prev[i] = best[j] + gain[i] - cost, j
    i = int(np.argmax(best))
    line = []
    while i >= 0:
        line.append(top[i])
        i = prev[i]
    line.reverse()
    melody = make_monophonic(line)
    span = notes[-1][1] - notes[0][0]
    if len(melody) < 12 or sum(n[1] - n[0] for n in melody) < 0.12 * span:
        return notes, []
    used = set(line)
    return [n for n in notes if n not in used], melody


def shape_chords(notes: list[Note]) -> list[Note]:
    """Notes struck together start together, are let go together and are about equally loud."""
    groups: list[list[Note]] = []
    for n in sorted(notes):
        if groups and n[0] - groups[-1][0][0] < 0.045:
            groups[-1].append(n)
        else:
            groups.append([n])
    out = []
    for g in groups:
        start = min(n[0] for n in g)
        end = float(np.median([n[1] for n in g]))
        loud = max(n[3] for n in g)
        for _, e, p, v in g:
            out.append((start, max(start + 0.08, end), p, int(0.5 * v + 0.5 * loud)))
    return out


def _track_pitch(a16: np.ndarray, hop: int, dev: str):
    """CREPE's pitch and confidence every hop samples (16 kHz). Same result as torchcrepe.predict with
    batch_size=2048, but the network sees fewer slices at once: 2048 need several GB of memory."""
    import torch
    import torchcrepe
    size = 2048 if dev == "cuda" else 64
    pitch, per = [], []
    for frames in torchcrepe.preprocess(torch.from_numpy(a16)[None], 16000, hop, 2048, "cpu"):
        prob = torch.cat([torchcrepe.infer(f.to(dev), "full", dev).cpu() for f in frames.split(size)])
        if not torch.isfinite(prob).all():
            raise RuntimeError("the pitch tracker returned nonsense")   # with_cpu_fallback tries again on the processor
        a, b = torchcrepe.postprocess(prob.reshape(1, -1, 360).transpose(1, 2), 65.0, 1000.0, torchcrepe.decode.viterbi,
                                      return_periodicity=True)
        pitch.append(a)
        per.append(b)
    return torch.cat(pitch, 1), torch.cat(per, 1)


def transcribe_vocal_melody(vocal: np.ndarray, device: str) -> list[Note] | None:
    """Lead-vocal melody as clean, singable notes.

    Basic Pitch is polyphonic, so on a vocal stem it also transcribes backing vocals (the salsa coro),
    reverb tails and instrument bleed: that is the "bloat". CREPE instead tracks ONE pitch (the
    dominant voice) every 10 ms with a confidence value; notes are then cut where the voice stops or
    the pitch settles on a new semitone. Returns None if torchcrepe isn't installed (old engines)."""
    try:
        import torch
        import torchcrepe
    except ImportError:
        return None
    import librosa

    device = resolve_device(device)
    mono = vocal.mean(axis=0)
    a16 = librosa.resample(mono, orig_sr=SR, target_sr=16000, res_type="soxr_hq").astype(np.float32)
    hop, dt = 160, 0.01
    with torch.no_grad():
        pitch, per = with_cpu_fallback(
            lambda dev: _track_pitch(a16, hop, dev), device, 0.9)
        per = torchcrepe.filter.median(per, 3)
        pitch = torchcrepe.filter.mean(pitch, 3)
    pitch = pitch[0].cpu().numpy()
    per = per[0].cpu().numpy()
    rms = librosa.feature.rms(y=a16, frame_length=1024, hop_length=hop)[0]
    n = min(len(pitch), len(per), len(rms))
    pitch, per, rms = pitch[:n], per[:n], rms[:n]
    db = 20 * np.log10(rms + 1e-9)
    voiced = (per > 0.5) & (db > np.percentile(db, 99) - 40)
    midi = 69 + 12 * np.log2(np.maximum(pitch, 1.0) / 440.0)

    # 1. segment: a note ends when the voice stops, or when the pitch moves > 0.7 semitone and stays
    #    there for 30 ms (vibrato and scoops inside a note don't split it)
    raw = []
    i = 0
    while i < n:
        if not voiced[i]:
            i += 1
            continue
        j, cur = i, [midi[i]]
        while j + 1 < n and voiced[j + 1]:
            ref = np.median(cur[-6:])
            if abs(midi[j + 1] - ref) > 0.7 and all(j + k < n and abs(midi[j + k] - ref) > 0.7 for k in range(1, 4)):
                break
            j += 1
            cur.append(midi[j])
        if (j - i + 1) * dt >= 0.06:
            # the settled part decides the pitch (skip the first 30 ms of attack / scoop)
            body = cur[3:] if len(cur) > 8 else cur
            raw.append([i * dt, (j + 1) * dt, float(np.median(body)), float(np.mean(db[i:j + 1]))])
        i = j + 1
    if not raw:
        return []

    # 2. octave errors: the tracker sometimes jumps an octave on breathy or doubled notes
    centre = float(np.median([r[2] for r in raw]))
    for r in raw:
        while r[2] - centre > 12.5:
            r[2] -= 12
        while centre - r[2] > 12.5:
            r[2] += 12

    # 3. merge: same semitone with a gap < 60 ms (a consonant or a breath inside a held note), and
    #    short slides (< 110 ms, pitch between its neighbours) fold into the following note
    notes = [[s, e, int(round(p)), d] for s, e, p, d in raw]
    merged = []
    for s, e, p, d in notes:
        if merged and merged[-1][2] == p and s - merged[-1][1] < 0.06:
            merged[-1][1] = e
            continue
        merged.append([s, e, p, d])
    cleaned = []
    for k, (s, e, p, d) in enumerate(merged):
        if e - s < 0.11 and 0 < k < len(merged) - 1:
            a, b = merged[k - 1][2], merged[k + 1][2]
            if min(a, b) <= p <= max(a, b) and merged[k + 1][0] - e < 0.05:
                merged[k + 1][0] = s   # a scoop into the next note
                continue
        if e - s >= 0.08:
            cleaned.append([s, e, p, d])

    loud = np.array([c[3] for c in cleaned])
    lo, hi = np.percentile(loud, 5), np.percentile(loud, 95) + 1e-6
    return [(s, e, p, int(np.clip(55 + 60 * (d - lo) / (hi - lo), 40, 120))) for s, e, p, d in cleaned]


# ---------------------------------------------------------------------------------------------
# Chords and bar lines
# ---------------------------------------------------------------------------------------------
CHORD_QUALITIES = {"": (0, 4, 7), "m": (0, 3, 7), "7": (0, 4, 7, 10)}   # detected
# every quality the app's chord editor can set (Restyle voices these)
CHORD_TONES = dict(CHORD_QUALITIES, **{"m7": (0, 3, 7, 10), "maj7": (0, 4, 7, 11), "dim": (0, 3, 6), "sus4": (0, 5, 7)})


def chord_name(root: int, quality: str) -> str:
    return KEYS[root % 12] + quality


def _chord_templates():
    temps, names = [], []
    for q, iv in CHORD_QUALITIES.items():
        for r in range(12):
            v = np.zeros(12)
            for k, i in enumerate(iv):
                v[(r + i) % 12] = 1.0 if k < 3 else 0.55
            temps.append(v / np.linalg.norm(v))
            names.append((r, q))
    return np.array(temps), names


def _beat_chroma(y: np.ndarray, beats: np.ndarray, fmin: str, octaves: int) -> np.ndarray:
    import librosa
    C = librosa.feature.chroma_cqt(y=y, sr=SR, hop_length=512, fmin=librosa.note_to_hz(fmin), n_octaves=octaves)
    frames = librosa.time_to_frames(beats, sr=SR, hop_length=512)
    sync = librosa.util.sync(C, frames, aggregate=np.median, pad=True)
    return sync[:, 1:len(beats)]   # column j = beats[j] .. beats[j + 1]


def detect_chords(harmonic: np.ndarray, bass: np.ndarray | None, beats: np.ndarray, key: str = "") -> dict | None:
    """Chords per half bar (2 beats) and the bar line.

    Pitch-class energy of the accompaniment (no vocals, no drums) is matched against major, minor
    and dominant-7th templates; the bass stem votes for the root. The bar line is where the harmony
    changes most often. A Viterbi pass keeps chords from flickering."""
    if len(beats) < 9:
        return None
    hc = _beat_chroma(harmonic, beats, "C2", 5)
    bc = _beat_chroma(bass, beats, "C1", 3) if bass is not None else np.zeros_like(hc)
    nb = hc.shape[1]
    # beat loudness, to mark silent stretches as "no chord"
    edges = (beats * SR).astype(int)
    loud = np.array([rms_db(harmonic[edges[j]:edges[j + 1]]) for j in range(nb)])

    hn = hc / (np.linalg.norm(hc, axis=0, keepdims=True) + 1e-9)
    novelty = np.r_[0.0, 1.0 - np.sum(hn[:, 1:] * hn[:, :-1], axis=0)]
    phase = int(np.argmax([novelty[p::4].mean() for p in range(4)]))

    temps, names = _chord_templates()
    # Key prior: only minor chords outside the key are discouraged (they are rare and usually a
    # misread). Measured on real songs, favouring diatonic triads or penalising 7ths made results
    # worse: dominant 7ths (G7->C, A7->D in G) are everywhere in Latin music.
    prior = np.zeros(len(names))
    if key:
        kr, kmin = _parse_key(key)
        sc = [(kr + s) % 12 for s in (MINOR_SCALE if kmin else MAJOR_SCALE)]
        for i, (r, q) in enumerate(names):
            tones_in = all((r + iv) % 12 in sc for iv in CHORD_QUALITIES[q][:3])
            if q == "m" and not tones_in:
                prior[i] = -0.04
    seg_beats = list(range(phase % 2, nb - 1, 2))
    scores = []
    for b in seg_beats:
        h = hc[:, b:b + 2].mean(axis=1)
        h = h / (np.linalg.norm(h) + 1e-9)
        bs = bc[:, b:b + 2].mean(axis=1)
        bs = bs / (bs.max() + 1e-9)
        s = temps @ h + 0.35 * np.array([bs[r] for r, _ in names]) + prior
        scores.append(s)
    scores = np.array(scores)

    # Viterbi: stay on a chord unless another one fits clearly better
    penalty = 0.12
    dp = scores[0].copy()
    back = np.zeros(scores.shape, dtype=int)
    for k in range(1, len(scores)):
        best_prev = int(np.argmax(dp))
        stay = dp
        switch = dp[best_prev] - penalty
        back[k] = np.where(stay >= switch, np.arange(len(dp)), best_prev)
        dp = np.maximum(stay, switch) + scores[k]
    path = [int(np.argmax(dp))]
    for k in range(len(scores) - 1, 0, -1):
        path.append(int(back[k][path[-1]]))
    path.reverse()

    loud_ref = np.percentile(loud, 90)
    chords = []
    for k, b in enumerate(seg_beats):
        r, q = names[path[k]]
        silent = max(loud[b], loud[min(b + 1, nb - 1)]) < loud_ref - 30
        chords.append(dict(beat=int(b), beats=2, root=-1 if silent else int(r), quality="" if silent else q,
                           name="N" if silent else chord_name(r, q)))
    return dict(downbeat=phase, chords=chords)


def transcribe_drums(drum_audio: np.ndarray, gate: float = 0.2) -> list[Note]:
    import librosa

    y = drum_audio.mean(axis=0)
    hop, n_fft = 256, 2048
    S = np.abs(librosa.stft(y, n_fft=n_fft, hop_length=hop))
    freqs = librosa.fft_frequencies(sr=SR, n_fft=n_fft)
    logS = np.log1p(100 * S)
    flux = np.maximum(0, np.diff(logS, axis=1, prepend=logS[:, :1]))

    # Spectral balance at each frame (mean onset energy per bin, linear), used to reject
    # cross-talk: a snare's noise also hits the kick band, hats also hit the snare band.
    lin_flux = np.maximum(0, np.diff(S, axis=1, prepend=S[:, :1]))
    def band_mean(lo, hi):
        sel = (freqs >= lo) & (freqs < hi)
        return lin_flux[sel].mean(axis=0) + 1e-9
    low, mid, high = band_mean(30, 140), band_mean(1000, 4500), band_mean(7000, 16000)
    perc = band_mean(250, 900)
    body = band_mean(280, 900)
    sub = S[(freqs >= 30) & (freqs < 140)].mean(axis=0)
    accept = {
        36: lambda f: low[f] > 3.0 * mid[f],    # kick: energy concentrated in the sub
        # snare: noise plus low-mid body (a hat has none), and not just the click of a kick
        38: lambda f: mid[f] > 0.4 * high[f] and body[f] > 0.45 * mid[f] and low[f] < 25.0 * mid[f],
        42: lambda f: True,
        # hand percussion (congas, bongos, timbales): tonal low-mids, not a kick, not a snare/hat
        63: lambda f: perc[f] > 1.5 * low[f] and perc[f] > 1.8 * mid[f] and perc[f] > 2.0 * high[f],
    }

    # The log flux also peaks on faint ripples (decays, separation residue). A real hit must reach a
    # fraction (gate) of the energy of that drum's loud hits.
    energy = {36: low, 38: np.sqrt(mid * body), 42: high, 63: perc}   # (a snare needs noise and body)

    # (GM note, low Hz, high Hz, threshold)
    bands = [(36, 30, 140, 0.18), (38, 1000, 4500, 0.20), (42, 7000, 16000, 0.10), (63, 250, 900, 0.25)]
    frame_t = hop / SR
    wait = max(1, int(0.07 / frame_t))
    notes: list[Note] = []
    for gm, lo, hi, thr in bands:
        idx = (freqs >= lo) & (freqs < hi)
        env = flux[idx].sum(axis=0)
        ref = np.percentile(env, 99.5) + 1e-9
        env = np.clip(env / ref, 0, 1.5)
        peaks = librosa.util.peak_pick(env, pre_max=3, post_max=3, pre_avg=12, post_avg=12,
                                       delta=thr, wait=wait)
        strength = [float(energy[gm][p:p + 4].max()) for p in peaks]
        loud = np.percentile(strength, 90) if strength else 0.0
        for p, power in zip(peaks, strength):
            if power < (0.05 if gm == 42 else gate) * loud:   # (hats are far quieter than a clap's sizzle)
                continue
            # a kick raises the sub level; the wobble of a ringing 808 doesn't
            if gm == 36 and sub[p + 1:p + 9].max(initial=0.0) < 1.6 * sub[max(0, p - 10):max(1, p - 3)].mean():
                continue
            # ripples in the tail of a louder hit (long 808 kicks, room) are not new hits
            if any(q < p and (p - q) * frame_t < 0.3 and power < 0.4 * other for q, other in zip(peaks, strength)):
                continue
            # check the strongest of the next few frames (attack may straddle a frame boundary)
            f = p + int(np.argmax([low[q] + mid[q] + high[q] for q in range(p, min(p + 3, len(low)))]))
            if not accept[gm](f):
                continue
            t = p * frame_t + 0.012   # the centred analysis window sees a hit ~12 ms before it starts
            vel = int(np.clip(35 + 92 * min(env[p], 1.0), 1, 127))
            notes.append((t, t + 0.1, gm, vel))
    notes.sort()
    return notes


def align_beats(beats: np.ndarray, hits: list[Note], reach: int = 8) -> np.ndarray:
    """Move the tracked beats onto the drum hits.

    The beat tracker follows a smoothed onset curve that peaks ~20 ms after the attack, so its grid is
    late: notes quantized to it drag behind the groove. Every beat is shifted by the weighted median
    distance between the hits around it and the grid (beats count most, 16ths least)."""
    if len(beats) < 8 or len(hits) < 16:
        return beats
    t = np.array([h[0] for h in hits])
    n = len(beats)
    b = np.array(beats, dtype=float)
    for rnd in range(4):
        d = np.diff(b)
        ext = np.concatenate([[b[0] - d[:8].mean()], b, [b[-1] + d[-8:].mean()]])
        p = np.interp(t, ext, np.arange(n + 2) - 1.0)
        p = p[(p > -0.99) & (p < n - 0.01)]
        q = np.round(p * 4) / 4
        e = p - q
        w = np.where(q % 1 == 0, 1.0, np.where(q % 0.5 == 0, 0.7, 0.25))
        if rnd == 0 and (w > 0.5).any():   # hits right between two 16ths: decide by the common offset
            common = np.median(e[w > 0.5])
            e = (e - common + 0.125) % 0.25 - 0.125 + common
        off = np.full(n, np.nan)
        for i in range(n):
            near = np.abs(q - i) <= reach
            if near.sum() < 4:
                continue
            x = e[near]
            ww = w[near] * np.exp(-0.5 * ((q[near] - i) / (reach / 2)) ** 2)
            order = np.argsort(x)
            c = np.cumsum(ww[order])
            off[i] = x[order][np.searchsorted(c, c[-1] / 2)]
        known = np.flatnonzero(~np.isnan(off))
        if len(known) < 4:
            return beats
        b = b + np.interp(np.arange(n), known, off[known]) * np.gradient(b)
    # a correction this large means the hits don't follow the beats: keep the tracker's own grid
    if np.abs(b - beats).max() > 0.12 or np.diff(b).min() <= 0:
        return beats
    return np.maximum(b, 0.0)


def snap_to_attacks(notes: list[Note], audio: np.ndarray) -> list[Note]:
    """Start each bass note at the attack heard in the stem. On long, sliding bass notes the pitch
    model reports the start up to ~100 ms late."""
    import librosa
    if not notes:
        return notes
    hop = 256
    env = librosa.onset.onset_strength(y=audio.mean(axis=0), sr=SR, hop_length=hop, lag=2, max_size=3)
    peaks = librosa.util.peak_pick(env, pre_max=4, post_max=4, pre_avg=20, post_avg=20,
                                   delta=0.15 * np.percentile(env, 98), wait=6)
    att = peaks * hop / SR - 0.018
    out: list[Note] = []
    for s, e, p, v in notes:
        near = att[(att > s - 0.13) & (att < s + 0.05)]
        if len(near):
            a = float(near[np.abs(near - s).argmin()])
            if (not out or a > out[-1][0] + 0.05) and e - a > 0.05:
                s = max(0.0, a)
        if out and out[-1][1] > s:
            ps, _, pp, pv = out[-1]
            out[-1] = (ps, s, pp, pv)
        out.append((s, e, p, v))
    return [n for n in out if n[1] - n[0] > 0.03]


def beat_grid(beats: np.ndarray, end: float, div: int) -> np.ndarray:
    d = np.diff(beats)
    lead = np.arange(beats[0] - d[:8].mean(), -d[:8].mean(), -d[:8].mean())[::-1]
    tail = np.arange(beats[-1] + d[-8:].mean(), end + 2 * d[-8:].mean(), d[-8:].mean())
    b = np.concatenate([lead, beats, tail])
    return np.concatenate([np.linspace(b[i], b[i + 1], div, endpoint=False) for i in range(len(b) - 1)])


def grid_division(hits: list[Note], beats: np.ndarray) -> int:
    """4 = straight 16ths, 3 = triplets / shuffle. Only the hits between the beats can tell."""
    if len(beats) < 8 or len(hits) < 32:
        return 4
    p = np.interp([h[0] for h in hits], beats, np.arange(len(beats))) % 1.0
    p = p[(p > 0.12) & (p < 0.88)]
    if len(p) < 24:
        return 4
    straight = np.min([np.abs(p - x) for x in (0.25, 0.5, 0.75)], axis=0) < 0.05
    triplet = np.min([np.abs(p - x) for x in (1 / 3, 2 / 3)], axis=0) < 0.05
    return 3 if triplet.mean() > 0.6 and triplet.mean() > 2 * straight.mean() else 4


def quantize(notes: list[Note], beats: np.ndarray, bpm: float, strength: float, div: int = 4) -> list[Note]:
    """Pull note starts to the grid. Lengths are kept, so the phrasing stays; a hit that lands on the
    same grid line as another one of the same pitch is dropped (it would only double and phase)."""
    if strength <= 0 or not notes:
        return notes
    if len(beats) >= 4:
        grid = beat_grid(np.asarray(beats, dtype=float), max(n[1] for n in notes), div)
    else:
        grid = np.arange(0, notes[-1][1] + 1, 60.0 / bpm / div)

    best: dict = {}
    for s, e, p, v in notes:
        g = int(np.abs(grid - s).argmin())
        ns = max(0.0, s + (float(grid[g]) - s) * strength)
        n = (ns, ns + (e - s), p, v)
        old = best.get((g, p))
        if old is None:
            best[(g, p)] = n
        else:   # keep the louder hit, and the longer tail
            keep = n if v > old[3] else old
            best[(g, p)] = (keep[0], max(n[1], old[1]), p, keep[3])
    out = sorted(best.values())
    # the same pitch can't start again while it still sounds
    last: dict = {}
    for i, (s, e, p, v) in enumerate(out):
        j = last.get(p)
        if j is not None and out[j][1] > s:
            out[j] = (out[j][0], max(out[j][0] + 0.03, s), p, out[j][3])
        last[p] = i
    return out

# ---------------------------------------------------------------------------------------------
# Output
# ---------------------------------------------------------------------------------------------
def write_midi(path: Path, bpm: float, tracks: list[dict]) -> None:
    import pretty_midi
    pm = pretty_midi.PrettyMIDI(initial_tempo=bpm)
    for t in tracks:
        inst = pretty_midi.Instrument(program=t["program"], is_drum=t["is_drum"], name=t["name"])
        for s, e, p, v in t["notes"]:
            inst.notes.append(pretty_midi.Note(velocity=int(v), pitch=int(p), start=float(s), end=float(e)))
        pm.instruments.append(inst)
    pm.write(str(path))


def run(args) -> Path:
    src = Path(args.input).expanduser().resolve()
    out = Path(args.out).expanduser().resolve()
    stems_dir = out / "stems"
    stems_dir.mkdir(parents=True, exist_ok=True)

    song_title, reuse = src.stem, None
    if args.stems_from:   # an earlier project: keep its stems, redo everything after them
        reuse = Path(args.stems_from).expanduser().resolve()
        try:
            song_title = json.loads((reuse / "song.json").read_text(encoding="utf-8")).get("title", reuse.name)
        except (OSError, ValueError):
            song_title = reuse.name
    progress(0.01, f"Decoding {src.name}")
    mix = load_audio(src)
    write_wav(out / "mix.wav", mix)
    duration = mix.shape[1] / SR

    vocal_model = args.vocal_model
    if vocal_model == "auto":
        vocal_model = "htdemucs_ft" if args.model == "htdemucs_6s" else "same"
    if reuse is not None:
        progress(0.05, "Loading the stems")
        stems = {p.stem: load_audio(p) for p in sorted((reuse / "stems").glob("*.wav")) if p.stem in DISPLAY_NAMES}
        if not stems:
            raise RuntimeError("This project has no stems to read.")
    else:
        stems = separate(mix, args.model, args.device, frac=(0.05, 0.08))
        if vocal_model not in ("same", args.model):
            # The model fine-tuned per source is much cleaner on vocals, drums and bass, and leaks less of
            # them into the rest. The 6-stem model then only says how the rest divides into instruments.
            fine = separate(mix, vocal_model, args.device, frac=(0.32, 0.34))
            rest = {n: a for n, a in stems.items() if n not in ("vocals", "drums", "bass")}
            stems = {n: fine[n] for n in ("vocals", "drums", "bass")}
            stems.update(split_other(fine["other"], rest))
    progress(0.55, "Writing stems")
    stem_paths = {}
    for name, audio in stems.items():
        p = stems_dir / f"{name}.wav"
        write_wav(p, audio)
        stem_paths[name] = p
    progress(0.58, "Detecting tempo and key")
    import librosa  # noqa: F401  (import cost shows up here, not mid-transcription)
    bpm, beats = analyse_tempo(mix.mean(axis=0), stems["drums"].mean(axis=0) if "drums" in stems else None)
    hits = transcribe_drums(stems["drums"]) if "drums" in stems and rms_db(stems["drums"]) >= -48 else []
    beats = align_beats(beats, hits)
    div = grid_division(hits, beats)
    harmonic = sum(a for n, a in stems.items() if n not in ("drums", "vocals")).mean(axis=0)
    key = analyse_key(harmonic)
    progress(0.59, "Detecting chords and bar lines")
    harmony = detect_chords(harmonic, stems["bass"].mean(axis=0) if "bass" in stems else None, beats, key)

    tracks = []
    melody_engine = "basic-pitch"
    bass_notes: list[Note] = []
    order = ["drums", "bass", "piano", "guitar", "other", "vocals"]
    todo = [n for n in order if n in stems]
    for i, name in enumerate(todo):
        frac = 0.60 + 0.35 * i / len(todo)
        audio = stems[name]
        if rms_db(audio) < -48:
            progress(frac, f"Skipping {DISPLAY_NAMES[name]} (silent)")
            continue
        progress(frac, f"Transcribing {DISPLAY_NAMES[name]}")
        if name == "drums":
            # One track per drum element so each can get its own kit, level and stem.
            hits = quantize(hits, beats, bpm, args.quantize, div)
            for title, gm_notes in (("Kick", {36}), ("Snare", {38}), ("Hi-Hat", {42}), ("Percussion", {63})):
                part = [n for n in hits if n[2] in gm_notes]
                if part:
                    tracks.append(dict(name=title, stem="drums", program=0, is_drum=True,
                                       instrument="Drum Kit", notes=part, muted=False))
            continue
        cfg = PITCHED_STEMS[name]
        notes = transcribe_vocal_melody(audio, args.device) if name == "vocals" else None
        if name == "vocals" and notes is not None:
            melody_engine = "crepe"
        if notes is None:
            notes = transcribe_pitched(stem_paths[name], cfg)
        if name == "bass":
            notes = snap_to_attacks(notes, audio)
            bass_notes = make_monophonic(notes)
        instrument = cfg["instrument"]
        if not cfg["mono"]:
            notes = clean_polyphonic(notes, audio, bass_notes, max_voices=5 if name == "guitar" else 4)
            if name == "other":
                # This stem is everything that is left over: pull the tune out of it, so it can be heard,
                # changed and mixed on its own.
                notes, tune = split_melody(notes)
                tune = make_monophonic(quantize(tune, beats, bpm, args.quantize, div))
                # play it connected: close the small holes between notes
                tune = [(s, tune[k + 1][0] if k + 1 < len(tune) and 0 < tune[k + 1][0] - x < 0.15 else x, p, v)
                        for k, (s, x, p, v) in enumerate(tune)]
                if tune:
                    tracks.append(dict(name="Synth Melody", stem=name, program=11, is_drum=False,
                                       instrument="Mallets", notes=tune, muted=False))
            notes = shape_chords(notes)
            if name == "other" and notes and np.median([n[1] - n[0] for n in notes]) < 0.45:
                instrument = "Electric Piano"          # slow strings smear short chords
        notes = quantize(notes, beats, bpm, args.quantize, div)
        if PITCHED_STEMS[name]["mono"]:
            notes = make_monophonic(notes)
        if not notes:
            continue
        tracks.append(dict(
            name=DISPLAY_NAMES[name], stem=name, program=cfg["program"], is_drum=False,
            instrument=instrument, notes=notes,
            # The vocal melody is a guide line; muted by default so the instrumental stays vocal-free.
            muted=(name == "vocals"),
        ))

    progress(0.96, "Writing MIDI")
    write_midi(out / "song.mid", bpm, tracks)

    meta = dict(
        version=1, title=song_title, source=str(src), created=time.strftime("%Y-%m-%d %H:%M:%S"),
        bpm=round(bpm, 2), key=key, duration=round(duration, 3), sample_rate=SR, model=args.model,
        quantize=args.quantize, midi="song.mid", mix="mix.wav",
        stems={n: f"stems/{p.name}" for n, p in stem_paths.items()},
        tracks=[dict(name=t["name"], stem=t["stem"], instrument=t["instrument"], program=t["program"],
                     is_drum=t["is_drum"], muted=t["muted"], notes=len(t["notes"])) for t in tracks],
        vocal_model=vocal_model, melody_engine=melody_engine,
        beats=[round(float(b), 4) for b in beats], grid=div,
        downbeat=harmony["downbeat"] if harmony else 0,
        chords=harmony["chords"] if harmony else [],
    )
    song_json = out / "song.json"
    song_json.write_text(json.dumps(meta, indent=2), encoding="utf-8")
    progress(1.0, f"Done: {len(tracks)} tracks, {bpm:.1f} BPM, {key}")
    return song_json


# ---------------------------------------------------------------------------------------------
# Restyle: rebuild an analysed song as a new arrangement in another genre
# ---------------------------------------------------------------------------------------------
# Kept: the song's melody, harmony (chords) and form, bar for bar. Replaced: every instrument part,
# generated from scratch in the target style. Durations are re-timed on the beat grid, so the
# vocal phrasing lands on the same beats at the new tempo.
# "bachata" is written out in arrange(). Every other style is a table read by _arrange_pattern():
#   drums / lift   {drum note: steps}, one char per 16th, 16 or 32 chars: X accent, x normal, o soft.
#                  "lift" replaces those lines where nobody sings
#   bass           (instrument, gain, [(step, length, tone)]), tone: 0 root, 5 fifth, 7 seventh/fifth, 8 octave,
#                  "n" leads into the next chord; steps up to 31 make a two-bar phrase
#   parts          (track, instrument, gain, pan, reverb, lowest note, steps, note length, how)
#                  how: "chord" all chord tones, "arp" one after the other, "oct" the root in octaves
#   lead           (track, instrument, gain, lowest note): plays the hook, the fills and the solo sections
_P8, _P16, _OFF = "x.x.x.x.x.x.x.x.", "xoxoxoxoxoxoxoxo", "..x...x...x...x."
STYLES = {
    "bachata": dict(bpm=128, title="Bachata"),
    "salsa": dict(
        bpm=180, title="Salsa", kit="Dembow Kit",
        drums={75: "x.....x.....x.......x...x.......", 64: "............x.x.............x.x.", 63: "....x...............x...........",
               82: _P8, 36: "............o..............."+"...."},
        lift={56: "X...x.x.X...x.x.", 65: "x...x.x...x.x...", 49: "X"+"."*31},
        bass=("Finger Bass", 0.95, [(6, 6, 5), (12, 4, "n")]),
        parts=[("Montuno", "Piano", 0.72, -0.2, 0.12, 60, "x...x.x...x...x...x...x...x...x.", 2, "arp"),
               ("Piano Low", "Piano", 0.5, -0.2, 0.12, 48, "x...x.x...x...x...x...x...x...x.", 2, "arp")],
        lead=("Brass", "Brass", 0.62, 62)),
    "merengue": dict(
        bpm=150, title="Merengue", kit="Dembow Kit",
        drums={36: "X.......X.......", 73: "x.xxx.xxx.xxx.xx", 64: "x.......x...x.x.", 62: "....x.x.....x.x."},
        lift={56: "X...X...X...X...", 49: "X"+"."*31},
        bass=("Finger Bass", 0.95, [(0, 6, 0), (8, 6, 5)]),
        parts=[("Piano", "Piano", 0.66, -0.25, 0.10, 55, "x..x..x...x..x..", 2, "chord"),
               ("Saxes", "Brass", 0.42, 0.3, 0.12, 60, "..x...x...x.x...", 1, "arp")],
        lead=("Accordion", "Organ", 0.55, 64)),
    "cumbia": dict(
        bpm=96, title="Cumbia", kit="Dembow Kit",
        drums={36: "X.......X.......", 74: "x.xxx.xxx.xxx.xx", 63: "....x..x....x..x", 64: "x.......x.......", 37: "....x.......x..."},
        lift={56: "x...x...x...x...", 65: "..............xx"},
        bass=("Finger Bass", 0.95, [(0, 4, 0), (4, 3, 5), (8, 4, 0), (12, 3, 5)]),
        parts=[("Guitar", "Guitar", 0.62, 0.3, 0.10, 57, "....x.......x...", 2, "chord"),
               ("Organ", "Organ", 0.36, -0.3, 0.14, 55, _OFF, 1, "chord")],
        lead=("Accordion", "Organ", 0.52, 64)),
    "reggaeton": dict(
        bpm=94, title="Reggaeton", kit="Dembow Kit",
        drums={36: "X...x...X...x...", 38: "...x..x....x..x.", 42: _P8, 82: "o.oxo.oxo.oxo.ox"},
        lift={46: "..............x.", 65: "............x.xx"},
        bass=("808 Bass", 0.88, [(0, 3, 0), (3, 3, 0), (6, 2, 0), (8, 3, 0), (11, 3, 0), (14, 2, "n")]),
        parts=[("Pluck", "EDM Pluck", 0.58, 0.2, 0.22, 60, "x..x..x.x..x..x.", 2, "arp"),
               ("Pad", "Pad", 0.40, 0.0, 0.30, 55, "x...............", 15, "chord")],
        lead=("Lead", "Lead", 0.46, 67)),
    "dembow": dict(
        bpm=118, title="Dembow", kit="Dembow Kit",
        drums={36: "X...x...X...x...", 38: "...x..x....x..x.", 42: _P8, 74: "x.xx.xx.x.xx.xx."},
        lift={65: "..............x.", 66: "......x.........", 56: "x...x...x...x..."},
        bass=("808 Bass", 0.90, [(0, 3, 0), (3, 3, 0), (6, 2, 0), (8, 3, 0), (11, 3, 0), (14, 2, 5)]),
        parts=[("Stabs", "Supersaw", 0.36, 0.0, 0.14, 57, "...x..x....x..x.", 1, "chord"),
               ("Mallets", "Mallets", 0.52, 0.3, 0.16, 67, "x..x..x.x..x..x.", 1, "arp")],
        lead=("Lead", "Lead", 0.46, 67)),
    "afrobeats": dict(
        bpm=104, title="Afrobeats", swing=0.12, kit="Dembow Kit",
        drums={36: "X.....x...x.....X.....x...x..x..", 37: "...x..x....x..x.", 82: _P16, 63: "..x.x...x..x.x..", 64: "x.......x......."},
        lift={39: "........x.......", 56: "x..x..x...x.x..."},
        bass=("808 Bass", 0.84, [(0, 5, 0), (6, 3, 0), (10, 4, 5), (14, 2, 8)]),
        parts=[("Guitar", "Guitar", 0.60, 0.35, 0.16, 64, "..x.x..x..x.x..x", 1, "arp"),
               ("Keys", "Electric Piano", 0.52, -0.2, 0.18, 55, "x.....x...x.....", 4, "chord")],
        lead=("Mallets", "Mallets", 0.60, 67)),
    "dancehall": dict(
        bpm=100, title="Dancehall", kit="Dembow Kit",
        drums={36: "X..x..x.X..x..x.", 38: "....X.......X...", 37: "...x..x....x..x.", 42: _P8},
        lift={46: "..............x.", 65: "......x.......xx"},
        bass=("808 Bass", 0.88, [(0, 3, 0), (3, 3, 0), (6, 2, 0), (8, 3, 5), (11, 5, 0)]),
        parts=[("Skank", "Organ", 0.44, 0.2, 0.12, 57, "..x...x...x...x.", 1, "chord"),
               ("Pluck", "EDM Pluck", 0.50, -0.3, 0.22, 65, "x..x..x...x...x.", 2, "arp")],
        lead=("Lead", "Lead", 0.44, 67)),
    "reggae": dict(
        bpm=76, title="Reggae", swing=0.10, kit="Drum Kit",
        drums={36: "........X.......", 37: "........X.......", 42: "x.x.x.x.x.x.x.x.", 82: "xoXoxoXoxoXoxoXo"},
        lift={46: "..............x.", 65: "............x.xx"},
        bass=("Finger Bass", 1.0, [(0, 3, 0), (4, 2, 5), (6, 3, 8), (10, 2, 5), (12, 3, 0), (22, 2, 5), (24, 4, 0), (28, 3, "n")]),
        parts=[("Skank", "Guitar", 0.62, 0.3, 0.10, 60, "....x.......x...", 1, "chord"),
               ("Bubble", "Organ", 0.38, -0.3, 0.10, 55, "..x.x.x...x.x.x.", 1, "chord")],
        lead=("Horns", "Brass", 0.52, 62)),
    "house": dict(
        bpm=124, title="House", kit="EDM Kit",
        drums={36: "X...X...X...X...", 39: "....x.......x...", 42: "o.o.o.o.o.o.o.o.", 46: _OFF, 82: "oxoooxoooxoooxoo"},
        lift={49: "X"+"."*31, 63: "..x..x....x..x.."},
        bass=("Synth Bass", 0.80, [(2, 2, 0), (6, 2, 0), (10, 2, 8), (14, 2, 0)]),
        parts=[("Piano", "Piano", 0.62, 0.0, 0.18, 57, "x..x..x...x..x..", 2, "chord"),
               ("Strings", "Strings", 0.34, 0.0, 0.30, 60, "x...............", 15, "chord")],
        lead=("Lead", "EDM Pluck", 0.60, 67)),
    "edm": dict(
        bpm=128, title="EDM", kit="EDM Kit",
        drums={36: "X...X...X...X...", 39: "....X.......X...", 46: _OFF, 42: _P16},
        lift={49: "X"+"."*31, 38: "....x.......x..."},
        bass=("Reese Bass", 0.70, [(2, 2, 0), (6, 2, 0), (10, 2, 0), (14, 2, 0)]),
        parts=[("Saws", "Supersaw", 0.44, 0.0, 0.22, 57, "x..x..x...x..x..", 2, "chord"),
               ("Arp", "EDM Pluck", 0.46, 0.3, 0.26, 67, _P8, 1, "arp")],
        lead=("Lead", "Supersaw", 0.40, 67)),
    "trap": dict(
        bpm=140, title="Trap", kit="808 Kit",
        drums={36: "X......x..x.....X.....x...x.....", 39: "........X...............X.......", 42: "x.x.x.x.x.x.xxx.x.x.x.x.x.xxxxx."},
        lift={46: "......................x.........", 49: "X"+"."*31},
        bass=("808 Bass", 0.92, [(0, 7, 0), (7, 3, 0), (10, 6, 0), (16, 6, 0), (22, 4, 5), (26, 6, 0)]),
        parts=[("Bells", "Mallets", 0.58, 0.2, 0.30, 67, "x...x...x...x...", 3, "arp"),
               ("Pad", "Pad", 0.42, 0.0, 0.34, 55, "x...............", 15, "chord")],
        lead=("Lead", "Electric Piano", 0.60, 67)),
    "drill": dict(
        bpm=142, title="Drill", kit="808 Kit",
        drums={36: "X.........x.....X......x...x....", 38: "........X..x............X.......", 42: "x..x..x.x..x..x.x..x..x.xxx..x.."},
        lift={39: "...........................o....", 49: "X"+"."*31},
        bass=("808 Bass", 0.92, [(0, 9, 0), (10, 4, 5), (14, 2, 8), (16, 7, 0), (23, 4, 0), (27, 5, "n")]),
        parts=[("Strings", "Strings", 0.44, -0.2, 0.28, 57, "x.....x.....x...", 3, "chord"),
               ("Piano", "Piano", 0.56, 0.2, 0.26, 69, "x..x..x...x..x..", 2, "arp")],
        lead=("Lead", "Strings", 0.50, 67)),
    "boombap": dict(
        bpm=90, title="Boom Bap", swing=0.20, kit="Drum Kit",
        drums={36: "X......x.x......X......x..x.....", 38: "....X.......X.......X.......X..o", 42: _P8},
        lift={46: "..............x.", 49: "X"+"."*31},
        bass=("Finger Bass", 0.98, [(0, 6, 0), (7, 2, 0), (9, 5, 5), (16, 6, 0), (23, 3, 8), (26, 5, 5)]),
        parts=[("Keys", "Electric Piano", 0.66, -0.2, 0.16, 55, "x.........x.....", 6, "chord"),
               ("Strings", "Strings", 0.28, 0.2, 0.24, 60, "x...............", 15, "chord")],
        lead=("Horns", "Brass", 0.46, 62)),
    "poprock": dict(
        bpm=120, title="Pop Rock", kit="Drum Kit",
        drums={36: "X.....x.X.......X.....x.X.x.....", 38: "....X.......X...", 42: _P8},
        lift={51: "x...x...x...x...", 49: "X"+"."*31},
        bass=("Finger Bass", 0.95, [(i, 2, 0) for i in range(0, 14, 2)] + [(14, 2, "n")]),
        parts=[("Guitar L", "Guitar", 0.58, -0.45, 0.10, 52, "x...x.x...x.x.x.", 2, "chord"),
               ("Guitar R", "Guitar", 0.50, 0.45, 0.12, 60, _P8, 2, "arp"),
               ("Organ", "Organ", 0.26, 0.0, 0.16, 57, "x...............", 15, "chord")],
        lead=("Lead", "Lead", 0.46, 64)),
    "synthwave": dict(
        bpm=108, title="Synthwave", kit="EDM Kit",
        drums={36: "X...X...X...X...", 38: "....X.......X...", 42: _P8},
        lift={46: _OFF, 49: "X"+"."*31},
        bass=("Synth Bass", 0.80, [(i, 1, 8 if i % 4 == 2 else 0) for i in range(0, 16, 2)] + [(i, 1, 0) for i in (3, 7, 11, 15)]),
        parts=[("Pad", "Supersaw", 0.32, 0.0, 0.34, 55, "x...............", 15, "chord"),
               ("Arp", "EDM Pluck", 0.50, 0.25, 0.26, 60, "xxxxxxxxxxxxxxxx", 1, "arp")],
        lead=("Lead", "Lead", 0.48, 67)),
}
GM_PROGRAM = {"Piano": 0, "Electric Piano": 4, "Organ": 16, "Guitar": 25, "Finger Bass": 33, "Synth Bass": 38, "Strings": 48,
              "Pad": 89, "Lead": 81, "Brass": 61, "Mallets": 12, "808 Bass": 38, "Reese Bass": 38, "Supersaw": 81, "EDM Pluck": 81}


def _arrange_pattern(style, sections, chords, mel, spb, perc_from, rng):
    """Play a STYLES table over the song. chords: one (root, quality) per beat. Returns (layout, lead track)."""
    step, bar_len, swing = spb / 4, spb * 4, style.get("swing", 0.0)
    out: dict[str, list] = {}

    def add(track, bar, st, length, pitch, vel, jitter=0.003):
        t = bar * bar_len + (st + (swing if st % 2 else 0.0)) * step + (rng.uniform(-jitter, jitter) if st or bar else 0.0)
        t = max(0.0, t)
        out.setdefault(track, []).append((t, t + length * step * 0.95, int(pitch), int(np.clip(vel + rng.integers(-5, 6), 20, 127))))

    def place(pc, lo):
        return lo + (pc - lo) % 12

    def chord_at(bar, st):
        return chords[min(len(chords) - 1, bar * 4 + st // 4)]

    def tones(c):
        return [(c[0] + i) % 12 for i in CHORD_TONES.get(c[1], (0, 4, 7))]

    def drum_track(n):
        return "Kick" if n in (35, 36) else "Snare" if n in (37, 38, 39, 40) else "Hi-Hat" if n in (42, 44, 46, 49, 51) else "Percussion"

    vel = {"X": 116, "x": 92, "o": 58}
    lead, lead_inst, lead_gain, lead_lo = style["lead"]
    bass_inst, bass_gain, bass = style["bass"]
    phrase = 32 if any(st >= 16 for st, _, _ in bass) else 16
    bass_lo = 28 if bass_inst == "808 Bass" else 31
    for b, sec in enumerate(sections):
        if sec == "end":
            c = chord_at(b, 0)
            add("Kick", b, 0, 4, 36, 112, 0)
            add("Hi-Hat", b, 0, 8, 49, 96, 0)
            add("Bass", b, 0, 8, place(c[0], bass_lo), 108, 0)
            for name, _, _, _, _, lo, _, _, _ in style["parts"]:
                for pc in tones(c):
                    add(name, b, 0, 8, place(pc, lo), 88, 0)
            continue
        lift = sec == "mambo"
        turn = b + 1 < len(sections) and (sections[b + 1] != sec or b % 8 == 7)     # a drum fill leads into the next part
        if b >= perc_from:
            for n, steps in {**style["drums"], **(style["lift"] if lift else {})}.items():
                for st in range(16):
                    ch = steps[(st + 16 * (b % 2)) % len(steps)]
                    if ch in vel and not (turn and st >= 12 and n in (38, 39, 42)):
                        add(drum_track(n), b, st, 1, n, vel[ch])
            if turn:
                for k, n in enumerate((38, 38, 45, 45) if style["kit"] == "Drum Kit" else (65, 65, 66, 66)):
                    add(drum_track(n), b, 12 + k, 1, n, 84 + 9 * k)
            for st, ln, tone in bass:
                if not (b % 2) * 16 <= st + (16 * (b % 2) if phrase == 16 else 0) < (b % 2) * 16 + 16:
                    continue
                st %= 16
                c = chord_at(b, st)
                ct = tones(c)
                r = place(c[0], bass_lo)
                if tone == "n":
                    nxt = chord_at(b + 1, 0)
                    p = place(nxt[0], bass_lo) if nxt[0] != c[0] else r + (ct[2] - ct[0]) % 12
                else:
                    p = {0: r, 5: r + (ct[2] - ct[0]) % 12, 7: r + (ct[-1] - ct[0]) % 12, 8: r + 12}[tone]
                add("Bass", b, st, min(ln, 16 - st + 2), p, 104 if st % 8 == 0 else 90)
        for name, _, _, _, _, lo, steps, ln, how in style["parts"]:
            hit = 0
            for st in range(16):
                if steps[(st + 16 * (b % 2)) % len(steps)] == ".":
                    continue
                pool = sorted(place(pc, lo) for pc in tones(chord_at(b, st)))
                if how == "chord" and ln > 8:      # a held chord changes with the harmony
                    seg = 0
                    while seg < 16:
                        c, end = chord_at(b, seg), seg + 4
                        while end < 16 and chord_at(b, end) == c:
                            end += 4
                        for pc in tones(c):
                            add(name, b, seg, end - seg, place(pc, lo), 78)
                        seg = end
                    break
                v = (92 if st % 8 == 0 else 76) + (8 if lift else 0)
                if how == "chord":
                    for p in pool:
                        add(name, b, st, ln, p, v)
                elif how == "arp":
                    ladder = pool + [pool[0] + 12]
                    up_down = ladder + ladder[-2:0:-1]
                    add(name, b, st, ln, up_down[hit % len(up_down)], v)
                else:
                    add(name, b, st, ln, place(chord_at(b, st)[0], lo), v)
                hit += 1
        # the lead answers at the end of a phrase, and plays where nobody sings
        t0 = b * bar_len
        busy = any(s < t0 + bar_len and e > t0 + 2 * spb for s, e, _, _ in mel)
        spots = (0, 3, 6, 8, 11, 14) if lift else (8, 10, 12, 14) if sec == "derecho" and b % 4 == 3 and not busy else ()
        if sec == "intro" and not mel:
            spots = (0, 6, 8, 14)
        for k, st in enumerate(spots):
            pool = sorted(place(pc, lead_lo) for pc in tones(chord_at(b, st)))
            pool = pool + [pool[0] + 12]
            order = pool if (b // 2) % 2 == 0 else pool[::-1]
            add(lead, b, st, 2, order[k % len(order)], 94 if k == 0 else 80)
    out.setdefault(lead, [])

    layout = [("Kick", style["kit"], 0, True, 0.80, 0.0, 0.02, False), ("Snare", style["kit"], 0, True, 1.10, 0.0, 0.10, False),
              ("Hi-Hat", style["kit"], 0, True, 0.95, 0.12, 0.04, False), ("Percussion", style["kit"], 0, True, 0.95, -0.18, 0.08, False),
              ("Bass", bass_inst, GM_PROGRAM[bass_inst], False, round(bass_gain * (0.72 if bass_inst == "808 Bass" else 0.85), 3), 0.0, 0.02, False)]
    # the app's instruments are not equally loud: bring the short, thin ones up and the pianos down (measured)
    trim = {"Guitar": 1.75, "EDM Pluck": 1.75, "Organ": 1.6, "Supersaw": 1.7, "Piano": 0.72, "Electric Piano": 0.66, "Brass": 1.35,
            "Strings": 1.05, "Mallets": 0.95}
    layout += [(n, i, GM_PROGRAM[i], False, round(min(1.25, g * trim.get(i, 1.0)), 3), pan, rev, False) for n, i, g, pan, rev, *_ in style["parts"]]
    layout.append((lead, lead_inst, GM_PROGRAM[lead_inst], False, lead_gain, 0.1, 0.24, False))
    return [(*row, out[row[0]]) for row in layout if row[0] in out], lead, out

MAJOR_SCALE = (0, 2, 4, 5, 7, 9, 11)
MINOR_SCALE = (0, 2, 3, 5, 7, 8, 10)


def _parse_key(key: str) -> tuple[int, bool]:
    parts = (key or "C major").split()
    root = KEYS.index(parts[0]) if parts and parts[0] in KEYS else 0
    return root, len(parts) > 1 and parts[1].startswith("min")


def _ensure_analysis(folder: Path, meta: dict, device: str) -> dict:
    """Older projects lack beats / chords / the CREPE melody: compute them from the saved stems."""
    import soundfile as sf
    stems_dir = folder / "stems"

    def stem(name):
        p = stems_dir / f"{name}.wav"
        if not p.exists():
            return None
        a, _ = sf.read(str(p), dtype="float32", always_2d=True)
        return a.T

    if not meta.get("beats") or "chords" not in meta:
        progress(0.10, "Finding the beat grid and chords")
        drums = stem("drums")
        bpm, beats = analyse_tempo(load_audio(folder / "mix.wav").mean(axis=0), drums.mean(axis=0) if drums is not None else None)
        if drums is not None:
            beats = align_beats(beats, transcribe_drums(drums))
        parts = [stem(n) for n in ("bass", "piano", "guitar", "other")]
        parts = [p for p in parts if p is not None]
        if not parts:
            raise RuntimeError("This project has no stems to analyse. Analyse the original song again first.")
        n = min(p.shape[1] for p in parts)
        harmonic = sum(p[:, :n] for p in parts).mean(axis=0)
        bass = stem("bass")
        key = meta.get("key") or analyse_key(harmonic)
        harmony = detect_chords(harmonic, bass.mean(axis=0)[:n] if bass is not None else None, beats, key)
        meta.update(bpm=round(bpm, 2), beats=[round(float(b), 4) for b in beats],
                    downbeat=harmony["downbeat"] if harmony else 0, chords=harmony["chords"] if harmony else [])
    if meta.get("melody_engine") != "crepe":
        vocals = stem("vocals")
        if vocals is not None:
            progress(0.30, "Re-transcribing the vocal melody")
            notes = transcribe_vocal_melody(vocals, device)
            if notes is not None:
                meta["_melody"] = notes
                meta["melody_engine"] = "crepe"
    return meta


def arrange(args) -> Path:
    import pretty_midi
    import shutil
    rng = np.random.default_rng(7)

    folder = Path(args.arrange).expanduser().resolve()
    style = STYLES[args.style]
    meta = json.loads((folder / "song.json").read_text(encoding="utf-8"))
    progress(0.05, f"Reading {meta.get('title', folder.name)}")
    meta = _ensure_analysis(folder, meta, args.device)
    # analysis computed just now is saved back, so the next restyle is instant
    saved = {k: v for k, v in meta.items() if not k.startswith("_")}
    (folder / "song.json").write_text(json.dumps(saved, indent=2), encoding="utf-8")

    melody = meta.get("_melody")
    if melody is None:
        pm = pretty_midi.PrettyMIDI(str(folder / "song.mid"))
        mel = next((i for i in pm.instruments if i.name == "Vocal Melody"), None)
        melody = [(n.start, n.end, n.pitch, n.velocity) for n in mel.notes] if mel else []

    B = np.asarray(meta["beats"], dtype=float)
    if len(B) < 16:
        raise RuntimeError("Not enough beats were found to restyle this song.")
    src_bpm = 60.0 / float(np.median(np.diff(B)))
    new_bpm = float(args.bpm or style["bpm"])
    # Far-apart tempos: count the song in half or double time, so the singer is not slowed to a crawl
    # or rushed (a 180 BPM salsa becomes a 90 BPM boom bap, not a half-speed one).
    song_down, song_chords = int(meta.get("downbeat", 0)) % 4, [dict(c) for c in meta.get("chords", []) if "beat" in c]
    feel = min((1.0, 0.5, 2.0), key=lambda f: abs(np.log(new_bpm / (src_bpm * f))))
    if feel == 0.5:
        odd = song_down % 2
        B, song_down = B[odd::2], (song_down // 2) % 4
        for c in song_chords:
            c["beat"] = (int(c["beat"]) - odd) / 2
    elif feel == 2.0:
        mids = (B[:-1] + B[1:]) / 2
        B, song_down = np.sort(np.concatenate([B, mids])), (song_down * 2) % 4
        for c in song_chords:
            c["beat"] = int(c["beat"]) * 2
    spb_o = float(np.median(np.diff(B)))
    spb = 60.0 / new_bpm
    step = spb / 4
    down = song_down
    start_beat = down - 4 if down > 0 else 0          # a pickup bar if the song starts mid-bar
    key_root, key_minor = _parse_key(meta.get("key", ""))
    scale = [(key_root + s) % 12 for s in (MINOR_SCALE if key_minor else MAJOR_SCALE)]

    def beat_pos(t: float) -> float:
        if t <= B[0]:
            return (t - B[0]) / spb_o
        if t >= B[-1]:
            return len(B) - 1 + (t - B[-1]) / spb_o
        i = int(np.searchsorted(B, t)) - 1
        return i + (t - B[i]) / (B[i + 1] - B[i])

    def new_time(t: float) -> float:
        return (beat_pos(t) - start_beat) * spb

    n_bars = int(np.ceil((len(B) - start_beat) / 4.0)) + 1
    bar_len = 4 * spb

    # chords per half bar on the new grid (gaps keep the previous chord)
    halves: list = [None] * (n_bars * 2)
    per_beat: list = [None] * (n_bars * 4 + 4)
    for c in song_chords:
        if c.get("root", -1) < 0:
            continue
        at = int(np.floor(c["beat"])) - start_beat
        value = (int(c["root"]), c.get("quality", "") if c.get("quality", "") in CHORD_TONES else "")
        if 0 <= at // 2 < len(halves) and halves[at // 2] is None:
            halves[at // 2] = value
        if 0 <= at < len(per_beat) and per_beat[at] is None:
            per_beat[at] = value
    first = next((h for h in halves if h is not None), (key_root, "m" if key_minor else ""))
    prev = first
    for i in range(len(halves)):
        halves[i] = halves[i] or prev
        prev = halves[i]
    prev = first
    for i in range(len(per_beat)):
        per_beat[i] = per_beat[i] or prev
        prev = per_beat[i]

    # melody on the new grid; which bars have singing
    mel = []
    for s, e, p, v in melody:
        ns, ne = new_time(s), new_time(e)
        if ne > 0:
            mel.append((max(0.0, ns), max(ns + 0.05, ne), int(p), int(v)))
    sung = np.zeros(n_bars, dtype=bool)
    for s, e, _, _ in mel:
        for b in range(int(s // bar_len), min(n_bars, int(e // bar_len) + 1)):
            sung[b] = True
    first_vocal = int(np.argmax(sung)) if sung.any() else min(4, n_bars)
    intro_bars = max(2, first_vocal)
    # the song ends at the last bar with music
    last_note = max([e for _, e, _, _ in mel] + [new_time(B[-1])])
    n_bars = min(n_bars, int(np.ceil(last_note / bar_len)) + 1)
    sections = []
    for b in range(n_bars):
        if b == n_bars - 1:
            sections.append("end")
        elif b < intro_bars:
            sections.append("intro")
        elif not sung[b] and ((b > 0 and not sung[b - 1]) or (b + 1 < n_bars and not sung[b + 1])):
            sections.append("mambo")   # instrumental stretch: the band opens up
        else:
            sections.append("derecho")

    def tones(chord):
        root, q = chord
        return [(root + i) % 12 for i in CHORD_TONES.get(q, (0, 4, 7))]

    def place(pc: int, lo: int, hi: int) -> int:
        """Pitch class -> MIDI note inside [lo, hi]."""
        n = lo + ((pc - lo) % 12)
        return n if n <= hi else n - 12

    tracks = {name: [] for name in ("Requinto", "Segunda", "Bass", "Bongo", "Guira")}

    def add(track, bar, st, length_steps, pitch, vel, jitter=0.004):
        t = bar * bar_len + st * step + (rng.uniform(-jitter, jitter) if st or bar else 0.0)
        vel = int(np.clip(vel + rng.integers(-6, 7), 20, 127))
        tracks[track].append((max(0.0, t), max(0.0, t) + length_steps * step * 0.95, int(pitch), vel))

    progress(0.55, f"Arranging {n_bars} bars of {style['title']} at {new_bpm:g} BPM")
    perc_from = intro_bars - 2 if intro_bars >= 4 else 0     # long intros: guitars alone first
    layout, lead_track = None, "Requinto"
    if "drums" in style:
        layout, lead_track, tracks = _arrange_pattern(style, sections, per_beat, mel, spb, perc_from, rng)
    for b, sec in enumerate(sections if layout is None else []):   # bachata, written by hand
        h0, h1 = halves[2 * b], halves[min(2 * b + 1, len(halves) - 1)]
        nxt = halves[min(2 * b + 2, len(halves) - 1)]
        if sec == "end":
            for track, pitch, vel in (("Bass", place(h0[0], 31, 42), 110), ("Segunda", place(h0[0], 40, 51), 100),
                                      ("Requinto", place(h0[0], 72, 84), 105)):
                add(track, b, 0, 8, pitch, vel, 0)
            add("Guira", b, 0, 4, 74, 110, 0)
            add("Bongo", b, 0, 4, 61, 110, 0)
            continue

        # --- percussion ---------------------------------------------------------------------
        if b >= perc_from:
            for beat in range(4):
                s0 = beat * 4
                if sec == "mambo":
                    for k, v in ((0, 112), (1, 70), (2, 92), (3, 76)):
                        add("Guira", b, s0 + k, 1, 74 if k == 0 else 73, v, 0.003)
                    add("Bongo", b, s0, 1, 56, 112 if beat in (0, 2) else 88, 0.003)       # campana
                    add("Bongo", b, s0 + 2, 1, 56, 62, 0.003)
                    if beat == 3:
                        add("Bongo", b, s0, 1, 61, 100, 0.003)
                else:
                    add("Guira", b, s0, 2, 74, 100, 0.003)
                    add("Guira", b, s0 + 2, 1, 73, 68, 0.003)
                    add("Guira", b, s0 + 3, 1, 73, 80, 0.003)
                    # martillo: index-finger tones on the beat, thumb on the &, open low tone on 4
                    add("Bongo", b, s0, 1, 61 if beat == 3 else 60, 96 if beat == 3 else (88 if beat == 0 else 76), 0.003)
                    add("Bongo", b, s0 + 2, 1, 60, 56, 0.003)

        # --- bass -------------------------------------------------------------------------------
        if b >= perc_from:
            r0, r1, rn = place(h0[0], 31, 42), place(h1[0], 31, 42), place(nxt[0], 31, 42)
            fifth0 = place((h0[0] + 7) % 12, 31, 47)
            fifth1 = place((h1[0] + 7) % 12, 31, 47)
            oct1 = r1 + 12 if r1 + 12 <= 55 else r1
            approach = rn - 1 if rn - 1 >= 28 else rn + 2
            if sec == "mambo":
                pattern = ((0, 3, r0, 108), (3, 1, r0 + 12 if r0 + 12 <= 55 else r0, 78), (6, 2, fifth0, 92),
                           (8, 3, r1, 104), (11, 1, r1 + 12 if r1 + 12 <= 55 else r1, 78),
                           (12, 2, fifth1, 88), (14, 2, approach, 84))
            else:
                # roots and fifths carry a bachata bass; thirds belong to the guitars
                pattern = ((0, 4, r0, 104), (6, 2, fifth0, 86), (8, 4, r1, 98),
                           (12, 2, oct1, 82), (14, 2, approach, 80))
            for st, ln, p, v in pattern:
                add("Bass", b, st, ln, p, v)

        # --- segunda: 8th-note arpeggio, low root - fifth - tenth - octave ----------------------
        for half, chord in ((0, h0), (1, h1)):
            t = tones(chord)
            root = place(t[0], 40, 51)
            seq = (root, root + 7, root + 12 + ((t[1] - t[0]) % 12), root + 12)
            for k, p in enumerate(seq):
                v = (88, 64, 74, 62)[k] + (8 if sec == "mambo" else 0)
                add("Segunda", b, half * 8 + k * 2, 3, p, v)

        # --- requinto ------------------------------------------------------------------------------
        if sec == "mambo" or (sec == "intro" and not mel):
            # adornos: 16th-note arpeggio runs over two octaves of chord tones
            for half, chord in ((0, h0), (1, h1)):
                pcs = tones(chord)
                pool = sorted({place(pc, 64, 75) + o for pc in pcs for o in (0, 12) if place(pc, 64, 75) + o <= 88})
                up = (b + half) % 2 == 0
                run = pool[:6] if up else pool[-6:][::-1]
                order = list(run) + [run[-2], run[-3]]
                for k in range(8):
                    add("Requinto", b, half * 8 + k, 1, order[k % len(order)], 100 if k % 4 == 0 else 74, 0.002)
        elif sec == "derecho":
            # a short descending fill where the singer breathes (end of a phrase)
            last_two_beats = (b * bar_len + 2 * spb, b * bar_len + 4 * spb)
            busy = any(s < last_two_beats[1] and e > last_two_beats[0] for s, e, _, _ in mel)
            if not busy:
                pcs = tones(h1)
                pool = sorted({place(pc, 67, 79) + o for pc in pcs for o in (0, 12) if place(pc, 67, 79) + o <= 88})[::-1]
                for k in range(6):
                    add("Requinto", b, 10 + k, 1, pool[k % len(pool)], 92 if k == 0 else 70, 0.002)

    # intro: the requinto plays the song's hook (the first sung phrase) in parallel thirds
    if mel and intro_bars >= 2:
        span = intro_bars * bar_len - spb   # leave the last beat free before the singer comes in
        phrase_start = mel[0][0]
        hook = [(s - phrase_start, e - phrase_start, p, v) for s, e, p, v in mel if s - phrase_start < span]
        for s, e, p, v in hook:
            while p < 64:
                p += 12
            while p > 84:
                p -= 12
            pc = p % 12
            third = p
            if pc in scale:
                deg = scale.index(pc)
                third = p + ((scale[(deg + 2) % 7] - pc) % 12)
            for pitch, vel in ((p, 98), (third, 82)):
                tracks[lead_track].append((s, min(e, span), pitch, vel))

    # --- write the project ----------------------------------------------------------------------
    title = f"{meta.get('title', folder.name)} ({style['title']})"
    out = Path(args.out).expanduser().resolve() if args.out else folder.parent / title
    out.mkdir(parents=True, exist_ok=True)
    progress(0.85, "Writing the arrangement")
    if layout is None:
        layout = [  # name, instrument, GM program, drum?, gain, pan, reverb, muted, notes
            ("Requinto", "Guitar", 25, False, 0.85, 0.35, 0.22, False, tracks["Requinto"]),
            ("Segunda", "Guitar", 25, False, 0.70, -0.35, 0.16, False, tracks["Segunda"]),
            ("Bass", "Finger Bass", 33, False, 0.95, 0.0, 0.03, False, tracks["Bass"]),
            ("Bongo", "Drum Kit", 0, True, 0.80, -0.15, 0.08, False, tracks["Bongo"]),
            ("Guira", "Drum Kit", 0, True, 0.62, 0.20, 0.06, False, tracks["Guira"]),
        ]
    layout = [row for row in layout if row[-1]] + [("Vocal Melody", "Lead", 81, False, 0.60, 0.0, 0.12, True, sorted(mel))]
    write_midi(out / "song.mid", new_bpm, [dict(name=n, program=pg, is_drum=d, notes=sorted(nt))
                                          for n, _, pg, d, _, _, _, _, nt in layout])
    with open(out / "mixer.xml", "w", encoding="utf-8") as f:
        f.write('<?xml version="1.0" encoding="UTF-8"?>\n<MIXER masterLimiter="1">\n')
        for n, inst, _, _, g, pan, rev, muted, _ in layout:
            f.write(f'  <TRACK name="{n}" instrument="{inst}" gain="{g}" pan="{pan}" reverb="{rev}" mute="{int(muted)}"'
                    f' solo="0" tone="{0.8 if inst == "Guitar" else 1.0}" attack="0.5" release="0.5" octave="0"/>\n')
        f.write("</MIXER>\n")

    guide = None
    src_vocals = folder / "stems" / "vocals.wav"
    if src_vocals.exists():
        shutil.copyfile(src_vocals, out / "guide_vocal_original.wav")
        # The app stretches the guide at ONE constant ratio, so it must use the song's true average
        # tempo and start (a straight-line fit through every beat), not the median beat: a 0.2 %
        # error drifts the guide half a second off the melody by the end of a 3-minute song.
        idx = np.arange(len(B))
        spb_fit, start_fit = np.polyfit(idx, B, 1)
        guide = dict(file="guide_vocal_original.wav", from_bpm=round(60.0 / spb_fit, 5), to_bpm=new_bpm,
                     src_start=round(float(start_fit + start_beat * spb_fit), 5))

    out_meta = dict(
        version=1, title=title, source=meta.get("source", ""), arranged_from=str(folder), style=args.style,
        created=time.strftime("%Y-%m-%d %H:%M:%S"), bpm=new_bpm, source_bpm=round(src_bpm, 2), key=meta.get("key", ""),
        duration=round(n_bars * bar_len, 3), midi="song.mid", reference_aligned=False, guide=guide,
        sections=sections, chords=[dict(bar=i // 2, half=i % 2, name=chord_name(*h)) for i, h in enumerate(halves[:2 * n_bars])],
        tracks=[dict(name=n, instrument=inst, is_drum=d, muted=m, notes=len(nt)) for n, inst, _, d, _, _, _, m, nt in layout],
    )
    song_json = out / "song.json"
    song_json.write_text(json.dumps(out_meta, indent=2), encoding="utf-8")
    counts = {s: sections.count(s) for s in ("intro", "derecho", "mambo")}
    progress(1.0, f"Done: {style['title']} at {new_bpm:g} BPM, {n_bars} bars "
                  f"({counts['intro']} intro, {counts['derecho']} verse, {counts['mambo']} instrumental)")
    return song_json


def main() -> int:
    full_speed()
    ap = argparse.ArgumentParser(description="AlienCovers analysis engine")
    ap.add_argument("input", nargs="?")
    ap.add_argument("--out")
    ap.add_argument("--stems-from", metavar="PROJECT_FOLDER", help="redo the MIDI of an earlier project from its own stems")
    ap.add_argument("--arrange", metavar="PROJECT_FOLDER", help="restyle an analysed project instead of analysing audio")
    ap.add_argument("--style", default="bachata", choices=sorted(STYLES))
    ap.add_argument("--bpm", type=float, default=0.0, help="tempo of the new arrangement (default: the style's)")
    ap.add_argument("--model", default="htdemucs_6s", choices=["htdemucs_6s", "htdemucs", "htdemucs_ft"])
    ap.add_argument("--quantize", type=float, default=0.0)
    ap.add_argument("--device", default="auto", choices=["auto", "cuda", "mps", "cpu"])
    ap.add_argument("--vocal-model", default="auto", choices=["auto", "same", "htdemucs_ft"],
                    help="separate the lead vocal with a second, vocal-focused model (auto: with htdemucs_6s)")
    args = ap.parse_args()
    if not args.arrange and (not args.input or not args.out):
        ap.error("give INPUT and --out to analyse a song, or --arrange PROJECT_FOLDER to restyle one")
    try:
        song_json = arrange(args) if args.arrange else run(args)
        emit("DONE", str(song_json))
        return 0
    except Exception as e:  # report to the plugin instead of dying silently
        traceback.print_exc(file=sys.stderr)
        emit("ERROR", f"{type(e).__name__}: {e}".replace("\n", " "))
        return 1


if __name__ == "__main__":
    sys.exit(main())
