"""Restyle check: python restyle_test.py <analysed project> <out folder>. Every style on one song, then musical checks."""
import argparse, json, re, sys
from pathlib import Path
import numpy as np, pretty_midi
ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "engine"))
import aliencovers_engine as e

song, out = Path(sys.argv[1]), Path(sys.argv[2])
e.progress = lambda *a: None
src = json.loads((song / "song.json").read_text(encoding="utf-8"))
ui = dict((a, float(b)) for a, b in re.findall(r'\{ "(\w+)", "[^"]+", (\d+), "', (ROOT / "Source/PluginEditor.cpp").read_text(encoding="utf-8")))
bad = 0
def check(ok, what):
    global bad
    if not ok: bad += 1; print("FAIL ", what)
check(ui == {k: float(v["bpm"]) for k, v in e.STYLES.items()}, f"the app's list matches the engine: {set(ui) ^ set(e.STYLES)}")
for k, st in e.STYLES.items():
    for line in [*st.get("drums", {}).values(), *st.get("lift", {}).values(), *(p[6] for p in st.get("parts", []))]:
        check(len(line) in (16, 32), f"{k}: a pattern of {len(line)} steps")
    e.arrange(argparse.Namespace(arrange=str(song), style=k, out=str(out / k), bpm=0.0, device="cpu"))
    m = json.loads((out / k / "song.json").read_text(encoding="utf-8")); pm = pretty_midi.PrettyMIDI(str(out / k / "song.mid"))
    spb = 60 / m["bpm"]; ch = {}; q = {v: n for n, v in enumerate(e.KEYS)}
    chords = [None] * (2 * len(m["sections"]) + 2)
    for i, c in enumerate(m["chords"]): chords[i] = c["name"]
    def pcs(name):
        r = next(x for x in sorted(e.KEYS, key=len, reverse=True) if name.startswith(x)); return {(q[r] + i) % 12 for i in e.CHORD_TONES[name[len(r):]]}
    names = {i.name: i for i in pm.instruments}
    check(all(i.notes for i in pm.instruments), f"{k}: an empty track")
    check(max(n.end for i in pm.instruments for n in i.notes) < m["duration"] + 8 * spb, f"{k}: notes after the end")
    acc = [n for i in pm.instruments if not i.is_drum and i.name not in ("Vocal Melody", st.get("lead", ("Requinto",))[0]) for n in i.notes]
    fit = np.mean([n.pitch % 12 in pcs(chords[min(len(m["chords"]) - 1, int((n.start + .02) / (2 * spb)))]) for n in acc])
    # half time packs two chords into one half bar, so only same-time songs must match the half-bar list closely
    ratio = m["guide"]["to_bpm"] / m["guide"]["from_bpm"]
    check(fit > (0.85 if abs(m["guide"]["from_bpm"] / src["bpm"] - 1) < .1 else 0.6), f"{k}: only {fit:.0%} chord tones")
    check(0.7 < ratio < 1.42, f"{k}: the singer is stretched x{ratio:.2f}")
    check(all(28 <= n.pitch <= 60 for n in names["Bass"].notes), f"{k}: bass range")
    grid = [abs(n.start / (spb / 4) - round(n.start / (spb / 4))) for n in acc]
    check(np.percentile(grid, 95) < 0.25, f"{k}: off the grid")
    print(f"{k:10s} {m['bpm']:5.0f} BPM, singer x{ratio:.2f}, chord tones {fit:4.0%}, {len(m['sections'])} bars: " + ", ".join(f"{i.name} {len(i.notes)}" for i in pm.instruments))
print("ALL PASSED" if not bad else f"FAILURES: {bad}")
sys.exit(bad > 0)
