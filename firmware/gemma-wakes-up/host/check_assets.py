#!/usr/bin/env python3
"""Asset hash, source scan, and PPM to PNG for the face previews."""

import hashlib
import pathlib
import struct
import sys
import wave
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[3]
WAV = ROOT / "assets" / "gemma-baby-yawn.wav"
FW = ROOT / "firmware" / "gemma-wakes-up"
EXPECTED = "60a2bdd22163e6edaafb10056d570c3e8ab596134baf4a6f5554d38be91f7b6a"

FORBIDDEN = (
    "sarvam",
    "good morning",
    "synth_yawn",
    "yawn_osc",
    "formant",
    "vibrato",
    "text-to-speech",
)


def png_from_ppm(ppm_path: pathlib.Path, png_path: pathlib.Path) -> None:
    data = ppm_path.read_bytes()
    header, _, rest = data.partition(b"\n")
    assert header == b"P6"
    dims, _, rest = rest.partition(b"\n")
    w, h = (int(x) for x in dims.split())
    depth, _, rgb = rest.partition(b"\n")
    assert depth == b"255"
    assert len(rgb) == w * h * 3

    def chunk(tag: bytes, payload: bytes) -> bytes:
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)

    raw = b"".join(b"\x00" + rgb[y * w * 3 : (y + 1) * w * 3] for y in range(h))
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    png_path.write_bytes(png)


def main() -> int:
    digest = hashlib.sha256(WAV.read_bytes()).hexdigest()
    if digest != EXPECTED:
        print("wav hash mismatch", digest)
        return 1
    with wave.open(str(WAV)) as w:
        frames = w.getnframes()
        rate = w.getframerate()
        ch = w.getnchannels()
        width = w.getsampwidth()
    duration = frames / rate
    if (ch, rate, width, frames) != (1, 44100, 2, 87318) or abs(duration - 1.98) > 1e-9:
        print("wav format mismatch", ch, rate, width, frames, duration)
        return 1
    print(f"wav ok {frames} frames {duration:.3f}s sha256 {digest}")

    bad = []
    for path in FW.rglob("*"):
        if path.suffix not in {".c", ".h"}:
            continue
        text = path.read_text(encoding="utf-8", errors="replace").lower()
        for word in FORBIDDEN:
            if word in text:
                bad.append(f"{path}: {word}")
    if bad:
        print("forbidden tokens:")
        print("\n".join(bad))
        return 1
    yawn_audio = (FW / "main" / "audio.c").read_text(encoding="utf-8")
    if "_binary_gemma_baby_yawn_wav_start" not in yawn_audio:
        print("yawn playback is not the embedded wav")
        return 1
    if "sinf" in yawn_audio:
        print("audio.c synthesises; the chirp must stay in stir_chirp.c")
        return 1
    print("source scan ok")

    ppm_dir = pathlib.Path("/tmp/gemma-faces")
    out_dirs = [
        FW / "docs" / "previews",
        pathlib.Path("/opt/cursor/artifacts"),
    ]
    for dest in out_dirs:
        dest.mkdir(parents=True, exist_ok=True)
    count = 0
    for ppm in sorted(ppm_dir.glob("*.ppm")):
        for dest in out_dirs:
            png_from_ppm(ppm, dest / (ppm.stem + ".png"))
        count += 1
    print(f"wrote {count} png previews")
    return 0


if __name__ == "__main__":
    sys.exit(main())
