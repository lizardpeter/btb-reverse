#!/usr/bin/env python3
"""Boot the retail game headlessly and write a draw/sound/movie trace.

usage: run.py <game-root> --frames N [--out DIR] [--png-every K] [--script NAME]
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import btb_emu  # noqa: E402
import scripts  # noqa: E402


def save_png(pix, path: Path):
    import numpy as np
    from PIL import Image
    r = ((pix >> 11) & 31).astype(np.uint8) << 3
    g = ((pix >> 5) & 63).astype(np.uint8) << 2
    b = (pix & 31).astype(np.uint8) << 3
    Image.fromarray(np.dstack([r, g, b])).save(path)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("root", type=Path)
    p.add_argument("--frames", type=int, default=300)
    p.add_argument("--out", type=Path, default=Path("retail-trace"))
    p.add_argument("--png-every", type=int, default=0)
    p.add_argument("--script", default="idle", help="built-in name or a script file")
    p.add_argument("--tail-ms", type=int, default=2000, help="keep running after the script ends")
    p.add_argument("--verbose", action="store_true")
    p.add_argument("--seconds", type=float, default=600)
    p.add_argument("--watch", default="", help="comma-separated u32 globals (hex) logged when they change")
    a = p.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    emu = btb_emu.Emulator(a.root, verbose=a.verbose)
    if a.script in scripts.SCRIPTS:
        script = scripts.SCRIPTS[a.script]
    else:
        script = scripts.Runner(scripts.parse(Path(a.script).read_text()))
    shots = {}
    finished_at = [None]
    watch = [int(x, 16) for x in a.watch.split(",") if x]
    watched, last = [], {}

    def on_frame(e, frame):
        for addr in watch:
            value = e.read_u32(addr)
            if last.get(addr) != value:
                last[addr] = value
                watched.append([frame, f"{addr:08X}", value])
        script(e, frame)
        if getattr(script, "done", False):
            if finished_at[0] is None:
                finished_at[0] = e.clock_ms
            elif e.clock_ms - finished_at[0] >= a.tail_ms:
                e.max_frames = frame - 1
        presented = getattr(e.providers.com, "presented", None)
        if a.png_every and presented is not None and frame % a.png_every == 0:
            shots[frame] = presented.copy()

    error = None
    try:
        trace = emu.run(a.frames, on_frame, seconds=a.seconds)
    except Exception as exc:  # keep the partial trace for diagnosis
        trace, error = emu.trace, f"{type(exc).__name__}: {exc}"
    for frame, pix in shots.items():
        save_png(pix, a.out / f"frame{frame:05d}.png")
    for i, (label, frame, ms, pix) in enumerate(trace.marks):
        if pix is not None:
            save_png(pix, a.out / f"mark{i:02d}-{label}.png")
    data = {
        "frames": trace.frames,
        "error": error,
        "draws": [[d.frame, d.api, d.dst, d.src, d.src_tag, d.src_rect, d.dst_rect, d.flags] for d in trace.draws],
        "sounds": trace.sounds,
        "movies": trace.movies,
        "files": trace.files,
        "log": trace.log,
        "states": trace.states,
        "clock": trace.clock,
        "rand": trace.rand,
        "watch": watched,
        "marks": [[label, frame, ms] for label, frame, ms, _ in trace.marks],
        "script_done": getattr(script, "done", None),
    }
    (a.out / "trace.json").write_text(json.dumps(data))
    print(f"frames={trace.frames} draws={len(trace.draws)} sounds={len(trace.sounds)} "
          f"movies={len(trace.movies)} files={len(trace.files)} error={error}")
    return 1 if error else 0


if __name__ == "__main__":
    sys.exit(main())
