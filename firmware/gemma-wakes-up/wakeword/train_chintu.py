#!/usr/bin/env python3
"""Train the on-device "Chintu" streaming detector.

The feature front-end is firmware/gemma-wakes-up/components/gemma_logic/wakeword.c
compiled with -DWW_DUMP, so the weights see the same numbers the chip will.
Positives are espeak-ng (US, GB, Scottish, Caribbean, Hindi, Telugu, Tamil,
plus female variants) and a small vowel synthesizer, with noise and level jitter.
Negatives are other words, near-misses ("into", "chin up"), and noise.

Piper is used when the `piper` binary and a --piper-model are both present.
This environment trains without Piper; the steps to add it are in README.md.

Writes components/gemma_logic/include/chintu_wake_model.h and two raw fixtures.
"""

from __future__ import annotations

import argparse
import hashlib
import random
import re
import struct
import subprocess
import wave
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent
LOGIC = ROOT.parent / "components" / "gemma_logic"
HEADER_H = LOGIC / "include" / "gemma_wakeword.h"
MODEL_H = LOGIC / "include" / "chintu_wake_model.h"
WAKE_C = LOGIC / "wakeword.c"
CACHE = ROOT / "cache"
FIX = ROOT / "fixtures"
SR = 16000

ESPEAK_VOICES = [
    "en-us",
    "en-us+f3",
    "en-gb",
    "en-gb+f3",
    "en-gb-scotland",
    "en-029",
    "hi",
    "hi+f3",
    "te",
    "te+f2",
    "ta",
    "ta+f2",
]
NEG_WORDS = [
    "hello",
    "gemma",
    "computer",
    "okay",
    "stop",
    "thank you",
    "kitchen",
    "window",
    "into",
    "chin up",
    "hey there",
    "good night",
]


def macros() -> dict[str, int]:
    text = HEADER_H.read_text()
    out = {}
    for name in ("WW_FEATS", "WW_HIDDEN", "WW_FS", "WW_FRAME", "WW_HOP", "WW_CONTEXT"):
        match = re.search(rf"#define {name} (\d+)", text)
        if not match:
            # WW_FEATS is an expression. Fall through.
            continue
        out[name] = int(match.group(1))
    # Expressions are expanded from the literals in the header.
    frame = int(re.search(r"#define WW_FRAME (\d+)", text).group(1))
    hop = int(re.search(r"#define WW_HOP (\d+)", text).group(1))
    bands = int(re.search(r"#define WW_BANDS (\d+)", text).group(1))
    context = int(re.search(r"#define WW_CONTEXT (\d+)", text).group(1))
    stride = int(re.search(r"#define WW_STRIDE (\d+)", text).group(1))
    hidden = int(re.search(r"#define WW_HIDDEN (\d+)", text).group(1))
    steps = context // stride
    feats = steps * bands * 2
    out.update(
        WW_FRAME=frame,
        WW_HOP=hop,
        WW_BANDS=bands,
        WW_CONTEXT=context,
        WW_HIDDEN=hidden,
        WW_FEATS=feats,
        WW_FS=SR,
    )
    return out


def vowel(n: int, f0: float, formants, rng: np.random.Generator) -> np.ndarray:
    t = np.arange(n, dtype=np.float64) / SR
    y = np.zeros(n, dtype=np.float64)
    harm = 1
    while f0 * harm < 4500 and harm < 14:
        f = f0 * harm
        amp = 0.0
        for fc, bw, gain in formants:
            amp += gain * np.exp(-((f - fc) / bw) ** 2)
        phase = float(rng.uniform(0, 2 * np.pi))
        y += amp * np.sin(2 * np.pi * f * t + phase)
        harm += 1
    peak = np.max(np.abs(y)) + 1e-6
    return y / peak


def noise(n: int, rng: np.random.Generator, hp: bool) -> np.ndarray:
    y = rng.normal(0, 1, n)
    if hp:
        y = np.diff(y, prepend=y[0])
    peak = np.max(np.abs(y)) + 1e-6
    return y / peak


