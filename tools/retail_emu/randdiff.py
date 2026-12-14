#!/usr/bin/env python3
"""Compare rand() consumption between an original and a rebuild trace.

usage: randdiff.py <compare-out-dir>

For every visit of an outer state, lists the frames that drew rand() and how
many draws each made (the original also names the calling function), then
reports the first visit where the two sides diverge.
"""
from __future__ import annotations

import json
import sys
from collections import Counter
from pathlib import Path

MUL, INC, MASK = 0x343FD, 0x269EC3, 0xFFFFFFFF


def steps(before: int, after: int, limit: int = 100_000) -> int:
    s = before
    for n in range(1, limit + 1):
        s = (s * MUL + INC) & MASK
        if s == after:
            return n
    return -1


def visits(trace):
    """[(state, first_frame, last_frame)] in order."""
    st = trace["states"]
    out = []
    for i, (frame, _ms, state) in enumerate(st):
        end = st[i + 1][0] - 1 if i + 1 < len(st) else 10**9
        out.append((state, frame, end))
    return out


def per_frame_original(trace):
    calls = {}
    for frame, caller in trace.get("rand", []):
        calls.setdefault(frame, []).append(caller)
    return {f: (len(c), Counter(f"{x:08X}" for x in c)) for f, c in calls.items()}


def per_frame_rebuild(trace):
    return {f: (steps(b, a), None) for f, b, a in trace.get("rand", [])}


def grouped(trace, per_frame):
    out = []
    for state, lo, hi in visits(trace):
        frames = sorted(f for f in per_frame if lo <= f <= hi)
        out.append((state, [(f - lo, *per_frame[f]) for f in frames]))
    return out


def main():
    d = Path(sys.argv[1])
    o = json.loads((d / "original/trace.json").read_text())
    r = json.loads((d / "rebuild/trace.json").read_text())
    go = grouped(o, per_frame_original(o))
    gr = grouped(r, per_frame_rebuild(r))
    for (so, fo), (sr, fr) in zip(go, gr):
        to, tr = sum(x[1] for x in fo), sum(x[1] for x in fr)
        flag = "" if to == tr else "   <-- differs"
        print(f"state {so:02X}/{sr:02X}: original {to} draws in {len(fo)} frames, rebuild {tr} in {len(fr)}{flag}")
        if flag:
            print("  original:", [(off, n, dict(c)) for off, n, c in fo][:12])
            print("  rebuild: ", [(off, n) for off, n, _ in fr][:12])


if __name__ == "__main__":
    main()
