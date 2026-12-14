#!/usr/bin/env python3
"""Run one script through the original (emulated) and the rebuild, then diff.

usage: compare.py <game-root> <script> <out-dir> [--rebuild PATH-TO-btb_headless_game_trace]

Writes out-dir/report.md, out-dir/original/, out-dir/rebuild/ and, for each
`mark` in the script, a side-by-side PNG (original | rebuild | difference).
Both frames are composed from the same installed BMPs; the original's comes
from its own DirectDraw calls, the rebuild's from its ordered draw list.
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from com import _copy, read_bmp  # noqa: E402

KEY = 0xF81F  # 0x00FF00FF magenta in RGB565


class Compositor:
    def __init__(self, root: Path):
        self.root = root
        self.cache = {}

    def bitmap(self, tag):
        if tag not in self.cache:
            path = self.root / tag
            self.cache[tag] = read_bmp(path.read_bytes()) if path.is_file() else None
        return self.cache[tag]

    def compose(self, draws, underlay=None):
        frame = np.zeros((480, 640), np.uint16)
        missing = []
        for d in draws:
            tag, srect, pos, keyed = d[4], d[5], d[6], d[7]
            clip = d[8] if len(d) > 8 else None
            if tag == "<capture>":
                continue
            if tag == "<replay-underlay>":
                # 00428E30 first redraws the frame 0042CFD0 captured.
                if underlay is not None:
                    frame[:] = underlay(d[0])
                continue
            if tag == "<activity-movie>":
                # The emulated Bink decodes no pixels (the original's movie
                # surface stays black), so only the movie's rectangle is compared.
                sl, st, sr, sb = srect
                frame[pos[1]:pos[1] + sb - st, pos[0]:pos[0] + sr - sl] = 0
                continue
            pix = self.bitmap(tag)
            if pix is None:
                missing.append(tag)
                continue
            sl, st, sr, sb = srect if srect else (0, 0, pix.shape[1], pix.shape[0])
            x, y = pos
            target = frame
            ox = oy = 0
            if clip:
                cl, ct, cr, cb = clip
                target = frame[ct:cb, cl:cr]
                ox, oy = cl, ct
            _copy(target, x - ox, y - oy, pix, sl, st, sr - sl, sb - st, KEY if keyed else None)
        return frame, missing


def to_rgb(pix):
    r = ((pix >> 11) & 31).astype(np.uint8) << 3
    g = ((pix >> 5) & 63).astype(np.uint8) << 2
    b = (pix & 31).astype(np.uint8) << 3
    return np.dstack([r, g, b])


def png_to_565(path):
    from PIL import Image
    rgb = np.asarray(Image.open(path).convert("RGB")).astype(np.uint16)
    return ((rgb[..., 0] >> 3) << 11) | ((rgb[..., 1] >> 2) << 5) | (rgb[..., 2] >> 3)


def side_by_side(a, b, path):
    from PIL import Image
    diff = np.zeros((480, 640, 3), np.uint8)
    diff[a != b] = (255, 0, 255)
    Image.fromarray(np.hstack([to_rgb(a), to_rgb(b), diff])).save(path)


def sound_list(trace):
    return [(s[0], s[2]) for s in trace["sounds"] if s[1] == "play"]


def main():
    p = argparse.ArgumentParser()
    p.add_argument("root", type=Path)
    p.add_argument("script", type=Path)
    p.add_argument("out", type=Path)
    p.add_argument("--rebuild", type=Path, default=HERE.parents[1] / "build/rel/btb_headless_game_trace")
    p.add_argument("--max-frames", type=int, default=200_000)
    p.add_argument("--reuse", action="store_true", help="score the traces already in <out> without re-running")
    p.add_argument("--rebuild-only", action="store_true",
                   help="keep the original trace in <out>; re-run only the rebuild")
    a = p.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    orig_dir, re_dir = a.out / "original", a.out / "rebuild"
    re_dir.mkdir(exist_ok=True)
    if not a.reuse and not a.rebuild_only:
        subprocess.run([sys.executable, str(HERE / "run.py"), str(a.root), "--frames", str(a.max_frames),
                        "--out", str(orig_dir), "--script", str(a.script), "--seconds", "1200"], check=False)
    if not a.reuse:
        import shutil
        shutil.rmtree(re_dir / "profiles", ignore_errors=True)  # every run starts with no saved players
        subprocess.run([str(a.rebuild), str(a.root), str(a.script), str(a.max_frames), str(re_dir / "trace.json"),
                        str(re_dir / "profiles")], check=False)
    orig = json.loads((orig_dir / "trace.json").read_text())
    reb = json.loads((re_dir / "trace.json").read_text())
    comp = Compositor(a.root)

    lines = [f"# Original vs rebuild: {a.script.name}", ""]
    for name, t in (("original", orig), ("rebuild", reb)):
        lines.append(f"- {name}: {t['frames']} frames, script finished: {t.get('script_done')}, "
                     f"error: {t.get('error') or 'none'}")
    lines.append("")

    # States visited, in order.
    so = [s[2] for s in orig["states"]]
    sr = [s[2] for s in reb["states"]]
    lines.append("## State sequence")
    lines.append(f"- original: {' '.join(f'{s:02X}' for s in so)}")
    lines.append(f"- rebuild:  {' '.join(f'{s:02X}' for s in sr)}")
    lines.append("- **match**" if so == sr else "- **DIFFERENT**")
    lines.append("")

    # Sounds, as ordered tags.
    o_s = [t for _, t in sound_list(orig)]
    r_s = [s[2] for s in reb["sounds"] if s[1] in ("play", "loop")]
    lines.append("## Sounds started")
    lines.append(f"- original ({len(o_s)}): {', '.join(o_s[:40])}")
    lines.append(f"- rebuild ({len(r_s)}): {', '.join(r_s[:40])}")
    def collapse(seq):
        out = []
        for tag in seq:
            if not out or out[-1] != tag:
                out.append(tag)
        return out
    if o_s == r_s:
        lines.append("- **match**")
    elif collapse(o_s) == collapse(r_s):
        lines.append("- **match** apart from how many times a sound repeats back to back "
                     "(timing of the scripted input, not game logic)")
    else:
        k = next((i for i, (x, y) in enumerate(zip(o_s, r_s)) if x != y), min(len(o_s), len(r_s)))
        lines.append(f"- **DIFFERENT** from #{k}: original {o_s[k:k + 4]} vs rebuild {r_s[k:k + 4]}")
    lines.append("")

    # Screens at each mark.
    lines.append("## Screens at marks")
    lines.append("| mark | differing pixels | missing bitmaps | image |")
    lines.append("|---|---:|---|---|")
    draws_by_frame = {}
    for d in reb["draws"]:
        draws_by_frame.setdefault(d[0], []).append(d)
    marks_o = {m[0]: i for i, m in enumerate(orig["marks"])}
    captures = sorted(d[0] for d in reb["draws"] if d[1] == "capture")
    # The software cursor goes on after the game frame, so it is never
    # part of what 0042CFD0 captures.
    drawn = sorted(f for f, ds in draws_by_frame.items()
                   if any(d[1] not in ("flip", "capture", "cursor") for d in ds))

    def underlay(at):
        # The presented frame at the latest capture before `at`: when the
        # capture frame drew nothing it still shows the previous frame.
        earlier = [f for f in captures if f <= at]
        if not earlier:
            return np.zeros((480, 640), np.uint16)
        shown = [f for f in drawn if f <= earlier[-1]]
        if not shown:
            return np.zeros((480, 640), np.uint16)
        source = [d for d in draws_by_frame[shown[-1]] if d[1] not in ("flip", "cursor")]
        if any(d[4] == "<replay-underlay>" for d in source) and shown[-1] >= at:
            return np.zeros((480, 640), np.uint16)
        return comp.compose(source, underlay)[0]
    for label, frame, _ms in reb["marks"]:
        if label not in marks_o:
            lines.append(f"| {label} | original never reached it | | |")
            continue
        i = marks_o[label]
        o_png = orig_dir / f"mark{i:02d}-{label}.png"
        draws = [d for d in draws_by_frame.get(frame, []) if d[1] != "flip"]
        r_pix, missing = comp.compose(draws, underlay)
        o_pix = png_to_565(o_png) if o_png.exists() else np.zeros((480, 640), np.uint16)
        diff = int(np.count_nonzero(o_pix != r_pix))
        img = a.out / f"{i:02d}-{label}.png"
        side_by_side(o_pix, r_pix, img)
        lines.append(f"| {label} | {diff} ({diff / 3072:.1f}%) | {', '.join(sorted(set(missing))) or '-'} | {img.name} |")
    (a.out / "report.md").write_text("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
