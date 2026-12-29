"""SpeedForce: makes every sound of the mod from nothing (noise, sines, filters). Nothing is sampled or copied.
Usage: python -I tools/make_sounds.py <output folder>.  Mono, 44.1 kHz, 16 bit."""
import math, random, struct, sys, wave, os

SR = 44100
random.seed(20261220)

def noise(n): return [random.uniform(-1, 1) for _ in range(n)]

def biquad(x, kind, f, q=0.707):
    """RBJ filter; F may be a number or a list (one value a sample)."""
    y = [0.0] * len(x); x1 = x2 = y1 = y2 = 0.0
    fl = f if isinstance(f, list) else None
    b0 = b1 = b2 = a1 = a2 = 0.0
    for i, s in enumerate(x):
        if fl is not None and i % 32 == 0 or i == 0:
            w = 2 * math.pi * min(0.45 * SR, max(20.0, fl[i] if fl is not None else f)) / SR
            al = math.sin(w) / (2 * q); c = math.cos(w)
            if kind == 'lp': B = ((1 - c) / 2, 1 - c, (1 - c) / 2)
            elif kind == 'hp': B = ((1 + c) / 2, -(1 + c), (1 + c) / 2)
            else: B = (al, 0.0, -al)
            a0 = 1 + al
            b0, b1, b2, a1, a2 = B[0] / a0, B[1] / a0, B[2] / a0, -2 * c / a0, (1 - al) / a0
        o = b0 * s + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2
        x2, x1, y2, y1 = x1, s, y1, o
        y[i] = o
    return y

def mix(*parts):
    n = max(len(p) for p in parts); out = [0.0] * n
    for p in parts:
        for i, s in enumerate(p): out[i] += s
    return out

def gain(x, g): return [s * g for s in x]
def env(x, f): return [s * f(i / SR) for i, s in enumerate(x)]

def sweep(n, f0, f1, shape='sine', curve=1.0):
    out = []; ph = 0.0
    for i in range(n):
        u = (i / max(1, n - 1)) ** curve
        f = f0 * (f1 / f0) ** u
        ph += f / SR
        p = ph % 1.0
        out.append(math.sin(2 * math.pi * p) if shape == 'sine' else 2 * p - 1)
    return out

def crackles(n, rate, lo=2500, hi=9000, wrap=True, density=None):
    """Sparse electric ticks: each a few milliseconds of bright noise dying away. DENSITY(t) scales the rate."""
    out = [0.0] * n; t = 0.0
    while True:
        r = rate * (density(t) if density else 1.0)
        t += random.expovariate(max(0.5, r))
        i = int(t * SR)
        if i >= n: break
        ln = int(SR * random.uniform(0.0008, 0.006)); a = random.uniform(0.25, 1.0) ** 2
        f = random.uniform(lo, hi); ph = random.uniform(0, 6.28)
        for k in range(ln):
            j = i + k
            if j >= n:
                if not wrap: break
                j -= n
            d = math.exp(-5.0 * k / ln)
            out[j] += a * d * (0.6 * random.uniform(-1, 1) + 0.4 * math.sin(ph + 2 * math.pi * f * k / SR))
    return out

def loopable(x, fade=0.5):
    """The tail is folded into the start, so the end runs into the beginning."""
    f = int(fade * SR); n = len(x) - f; out = x[:n]
    for i in range(f):
        u = i / f
        out[i] = x[i] * math.sin(u * math.pi / 2) + x[n + i] * math.cos(u * math.pi / 2)
    return out

def norm(x, peak):
    m = max(1e-9, max(abs(s) for s in x)); return [s / m * peak for s in x]

def edges(x, a=0.003, r=0.02):
    n = len(x); na = int(a * SR); nr = int(r * SR)
    for i in range(min(na, n)): x[i] *= i / na
    for i in range(min(nr, n)): x[n - 1 - i] *= i / nr
    return x

def save(folder, name, x, peak=0.85, loop=False):
    x = norm(x, peak)
    if not loop: x = edges(x)
    with wave.open(os.path.join(folder, name), 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR)
        w.writeframes(b''.join(struct.pack('<h', int(max(-1, min(1, s)) * 32767)) for s in x))
    print(f'{name}: {len(x) / SR:.2f} s')

