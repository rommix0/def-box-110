"""Check that a Python mirror matches the C++ render sample for sample.

Usage: python -P tools/mirror_check.py <name> [<name> ...]
Renders voicefit.MIRRORS[name] through the same full-scale 16-bit path as engine_tests'
test_render_wavs and compares it with build/renders/<name>.wav. Exits 1 on any difference
above 2 LSB. Run engine_tests first.
"""
import os
import sys

import numpy as np
from scipy.io import wavfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import voicefit as V  # noqa: E402

BUILD = os.environ.get("DEFBOX_BUILD", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build"))


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    bad = 0
    for name in sys.argv[1:]:
        _, cpp = wavfile.read(os.path.join(BUILD, "renders", f"{name}.wav"))
        y = np.asarray(V.MIRRORS[name](), float)
        y = y * (np.float32(0.999) / np.float32(np.max(np.abs(y))))
        py = np.round(np.clip(y, -1, 1) * 32767).astype(int)
        n = min(len(py), len(cpp))
        diff = np.abs(py[:n] - cpp[:n].astype(int))
        worst = int(diff.max()) if n else 99999
        ok = len(py) == len(cpp) and worst <= 2
        print(f"{name}: {'MIRROR OK' if ok else 'MIRROR MISMATCH'} (max diff {worst} LSB at sample "
              f"{int(diff.argmax()) if n else -1}, lengths {len(py)}/{len(cpp)})")
        bad += not ok
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
