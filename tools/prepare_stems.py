#!/usr/bin/env python3
"""Prepare a local two-channel SFX Rebuilder stem file using Demucs.
Left = isolated mono vocals; right = mono accompaniment. Not ordinary stereo.
Only the editor imports this file. No source audio is embedded in the level.
"""
import argparse
import pathlib
import subprocess
import sys
import tempfile

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("audio", nargs="?", type=pathlib.Path)
    parser.add_argument("--device", choices=["cpu", "cuda"], default="cpu")
    args = parser.parse_args()
    if args.audio is None:
        from tkinter import Tk, filedialog
        root = Tk()
        root.withdraw()
        chosen = filedialog.askopenfilename(title="Select audio to separate")
        root.destroy()
        if not chosen:
            return
        args.audio = pathlib.Path(chosen)
    source = args.audio.resolve(strict=True)
    import numpy as np
    import soundfile as sf
    with tempfile.TemporaryDirectory(prefix="sfx-demucs-") as work:
        subprocess.run([sys.executable, "-m", "demucs.separate",
                        "-n", "htdemucs", "--two-stems", "vocals",
                        "--float32", "--clip-mode", "none", "-d", args.device,
                        "-o", work, str(source)], check=True)
        folder = pathlib.Path(work) / "htdemucs" / source.stem
        vocals, vr = sf.read(folder / "vocals.wav", dtype="float32", always_2d=True)
        backing, br = sf.read(folder / "no_vocals.wav", dtype="float32", always_2d=True)
        if vr != br or len(vocals) != len(backing):
            raise ValueError("Demucs stems have different lengths or sample rates")
        if len(vocals) > vr * 600:
            raise ValueError("Maximum length: 10 minutes")
        v = vocals.mean(axis=1)
        b = backing.mean(axis=1)
        peak = max(float(np.max(np.abs(v))), float(np.max(np.abs(b))),
                   float(np.max(np.abs(v+b))), 1e-8)
        gain = min(1.0, .98/peak)
        output = source.with_name(source.stem + ".sfxstems.wav")
        sf.write(output, np.column_stack((v,b))*gain, vr, subtype="PCM_16")
    print("Import in SFX Rebuilder v0.1.26:", output)

if __name__ == "__main__":
    main()
