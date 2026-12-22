"""Renders the built-in drum kits to Resources/drums/<kit>_<GM note>.flac.

    python make_drums.py <outDir>

Every sound is computed here from scratch (no recordings), so the kits carry the same licence as the
rest of AlienCovers. Rendering offline allows what the real-time synth can't afford: dozens of drum
head modes per hit, hundreds of cymbal partials, layered transients, saturation and a small room.
Needs numpy, scipy and soundfile (all part of the AlienCovers engine)."""
import sys
from pathlib import Path

import numpy as np
import soundfile as sf
from scipy import signal

OUT = 44100
FS = OUT * 2          # everything is made at 88.2 kHz, so saturation doesn't alias
rng = np.random.default_rng(1)


def T(sec): return np.arange(int(sec * FS)) / FS
def env(t, tau, hold=0.0): return np.exp(-np.maximum(0, t - hold) / tau)
def noise(t): return rng.standard_normal(len(t))
def sat(x, d): return np.tanh(x * d) / np.tanh(d)
def norm(x): return x / (np.abs(x).max() + 1e-12)


def band(x, lo, hi, order=2):
    if lo and hi:
        s = signal.butter(order, [lo, hi], "bandpass", fs=FS, output="sos")
    elif lo:
        s = signal.butter(order, lo, "highpass", fs=FS, output="sos")
    else:
        s = signal.butter(order, hi, "lowpass", fs=FS, output="sos")
    return signal.sosfilt(s, x)


def peak_eq(x, f, gain_db, q=1.0):
    a = 10 ** (gain_db / 40)
    w = 2 * np.pi * f / FS
    al = np.sin(w) / (2 * q)
    b = np.array([1 + al * a, -2 * np.cos(w), 1 - al * a])
    c = np.array([1 + al / a, -2 * np.cos(w), 1 - al / a])
    return signal.lfilter(b / c[0], c / c[0], x)


def sweep(t, f_end, *drops):
    """Sine whose pitch falls to f_end; drops = (extra Hz, seconds)"""
    f = np.full(len(t), float(f_end))
    for hz, tau in drops:
        f += hz * np.exp(-t / tau)
    return np.sin(2 * np.pi * np.cumsum(f) / FS)


def modes(t, freqs, gains, taus, bend=0.0, bend_tau=0.02):
    """Ringing drum head / shell: each mode has its own level and decay; the pitch settles after the hit."""
    b = np.cumsum(1 + bend * np.exp(-t / bend_tau)) / FS
    x = np.zeros(len(t))
    for f, g, tau in zip(freqs, gains, taus):
        x += g * np.sin(2 * np.pi * f * b + rng.uniform(0, 0.6)) * np.exp(-t / tau)
    return x


HEAD = np.array([1.0, 1.594, 2.136, 2.296, 2.653, 2.918, 3.156, 3.501, 3.6, 4.06])   # ideal circular membrane


def cymbal(t, lo, hi, n, tau_lo, tau_hi, tilt=0.0):
    """Hundreds of inharmonic partials; the high ones die first, like bronze"""
    f = np.exp(rng.uniform(np.log(lo), np.log(hi), n))
    pos = np.log(f / lo) / np.log(hi / lo)
    g = 10 ** (tilt * pos / 20) * rng.uniform(0.3, 1.0, n)
    tau = tau_lo * (tau_hi / tau_lo) ** pos * rng.uniform(0.7, 1.3, n)
    ph = rng.uniform(0, 2 * np.pi, n)
    x = np.zeros(len(t))
    for i in range(n):
        x += g[i] * np.sin(2 * np.pi * f[i] * t + ph[i]) * np.exp(-t / tau[i])
    return norm(x)


def squares808(t, scale=1.0):
    x = np.zeros(len(t))
    for f in (205.3, 304.4, 369.6, 522.7, 540.0, 800.0):
        x += signal.square(2 * np.pi * f * scale * t + rng.uniform(0, 6))
    return x / 6


