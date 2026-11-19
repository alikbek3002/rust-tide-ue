"""
Синтезирует звуки «Ржавого прилива» без внешних программ и библиотек (только стандартный Python):

    python3 Art/scripts/make_sounds.py

Пишет в Art/Sound/ моно WAV 44,1 кГц, 16 бит:
    engine_loop.wav    дизель на холостых, бесшовная петля ~2 с
    shot.wav           выстрел пушки: хлопок шума + низкий удар
    explosion.wav      разрыв: долгий низкий гул с треском
    splash.wav         снаряд в воду: нарастающий шум + капли
    ambience_loop.wav  ветер и плеск воды, тихая бесшовная петля ~8 с
    ui_click.wav       щелчок кнопки
    beacon.wav         сигнал маяка: два тона

Потом build_content.py (build_sounds) импортирует их в /Game/RustTide/Sound.
Случайность с фиксированным зерном — файлы при каждом запуске одинаковые.
"""
import math
import os
import random
import struct
import wave

RATE = 44100
OUT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'Sound'))
TWO_PI = 2 * math.pi


# ---------------------------------------------------------------- кирпичики

def noise(n, rnd):
    return [rnd.uniform(-1.0, 1.0) for _ in range(n)]


def lowpass(x, cutoff):
    """Однополюсный фильтр нижних частот. cutoff — число (Гц) или список по сэмплам."""
    out = []
    y = 0.0
    for i, v in enumerate(x):
        c = cutoff[i] if isinstance(cutoff, list) else cutoff
        a = 1.0 - math.exp(-TWO_PI * c / RATE)
        y += a * (v - y)
        out.append(y)
    return out


def highpass(x, cutoff):
    low = lowpass(x, cutoff)
    return [v - l for v, l in zip(x, low)]


def normalize(x, peak):
    m = max(abs(v) for v in x) or 1.0
    return [v * peak / m for v in x]


def fade_edges(x, ms_in=2.0, ms_out=20.0):
    """Короткие плавные края, чтобы не щёлкало в начале и конце."""
    n_in = int(RATE * ms_in / 1000)
    n_out = int(RATE * ms_out / 1000)
    y = list(x)
    for i in range(min(n_in, len(y))):
        y[i] *= i / n_in
    for i in range(min(n_out, len(y))):
        y[-1 - i] *= i / n_out
    return y


def make_loop(x, n, fade):
    """Бесшовная петля длиной n из сигнала длиной n + fade: хвост плавно вливается в начало
    (равная мощность), поэтому последний сэмпл переходит в первый без скачка."""
    assert len(x) >= n + fade
    y = x[:n]
    for i in range(fade):
        t = i / fade
        y[i] = x[i] * math.sin(t * math.pi / 2) + x[n + i] * math.cos(t * math.pi / 2)
    return y