def env(y: np.ndarray, ms: float = 12.0) -> np.ndarray:
    n = max(1, int(SR * ms / 1000))
    if len(y) < 2 * n:
        return y
    ramp = np.linspace(0, 1, n)
    y = y.copy()
    y[:n] *= ramp
    y[-n:] *= ramp[::-1]
    return y


def synth_chintu(rng: np.random.Generator) -> tuple[np.ndarray, int]:
    f0 = float(rng.uniform(105, 230))
    scale = float(rng.uniform(0.85, 1.25))

    def ms(a, b):
        return int(SR * float(rng.uniform(a, b)) * scale / 1000.0)

    parts = [
        0.45 * noise(ms(35, 70), rng, True),
        0.8 * vowel(ms(90, 150), f0, [(300, 90, 1.0), (2200, 180, 0.85), (3000, 250, 0.45)], rng),
        0.45 * vowel(ms(50, 90), f0, [(280, 80, 1.0), (1300, 160, 0.55), (2500, 220, 0.25)], rng),
        0.15 * np.zeros(ms(15, 35)),
        0.55 * noise(ms(18, 35), rng, True),
        0.85 * vowel(ms(130, 200), f0 * 0.96, [(360, 90, 1.0), (820, 140, 0.7), (2300, 220, 0.3)], rng),
    ]
    speech = env(np.concatenate(parts))
    return speech, len(speech)


def synth_other(rng: np.random.Generator, kind: str) -> tuple[np.ndarray, int]:
    f0 = float(rng.uniform(100, 210))

    def ms(a, b):
        return int(SR * float(rng.uniform(a, b)) / 1000.0)

    if kind == "hello":
        parts = [
            vowel(ms(80, 140), f0, [(500, 90, 1), (1700, 160, 0.5), (2500, 200, 0.3)], rng),
            vowel(ms(60, 100), f0, [(400, 80, 1), (1200, 140, 0.6), (2600, 200, 0.25)], rng),
            vowel(ms(120, 180), f0, [(450, 90, 1), (900, 140, 0.7), (2400, 200, 0.2)], rng),
        ]
    elif kind == "tone":
        parts = [np.sin(2 * np.pi * float(rng.uniform(200, 800)) * np.arange(ms(400, 800)) / SR)]
    else:
        parts = [
            noise(ms(200, 500), rng, bool(rng.integers(0, 2))),
            vowel(ms(80, 160), f0, [(700, 120, 1), (1100, 150, 0.4), (2600, 200, 0.2)], rng),
        ]
    speech = env(np.concatenate(parts))
    return speech, len(speech)


def pad_and_level(speech: np.ndarray, rng: np.random.Generator, snr_db: float) -> tuple[np.ndarray, int]:
    pre = int(0.35 * SR)
    post = int(0.28 * SR)
    y = np.concatenate([np.zeros(pre), speech, np.zeros(post)])
    word_end = pre + len(speech)
    peak = np.max(np.abs(y)) + 1e-6
    y = y / peak * float(rng.uniform(0.18, 0.95))
    noise_amp = float(np.sqrt(np.mean(y[pre:word_end] ** 2) + 1e-8) / (10 ** (snr_db / 20.0)))
    y = y + rng.normal(0, noise_amp, len(y))
    y = np.clip(y, -1, 1)
    return (y * 32767.0).astype(np.int16), word_end


def write_raw(path: Path, pcm: np.ndarray) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(pcm.astype("<i2").tobytes())


def read_wav(path: Path) -> np.ndarray | None:
    with wave.open(str(path), "rb") as wf:
        if wf.getsampwidth() != 2:
            return None
        sr = wf.getframerate()
        ch = wf.getnchannels()
        pcm = np.frombuffer(wf.readframes(wf.getnframes()), dtype=np.int16).astype(np.float64)
        if ch > 1:
            pcm = pcm.reshape(-1, ch).mean(axis=1)
    if sr != SR and len(pcm) > 1:
        n2 = int(len(pcm) * SR / sr)
        pcm = np.interp(np.linspace(0, len(pcm) - 1, n2), np.arange(len(pcm)), pcm)
    return pcm