def room(x, level, size=0.25, lo=250, hi=7000, seconds=None):
    """A short stereo room: a few early reflections, then diffuse decay"""
    n = int((seconds or size * 2.2) * FS)
    t = np.arange(n) / FS
    out = []
    for _ in range(2):
        ir = noise(t) * np.exp(-t / (size / 3)) * np.minimum(1, t / 0.004)
        for _ in range(7):
            ir[int(rng.uniform(0.003, 0.03) * FS)] += rng.uniform(4, 9) * rng.choice([-1, 1])
        ir = band(ir, lo, hi)
        ir /= np.sqrt((ir ** 2).sum())
        wet = signal.fftconvolve(np.r_[x, np.zeros(n)], ir)[: len(x) + n]
        out.append(np.r_[x, np.zeros(n)] + level * wet)
    return np.stack(out)


def click(t, lo, hi, tau):
    return norm(band(noise(t) * env(t, tau), lo, hi))


# --------------------------------------------------------------------------------------------- kicks
def kick_studio():
    t = T(0.6)
    body = sweep(t, 52, (95, 0.011), (28, 0.045)) * env(t, 0.068, 0.016)
    shell = modes(t, 98 * HEAD[:6], [0.35, 0.22, 0.16, 0.1, 0.08, 0.05], [0.05, 0.035, 0.03, 0.02, 0.02, 0.015], 0.3, 0.01)
    beat = 0.30 * click(t, 2200, 6500, 0.0035) + 0.32 * click(t, 700, 1800, 0.005)
    x = sat(body + 0.55 * shell + beat, 1.5)
    x = peak_eq(peak_eq(x, 330, -5, 1.0), 62, 3, 1.0)
    return room(x, 0.10, 0.18, 150, 5000)


def kick_808():
    t = T(1.6)
    x = sweep(t, 47, (120, 0.006), (14, 0.05)) * env(t, 0.42, 0.03)
    x = sat(x, 1.9) + 0.10 * click(t, 1200, 5000, 0.002)
    return np.stack([band(x, 25, None)] * 2)


def kick_dembow():
    t = T(0.5)
    body = sweep(t, 56, (210, 0.007), (45, 0.03)) * env(t, 0.075, 0.03)
    beat = 0.34 * click(t, 2500, 7500, 0.003) + 0.28 * click(t, 500, 1500, 0.006)
    x = sat(body + beat, 2.0)
    return room(peak_eq(x, 95, 3, 1.1), 0.05, 0.12, 200, 5000)


def kick_edm():
    t = T(0.6)
    body = sweep(t, 50, (420, 0.006), (70, 0.032)) * env(t, 0.12, 0.05)
    beat = 0.45 * click(t, 3000, 10000, 0.0025) + 0.2 * click(t, 900, 2200, 0.004)
    x = sat(sat(body, 2.6) + beat, 1.6)
    return np.stack([peak_eq(peak_eq(x, 260, -4), 4200, 3)] * 2)


# --------------------------------------------------------------------------------------------- snares
def wires(t, lo, hi, tau, delay=0.0015):
    """Snare wires rattle against the head: noise that swells just after the stick and flutters"""
    n = band(noise(t), lo, hi)
    flutter = 1 + 0.35 * band(noise(t), None, 140) / 0.04 * 0.15
    return norm(n) * env(t, tau) * np.minimum(1, t / delay) * np.clip(flutter, 0.3, 1.8)


def snare_studio():
    t = T(0.55)
    head = modes(t, [186, 278, 331, 402, 468, 552, 655, 790, 934], [1.0, .5, .75, .35, .4, .3, .25, .2, .12],
                 [.060, .042, .045, .03, .03, .025, .02, .018, .014], 0.12, 0.010)
    stick = click(t, 1800, 9000, 0.0022)
    w = 0.62 * wires(t, 1700, 9500, 0.062) + 0.22 * wires(t, 5000, 15000, 0.04)
    x = sat(0.50 * norm(head) + 1.9 * w + 0.55 * stick, 1.5)
    return room(peak_eq(peak_eq(x, 210, 3, 1.2), 4800, 2), 0.32, 0.30, 350, 8000)


def snare_808():
    t = T(0.4)
    x = 0.75 * np.sin(2 * np.pi * 185 * t) * env(t, 0.055) + 0.5 * np.sin(2 * np.pi * 335 * t) * env(t, 0.032)
    x += 1.35 * norm(band(noise(t), 1100, 11000)) * env(t, 0.052) + 0.2 * click(t, 2000, 8000, 0.001)
    return room(sat(x, 1.4), 0.05, 0.1)