def main(folder):
    os.makedirs(folder, exist_ok=True)
    # --- the crackle of the charge while standing: ticks, a faint bright hiss that comes and goes
    n = 4 * SR
    hiss = biquad(noise(n), 'bp', 5200, 1.2)
    hiss = [s * (0.25 + 0.75 * (0.5 + 0.5 * math.sin(2 * math.pi * 0.75 * i / SR)) ** 2) for i, s in enumerate(hiss)]
    buzz = [0.5 * math.sin(2 * math.pi * 100 * i / SR) * (1 if (i * 100 // SR) % 2 == 0 else 0.6) for i in range(n)]
    buzz = biquad(buzz, 'lp', 400)
    save(folder, 'crackle.wav', mix(crackles(n, 42), gain(crackles(n, 9, 800, 2500), 1.4), gain(hiss, 0.10), gain(buzz, 0.05)), 0.7, loop=True)
    # --- the rush of the run: wind through a moving band, a low rumble under it
    n = int(4.5 * SR)
    centre = [520 + 260 * math.sin(2 * math.pi * 0.5 * i / SR) + 120 * math.sin(2 * math.pi * 1.25 * i / SR) for i in range(n)]
    wind = mix(biquad(noise(n), 'bp', centre, 0.9), gain(biquad(noise(n), 'lp', 140), 1.6), gain(biquad(noise(n), 'hp', 3500), 0.06))
    save(folder, 'wind.wav', loopable(wind), 0.8, loop=True)
    # --- the energy under it: a hum of a few partials beating against each other, a little grit
    n = 3 * SR
    hum = [0.0] * n
    for f, a in ((110.0, 1.0), (165.0, 0.35), (220.0 + 1 / 3, 0.6), (331.0, 0.30), (440.0 + 2 / 3, 0.22), (662.0, 0.10)):
        for i in range(n): hum[i] += a * math.sin(2 * math.pi * f * i / SR)
    grit = biquad(noise(n), 'bp', 1800, 2.0)
    hum = [h * (0.8 + 0.2 * math.sin(2 * math.pi * 4 * i / SR)) + 0.25 * g * (0.5 + 0.5 * math.sin(2 * math.pi * 110 * i / SR)) for i, (h, g) in enumerate(zip(hum, grit))]
    save(folder, 'energy.wav', hum, 0.6, loop=True)
    # --- the change: a crack, a boom falling away, a discharge crackling out
    n = int(1.4 * SR)
    crack = env(biquad(noise(int(0.05 * SR)), 'hp', 1500), lambda t: math.exp(-t * 90))
    boom = env(sweep(int(0.8 * SR), 130, 36, 'sine', 0.6), lambda t: math.exp(-t * 5.5))
    zapd = env(biquad(sweep(int(0.22 * SR), 2600, 240, 'saw', 0.7), 'lp', 5000), lambda t: math.exp(-t * 13))
    tail = biquad(crackles(n, 260, 1800, 8000, wrap=False, density=lambda t: math.exp(-t * 3.2)), 'hp', 900)
    whoosh = env(biquad(noise(n), 'bp', [300 + 2600 * math.exp(-3.0 * i / SR) for i in range(n)], 1.4), lambda t: math.exp(-t * 3.5))
    save(folder, 'bang.wav', mix(gain(crack, 1.0), gain(boom, 1.1), gain(zapd, 0.45), gain(tail, 0.55), gain(whoosh, 0.5)), 0.95)
    # --- the change back: the charge running out
    n = int(0.9 * SR)
    down = env(biquad(sweep(int(0.45 * SR), 950, 110, 'saw', 0.8), 'lp', 2600), lambda t: math.exp(-t * 6))
    thump = env(sweep(int(0.4 * SR), 90, 42, 'sine'), lambda t: math.exp(-t * 9))
    tail = biquad(crackles(n, 120, 1500, 6000, wrap=False, density=lambda t: math.exp(-t * 5)), 'hp', 900)
    save(folder, 'off.wav', mix(gain(down, 0.5), gain(thump, 0.9), gain(tail, 0.4)), 0.8)
    # --- the charge-up from standing: rising, tightening
    n = int(0.85 * SR)
    rise = env(biquad(noise(n), 'bp', [260 * (3400 / 260) ** (i / n) for i in range(n)], 2.2), lambda t: (t / 0.85) ** 1.6)
    tone = env(biquad(sweep(n, 70, 520, 'saw', 1.6), 'lp', 3000), lambda t: 0.6 * (t / 0.85) ** 2)
    ticks = crackles(n, 30, 2500, 9000, wrap=False, density=lambda t: 0.3 + 9 * (t / 0.85) ** 2)
    save(folder, 'charge.wav', mix(rise, tone, gain(ticks, 0.7)), 0.8)
    # --- the levels: a step up, each one higher and fuller
    for lv, (f0, f1) in enumerate(((420, 840), (520, 1240), (640, 1760)), 1):
        n = int((0.45 + 0.1 * lv) * SR); up = int(0.20 * SR)
        tone = [0.0] * n; ph = 0.0
        for i in range(n):
            f = f0 * (f1 / f0) ** min(1.0, i / up)
            ph += f / SR
            v = math.sin(2 * math.pi * ph) + 0.35 * math.sin(4 * math.pi * ph) + (0.25 * math.sin(6 * math.pi * ph) if lv > 1 else 0) + (0.3 * math.sin(3 * math.pi * ph) if lv > 2 else 0)
            tone[i] = v * math.exp(-max(0.0, i / SR - 0.12) * (7.5 - lv))
        zz = env(biquad(noise(int(0.12 * SR)), 'bp', 3000 + 600 * lv, 1.5), lambda t: math.exp(-t * 30))
        zz = [s * (1 if int(i * (110 + 30 * lv) * 2 / SR) % 2 == 0 else 0.25) for i, s in enumerate(zz)]
        th = env(sweep(int(0.3 * SR), 110, 50, 'sine'), lambda t: math.exp(-t * 11))
        tail = crackles(n, 40 + 50 * lv, 2000, 8000, wrap=False, density=lambda t: math.exp(-t * 6))
        save(folder, f'level{lv}.wav', mix(gain(tone, 0.6), gain(zz, 0.5), gain(th, 0.25 * lv), gain(tail, 0.3)), 0.75 + 0.05 * lv)
    # --- zaps: short arcs, each a little different
    for k in range(1, 5):
        n = int(random.uniform(0.07, 0.15) * SR); rate = random.uniform(95, 190)
        arc = biquad(noise(n), 'bp', random.uniform(2200, 5200), 1.1)
        arc = [s * (1.0 if int(i * rate * 2 / SR) % 2 == 0 else 0.15) * math.exp(-i / n * 4.5) for i, s in enumerate(arc)]
        chirp = env(sweep(n, random.uniform(1800, 3200), random.uniform(500, 900), 'saw', 0.7), lambda t: math.exp(-t * 40))
        save(folder, f'zap{k}.wav', mix(arc, gain(chirp, 0.25), gain(crackles(n, 300, 3000, 9000, wrap=False), 0.4)), 0.7)

    # --- 0.10.0, the speedster. (Added after everything else, so the sounds above come out as before.)
    # whoom: the world brakes: a deep tone that sinks, air being drawn in, a soft thump under it
    n = int(1.5 * SR)
    deep = env(sweep(n, 130, 32, 'sine', 0.6), lambda t: min(1.0, t / 0.04) * math.exp(-t * 2.2))
    sub = env(sweep(n, 60, 28, 'sine', 0.5), lambda t: math.exp(-t * 3.0))
    air = biquad(noise(n), 'lp', [3200 * math.exp(-i / SR * 3.2) + 160 for i in range(n)], 0.9)
    air = env(air, lambda t: min(1.0, t / 0.03) * math.exp(-t * 2.6))
    save(folder, 'whoom.wav', mix(gain(deep, 0.9), gain(sub, 0.8), gain(air, 0.35)), 0.85)
    # release: the world picks up again: the tone rises, the air lets go
    n = int(0.9 * SR)
    up = env(sweep(n, 38, 170, 'sine', 1.6), lambda t: min(1.0, t / 0.25) * (1.0 if t < 0.7 else max(0.0, 1 - (t - 0.7) / 0.2)))
    air = biquad(noise(n), 'lp', [180 + 3800 * (i / n) ** 2 for i in range(n)], 0.9)
    air = env(air, lambda t: (t / 0.9) ** 2 * (1.0 if t < 0.8 else max(0.0, 1 - (t - 0.8) / 0.1)))
    save(folder, 'release.wav', mix(gain(up, 0.8), gain(air, 0.4)), 0.7)
    # heart: a low pulse, two beats and a rest; a loop of 1.15 s
    n = int(1.15 * SR)
    def thump(at, f, a):
        out = [0.0] * n; i0 = int(at * SR)
        for i in range(i0, n):
            t = (i - i0) / SR
            out[i] = a * math.sin(2 * math.pi * (f * t - 14.0 * t * t if t < 0.2 else f * t)) * math.exp(-t * 16) * min(1.0, t / 0.004)
        return out
    heart = biquad(mix(thump(0.05, 58, 1.0), thump(0.33, 50, 0.7)), 'lp', 180)
    save(folder, 'heart.wav', heart, 0.8, loop=True)
    # --- the run over water: a deep roar that rolls, a bright
    # rushing hiss over it that swells and ebbs, and the spatter of the drops
    n = int(3.6 * SR)
    swell = [0.62 + 0.25 * math.sin(2 * math.pi * 1.1 * i / SR) + 0.13 * math.sin(2 * math.pi * 2.9 * i / SR + 1.0) for i in range(n)]
    hiss = biquad(noise(n), 'bp', [4200 + 1500 * math.sin(2 * math.pi * 0.55 * i / SR) for i in range(n)], 0.8)
    hiss = [s * swell[i] for i, s in enumerate(hiss)]
    fizz = gain(biquad(noise(n), 'hp', 7000), 0.22)
    wash = gain(biquad(noise(n), 'bp', [700 + 300 * math.sin(2 * math.pi * 0.8 * i / SR) for i in range(n)], 1.1), 0.45)
    roll = [0.70 + 0.18 * math.sin(2 * math.pi * 1.7 * i / SR + 0.6) + 0.12 * math.sin(2 * math.pi * 4.3 * i / SR) for i in range(n)]
    roar = mix(gain(biquad(noise(n), 'bp', 150, 0.6), 2.6), gain(biquad(noise(n), 'bp', 380, 0.7), 1.3))
    roar = [s * roll[i] for i, s in enumerate(roar)]
    spat = gain(crackles(n, 170, 1200, 5200), 0.30)
    save(folder, 'water.wav', loopable(mix(hiss, fizz, wash, roar, spat)), 0.92, loop=True)
    # --- the destination is reached: two soft rising tones with a shimmer
    n = int(1.1 * SR)
    def tone(at, f, a):
        out = [0.0] * n; i0 = int(at * SR)
        for i in range(i0, n):
            t = (i - i0) / SR
            out[i] = a * (math.sin(2 * math.pi * f * t) + 0.35 * math.sin(2 * math.pi * 2 * f * t) + 0.12 * math.sin(2 * math.pi * 3.01 * f * t)) * math.exp(-t * 5.5) * min(1.0, t / 0.006)
        return out
    save(folder, 'arrive.wav', edges(mix(tone(0.0, 659.3, 0.8), tone(0.16, 987.8, 1.0))), 0.6)
    # --- phasing: a deep electric hum that shivers very fast, a thin bright shimmer over it; a loop
    n = 4 * SR
    hum = [0.0] * n
    for f, a in ((55.0, 1.0), (82.5, 0.55), (110.25, 0.7), (165.5, 0.35), (220.75, 0.22), (331.25, 0.12)):
        for i in range(n): hum[i] += a * math.sin(2 * math.pi * f * i / SR)
    shiver = [0.62 + 0.38 * math.sin(2 * math.pi * 27.0 * i / SR) * (0.75 + 0.25 * math.sin(2 * math.pi * 0.5 * i / SR)) for i in range(n)]
    hum = [math.tanh(1.3 * h * s) for h, s in zip(hum, shiver)]
    thin = biquad(noise(n), 'bp', [6200 + 1500 * math.sin(2 * math.pi * 0.25 * i / SR) for i in range(n)], 2.2)
    thin = [s * (0.35 + 0.65 * (0.5 + 0.5 * math.sin(2 * math.pi * 27.0 * i / SR)) ** 3) for i, s in enumerate(thin)]
    save(folder, 'phase.wav', mix(gain(hum, 0.85), gain(thin, 0.16), gain(crackles(n, 11, 3000, 9000), 0.35)), 0.75, loop=True)
    n = int(0.7 * SR)
    rise = env(sweep(n, 45, 210, 'sine', 1.8), lambda t: min(1.0, t / 0.05) * math.exp(-t * 3.2) * (0.6 + 0.4 * math.sin(2 * math.pi * 31 * t)))
    spark = env(biquad(noise(n), 'bp', [1500 + 6500 * (i / n) for i in range(n)], 1.6), lambda t: min(1.0, t / 0.03) * math.exp(-t * 6))
    save(folder, 'phase_on.wav', mix(rise, gain(spark, 0.45), gain(crackles(n, 60, wrap=False), 0.4)), 0.75)
    fall = env(sweep(n, 190, 40, 'sine', 0.7), lambda t: min(1.0, t / 0.01) * math.exp(-t * 5.0))
    save(folder, 'phase_off.wav', mix(fall, gain(env(biquad(noise(n), 'bp', 2600, 1.2), lambda t: math.exp(-t * 14)), 0.4)), 0.65)
    # through the door: a soft suck of air that turns over, a glassy ring
    n = int(0.6 * SR)
    air = env(biquad(noise(n), 'bp', [500 + 3800 * math.exp(-((i / SR - 0.16) / 0.09) ** 2) for i in range(n)], 1.3), lambda t: math.exp(-((t - 0.16) / 0.11) ** 2))
    ring = [0.0] * n
    for f, a in ((1318.5, 0.5), (1975.5, 0.35), (2637.0, 0.22)):
        for i in range(n):
            t = i / SR - 0.12
            if t > 0: ring[i] += a * math.sin(2 * math.pi * f * t) * math.exp(-t * 11)
    deep = env(sweep(n, 120, 48, 'sine', 1.0), lambda t: math.exp(-((t - 0.17) / 0.12) ** 2))
    save(folder, 'phase_through.wav', mix(air, gain(ring, 0.25), gain(deep, 0.9)), 0.8)

    # --- the attacks
    n = int(0.34 * SR)   # a blow through the air
    air = env(biquad(noise(n), 'bp', [500 + 2600 * math.exp(-((i / SR - 0.12) / 0.06) ** 2) for i in range(n)], 1.1), lambda t: math.exp(-((t - 0.12) / 0.07) ** 2))
    save(folder, 'swing.wav', mix(air, gain(env(crackles(n, 60, wrap=False), lambda t: math.exp(-((t - 0.12) / 0.08) ** 2)), 0.35)), 0.7)
    n = int(0.16 * SR)   # one of many blows
    body = env(sweep(n, 210, 70, 'sine', 0.6), lambda t: math.exp(-t * 34))
    slap = env(biquad(noise(n), 'bp', 1700, 0.8), lambda t: math.exp(-t * 60))
    save(folder, 'hit.wav', mix(body, gain(slap, 0.8), gain(crackles(n, 90, 3000, 9000, wrap=False), 0.25)), 0.8)
    n = int(1.0 * SR)    # the heavy one
    deep = env(sweep(n, 120, 30, 'sine', 0.5), lambda t: math.exp(-t * 6.5))
    knock = env(sweep(int(0.09 * SR), 420, 90, 'sine', 0.6), lambda t: math.exp(-t * 40))
    slap = env(biquad(noise(int(0.2 * SR)), 'bp', 1300, 0.7), lambda t: math.exp(-t * 38))
    dust = env(biquad(noise(n), 'lp', 700), lambda t: math.exp(-t * 7))
    tail = crackles(n, 90, 2000, 8000, wrap=False, density=lambda t: math.exp(-t * 5))
    save(folder, 'impact.wav', [math.tanh(1.5 * s) for s in mix(deep, gain(knock, 0.9), gain(slap, 0.9), gain(dust, 0.45), gain(tail, 0.25))], 0.95)
    n = int(1.5 * SR)    # the lightning leaves the hand: a tearing crack, thunder rolling after it
    tear = env(biquad(noise(int(0.16 * SR)), 'hp', 1200), lambda t: math.exp(-t * 26) * (1.0 if int(t * 240) % 2 == 0 else 0.35))
    roll = biquad(noise(n), 'lp', [900 * math.exp(-i / SR * 2.4) + 90 for i in range(n)], 0.8)
    roll = env(roll, lambda t: min(1.0, t / 0.01) * math.exp(-t * 3.0) * (0.75 + 0.25 * math.sin(2 * math.pi * 7 * t)))
    zz = env(biquad(sweep(int(0.3 * SR), 3200, 160, 'saw', 0.6), 'lp', 5200), lambda t: math.exp(-t * 11))
    save(folder, 'thunder.wav', [math.tanh(1.4 * s) for s in mix(gain(tear, 1.1), gain(roll, 1.3), gain(zz, 0.45), gain(crackles(n, 160, 1800, 8000, wrap=False, density=lambda t: math.exp(-t * 4)), 0.5))], 0.95)
    n = int(1.3 * SR)    # it goes off: a round push of air, a swarm of arcs, no fire
    push = env(sweep(n, 95, 26, 'sine', 0.5), lambda t: min(1.0, t / 0.006) * math.exp(-t * 4.2))
    air = env(biquad(noise(n), 'bp', [260 + 2600 * math.exp(-i / SR * 9) for i in range(n)], 0.9), lambda t: math.exp(-t * 6))
    buzz = env([s * (1.0 if int(i * 118 / SR) % 2 == 0 else 0.2) for i, s in enumerate(biquad(noise(n), 'bp', 2700, 1.3))], lambda t: math.exp(-t * 5.5))
    save(folder, 'blast.wav', [math.tanh(1.4 * s) for s in mix(push, gain(air, 0.8), gain(buzz, 0.7), gain(crackles(n, 220, 1500, 9000, wrap=False, density=lambda t: math.exp(-t * 3)), 0.6))], 0.95)
    n = 2 * SR           # the charged hand: a tight, fast buzz; a loop
    b = [0.0] * n
    for f, a in ((180.0, 1.0), (360.0, 0.5), (541.0, 0.35), (902.0, 0.18)):
        for i in range(n): b[i] += a * math.sin(2 * math.pi * f * i / SR)
    b = [math.tanh(1.6 * s * (0.55 + 0.45 * math.sin(2 * math.pi * 61.0 * i / SR))) for i, s in enumerate(b)]
    save(folder, 'hand.wav', mix(gain(b, 0.6), gain(crackles(n, 55, 2800, 9000), 0.8)), 0.65, loop=True)

def blows(folder):
    """Speed instead of lightning: fists, air and cloth, nothing electric. Its own seed, so that the others stay as they are."""
    random.seed(88)
    # one of many blows: four of them. The knuckles (a short dry smack), the body behind it (a thud), the cloth
    for k, (f0, f1, dec, smack, sm_f, cloth) in enumerate(((185, 62, 30, 1.00, 1500, 0.30), (240, 85, 40, 1.25, 2100, 0.20), (150, 48, 24, 0.70, 950, 0.45), (205, 58, 27, 1.15, 1250, 0.35)), 1):
        n = int(0.24 * SR)
        thud = env(sweep(n, f0, f1, 'sine', 0.5), lambda t: min(1.0, t / 0.0015) * math.exp(-t * dec))
        knuckle = env(biquad(noise(n), 'bp', sm_f, 0.9), lambda t: math.exp(-t * 95))
        click = env(biquad(noise(n), 'hp', 3200), lambda t: math.exp(-t * 420))
        rag = env(biquad(noise(n), 'bp', [2600 * math.exp(-i / SR * 14) + 320 for i in range(n)], 0.8), lambda t: min(1.0, t / 0.012) * math.exp(-t * 26))
        save(folder, f'fist{k}.wav', [math.tanh(1.7 * s) for s in mix(gain(thud, 1.25), gain(knuckle, 1.1 * smack), gain(click, 0.40 * smack), gain(rag, cloth))], 0.9)
    # an arm that is too fast to be seen: a whip of air, 90 ms
    n = int(0.15 * SR)
    whip = env(biquad(noise(n), 'bp', [900 + 5200 * math.exp(-((i / SR - 0.050) / 0.020) ** 2) for i in range(n)], 1.5), lambda t: math.exp(-((t - 0.050) / 0.026) ** 2))
    save(folder, 'whip.wav', whip, 0.7)
    # the last blow: the air cracks first, then the weight, then what it pushes away rolls off
    n = int(1.3 * SR)
    crack = env(biquad(noise(n), 'hp', 900), lambda t: math.exp(-t * 150))
    crack2 = env(biquad(noise(n), 'bp', 2400, 0.7), lambda t: 0.0 if t < 0.011 else math.exp(-(t - 0.011) * 85))
    deep = env(sweep(n, 135, 27, 'sine', 0.45), lambda t: min(1.0, t / 0.002) * math.exp(-t * 5.6))
    knock = env(sweep(int(0.10 * SR), 360, 80, 'sine', 0.6), lambda t: math.exp(-t * 36))
    push = env(biquad(noise(n), 'lp', [1500 * math.exp(-i / SR * 5) + 110 for i in range(n)], 0.8), lambda t: min(1.0, t / 0.03) * math.exp(-t * 4.6))
    save(folder, 'boom.wav', [math.tanh(1.8 * s) for s in mix(gain(crack, 1.0), gain(crack2, 0.7), gain(deep, 1.25), gain(knock, 0.8), gain(push, 0.75))], 0.97)
    # the hand that goes into the chest: cloth gives, a dull wet push, what follows it
    n = int(0.55 * SR)
    cloth = env(biquad(noise(n), 'bp', 2900, 0.9), lambda t: math.exp(-((t - 0.012) / 0.014) ** 2))
    dull = env(sweep(n, 150, 44, 'sine', 0.55), lambda t: min(1.0, t / 0.004) * math.exp(-t * 17))
    wet = env(biquad(noise(n), 'bp', [420 + 900 * abs(math.sin(2 * math.pi * 13 * i / SR)) * math.exp(-i / SR * 7) for i in range(n)], 2.6), lambda t: min(1.0, t / 0.02) * math.exp(-t * 11) * (0.45 + 0.55 * abs(math.sin(2 * math.pi * 17 * t + 0.6))))
    save(folder, 'stab.wav', [math.tanh(1.6 * s) for s in mix(gain(cloth, 0.55), gain(dull, 1.2), gain(wet, 1.7))], 0.92)
    # ... and comes out again: the same, thinner, drawn upwards
    n = int(0.42 * SR)
    suck = env(biquad(noise(n), 'bp', [380 + 1900 * (i / n) ** 1.6 for i in range(n)], 2.4), lambda t: math.exp(-((t - 0.10) / 0.065) ** 2) * (0.6 + 0.4 * abs(math.sin(2 * math.pi * 21 * t))))
    pop = env(sweep(n, 95, 170, 'sine', 1.0), lambda t: 0.0 if t < 0.15 else math.exp(-(t - 0.15) * 38))
    save(folder, 'pull.wav', mix(gain(suck, 1.5), gain(pop, 0.55)), 0.8)
    # the dash: he is there before the sound is. The air opens (rising), he passes, it falls off behind him
    n = int(0.62 * SR)
    peak = 0.13
    rush = env(biquad(noise(n), 'bp', [350 + 3300 * math.exp(-((i / SR - peak) / (0.07 if i / SR < peak else 0.15)) ** 2) for i in range(n)], 1.0), lambda t: math.exp(-((t - peak) / (0.06 if t < peak else 0.17)) ** 2))
    low = env(sweep(n, 190, 52, 'sine', 0.8), lambda t: math.exp(-((t - peak) / (0.05 if t < peak else 0.14)) ** 2))
    save(folder, 'dash.wav', mix(rush, gain(low, 0.7)), 0.85)

def bullets(folder):
    """A bullet that hits him: the crack of the air it splits, a short hard smack, a spit of cloth."""
    random.seed(1226)
    for k, (snap, smack, body) in enumerate(((5200, 1500, 310), (6100, 1250, 270), (4600, 1750, 340), (5700, 1400, 290)), 1):
        n = int(0.16 * SR)
        crack = env(biquad(noise(n), 'hp', snap), lambda t: min(1.0, t / 0.0005) * math.exp(-t / 0.0042))
        slap = env(biquad(noise(n), 'bp', smack, 1.1), lambda t: 0.0 if t < 0.0015 else math.exp(-(t - 0.0015) / 0.0115))
        push = [math.sin(2 * math.pi * body * i / SR * (1 - 1.2 * i / SR)) * min(1.0, i / SR / 0.002) * math.exp(-i / SR / 0.016) for i in range(n)]
        spit = env(biquad(noise(n), 'bp', 3300, 0.9), lambda t: 0.0 if t < 0.012 else min(1.0, (t - 0.012) / 0.004) * math.exp(-(t - 0.012) / 0.024))
        save(folder, f'bullet{k}.wav', [math.tanh(1.7 * s) for s in mix(gain(crack, 0.9), gain(slap, 1.8), gain(push, 0.55), gain(spit, 0.35))], 0.85)

if __name__ == '__main__':
    if len(sys.argv) > 1 and sys.argv[1] == 'bullets': bullets('assets/sounds'), sys.exit()

    if len(sys.argv) > 1 and sys.argv[1] == 'blows': blows('assets/sounds')
    else:
        main(sys.argv[1] if len(sys.argv) > 1 else 'assets/sounds')
        blows(sys.argv[1] if len(sys.argv) > 1 else 'assets/sounds')
        bullets(sys.argv[1] if len(sys.argv) > 1 else 'assets/sounds')

