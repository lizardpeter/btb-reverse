#!/usr/bin/env python3
"""Run the unmodified retail Bob Builds a Park executable headlessly.

The SHA-verified PE32 runs instruction-for-instruction in Unicorn. Only the
operating system boundary is replaced: every Win32/DirectX/Bink import is a
small, deterministic provider that records what the game asked for (blits,
sounds, movies, file reads). Nothing in src/ or runtime/ is used, so the trace
is an independent reference for the reconstruction.

The game files are never bundled: pass the installed/CD root on the command
line (the folder that contains Exe/, Data/ and loaddata/).
"""
from __future__ import annotations

import hashlib
import os
import struct
import sys
from dataclasses import dataclass, field
from pathlib import Path

from unicorn import (UC_ARCH_X86, UC_HOOK_CODE, UC_HOOK_MEM_INVALID, UC_MODE_32,
                     UC_PROT_ALL, Uc, UcError)
from unicorn.x86_const import (UC_X86_REG_CS, UC_X86_REG_DS, UC_X86_REG_EAX,
                               UC_X86_REG_EBP, UC_X86_REG_EBX, UC_X86_REG_ECX,
                               UC_X86_REG_EDI, UC_X86_REG_EDX, UC_X86_REG_EFLAGS,
                               UC_X86_REG_EIP, UC_X86_REG_ES, UC_X86_REG_ESI,
                               UC_X86_REG_ESP, UC_X86_REG_FS, UC_X86_REG_GDTR,
                               UC_X86_REG_GS, UC_X86_REG_SS)

RETAIL_SHA256 = "c6e35972af53e972382f095ac3eaf13e00efbe1573a0fbfeccd39c2eff388b05"
EXE_RELATIVE = "Exe/Bob the Builder - Bob Builds a Park.exe"
CD_DRIVE = "D"
CD_LABEL = "BTB-BBP"
# A full install: the installer copies Exe\ (exe, error.txt, tune.wav) and
# the CD's data folders into one directory, which the game's cwd-relative
# paths (e.g. the pregame walkthrough reader) depend on.
INSTALL_DIR = "C:\\BTB"

# Guest address map (the image itself occupies 0x00400000..).
STACK_BASE, STACK_SIZE = 0x00100000, 0x00100000
GDT_BASE = 0x00080000
TEB_BASE = 0x7FFDE000
PEB_BASE = 0x7FFDF000
THUNK_BASE, THUNK_SIZE = 0x70000000, 0x00100000
HEAP_BASE, HEAP_SIZE = 0x10000000, 0x20000000
VIRT_BASE, VIRT_SIZE = 0x30000000, 0x10000000
EXIT_ADDR = THUNK_BASE + THUNK_SIZE - 16

RUN_ACTIVE_GAME_FRAME = 0x00402440
CRT_RAND = 0x0042FFC4          # rand(); its state is the global below
CRT_RAND_STATE = 0x00447558


class GuestExit(Exception):
    def __init__(self, code: int):
        super().__init__(f"guest exited with code {code}")
        self.code = code


class Unimplemented(Exception):
    pass


@dataclass
class Jump:
    target: int
    esp: int


@dataclass
class Surface:
    ident: int
    width: int = 640
    height: int = 480
    primary: bool = False
    tag: str = ""
    color_key: int | None = None
    pixels_addr: int = 0
    pitch: int = 0


@dataclass
class Draw:
    frame: int
    api: str
    dst: int
    src: int
    src_tag: str
    src_rect: tuple | None
    dst_rect: tuple | None
    flags: int


@dataclass
class Trace:
    frames: int = 0
    draws: list = field(default_factory=list)
    sounds: list = field(default_factory=list)
    movies: list = field(default_factory=list)
    files: list = field(default_factory=list)
    log: list = field(default_factory=list)
    states: list = field(default_factory=list)   # (frame, ms, state) on change
    marks: list = field(default_factory=list)    # (label, frame, ms, pixels)
    clock: list = field(default_factory=list)    # ms at the start of each frame
    rand: list = field(default_factory=list)     # (frame, caller) per rand() call


