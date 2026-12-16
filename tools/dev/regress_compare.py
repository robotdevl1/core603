#!/usr/bin/env python3
"""tools/dev/regress.sh's comparison: each run's RAM (by its SHA-256) and its
pictures against the recording in ref/regress/<name>/ (TECHNICAL 18).
   regress_compare.py OUT REF [--accept] NAME...
Prints one line a run; the pictures that changed go side by side (recorded,
new, the difference x4) into OUT/changes.png. Exit 1 when one fails."""
import hashlib, shutil, sys
from pathlib import Path
import numpy as np
from PIL import Image

PIXEL_STEP = 16       # a pixel changed: a channel moved more than this
MAX_CHANGED = 0.001   # a picture passes under 0.1% of its pixels changed


def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def main():
    args = [a for a in sys.argv[1:] if a != "--accept"]
    accept = "--accept" in sys.argv
    out, ref, names = Path(args[0]), Path(args[1]), args[2:]
    failed, sheet = False, []
    (out / "changes.png").unlink(missing_ok=True)
    for name in names:
        d, g = out / name, ref / name
        if (d / "error").exists():
            print(f"  {name}: {(d / 'error').read_text().strip()}")
            failed = True
            continue
        pics = sorted(d.glob("f*.png"))
        if accept:
            if g.exists():
                shutil.rmtree(g)
            g.mkdir(parents=True)
            (g / "ram.sha256").write_text(sha(d / "ram.bin") + "\n")
            for p in pics:
                shutil.copy(p, g / p.name)
            print(f"  {name}: recorded ({len(pics)} pictures)")
            continue
        if not (g / "ram.sha256").exists():
            print(f"  {name}: no recording yet (tools/dev/regress.sh --accept {name})")
            failed = True
            continue
        notes, bad = [], False
        if sha(d / "ram.bin") != (g / "ram.sha256").read_text().strip():
            notes.append("RAM differs")
            bad = True
        for p in pics:
            q = g / p.name
            if not q.exists():
                notes.append(f"{p.stem} new")
                continue
            a = np.asarray(Image.open(q).convert("RGB"), dtype=np.int16)
            b = np.asarray(Image.open(p).convert("RGB"), dtype=np.int16)
            if a.shape != b.shape:
                notes.append(f"{p.stem} size {a.shape[1]}x{a.shape[0]} -> {b.shape[1]}x{b.shape[0]}")
                bad = True
                continue
            diff = np.abs(a - b).max(axis=2)
            changed = float((diff > PIXEL_STEP).mean())
            if changed == 0:
                continue
            notes.append(f"{p.stem} {changed * 100:.2f}%")
            bad = bad or changed >= MAX_CHANGED
            d4 = np.clip(diff * 4, 0, 255).astype(np.uint8)
            sheet.append(np.concatenate([a.astype(np.uint8), b.astype(np.uint8), np.stack([d4] * 3, axis=2)], axis=1))
        failed = failed or bad
        print(f"  {name}: {'FAILED' if bad else 'ok'}{' (' + ', '.join(notes) + ')' if notes else ''}")
    if sheet:
        w = max(s.shape[1] for s in sheet)
        rows = [np.pad(s, ((0, 4), (0, w - s.shape[1]), (0, 0))) for s in sheet]
        Image.fromarray(np.concatenate(rows, axis=0)).save(out / "changes.png")
        print(f"  pictures changed: {out / 'changes.png'} (recorded | new | difference x4)")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