def write(name, x):
    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, name)
    with wave.open(path, 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(b''.join(struct.pack('<h', max(-32767, min(32767, int(round(v * 32767))))) for v in x))
    return path


# ---------------------------------------------------------------- звуки

def engine_loop(rnd):
    """Дизель: пила 38 Гц с гармониками, такты-толчки, шум выхлопа и медленное тремоло.
    Все периоды укладываются в 2 с целое число раз; шум сшивается перекрёстным переходом."""
    n = 2 * RATE
    fade = int(0.25 * RATE)
    total = n + fade
    f0 = 38.0  # 76 периодов за 2 с
    rough = lowpass(noise(total, rnd), 900)
    rumble = lowpass(noise(total, rnd), 160)
    x = []
    for i in range(total):
        t = i / RATE
        ph = (t * f0) % 1.0
        saw = 2.0 * ph - 1.0
        # толчок каждого такта: короткий импульс в начале периода
        pulse = math.exp(-ph * 9.0)
        sub = math.sin(TWO_PI * f0 / 2 * t)  # 19 Гц, 38 периодов
        trem = 0.8 + 0.2 * math.sin(TWO_PI * 4.0 * t)  # 8 периодов
        v = (0.35 * saw + 0.45 * pulse * (0.6 + rough[i]) + 0.35 * sub + 0.5 * rumble[i]) * trem
        x.append(v)
    x = lowpass(x, 1400)
    return normalize(make_loop(x, n, fade), 0.5)


def shot(rnd):
    """Пушка: резкий хлопок шума, низкий удар со спадом частоты и хвост гула."""
    n = int(1.3 * RATE)
    crack = noise(n, rnd)
    cutoff = [300 + 6000 * math.exp(-i / RATE * 30) for i in range(n)]
    crack = lowpass(crack, cutoff)
    tail = lowpass(noise(n, rnd), 220)
    x = []
    ph = 0.0
    for i in range(n):
        t = i / RATE
        f = 40 + 70 * math.exp(-t * 12)
        ph += TWO_PI * f / RATE
        thump = math.sin(ph) * math.exp(-t * 7)
        v = 1.2 * crack[i] * math.exp(-t * 22) + 0.9 * thump + 1.4 * tail[i] * math.exp(-t * 3.5)
        x.append(v)
    return normalize(fade_edges(x, 0.5, 60), 0.9)


def explosion(rnd):
    """Разрыв: треск в начале, долгий низкий гул, редкие хлопки обломков."""
    n = int(2.8 * RATE)
    cutoff = [120 + 2500 * math.exp(-i / RATE * 6) for i in range(n)]
    body = lowpass(noise(n, rnd), cutoff)
    deep = lowpass(lowpass(noise(n, rnd), 90), 90)
    pops = [0.0] * n
    for _ in range(26):
        at = int(rnd.uniform(0.05, 1.6) * RATE)
        amp = rnd.uniform(0.2, 0.6)
        for k in range(int(0.012 * RATE)):
            if at + k < n:
                pops[at + k] += amp * rnd.uniform(-1, 1) * math.exp(-k / (0.003 * RATE))
    pops = lowpass(pops, 2500)
    x = []
    ph = 0.0
    for i in range(n):
        t = i / RATE
        f = 30 + 30 * math.exp(-t * 4)
        ph += TWO_PI * f / RATE
        boom = math.sin(ph) * math.exp(-t * 2.2)
        env = (1 - math.exp(-t * 200)) * math.exp(-t * 1.6)
        x.append(1.3 * body[i] * env + 2.5 * deep[i] * math.exp(-t * 1.2) + 0.8 * boom + pops[i] * math.exp(-t * 1.5))
    return normalize(fade_edges(x, 1, 200), 0.9)


def splash(rnd):
    """Всплеск: шум в полосе 300–3000 Гц нарастает и стихает, сверху сыплются капли."""
    n = int(1.6 * RATE)
    band = highpass(lowpass(noise(n, rnd), [800 + 2200 * math.exp(-i / RATE * 3) for i in range(n)]), 250)
    drops = [0.0] * n
    for _ in range(40):
        at = int(rnd.uniform(0.15, 1.3) * RATE)
        f = rnd.uniform(900, 2600)
        amp = rnd.uniform(0.05, 0.2)
        for k in range(int(0.03 * RATE)):
            if at + k < n:
                tt = k / RATE
                drops[at + k] += amp * math.sin(TWO_PI * (f + 3000 * tt) * tt) * math.exp(-tt * 140)
    x = []
    for i in range(n):
        t = i / RATE
        env = min(1.0, t / 0.06) * math.exp(-max(0.0, t - 0.06) * 2.6)
        x.append(band[i] * env + drops[i])
    return normalize(fade_edges(x, 1, 150), 0.7)


def ambience_loop(rnd):
    """Ветер (низкий шум с медленно плывущим фильтром) и накаты воды (три волны за петлю). Тихо."""
    n = 8 * RATE
    fade = int(1.0 * RATE)
    total = n + fade
    wind_cut = [350 + 250 * math.sin(TWO_PI * t / RATE / 8.0) + 120 * math.sin(TWO_PI * 2 * t / RATE / 8.0) for t in range(total)]
    wind = lowpass(lowpass(noise(total, rnd), wind_cut), 600)
    wash = highpass(lowpass(noise(total, rnd), 1800), 300)
    x = []
    for i in range(total):
        t = i / RATE
        gust = 0.7 + 0.3 * math.sin(TWO_PI * t / 8.0 + 1.0)        # 1 период за петлю
        waves = 0.5 + 0.5 * math.sin(TWO_PI * 3 * t / 8.0) ** 3     # 3 наката
        waves = max(0.0, waves) ** 2
        x.append(1.6 * wind[i] * gust + 0.5 * wash[i] * waves)
    return normalize(make_loop(x, n, fade), 0.22)


def ui_click(rnd):
    n = int(0.07 * RATE)
    nz = highpass(noise(n, rnd), 2000)
    x = []
    for i in range(n):
        t = i / RATE
        x.append(math.sin(TWO_PI * 1700 * t) * math.exp(-t * 110) + 0.3 * nz[i] * math.exp(-t * 300))
    return normalize(fade_edges(x, 0.3, 10), 0.5)


def beacon(_rnd):
    """Два тона колокольчика: ми и си (659 и 988 Гц) с обертонами и спадом."""
    n = int(1.2 * RATE)
    x = [0.0] * n
    for start, f in ((0.0, 659.0), (0.16, 988.0)):
        s0 = int(start * RATE)
        for i in range(s0, n):
            t = (i - s0) / RATE
            env = min(1.0, t / 0.004) * math.exp(-t * 4.0)
            v = math.sin(TWO_PI * f * t) + 0.35 * math.sin(TWO_PI * 2 * f * t) * math.exp(-t * 6) + 0.12 * math.sin(TWO_PI * 3.01 * f * t) * math.exp(-t * 9)
            x[i] += v * env
    return normalize(fade_edges(x, 0.5, 100), 0.6)


SOUNDS = (
    ('engine_loop.wav', engine_loop),
    ('shot.wav', shot),
    ('explosion.wav', explosion),
    ('splash.wav', splash),
    ('ambience_loop.wav', ambience_loop),
    ('ui_click.wav', ui_click),
    ('beacon.wav', beacon),
)


def main():
    for name, fn in SOUNDS:
        rnd = random.Random(sum(map(ord, name)))  # своё зерно у каждого файла
        x = fn(rnd)
        path = write(name, x)
        peak = max(abs(v) for v in x)
        jump = abs(x[-1] - x[0])
        print(f'{name:18s} {len(x) / RATE:5.2f} с  пик {20 * math.log10(peak):6.1f} дБ  стык {jump:.4f}  → {path}')


if __name__ == '__main__':
    main()