class Emulator:
    def __init__(self, root: Path, *, verbose: bool = False):
        self.root = root
        self.verbose = verbose
        exe = self.resolve_host(EXE_RELATIVE)
        if exe is None:
            raise FileNotFoundError(f"{EXE_RELATIVE} not found under {root}")
        self.raw = exe.read_bytes()
        if hashlib.sha256(self.raw).hexdigest() != RETAIL_SHA256:
            raise ValueError("unexpected executable SHA-256; only the verified retail build is supported")
        self.uc = Uc(UC_ARCH_X86, UC_MODE_32)
        self.trace = Trace()
        self.thunks: dict[int, tuple[str, callable]] = {}
        self.next_thunk = THUNK_BASE
        self.heap_next = HEAP_BASE
        self.heap_sizes: dict[int, int] = {}
        self.free_lists: dict[int, list[int]] = {}
        self.virt_next = VIRT_BASE
        self.handles: dict[int, object] = {}
        self.next_handle = 0x1000
        self.last_error = 0
        self.clock_ms = 100_000
        self.cwd = INSTALL_DIR
        self.surfaces: dict[int, Surface] = {}
        self.dcs: dict[int, dict] = {}
        self.frame = 0
        self.max_frames = 0
        self.input_script = None
        self.mouse = [0, 0, 0, 0]  # dx, dy, dz, buttons bitmask
        self.keyboard = bytearray(256)
        self.wndproc = 0
        self.hwnd = 0
        self.messages: list[tuple[int, int, int]] = []
        self.vtables: dict[str, int] = {}
        self.last_mmio_path = ""
        self.recent: list[str] = []
        self.buffer_sources: dict[int, str] = {}
        self._load_image()
        self._setup_segments()
        self._bind_imports()
        self.uc.hook_add(UC_HOOK_CODE, self._on_thunk, begin=THUNK_BASE, end=THUNK_BASE + THUNK_SIZE - 1)
        self.uc.hook_add(UC_HOOK_CODE, self._on_frame, begin=RUN_ACTIVE_GAME_FRAME, end=RUN_ACTIVE_GAME_FRAME)
        self.uc.hook_add(UC_HOOK_CODE, self._on_rand, begin=CRT_RAND, end=CRT_RAND)

    # ------------------------------------------------------------------ host fs
    def resolve_host(self, guest: str) -> Path | None:
        """Case-insensitive lookup of a guest path inside the game root.

        D: is the CD (the root itself). C:\\BTB is the installed copy: the
        CD's Exe\\ folder merged over the CD root."""
        text = guest.replace("\\", "/")
        install = INSTALL_DIR.replace("\\", "/").lower() + "/"
        if text.lower().startswith(install) or text.lower() == install[:-1]:
            rest = text[len(install):]
            return self.resolve_host(f"{CD_DRIVE}:/Exe/{rest}") or self.resolve_host(f"{CD_DRIVE}:/{rest}")
        if len(text) >= 2 and text[1] == ":":
            if text[0].upper() != CD_DRIVE:
                return None
            text = text[2:]
        parts = [p for p in text.split("/") if p not in ("", ".")]
        node = self.root
        for part in parts:
            if part == "..":
                node = node.parent if node != self.root else node
                continue
            exact = node / part
            if exact.exists():
                node = exact
                continue
            if not node.is_dir():
                return None
            lower = part.lower()
            match = next((c for c in node.iterdir() if c.name.lower() == lower), None)
            if match is None:
                return None
            node = match
        return node

    def absolute_guest(self, path: str) -> str:
        if len(path) >= 2 and path[1] == ":":
            return path
        if path.startswith("\\"):
            return f"{CD_DRIVE}:{path}"
        return self.cwd.rstrip("\\") + "\\" + path

    def relative_tag(self, guest: str) -> str:
        host = self.resolve_host(self.absolute_guest(guest))
        if host is None:
            return guest.replace("\\", "/")
        tag = host.relative_to(self.root).as_posix()
        # Exe\ files are the install folder's own: name them like the CD root.
        return tag[4:] if tag.lower().startswith("exe/") and tag.count("/") == 1 else tag

    # ------------------------------------------------------------------ memory
    def _load_image(self):
        raw = self.raw
        pe = struct.unpack_from("<I", raw, 60)[0]
        nsec, optsize = struct.unpack_from("<HH", raw, pe + 6)[0], struct.unpack_from("<H", raw, pe + 20)[0]
        nsec = struct.unpack_from("<H", raw, pe + 6)[0]
        self.image_base = struct.unpack_from("<I", raw, pe + 52)[0]
        self.image_size = struct.unpack_from("<I", raw, pe + 80)[0]
        self.entry = self.image_base + struct.unpack_from("<I", raw, pe + 40)[0]
        self.import_dir = struct.unpack_from("<II", raw, pe + 24 + 104)
        self.resource_dir = struct.unpack_from("<II", raw, pe + 24 + 112)
        uc = self.uc
        uc.mem_map(self.image_base, (self.image_size + 0xFFF) & ~0xFFF, UC_PROT_ALL)
        headers = struct.unpack_from("<I", raw, pe + 84)[0]
        uc.mem_write(self.image_base, raw[:headers])
        for i in range(nsec):
            at = pe + 24 + optsize + 40 * i
            vsize, va, rawsize, rawptr = struct.unpack_from("<IIII", raw, at + 8)
            if rawsize:
                uc.mem_write(self.image_base + va, raw[rawptr:rawptr + min(rawsize, max(vsize, rawsize))])
        for base, size in ((STACK_BASE, STACK_SIZE), (THUNK_BASE, THUNK_SIZE), (HEAP_BASE, HEAP_SIZE),
                           (VIRT_BASE, VIRT_SIZE), (GDT_BASE, 0x1000), (TEB_BASE, 0x2000)):
            uc.mem_map(base, size, UC_PROT_ALL)
        # Every thunk byte is RET so an un-hooked jump still fails loudly via log.
        uc.mem_write(THUNK_BASE, b"\xC3" * THUNK_SIZE)

    def _setup_segments(self):
        uc = self.uc

        def descriptor(base, limit, access, flags=0xC):
            return struct.pack("<HHBBBB", limit & 0xFFFF, base & 0xFFFF, (base >> 16) & 0xFF,
                               access, ((flags << 4) | ((limit >> 16) & 0xF)), (base >> 24) & 0xFF)

        gdt = b"\0" * 8
        gdt += descriptor(0, 0xFFFFF, 0x9A)          # 0x08 code
        gdt += descriptor(0, 0xFFFFF, 0x92)          # 0x10 data
        gdt += descriptor(TEB_BASE, 0xFFF, 0x92, 0x4)  # 0x18 fs (TEB)
        gdt += descriptor(0, 0xFFFFF, 0x96)          # 0x20 stack data (ring 0)
        uc.mem_write(GDT_BASE, gdt)
        uc.reg_write(UC_X86_REG_GDTR, (0, GDT_BASE, len(gdt) - 1, 0))
        uc.reg_write(UC_X86_REG_CS, 0x08)
        uc.reg_write(UC_X86_REG_SS, 0x10)
        for reg in (UC_X86_REG_DS, UC_X86_REG_ES, UC_X86_REG_GS):
            uc.reg_write(reg, 0x10)
        uc.reg_write(UC_X86_REG_FS, 0x18)
        teb = bytearray(0x1000)
        struct.pack_into("<I", teb, 0x00, 0xFFFFFFFF)        # SEH chain end
        struct.pack_into("<I", teb, 0x04, STACK_BASE + STACK_SIZE)
        struct.pack_into("<I", teb, 0x08, STACK_BASE)
        struct.pack_into("<I", teb, 0x18, TEB_BASE)
        struct.pack_into("<I", teb, 0x20, 0x100)              # process id
        struct.pack_into("<I", teb, 0x24, 0x104)              # thread id
        struct.pack_into("<I", teb, 0x30, PEB_BASE)
        uc.mem_write(TEB_BASE, bytes(teb))
        peb = bytearray(0x1000)
        struct.pack_into("<I", peb, 0x08, self.image_base)
        uc.mem_write(PEB_BASE, bytes(peb))

    # ------------------------------------------------------------------ thunks
    def thunk(self, name: str, fn) -> int:
        addr = self.next_thunk
        self.next_thunk += 16
        self.thunks[addr] = (name, fn)
        return addr

    def _bind_imports(self):
        import providers  # noqa: local module
        self.providers = providers.Providers(self)
        raw, base = self.raw, self.image_base
        rva = self.import_dir[0]
        uc = self.uc
        while True:
            desc = bytes(uc.mem_read(base + rva, 20))
            oft, _, _, name_rva, ft = struct.unpack("<IIIII", desc)
            if not name_rva:
                break
            dll = self.cstr(base + name_rva).lower()
            lookup = oft or ft
            i = 0
            while True:
                entry = struct.unpack("<I", bytes(uc.mem_read(base + lookup + 4 * i, 4)))[0]
                if not entry:
                    break
                if entry & 0x80000000:
                    sym = f"#{entry & 0xFFFF}"
                else:
                    sym = self.cstr(base + entry + 2)
                addr = self.thunk(f"{dll}!{sym}", self.providers.lookup(dll, sym))
                uc.mem_write(base + ft + 4 * i, struct.pack("<I", addr))
                i += 1
            rva += 20

    def make_vtable(self, interface: str, methods: list[str], impl) -> int:
        if interface in self.vtables:
            return self.vtables[interface]
        table = self.alloc(4 * len(methods))
        for i, method in enumerate(methods):
            fn = getattr(impl, f"{interface}_{method}", None)
            addr = self.thunk(f"{interface}::{method}", fn)
            self.write_u32(table + 4 * i, addr)
        self.vtables[interface] = table
        return table

    def new_object(self, interface: str, methods: list[str], impl, extra: int = 64) -> int:
        obj = self.alloc(4 + extra)
        self.write_u32(obj, self.make_vtable(interface, methods, impl))
        return obj

    def _on_thunk(self, uc, address, size, _):
        if address == EXIT_ADDR:
            uc.emu_stop()
            return
        entry = self.thunks.get(address)
        if entry is None:
            raise Unimplemented(f"jump into unbound thunk {address:#x}")
        name, fn = entry
        self.recent = (self.recent + [name])[-12:]
        esp = uc.reg_read(UC_X86_REG_ESP)
        ret = self.read_u32(esp)
        if fn is None:
            self.trace.log.append(f"UNIMPLEMENTED {name} from {ret:#x}")
            self.fatal = Unimplemented(f"{name} (called from {ret:#010x})")
            uc.emu_stop()
            return
        result = fn(self, esp + 4)
        if isinstance(result, Jump):
            # Tail-call into guest code (e.g. DispatchMessage -> WndProc).
            uc.reg_write(UC_X86_REG_ESP, result.esp)
            uc.reg_write(UC_X86_REG_EIP, result.target)
            return
        value, pop = result if isinstance(result, tuple) else (result, None)
        if pop is None:
            pop = getattr(fn, "stdcall_args", 0)
        if self.verbose:
            print(f"[{self.frame}] {name} -> {value if value is None else hex(value & 0xFFFFFFFF)}", file=sys.stderr)
        if value is not None:
            uc.reg_write(UC_X86_REG_EAX, value & 0xFFFFFFFF)
        uc.reg_write(UC_X86_REG_ESP, esp + 4 + 4 * pop)
        uc.reg_write(UC_X86_REG_EIP, ret)

    def _on_frame(self, uc, address, size, _):
        self.frame += 1
        self.trace.frames = self.frame
        self.clock_ms += 10
        self.trace.clock.append(self.clock_ms)
        if self.input_script is not None:
            self.input_script(self, self.frame)
        if self.max_frames and self.frame > self.max_frames:
            uc.emu_stop()

    def _on_rand(self, uc, address, size, _):
        esp = uc.reg_read(UC_X86_REG_ESP)
        self.trace.rand.append((self.frame, self.read_u32(esp)))

    # ------------------------------------------------------------------ helpers
    def read_u32(self, addr: int) -> int:
        return struct.unpack("<I", bytes(self.uc.mem_read(addr, 4)))[0]

    def write_u32(self, addr: int, value: int):
        self.uc.mem_write(addr, struct.pack("<I", value & 0xFFFFFFFF))

    def arg(self, argp: int, index: int) -> int:
        return self.read_u32(argp + 4 * index)

    def cstr(self, addr: int, limit: int = 4096) -> str:
        if not addr:
            return ""
        out = bytearray()
        while len(out) < limit:
            chunk = bytes(self.uc.mem_read(addr + len(out), 64))
            end = chunk.find(b"\0")
            if end >= 0:
                out += chunk[:end]
                break
            out += chunk
        return out.decode("latin-1")

    def wstr(self, addr: int, limit: int = 4096) -> str:
        out = []
        while addr and len(out) < limit:
            ch = struct.unpack("<H", bytes(self.uc.mem_read(addr + 2 * len(out), 2)))[0]
            if not ch:
                break
            out.append(chr(ch))
        return "".join(out)

    def free(self, addr: int):
        size = self.heap_sizes.pop(addr, None)
        if size is not None:
            self.free_lists.setdefault(size, []).append(addr)

    def alloc(self, size: int, zero: bool = True) -> int:
        size = max(16, (size + 15) & ~15)
        bucket = self.free_lists.get(size)
        if bucket:
            addr = bucket.pop()
            self.heap_sizes[addr] = size
            if zero:
                self.uc.mem_write(addr, b"\0" * size)
            return addr
        addr = self.heap_next + 16
        self.heap_next = addr + size
        if self.heap_next >= HEAP_BASE + HEAP_SIZE:
            raise MemoryError("guest heap exhausted")
        self.heap_sizes[addr] = size
        if zero:
            self.uc.mem_write(addr, b"\0" * size)
        return addr

    def new_handle(self, value) -> int:
        h = self.next_handle
        self.next_handle += 4
        self.handles[h] = value
        return h

    def describe(self) -> str:
        uc = self.uc
        names = ["EAX", "EBX", "ECX", "EDX", "ESI", "EDI", "EBP", "ESP", "EIP"]
        regs = [UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_ESI,
                UC_X86_REG_EDI, UC_X86_REG_EBP, UC_X86_REG_ESP, UC_X86_REG_EIP]
        lines = [" ".join(f"{n}={uc.reg_read(r):08x}" for n, r in zip(names, regs))]
        try:
            from capstone import CS_ARCH_X86, CS_MODE_32, Cs
            eip = uc.reg_read(UC_X86_REG_EIP)
            code = bytes(uc.mem_read(eip, 32))
            for ins in list(Cs(CS_ARCH_X86, CS_MODE_32).disasm(code, eip))[:3]:
                lines.append(f"  {ins.address:08x} {ins.mnemonic} {ins.op_str}")
            esp = uc.reg_read(UC_X86_REG_ESP)
            lines.append("  stack: " + " ".join(f"{self.read_u32(esp + 4 * i):08x}" for i in range(8)))
        except Exception as exc:  # diagnostics only
            lines.append(f"  (no disassembly: {exc})")
        return "\n".join(lines)

    # ------------------------------------------------------------------ run
    def run(self, max_frames: int, input_script=None, instruction_budget: int = 0,
            seconds: float = 0) -> Trace:
        self.max_frames = max_frames
        self.input_script = input_script
        self.fatal = None
        uc = self.uc
        esp = STACK_BASE + STACK_SIZE - 0x100
        self.write_u32(esp, EXIT_ADDR)
        uc.reg_write(UC_X86_REG_ESP, esp)
        uc.reg_write(UC_X86_REG_EBP, 0)
        uc.reg_write(UC_X86_REG_EFLAGS, 0x202)
        for reg in (UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_ESI, UC_X86_REG_EDI):
            uc.reg_write(reg, 0)
        try:
            uc.emu_start(self.entry, EXIT_ADDR, timeout=int(seconds * 1_000_000), count=instruction_budget)
            if seconds and uc.reg_read(UC_X86_REG_EIP) != EXIT_ADDR and not self.fatal and \
                    not (self.max_frames and self.frame > self.max_frames):
                raise RuntimeError(f"watchdog: no exit after {seconds}s at frame {self.frame}\n{self.describe()}\n"
                                   + "recent imports: " + ", ".join(self.recent))
        except GuestExit as done:
            self.trace.log.append(f"exit {done.code}")
        except UcError as err:
            eip = uc.reg_read(UC_X86_REG_EIP)
            raise RuntimeError(f"emulation fault at {eip:#010x} (frame {self.frame}): {err}\n{self.describe()}") from err
        if self.fatal:
            raise self.fatal
        return self.trace
