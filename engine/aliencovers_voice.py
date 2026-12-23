"""
AlienCovers AI voice: converts a sung take into another voice with Seed-VC (singing model, 44.1 kHz,
pitch-conditioned so the melody and timing stay exactly as sung).

  python aliencovers_voice.py --source take.wav --reference voice.wav --out converted.wav
                              [--semitones 0] [--steps 30] [--seedvc DIR]

The reference is 10-30 s of clean singing in the target voice. Use only a voice you have the right
to use (your own, a singer who agreed, or a voice licensed for commercial use).

Seed-VC (https://github.com/Plachtaa/seed-vc) is GPL-3.0 and is downloaded separately by
setup_engine.ps1; this bridge only runs it as a separate program. This file is GPL-3.0 as well.

Progress protocol (stdout): PROGRESS <0..1> <message> / DONE <path> / ERROR <message>
"""
from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

try:
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
except Exception:
    pass


def emit(*parts):
    print(*parts, flush=True)


def progress(frac: float, msg: str):
    emit("PROGRESS", f"{max(0.0, min(1.0, frac)):.3f}", msg)


def default_seedvc() -> Path:
    if sys.platform == "darwin":
        return Path.home() / "Library/Application Support/AlienCovers/voice/seed-vc"
    local = os.environ.get("LOCALAPPDATA") or str(Path.home() / "AppData" / "Local")
    return Path(local) / "AlienCovers" / "voice" / "seed-vc"


SHIM_MARK = "# AlienCovers stand-in (see aliencovers_voice.py)\n"

# Seed-VC imports these at module level but only uses them for things the singing model never does:
#  - dac (descript-audio-codec): VectorQuantize is built only when `vector_quantize` is on, which the
#    f0 44 kHz model doesn't use. The real package pulls in ~35 packages and downgrades protobuf.
#  - matplotlib: only used to plot spectrograms during training.
# Stand-ins are placed next to Seed-VC (so only the Seed-VC process sees them) and fail loudly if used.
SHIMS = {
    "dac": {
        "dac/__init__.py": "",
        "dac/nn/__init__.py": "",
        "dac/nn/quantize.py":
            "class VectorQuantize:\n"
            "    def __init__(self, *args, **kwargs):\n"
            "        raise RuntimeError('This Seed-VC model needs descript-audio-codec: pip install descript-audio-codec')\n",
    },
    "matplotlib": {
        "matplotlib/__init__.py": "def use(*args, **kwargs):\n    pass\n",
        "matplotlib/pylab.py":
            "def __getattr__(name):\n"
            "    raise RuntimeError('Plotting needs matplotlib: pip install matplotlib')\n",
        "matplotlib/pyplot.py":
            "def __getattr__(name):\n"
            "    raise RuntimeError('Plotting needs matplotlib: pip install matplotlib')\n",
    },
}


def ensure_shims(seedvc: Path) -> None:
    import importlib.util
    import shutil
    for pkg, files in SHIMS.items():
        folder = seedvc / pkg
        ours = (folder / "__init__.py").exists() and (folder / "__init__.py").read_text().startswith(SHIM_MARK)
        # this process doesn't have the Seed-VC folder on its path, so this finds only a real install
        if importlib.util.find_spec(pkg) is not None:
            if ours:
                shutil.rmtree(folder, ignore_errors=True)  # the real package is installed now
            continue
        if folder.exists() and not ours:
            continue  # something else lives there; leave it alone
        for rel, text in files.items():
            p = seedvc / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text((SHIM_MARK + text) if rel == f"{pkg}/__init__.py" else text)