def espeak(voice: str, text: str, speed: int, pitch: int, dest: Path) -> np.ndarray | None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    if not dest.exists():
        try:
            subprocess.run(
                ["espeak-ng", "-v", voice, "-s", str(speed), "-p", str(pitch), "-w", str(dest), text],
                check=True,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
        except (subprocess.CalledProcessError, FileNotFoundError):
            return None
    return read_wav(dest)


def piper(model: str, text: str, dest: Path) -> np.ndarray | None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    if not dest.exists():
        try:
            subprocess.run(
                ["piper", "--model", model, "--output_file", str(dest)],
                input=text.encode(),
                check=True,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
        except (subprocess.CalledProcessError, FileNotFoundError):
            return None
    return read_wav(dest)


def compile_dump(tool: Path) -> None:
    subprocess.check_call(
        [
            "gcc",
            "-std=c11",
            "-O2",
            "-DWW_DUMP",
            "-I",
            str(LOGIC / "include"),
            "-o",
            str(tool),
            str(WAKE_C),
            "-lm",
        ]
    )


def compile_score(tool: Path) -> None:
    subprocess.check_call(
        [
            "gcc",
            "-std=c11",
            "-O2",
            "-DWW_TOOL",
            "-I",
            str(LOGIC / "include"),
            "-o",
            str(tool),
            str(WAKE_C),
            "-lm",
        ]
    )


def dump_file(tool: Path, raw: Path, feats: int) -> list[tuple[int, np.ndarray]]:
    blob = subprocess.check_output([str(tool), str(raw)])
    rec = 4 + feats * 4
    rows = []
    for i in range(0, len(blob) - rec + 1, rec):
        end = struct.unpack_from("<i", blob, i)[0]
        feat = np.frombuffer(blob, dtype=np.float32, count=feats, offset=i + 4).copy()
        rows.append((end, feat))
    return rows


def holdout(key: str) -> bool:
    return hashlib.sha256(key.encode()).digest()[0] < 64  # about 25%


def fmt_floats(values: np.ndarray, per: int = 8) -> str:
    flat = np.asarray(values, dtype=np.float32).reshape(-1)
    lines = []
    for i in range(0, len(flat), per):
        chunk = ", ".join(f"{v:.7e}f" for v in flat[i : i + per])
        lines.append("    " + chunk + ",")
    return "\n".join(lines)


def write_model(path: Path, mean, inv_std, w1, b1, w2, b2, thr: int, placeholder: int, note: str, metrics: str) -> None:
    text = f"""/* Generated by wakeword/train_chintu.py. Do not edit by hand. */
#ifndef CHINTU_WAKE_MODEL_H
#define CHINTU_WAKE_MODEL_H

/* {metrics} */

#define WW_DEFAULT_THR_MILLI {thr}
#define WW_MODEL_PLACEHOLDER {placeholder}
#define WW_MODEL_NOTE "{note}"

static const float WW_MEAN[WW_FEATS] = {{
{fmt_floats(mean)}
}};

static const float WW_INV_STD[WW_FEATS] = {{
{fmt_floats(inv_std)}
}};

static const float WW_W1[WW_HIDDEN * WW_FEATS] = {{
{fmt_floats(w1)}
}};

static const float WW_B1[WW_HIDDEN] = {{
{fmt_floats(b1)}
}};

static const float WW_W2[WW_HIDDEN] = {{
{fmt_floats(w2)}
}};

static const float WW_B2 = {float(b2):.7e}f;

#endif
"""
    path.write_text(text)


def train_mlp(x: np.ndarray, y: np.ndarray, hidden: int, seed: int):
    rng = np.random.default_rng(seed)
    n, feats = x.shape
    w1 = rng.normal(0, 0.04, size=(hidden, feats)).astype(np.float32)
    b1 = np.zeros(hidden, dtype=np.float32)
    w2 = rng.normal(0, 0.08, size=(hidden,)).astype(np.float32)
    b2 = np.float32(0)
    m = {k: np.zeros_like(v) for k, v in (("w1", w1), ("b1", b1), ("w2", w2), ("b2", b2))}
    v = {k: np.zeros_like(val) for k, val in m.items()}
    pos = max(1, int(y.sum()))
    neg = max(1, n - pos)
    weights = np.where(y > 0.5, 0.5 * n / pos, 0.5 * n / neg).astype(np.float32)
    tstep = 0
    idx = np.arange(n)
    best_loss = 1e9
    best = None
    for epoch in range(24):
        rng.shuffle(idx)
        for start in range(0, n, 128):
            batch = idx[start : start + 128]
            xb = x[batch]
            yb = y[batch]
            wb = weights[batch]
            z = xb @ w1.T + b1
            h = np.maximum(z, 0)
            logit = h @ w2 + b2
            logit = np.clip(logit, -20, 20)
            p = 1.0 / (1.0 + np.exp(-logit))
            dlogit = ((p - yb) * wb / max(1, len(batch))).astype(np.float32)
            gw2 = h.T @ dlogit + 1e-3 * w2
            gb2 = np.float32(dlogit.sum())
            dh = dlogit[:, None] * w2[None, :]
            dz = dh * (z > 0)
            gw1 = dz.T @ xb + 1e-3 * w1
            gb1 = dz.sum(axis=0)
            tstep += 1
            lr = 0.01
            for name, param, grad in (
                ("w1", w1, gw1.astype(np.float32)),
                ("b1", b1, gb1.astype(np.float32)),
                ("w2", w2, gw2.astype(np.float32)),
                ("b2", b2, np.array(gb2, dtype=np.float32)),
            ):
                m[name] = 0.9 * m[name] + 0.1 * grad
                v[name] = 0.999 * v[name] + 0.001 * (grad * grad)
                mhat = m[name] / (1 - 0.9**tstep)
                vhat = v[name] / (1 - 0.999**tstep)
                param -= lr * mhat / (np.sqrt(vhat) + 1e-8)
        if epoch % 4 == 0 or epoch == 23:
            z = x @ w1.T + b1
            h = np.maximum(z, 0)
            logit = np.clip(h @ w2 + b2, -20, 20)
            p = 1.0 / (1.0 + np.exp(-logit))
            loss = float(np.mean(weights * (-(y * np.log(p + 1e-8) + (1 - y) * np.log(1 - p + 1e-8)))))
            print(f"epoch {epoch} loss {loss:.4f}")
            if loss < best_loss:
                best_loss = loss
                best = (w1.copy(), b1.copy(), w2.copy(), float(b2))
    if best is None:
        return w1, b1, w2, float(b2)
    print(f"kept best loss {best_loss:.4f}")
    return best


def score_raw(tool: Path, raw: Path, thr: int) -> tuple[int, int]:
    out = subprocess.check_output([str(tool), str(thr), str(raw)], text=True)
    det = maxs = peak3 = 0
    for tok in out.split():
        if tok == "det":
            pass
    parts = out.split()
    # det N max N peak3 N
    vals = {parts[i]: int(parts[i + 1]) for i in range(0, len(parts) - 1, 2)}
    return vals.get("det", 0), vals.get("peak3", 0)


def build_corpus(rng: np.random.Generator, piper_model: str | None) -> list[dict]:
    items = []
    speeds = (125, 155, 185)
    pitches = (35, 65)
    for voice in ESPEAK_VOICES:
        for speed in speeds:
            for pitch in pitches:
                key = f"pos-{voice}-{speed}-{pitch}"
                wav = CACHE / "espeak" / f"{key}.wav"
                pcm = espeak(voice, "Chintu", speed, pitch, wav)
                if pcm is None or len(pcm) < 1000:
                    continue
                speech = pcm / 32768.0
                leveled, word_end = pad_and_level(speech, rng, float(rng.uniform(12, 28)))
                raw = CACHE / "raw" / f"{key}.raw"
                write_raw(raw, leveled)
                items.append({"key": key, "raw": raw, "positive": True, "word_end": word_end, "hold": holdout(key)})
    if piper_model:
        for i, length_scale in enumerate((0.9, 1.0, 1.1)):
            key = f"piper-{i}"
            wav = CACHE / "piper" / f"{key}.wav"
            pcm = piper(piper_model, "Chintu", wav)
            if pcm is None:
                continue
            leveled, word_end = pad_and_level(pcm / 32768.0, rng, 18)
            raw = CACHE / "raw" / f"{key}.raw"
            write_raw(raw, leveled)
            items.append({"key": key, "raw": raw, "positive": True, "word_end": word_end, "hold": holdout(key)})
            del length_scale
    for i in range(48):
        key = f"formant-chintu-{i}"
        speech, n = synth_chintu(rng)
        leveled, word_end = pad_and_level(speech, rng, float(rng.uniform(8, 30)))
        raw = CACHE / "raw" / f"{key}.raw"
        write_raw(raw, leveled)
        items.append({"key": key, "raw": raw, "positive": True, "word_end": word_end, "hold": holdout(key)})
        del n
    neg_voices = ESPEAK_VOICES[::2]
    for voice in neg_voices:
        for word in NEG_WORDS:
            key = f"neg-{voice}-{word.replace(' ', '_')}"
            wav = CACHE / "espeak" / f"{key}.wav"
            pcm = espeak(voice, word, 150, 50, wav)
            if pcm is None or len(pcm) < 800:
                continue
            leveled, word_end = pad_and_level(pcm / 32768.0, rng, float(rng.uniform(10, 25)))
            raw = CACHE / "raw" / f"{key}.raw"
            write_raw(raw, leveled)
            items.append({"key": key, "raw": raw, "positive": False, "word_end": word_end, "hold": holdout(key)})
    for i in range(36):
        kind = "hello" if i % 3 == 0 else ("tone" if i % 3 == 1 else "noise")
        key = f"formant-neg-{kind}-{i}"
        speech, _ = synth_other(rng, kind)
        leveled, word_end = pad_and_level(speech, rng, float(rng.uniform(6, 24)))
        raw = CACHE / "raw" / f"{key}.raw"
        write_raw(raw, leveled)
        items.append({"key": key, "raw": raw, "positive": False, "word_end": word_end, "hold": holdout(key)})
    for i in range(16):
        key = f"silence-noise-{i}"
        n = int(SR * float(rng.uniform(0.8, 1.4)))
        y = rng.normal(0, float(rng.uniform(0.002, 0.08)), n)
        pcm = np.clip(y, -1, 1)
        raw = CACHE / "raw" / f"{key}.raw"
        write_raw(raw, (pcm * 32767).astype(np.int16))
        items.append({"key": key, "raw": raw, "positive": False, "word_end": 0, "hold": holdout(key)})
    return items


def rows_for(item: dict, tool: Path, feats: int) -> tuple[np.ndarray, np.ndarray]:
    rows = dump_file(tool, item["raw"], feats)
    xs = []
    ys = []
    if item["positive"]:
        lo = item["word_end"] - int(0.18 * SR)
        hi = item["word_end"] + int(0.08 * SR)
        for end, feat in rows:
            if lo <= end <= hi:
                xs.append(feat)
                ys.append(1)
    else:
        for i, (_, feat) in enumerate(rows):
            if i % 2 == 0:
                xs.append(feat)
                ys.append(0)
    if not xs:
        return np.zeros((0, feats), np.float32), np.zeros((0,), np.float32)
    return np.stack(xs).astype(np.float32), np.asarray(ys, dtype=np.float32)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--piper-model", default="", help="optional Piper .onnx voice")
    args = parser.parse_args()
    dims = macros()
    feats = dims["WW_FEATS"]
    hidden = dims["WW_HIDDEN"]
    print(f"features {feats} hidden {hidden}")
    rng = np.random.default_rng(20261206)
    random.seed(20261206)
    CACHE.mkdir(parents=True, exist_ok=True)
    items = build_corpus(rng, args.piper_model or None)
    print(f"clips {len(items)} positive {sum(1 for i in items if i['positive'])}")
    dump_tool = CACHE / "ww_dump"
    compile_dump(dump_tool)
    xs = []
    ys = []
    train_items = []
    for item in items:
        if item["hold"]:
            continue
        x, y = rows_for(item, dump_tool, feats)
        if len(y) == 0:
            continue
        xs.append(x)
        ys.append(y)
        train_items.append(item)
    x = np.concatenate(xs)
    y = np.concatenate(ys)
    print(f"train frames {len(y)} pos {int(y.sum())}")
    mean = x.mean(axis=0)
    std = x.std(axis=0)
    std = np.maximum(std, 1e-3)
    inv_std = (1.0 / std).astype(np.float32)
    xz = ((x - mean) / std).astype(np.float32)
    w1, b1, w2, b2 = train_mlp(xz, y, hidden, 7)
    note = (
        "synthetic speech only (espeak-ng en-US/en-GB/Scottish/Caribbean, Hindi, Telugu, Tamil, "
        "female variants, plus a small vowel synthesizer). Not validated on the ES7210. Piper not used."
    )
    write_model(
        MODEL_H,
        mean.astype(np.float32),
        inv_std,
        w1.astype(np.float32),
        b1.astype(np.float32),
        w2.astype(np.float32),
        np.float32(b2),
        500,
        0,
        note,
        "threshold pending C-side calibration",
    )
    score_tool = CACHE / "ww_score"
    compile_score(score_tool)

    def peaks(group):
        out = []
        for item in group:
            _det, peak3 = score_raw(score_tool, item["raw"], 1000)
            out.append(peak3)
        return out

    train_pos = [i for i in items if i["positive"] and not i["hold"]]
    train_neg = [i for i in items if not i["positive"] and not i["hold"]]
    hold_pos = [i for i in items if i["positive"] and i["hold"]]
    hold_neg = [i for i in items if not i["positive"] and i["hold"]]
    tp = peaks(train_pos)
    tn = peaks(train_neg)
    hp = peaks(hold_pos)
    hn = peaks(hold_neg)
    max_neg = max(tn) if tn else 0
    min_pos = min(tp) if tp else 0
    if min_pos > max_neg:
        thr = int(max_neg + max(1, (min_pos - max_neg) // 2))
        placeholder = 0
    else:
        thr = int(max(1, min(999, int(np.percentile(tp, 20)) if tp else 900)))
        placeholder = 1
    # Prefer zero false accepts on the training negatives when any positive still clears it.
    if any(p >= max_neg + 1 for p in tp):
        thr = max_neg + max(1, (max(1, min(p for p in tp if p > max_neg) - max_neg) // 3))
        placeholder = 0

    def accept_rate(vals, threshold):
        if not vals:
            return 0.0
        return sum(1 for p in vals if p >= threshold) / len(vals)

    train_recall = accept_rate(tp, thr)
    train_fa = accept_rate(tn, thr)
    hold_recall = accept_rate(hp, thr)
    hold_fa = accept_rate(hn, thr)
    if hold_recall < 0.55 or hold_fa > 0.08:
        placeholder = 1
    for item, peak in zip(hold_neg, hn):
        if peak >= thr:
            print(f"held-out false accept {item['key']} peak3 {peak}")
    metrics = (
        f"train clips pos {len(tp)} recall {train_recall:.3f} neg {len(tn)} false-accept {train_fa:.3f}; "
        f"held-out pos {len(hp)} recall {hold_recall:.3f} neg {len(hn)} false-accept {hold_fa:.3f}; "
        f"thr {thr}; placeholder {placeholder}"
    )
    print(metrics)
    write_model(
        MODEL_H,
        mean.astype(np.float32),
        inv_std,
        w1.astype(np.float32),
        b1.astype(np.float32),
        w2.astype(np.float32),
        np.float32(b2),
        thr,
        placeholder,
        note,
        metrics,
    )
    compile_score(score_tool)
    FIX.mkdir(parents=True, exist_ok=True)
    pos_pick = next(i for i in train_pos if score_raw(score_tool, i["raw"], thr)[1] >= thr)
    neg_pick = next(i for i in train_neg if score_raw(score_tool, i["raw"], thr)[1] < thr)
    (FIX / "chintu.raw").write_bytes(pos_pick["raw"].read_bytes())
    (FIX / "other.raw").write_bytes(neg_pick["raw"].read_bytes())
    (ROOT / "metrics.txt").write_text(metrics + "\n" + f"positive fixture {pos_pick['key']}\nnegative fixture {neg_pick['key']}\n")
    print("wrote", MODEL_H)


if __name__ == "__main__":
    main()
