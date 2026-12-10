"""Shared state-driven input scripts for the original and the rebuild.

A script is a list of lines; both tools/retail_emu and
btb_headless_game_trace interpret the same text:

    wait_state <n>     block until the 68-state dispatcher reaches state n
    wait <ms>          block for a virtual-time interval
    frames <n>         block for n game frames (where movie pacing makes
                       the two clocks quantize differently)
    move <x> <y>       put the cursor at (x, y)
    click              press the left button, release it on the next frame
    key <vk>           tap a virtual key (down this frame, up next frame)
    hold <vk>          press a virtual key and keep it down
    release <vk>       let a held key go
    char <code>        type one character (name entry)
    mark <label>       record a comparison point (the current screen)

Waiting on states instead of frame numbers keeps both games in step even
though movies and spin-waits make their frame counts differ.
"""
from __future__ import annotations

from dataclasses import dataclass, field

STATE_GLOBAL = 0x0044DE14
CURSOR_X, CURSOR_Y = 0x004FBD24, 0x004FBD30

# DirectInput DIK codes for the virtual keys scripts use.
VK_TO_DIK = {0x0D: 0x1C, 0x1B: 0x01, 0x20: 0x39, 0x25: 0xCB, 0x26: 0xC8, 0x27: 0xCD, 0x28: 0xD0, 0x08: 0x0E}
for _c in range(26):
    VK_TO_DIK[0x41 + _c] = [0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
                            0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C][_c]


def parse(text: str) -> list[list[str]]:
    steps = []
    for line in text.splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            steps.append(line.split())
    return steps


@dataclass
class Runner:
    steps: list
    index: int = 0
    wait_until: int | None = None
    target: tuple | None = None
    release: list = field(default_factory=list)
    marks: list = field(default_factory=list)
    timeout_ms: int = 120_000
    blocked_since: int | None = None

    def __call__(self, emu, frame):
        uc_state = emu.read_u32(STATE_GLOBAL)
        emu.trace.states.append((frame, emu.clock_ms, uc_state)) if not emu.trace.states or \
            emu.trace.states[-1][2] != uc_state else None
        # Finish last frame's presses.
        for kind, value in self.release:
            if kind == "mouse":
                emu.mouse[3] = 0
            else:
                emu.keyboard[value] = 0
        self.release.clear()
        # Keep steering the cursor toward the scripted target.
        if self.target is not None:
            x, y = emu.read_u32(CURSOR_X), emu.read_u32(CURSOR_Y)
            dx, dy = self.target[0] - x, self.target[1] - y
            emu.mouse[0], emu.mouse[1] = dx, dy
            if dx == 0 and dy == 0:
                self.target = None
        while self.index < len(self.steps):
            step = self.steps[self.index]
            op = step[0]
            if op == "wait_state":
                if uc_state != int(step[1]):
                    self._blocked(emu, step)
                    return
            elif op == "wait":
                if self.wait_until is None:
                    self.wait_until = emu.clock_ms + int(step[1])
                if emu.clock_ms < self.wait_until:
                    return
                self.wait_until = None
            elif op == "frames":
                if self.wait_until is None:
                    self.wait_until = frame + int(step[1])
                if frame < self.wait_until:
                    return
                self.wait_until = None
            elif op == "move":
                self.target = (int(step[1]), int(step[2]))
                x, y = emu.read_u32(CURSOR_X), emu.read_u32(CURSOR_Y)
                emu.mouse[0], emu.mouse[1] = self.target[0] - x, self.target[1] - y
                self.index += 1
                return  # moving takes effect on this frame's poll
            elif op == "click":
                if self.target is not None:
                    return  # wait until the cursor has arrived
                emu.mouse[3] = 1
                self.release.append(("mouse", 0))
                self.index += 1
                return
            elif op == "key":
                dik = VK_TO_DIK[int(step[1], 0)]
                emu.keyboard[dik] = 0x80
                self.release.append(("key", dik))
                self.index += 1
                return
            elif op in ("hold", "release"):
                emu.keyboard[VK_TO_DIK[int(step[1], 0)]] = 0x80 if op == "hold" else 0
                self.index += 1
                return
            elif op == "char":
                dik = VK_TO_DIK[ord(step[1].upper()) if len(step[1]) == 1 else int(step[1], 0)]
                emu.keyboard[dik] = 0x80
                self.release.append(("key", dik))
                self.index += 1
                return
            elif op == "mark":
                self.marks.append((step[1], frame, emu.clock_ms))
                emu.trace.marks.append((step[1], frame, emu.clock_ms, getattr(emu.providers.com, "presented", None)))
            else:
                raise ValueError(f"unknown script op {op}")
            self.blocked_since = None
            self.index += 1

    def _blocked(self, emu, step):
        if self.blocked_since is None:
            self.blocked_since = emu.clock_ms
        elif emu.clock_ms - self.blocked_since > self.timeout_ms:
            raise RuntimeError(f"script step {self.index} {' '.join(step)} timed out "
                               f"(state {emu.read_u32(STATE_GLOBAL)})")

    @property
    def done(self):
        return self.index >= len(self.steps)


def idle(emu, frame):
    pass


SCRIPTS = {"idle": idle}