def main() -> int:
    ap = argparse.ArgumentParser(description="AlienCovers AI voice (Seed-VC singing voice conversion)")
    ap.add_argument("--source", required=True)
    ap.add_argument("--reference", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--semitones", type=int, default=0)
    ap.add_argument("--steps", type=int, default=30)
    ap.add_argument("--seedvc", default=str(default_seedvc()))
    args = ap.parse_args()

    try:
        import numpy as np
        import soundfile as sf
        import torch
        import librosa

        seedvc = Path(args.seedvc)
        if not (seedvc / "inference.py").exists():
            raise RuntimeError("The AI voice component isn't installed. Install the AI engine again.")
        src, ref, out = Path(args.source).resolve(), Path(args.reference).resolve(), Path(args.out).resolve()
        for p in (src, ref):
            if not p.exists():
                raise RuntimeError(f"File not found: {p}")
        ref_len = sf.info(str(ref)).duration
        if ref_len < 3:
            raise RuntimeError("The reference voice is too short: give it 10-30 seconds of clean singing.")

        ensure_shims(seedvc)
        cuda = torch.cuda.is_available()
        gpu = cuda or (sys.platform == "darwin" and torch.backends.mps.is_available())
        progress(0.02, f"Loading the AI voice models ({'GPU' if gpu else 'CPU - this will be slow'})")
        with tempfile.TemporaryDirectory() as td:
            # Seed-VC uses at most ~25 s of reference; trim long references to their loudest 25 s
            ref_use = Path(td) / "reference.wav"
            y, sr = librosa.load(str(ref), sr=44100, mono=True)
            if len(y) > 25 * sr:
                hop = sr // 2
                rms = np.array([np.sqrt(np.mean(y[i:i + hop] ** 2)) for i in range(0, len(y) - hop, hop)])
                win = 50
                best = int(np.argmax(np.convolve(rms, np.ones(win), "valid"))) if len(rms) > win else 0
                y = y[best * hop: best * hop + 25 * sr]
            sf.write(str(ref_use), y, sr)

            cmd = [sys.executable, "-u", "inference.py", "--source", str(src), "--target", str(ref_use),
                   "--output", td, "--diffusion-steps", str(args.steps), "--length-adjust", "1.0",
                   "--inference-cfg-rate", "0.7", "--f0-condition", "True", "--auto-f0-adjust", "False",
                   "--semi-tone-shift", str(args.semitones), "--fp16", "True" if cuda else "False"]
            env = dict(os.environ, PYTHONIOENCODING="utf-8")
            proc = subprocess.Popen(cmd, cwd=str(seedvc), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                    text=True, encoding="utf-8", errors="replace", env=env)
            frac, tail = 0.05, []
            for line in proc.stdout:
                line = line.strip()
                if not line:
                    continue
                tail = (tail + [line])[-12:]
                m = re.search(r"(\d+)%\|", line)
                if "Downloading" in line or "download" in line.lower():
                    progress(frac, "Downloading the AI voice models (first time only)")
                elif m:
                    frac = max(frac, 0.1 + 0.85 * int(m.group(1)) / 100.0)
                    progress(frac, "Converting the voice")
            if proc.wait() != 0:
                raise RuntimeError("Seed-VC failed: " + " | ".join(tail[-4:]))
            made = sorted(Path(td).glob("*.wav"), key=lambda p: p.stat().st_mtime)
            made = [p for p in made if p.name != "reference.wav"]
            if not made:
                raise RuntimeError("Seed-VC produced no audio: " + " | ".join(tail[-4:]))

            # same length and rate as the take, so it stays in time with the song
            conv, csr = sf.read(str(made[-1]), dtype="float32", always_2d=True)
            info = sf.info(str(src))
            if csr != info.samplerate:
                conv = librosa.resample(conv.T, orig_sr=csr, target_sr=info.samplerate).T
            n = info.frames
            conv = conv[:n] if len(conv) >= n else np.pad(conv, ((0, n - len(conv)), (0, 0)))
            out.parent.mkdir(parents=True, exist_ok=True)
            sf.write(str(out), np.clip(conv, -1, 1), info.samplerate, subtype="PCM_24")
        progress(1.0, "AI voice done")
        emit("DONE", str(out))
        return 0
    except Exception as e:  # report to the app instead of dying silently
        emit("ERROR", f"{type(e).__name__}: {e}".replace("\n", " "))
        return 1


if __name__ == "__main__":
    sys.exit(main())