def snare_dembow():
    t = T(0.45)
    # the reggaeton snare: tight high drum, a timbale-like ring and a clap edge
    head = modes(t, [255, 405, 548, 690, 868, 1090], [1, .7, .5, .35, .25, .2], [.036, .034, .03, .024, .02, .016], 0.18, 0.007)
    x = 0.65 * norm(head) + 1.7 * wires(t, 1900, 10500, 0.040) + 0.6 * click(t, 1500, 7000, 0.002)
    late = np.zeros(len(t)); k = int(0.009 * FS); late[k:] = 0.35 * norm(band(noise(t), 1000, 5000))[:-k] * env(t[:-k], 0.02)
    return room(peak_eq(sat(x + late, 2.0), 2600, 2), 0.22, 0.20, 500, 9000)


def snare_edm():
    t = T(0.6)
    head = sweep(t, 196, (120, 0.008)) * env(t, 0.055, 0.008) + 0.4 * sweep(t, 392, (90, 0.006)) * env(t, 0.03)
    w = norm(band(noise(t), 1300, 13000)) * env(t, 0.085, 0.012)
    clap = clap_dry(t, 0.05)
    x = sat(0.8 * head + 1.1 * w + 0.5 * clap + 0.5 * click(t, 2500, 9000, 0.002), 2.0)
    return room(x, 0.40, 0.42, 500, 9000)


def clap_dry(t, tail):
    x = np.zeros(len(t))
    for at, g in ((0.0, 0.8), (0.0095, 0.75), (0.0205, 0.85), (0.0300, 1.0)):
        k = int(at * FS)
        tt = t[: len(t) - k]
        n = band(noise(tt), 850, 6500)
        x[k:] += g * norm(n) * (env(tt, 0.0035) if at < 0.03 else 0.5 * env(tt, 0.006) + 0.5 * env(tt, tail))
    return norm(peak_eq(x, 1250, 6, 1.4))


def clap(tail, wet, size):
    t = T(0.45)
    return room(sat(clap_dry(t, tail), 1.5), wet, size, 600, 8000)


def rim():
    t = T(0.18)
    x = modes(t, [480, 1040, 1720, 2390, 3350], [.45, .6, 1, .55, .3], [.012, .011, .010, .007, .005]) + 0.5 * click(t, 2000, 9000, 0.001)
    return room(sat(norm(x), 1.3), 0.18, 0.18, 400, 8000)


# --------------------------------------------------------------------------------------------- cymbals
def hat_studio(open_):
    t = T(0.75 if open_ else 0.22)
    a = cymbal(t, 2900, 16500, 260, 0.20 if open_ else 0.024, 0.16 if open_ else 0.017, 5)
    h = norm(band(noise(t), 6500, 17000)) * env(t, 0.13 if open_ else 0.014)
    tick = click(t, 4000, 12000, 0.0015)
    x = band(0.75 * a + 0.55 * h + 0.45 * tick, 2800 if open_ else 3500, None, 3)
    return room(x, 0.10, 0.15, 1500, 12000)


def hat_808(tau, bright=1.0):
    t = T(min(1.1, tau * 8 + 0.05))
    m = squares808(t, 1.72)
    x = band(m, 7000 * bright, 13500, 2) * 3 + 0.35 * band(m, 3300, 5200) * env(t, 0.012)
    x = norm(x) * env(t, tau) + 0.22 * norm(band(noise(t), 8000, None)) * env(t, tau * 0.8)
    return np.stack([band(x, 4000, None, 3)] * 2)


def hat_edm(tau):
    t = T(min(0.9, tau * 8 + 0.05))
    x = norm(band(noise(t), 7500, 17000, 3)) * env(t, tau) + 0.45 * cymbal(t, 5200, 14000, 90, tau, tau * 0.7) + 0.35 * click(t, 5000, 14000, 0.001)
    return room(x, 0.06, 0.12, 3000, 14000)


def crash():
    t = T(2.6)
    x = cymbal(t, 380, 15500, 620, 0.85, 0.38, 9)
    wash = norm(band(noise(t), 3500, 15000)) * env(t, 0.32) * np.minimum(1, t / 0.006)
    x = band(x + 0.40 * wash + 0.35 * click(t, 2500, 9000, 0.004), 320, None)
    return room(x, 0.12, 0.3, 800, 12000)


