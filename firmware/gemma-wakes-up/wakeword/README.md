# Training the "Chintu" detector

The firmware scores audio with `components/gemma_logic/wakeword.c`. This script generates the weights in `components/gemma_logic/include/chintu_wake_model.h` and the two raw clips under `wakeword/fixtures/`. The host test and the chip run that same C, so a retrain that forgets to commit the header will fail `make -C firmware/gemma-wakes-up/host test`.

WakeNet has no "Chintu" model. Espressif custom WakeNet training is a paid service. microWakeWord's trainer is a separate TensorFlow job plus large background corpora this tree does not carry. The network here is small enough to train on a CPU in a few seconds: 16 kHz, 16 ms frames, 8 ms hop, 40-frame context, 16 log bands with the per-frame mean removed, deltas, then a 24-unit ReLU layer. Audio is never uploaded. The board only sees the weights.

## What the shipped model is

Trained from espeak-ng voices `en-us`, `en-gb`, `en-gb-scotland`, `en-029` (Caribbean), `hi`, `te`, `ta`, including female variants (`+f2`, `+f3`), at a few speeds and pitches. A small vowel synthesizer adds more "Chintu" takes and non-words. Noise and gain are mixed in. Negatives include "gemma", "hello", "into", "chin up", tones, and noise.

Held-out clips (about a quarter of the files, not used for the fit):

- "Chintu" recall **0.886** (35 clips)
- other-word false accept **0.000** (34 clips)
- default threshold **997 / 1000**

That split is still synthetic. It is not the ES7210, not a room, and not a person. Expect misses until the threshold is lowered on the board, and expect false accepts if it is lowered a lot. Say the name, read `wake level` / `wake detect`, then `wake threshold N`.

Piper was not installed for this run. The script calls it when both the `piper` binary and `--piper-model` are present.

## Reproduce

```bash
sudo apt-get install -y espeak-ng gcc
cd firmware/gemma-wakes-up
python3 wakeword/train_chintu.py
make -C host test
```

Cached wavs land in `wakeword/cache/` and are gitignored. The script compiles `wakeword.c` twice: once to dump features (`-DWW_DUMP`) and once to score clips with the new weights (`-DWW_TOOL`). The threshold is chosen from those on-device scores so the C detector, not a second Python copy of the math, decides.

## Add Piper or a real recording

Indian English in espeak-ng is not a separate voice. Hindi, Telugu, and Tamil saying "Chintu" are the stand-in. A Piper Indian-English voice is the next step:

```bash
# after installing piper and downloading a voice, for example en_GB-cori-medium.onnx
python3 wakeword/train_chintu.py --piper-model /path/to/en_GB-cori-medium.onnx
```

To teach it the actual watch microphones, record 16 kHz mono s16le clips of "Chintu" and of other words on the ES7210 (a future serial dump, or a laptop mic as a rough start) and extend `build_corpus` to load that directory the same way it loads espeak wavs: pad, remember where the word ends, and label only the frames that land on the end of the word. Then rerun the script and commit the header and fixtures.

Do not point the trainer at `assets/gemma-baby-yawn.wav`. That file stays the ritual recording.