def ride(bell=False):
    t = T(1.8)
    x = cymbal(t, 480, 13500, 340, 0.60, 0.32, 3) * (0.35 if bell else 0.5)
    x += (0.75 if bell else 0.22) * modes(t, [772, 1240, 1853, 2790, 3960, 5210], [.5, .7, 1, .7, .5, .3], [.5, .45, .4, .3, .22, .16])
    x += 0.8 * click(t, 3000, 11000, 0.0018)
    return room(band(x, 420, None), 0.08, 0.2, 800, 11000)


# --------------------------------------------------------------------------------------------- toms, percussion
def tom(f, tau):
    t = T(0.95)
    x = modes(t, f * HEAD[:8], [1, .42, .28, .2, .15, .1, .08, .05], tau * np.array([1, .5, .4, .33, .28, .22, .2, .15]), 0.22, 0.035)
    x = norm(x) + 0.28 * click(t, 1500, 6000, 0.003) + 0.2 * click(t, 300, 900, 0.008)
    return room(sat(x, 1.4), 0.22, 0.30, 200, 6000)


def tom_808(f):
    t = T(1.0)
    x = sweep(t, f, (f * 0.35, 0.03)) * env(t, 0.17, 0.01) + 0.08 * norm(band(noise(t), 400, 3000)) * env(t, 0.03)
    return np.stack([sat(x, 1.2)] * 2)


def skin(f, tau, slap, ring=(1, .55, .35, .28, .2, .14, .1), wet=0.16, bend=0.06):
    t = T(0.6)
    x = modes(t, f * HEAD[:7], ring, tau * np.array([1, .55, .42, .36, .3, .24, .2]), bend, 0.012)
    x = norm(x) + slap * click(t, 900, 5500, 0.0035) + 0.25 * click(t, 250, 800, 0.006)
    return room(sat(x, 1.25), wet, 0.25, 300, 8000)


def timbale(f):
    t = T(0.8)
    x = modes(t, f * np.array([1, 1.58, 2.11, 2.44, 2.92, 3.71, 4.63, 5.9]), [1, .75, .6, .5, .42, .33, .25, .16],
              [.13, .11, .10, .09, .075, .06, .045, .03], 0.05, 0.008)
    x = norm(x) + 0.55 * click(t, 2200, 9500, 0.003) + 0.22 * norm(band(noise(t), 1500, 8000)) * env(t, 0.03)
    return room(sat(x, 1.5), 0.22, 0.28, 400, 9000)


def cowbell():
    t = T(0.55)
    x = signal.square(2 * np.pi * 562 * t) + signal.square(2 * np.pi * 845 * t + 1)
    x = band(x, 600, 4200) * (0.55 * env(t, 0.018) + 0.45 * env(t, 0.11))
    return room(norm(x) + 0.15 * click(t, 2500, 8000, 0.001), 0.12, 0.2, 500, 8000)


def tambourine():
    t = T(0.4)
    e = np.zeros(len(t))
    for at, g in ((0, .7), (0.012, 1), (0.031, .5), (0.055, .3)):
        k = int(at * FS); e[k:] += g * env(t[: len(t) - k], 0.028)
    x = cymbal(t, 5200, 16000, 160, 1.0, 1.0, 2) * e + 0.35 * norm(band(noise(t), 6000, 15000)) * e
    return room(x, 0.1, 0.18, 2000, 12000)


def shaker(tau, attack):
    t = T(0.3)
    grains = np.abs(band(noise(t), None, 900)); grains /= grains.mean()
    x = norm(band(noise(t), 4800, 14000)) * (0.45 + 0.55 * np.clip(grains, 0, 2.5)) * np.minimum(1, t / attack) ** 1.6 * env(t, tau, attack)
    return room(x, 0.08, 0.15, 2000, 12000)


def guira(length):
    t = T(length + 0.12)
    rate = 95 * (1 + 0.35 * t / length)                              # teeth per second, a wrist that speeds up
    ph = np.cumsum(rate) / FS % 1.0
    teeth = np.exp(-ph / 0.22)
    x = norm(band(noise(t), 3800, 13500)) * teeth
    x += 0.25 * cymbal(t, 4200, 11000, 60, 1.0, 1.0) * teeth
    x *= np.minimum(1, t / 0.006) * env(t, 0.02, length)
    return room(x, 0.10, 0.18, 1500, 12000)


def wood(f, tau, second=2.71):
    t = T(0.25)
    x = modes(t, [f, f * second, f * 4.6], [1, .3, .12], [tau, tau * .5, tau * .3]) + 0.25 * click(t, f, min(12000, f * 5), 0.001)
    return room(norm(x), 0.16, 0.22, 500, 9000)


# --------------------------------------------------------------------------------------------- the kits
TOMS = {41: (76, .19), 43: (90, .175), 45: (107, .16), 47: (126, .145), 48: (148, .13), 50: (175, .115)}

SOUNDS = {
    # (peak level: the balance inside a kit, measured against real drum stems)
    "studio_36": (kick_studio, .95), "studio_38": (snare_studio, .80), "studio_39": (lambda: clap(.045, .30, .28), .62),
    "studio_42": (lambda: hat_studio(False), .41), "studio_46": (lambda: hat_studio(True), .41),
    "k808_36": (kick_808, .95), "k808_38": (snare_808, .72), "k808_39": (lambda: clap(.075, .22, .35), .66),
    "k808_42": (lambda: hat_808(.022), .41), "k808_46": (lambda: hat_808(.15), .36),
    "dembow_36": (kick_dembow, .95), "dembow_38": (snare_dembow, .80), "dembow_39": (lambda: clap(.040, .22, .22), .66),
    "dembow_42": (lambda: hat_808(.017, 1.1), .38), "dembow_46": (lambda: hat_808(.11, 1.1), .35),
    "edm_36": (kick_edm, .95), "edm_38": (snare_edm, .82), "edm_39": (lambda: clap(.085, .45, .45), .70),
    "edm_42": (lambda: hat_edm(.020), .41), "edm_46": (lambda: hat_edm(.12), .38),
    "perc_37": (rim, .50), "perc_49": (crash, .48), "perc_51": (ride, .34), "perc_53": (lambda: ride(True), .36),
    "perc_54": (tambourine, .30), "perc_56": (cowbell, .42),
    "perc_60": (lambda: skin(405, .060, .55), .55), "perc_61": (lambda: skin(296, .075, .45), .58),
    "perc_62": (lambda: skin(345, .028, .9), .52), "perc_63": (lambda: skin(322, .105, .40), .58), "perc_64": (lambda: skin(212, .13, .32), .62),
    "perc_65": (lambda: timbale(565), .55), "perc_66": (lambda: timbale(405), .58),
    "perc_69": (lambda: shaker(.030, .010), .30), "perc_70": (lambda: shaker(.018, .006), .30), "perc_82": (lambda: shaker(.042, .022), .30),
    "perc_73": (lambda: guira(.07), .34), "perc_74": (lambda: guira(.20), .34),
    "perc_75": (lambda: wood(2480, .022), .45), "perc_76": (lambda: wood(1120, .026), .45), "perc_77": (lambda: wood(815, .032), .48),
}
for _n, (_f, _tau) in TOMS.items():
    SOUNDS[f"studio_{_n}"] = (lambda f=_f, tau=_tau: tom(f, tau), .78)
    SOUNDS[f"k808_{_n}"] = (lambda f=_f: tom_808(f), .74)


def main(out: Path) -> None:
    global rng
    out.mkdir(parents=True, exist_ok=True)
    for name, (make, level) in SOUNDS.items():
        rng = np.random.default_rng(sum(map(ord, name)))      # each file is reproducible on its own
        x = signal.resample_poly(np.atleast_2d(make()), 1, 2, axis=1)
        x = signal.sosfilt(signal.butter(2, 22, "highpass", fs=OUT, output="sos"), x)
        x *= level / np.abs(x).max()
        loud = np.flatnonzero(np.abs(x).max(0) > level * 10 ** (-62 / 20))   # stop where it is inaudible
        x = x[:, : loud[-1] + 1]
        fade = min(x.shape[1] // 4, 1500)
        x[:, -fade:] *= np.linspace(1, 0, fade) ** 2
        if np.allclose(x[0], x[-1]):
            x = x[:1]
        sf.write(out / f"{name}.flac", x.T, OUT, subtype="PCM_16")
    print(f"{len(SOUNDS)} sounds, {sum(f.stat().st_size for f in out.glob('*.flac')) / 1e6:.1f} MB")


if __name__ == "__main__":
    main(Path(sys.argv[1]))
