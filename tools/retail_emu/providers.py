"""Deterministic Win32/DirectX/Bink providers for btb_emu.

Each provider receives (emu, argp) where argp points at the first stack
argument, and returns the EAX value. `stdcall(n)` records how many argument
words the callee pops; cdecl providers pop nothing. Providers never execute
host code on behalf of the game beyond what the import itself promises.
"""
from __future__ import annotations

import datetime
import struct
import time

import com
from btb_emu import (CD_DRIVE, CD_LABEL, EXE_RELATIVE, INSTALL_DIR, GuestExit, HEAP_BASE, Jump,
                     VIRT_BASE, VIRT_SIZE)

WM_SIZE, WM_ACTIVATE, WM_QUIT = 0x0005, 0x0006, 0x0012

from scripts import VK_TO_DIK  # noqa: E402  (US keyboard layout)
DIK_TO_VK = {dik: vk for vk, dik in VK_TO_DIK.items()}


def stdcall(n):
    def wrap(fn):
        fn.stdcall_args = n
        return fn
    return wrap


def ret(value, n):
    """Provider that returns a constant and pops n argument words."""
    @stdcall(n)
    def fn(emu, argp):
        return value
    return fn


INVALID_HANDLE = 0xFFFFFFFF
# The retail installer's only key: the full-install folder.
REGISTRY = {
    "HKLM\\Software\\BBC Multimedia\\Bob the Builder - Bob Builds a Park\\1.0.0\\Install Path": INSTALL_DIR,
}
GENERIC_WRITE = 0x40000000


class FileHandle:
    def __init__(self, host, data: bytearray, writable: bool, tag: str):
        self.host = host
        self.data = data
        self.pos = 0
        self.writable = writable
        self.tag = tag
        self.dirty = False


class Providers:
    def __init__(self, emu):
        self.emu = emu
        self.com = com.Com(emu)
        self.table = {}
        for owner in (self, self.com, self.com.gdi, self.com.bink, self.com.mmio):
            for name in dir(owner):
                if "__" in name and not name.startswith("_"):
                    dll, sym = name.split("__", 1)
                    self.table[(dll, sym)] = getattr(owner, name)
        self.command_line = emu.alloc(256)
        emu.uc.mem_write(self.command_line, f'"{INSTALL_DIR}\\Bob the Builder - Bob Builds a Park.exe"\0'.encode())
        env = b"PATH=C:\\WINDOWS\0\0"
        self.env_a = emu.alloc(len(env))
        emu.uc.mem_write(self.env_a, env)
        self.env_w = emu.alloc(len(env) * 2)
        emu.uc.mem_write(self.env_w, env.decode().encode("utf-16-le"))
        self.saved_files = {}
        self.reg_keys = {}

    def lookup(self, dll: str, sym: str):
        dll = dll.replace(".dll", "")
        fn = self.table.get((dll, sym))
        if fn is None and sym.startswith("#"):
            fn = self.table.get((dll, "ord" + sym[1:]))
        if fn is None and sym.startswith("_") and "@" in sym:
            fn = self.table.get((dll, sym[1:sym.index("@")]))
        return fn

    # ================================================================ KERNEL32
    kernel32__GetVersion = staticmethod(ret(0x0A280105, 0))  # Windows XP
    kernel32__GetCommandLineA = None

    @stdcall(0)
    def kernel32__GetCommandLineA(self, emu, argp):  # noqa: F811
        return self.command_line

    @stdcall(1)
    def kernel32__GetVersionExA(self, emu, argp):
        info = emu.arg(argp, 0)
        size = emu.read_u32(info)
        data = struct.pack("<IIIII", size, 5, 1, 2600, 2)
        emu.uc.mem_write(info, data + b"\0" * max(0, size - len(data)))
        return 1

    @stdcall(1)
    def kernel32__GetStartupInfoA(self, emu, argp):
        info = emu.arg(argp, 0)
        emu.uc.mem_write(info, struct.pack("<I", 68) + b"\0" * 64)
        return None

    @stdcall(1)
    def kernel32__GetModuleHandleA(self, emu, argp):
        name = emu.cstr(emu.arg(argp, 0))
        if not name:
            return emu.image_base
        return 0x77E00000 if name.lower().startswith("kernel32") else 0

    @stdcall(3)
    def kernel32__HeapCreate(self, emu, argp):
        return 0x00140000

    @stdcall(1)
    def kernel32__HeapDestroy(self, emu, argp):
        return 1

    @stdcall(3)
    def kernel32__HeapAlloc(self, emu, argp):
        flags, size = emu.arg(argp, 1), emu.arg(argp, 2)
        return emu.alloc(size, zero=True)

    @stdcall(3)
    def kernel32__HeapFree(self, emu, argp):
        emu.free(emu.arg(argp, 2))
        return 1

    @stdcall(3)
    def kernel32__HeapSize(self, emu, argp):
        return emu.heap_sizes.get(emu.arg(argp, 2), 0xFFFFFFFF)

    @stdcall(4)
    def kernel32__HeapReAlloc(self, emu, argp):
        old, size = emu.arg(argp, 2), emu.arg(argp, 3)
        flags = emu.arg(argp, 1)
        if flags & 0x10:  # HEAP_REALLOC_IN_PLACE_ONLY
            return old if emu.heap_sizes.get(old, 0) >= size else 0
        new = emu.alloc(size)
        keep = min(size, emu.heap_sizes.get(old, 0))
        if keep:
            emu.uc.mem_write(new, bytes(emu.uc.mem_read(old, keep)))
        emu.free(old)
        return new

    @stdcall(4)
    def kernel32__VirtualAlloc(self, emu, argp):
        addr, size, kind = emu.arg(argp, 0), emu.arg(argp, 1), emu.arg(argp, 2)
        if addr:
            return addr  # commit inside an earlier reservation
        size = (size + 0xFFFF) & ~0xFFFF
        addr = emu.virt_next
        emu.virt_next += size
        if emu.virt_next > VIRT_BASE + VIRT_SIZE:
            return 0
        return addr

    kernel32__VirtualFree = staticmethod(ret(1, 3))

    @stdcall(0)
    def kernel32__GetEnvironmentStrings(self, emu, argp):
        return self.env_a

    @stdcall(0)
    def kernel32__GetEnvironmentStringsW(self, emu, argp):
        return self.env_w

    kernel32__FreeEnvironmentStringsA = staticmethod(ret(1, 1))
    kernel32__FreeEnvironmentStringsW = staticmethod(ret(1, 1))

    @stdcall(3)
    def kernel32__GetEnvironmentVariableA(self, emu, argp):
        return 0

    kernel32__SetEnvironmentVariableA = staticmethod(ret(1, 2))
    kernel32__SetHandleCount = staticmethod(ret(32, 1))

    @stdcall(1)
    def kernel32__GetStdHandle(self, emu, argp):
        return 0xFFFFFFFF if emu.arg(argp, 0) == 0xFFFFFFF6 else 0  # no console

    @stdcall(1)
    def kernel32__GetFileType(self, emu, argp):
        return 1 if isinstance(emu.handles.get(emu.arg(argp, 0)), FileHandle) else 0
    kernel32__SetStdHandle = staticmethod(ret(1, 2))
    kernel32__GetACP = staticmethod(ret(1252, 0))
    kernel32__GetOEMCP = staticmethod(ret(437, 0))

    @stdcall(2)
    def kernel32__GetCPInfo(self, emu, argp):
        info = emu.arg(argp, 1)
        emu.uc.mem_write(info, struct.pack("<I", 1) + b"?\0" + b"\0" * 12)
        return 1

    @stdcall(3)
    def kernel32__GetModuleFileNameA(self, emu, argp):
        out, size = emu.arg(argp, 1), emu.arg(argp, 2)
        text = (INSTALL_DIR + "\\" + EXE_RELATIVE.split("/")[-1]).encode()[:size - 1]
        emu.uc.mem_write(out, text + b"\0")
        return len(text)

    @stdcall(2)
    def kernel32__GetProcAddress(self, emu, argp):
        module, name_ptr = emu.arg(argp, 0), emu.arg(argp, 1)
        name = emu.cstr(name_ptr) if name_ptr > 0xFFFF else f"#{name_ptr}"
        emu.trace.log.append(f"GetProcAddress {module:#x} {name}")
        dll = {0x77D00000: "user32"}.get(module)
        if dll is None:
            return 0
        fn = self.lookup(dll, name)
        return emu.thunk(f"{dll}!{name}", fn) if fn else 0

    @stdcall(1)
    def kernel32__LoadLibraryA(self, emu, argp):
        name = emu.cstr(emu.arg(argp, 0)).lower()
        emu.trace.log.append(f"LoadLibraryA {name}")
        return 0x77D00000 if name.startswith("user32") else 0

    @stdcall(0)
    def kernel32__GetLastError(self, emu, argp):
        return emu.last_error

    kernel32__SetUnhandledExceptionFilter = staticmethod(ret(0, 1))
    kernel32__UnhandledExceptionFilter = staticmethod(ret(0, 1))
    kernel32__OutputDebugStringA = None

    @stdcall(1)
    def kernel32__OutputDebugStringA(self, emu, argp):  # noqa: F811
        emu.trace.log.append("OutputDebugString " + emu.cstr(emu.arg(argp, 0)))
        return None

    @stdcall(0)
    def kernel32__GetCurrentProcess(self, emu, argp):
        return 0xFFFFFFFF

    @stdcall(2)
    def kernel32__TerminateProcess(self, emu, argp):
        raise GuestExit(emu.arg(argp, 1))

    @stdcall(1)
    def kernel32__ExitProcess(self, emu, argp):
        raise GuestExit(emu.arg(argp, 0))

    @stdcall(4)
    def kernel32__RaiseException(self, emu, argp):
        raise RuntimeError(f"guest RaiseException code {emu.arg(argp, 0):#x}")

    @stdcall(4)
    def kernel32__RtlUnwind(self, emu, argp):
        raise RuntimeError("guest RtlUnwind (C++ exception) is not modelled")

    @stdcall(2)
    def kernel32__IsBadReadPtr(self, emu, argp):
        return 0

    @stdcall(2)
    def kernel32__IsBadWritePtr(self, emu, argp):  # noqa: F811
        return 0

    @stdcall(1)
    def kernel32__IsBadCodePtr(self, emu, argp):
        return 0

    @stdcall(0)
    def kernel32__GetTickCount(self, emu, argp):
        return emu.clock_ms

    @stdcall(1)
    def kernel32__Sleep(self, emu, argp):
        emu.clock_ms += emu.arg(argp, 0)
        return None

    def _systemtime(self, emu, out):
        emu.uc.mem_write(out, struct.pack("<8H", 2002, 8, 2, 6, 12, 0, 0, 0))

    @stdcall(1)
    def kernel32__GetLocalTime(self, emu, argp):
        self._systemtime(emu, emu.arg(argp, 0))

    @stdcall(1)
    def kernel32__GetSystemTime(self, emu, argp):
        # UTC wall clock that advances with the virtual clock (Spud Maze's
        # countdown subtracts SystemTimeToFileTime values). GetLocalTime stays
        # fixed so time()/srand at startup is unchanged.
        t = datetime.datetime(2002, 8, 6, 12, 0, 0) + datetime.timedelta(milliseconds=emu.clock_ms)
        emu.uc.mem_write(emu.arg(argp, 0), struct.pack(
            "<8H", t.year, t.month, (t.weekday() + 1) % 7, t.day, t.hour, t.minute, t.second,
            t.microsecond // 1000))

    @stdcall(2)
    def kernel32__SystemTimeToFileTime(self, emu, argp):
        y, mo, _dow, d, h, mi, sec, ms = struct.unpack("<8H", bytes(emu.uc.mem_read(emu.arg(argp, 0), 16)))
        t = datetime.datetime(y, mo, d, h, mi, sec, ms * 1000)
        ticks = (t - datetime.datetime(1601, 1, 1)) // datetime.timedelta(microseconds=1) * 10
        emu.uc.mem_write(emu.arg(argp, 1), struct.pack("<Q", ticks))
        return 1

    @stdcall(1)
    def kernel32__GetTimeZoneInformation(self, emu, argp):
        emu.uc.mem_write(emu.arg(argp, 0), b"\0" * 172)
        return 0

    @stdcall(4)
    def kernel32__CreateEventA(self, emu, argp):
        return emu.new_handle("event")

    @stdcall(1)
    def kernel32__GlobalFree(self, emu, argp):
        return 0

    @stdcall(3)
    def kernel32__lstrcpynA(self, emu, argp):
        dst, src, n = emu.arg(argp, 0), emu.arg(argp, 1), emu.arg(argp, 2)
        text = emu.cstr(src)[:max(0, n - 1)]
        emu.uc.mem_write(dst, text.encode("latin-1") + b"\0")
        return dst

    @stdcall(6)
    def kernel32__MultiByteToWideChar(self, emu, argp):
        src, count, dst, dstlen = emu.arg(argp, 2), emu.arg(argp, 3), emu.arg(argp, 4), emu.arg(argp, 5)
        count = count if count < 0x80000000 else None
        data = bytes(emu.uc.mem_read(src, count)) if count is not None else emu.cstr(src).encode("latin-1") + b"\0"
        wide = data.decode("latin-1").encode("utf-16-le")
        if dstlen == 0:
            return len(data)
        emu.uc.mem_write(dst, wide[:2 * dstlen])
        return min(len(data), dstlen)

    @stdcall(8)
    def kernel32__WideCharToMultiByte(self, emu, argp):
        src, count, dst, dstlen = emu.arg(argp, 2), emu.arg(argp, 3), emu.arg(argp, 4), emu.arg(argp, 5)
        if count >= 0x80000000:
            text = emu.wstr(src) + "\0"
        else:
            text = bytes(emu.uc.mem_read(src, 2 * count)).decode("utf-16-le")
        data = text.encode("latin-1", "replace")
        if dstlen == 0:
            return len(data)
        emu.uc.mem_write(dst, data[:dstlen])
        return min(len(data), dstlen)

    @stdcall(6)
    def kernel32__LCMapStringA(self, emu, argp):
        flags, src, count, dst, dstlen = (emu.arg(argp, i) for i in range(1, 6))
        data = bytes(emu.uc.mem_read(src, count)) if count < 0x80000000 else emu.cstr(src).encode("latin-1") + b"\0"
        if flags & 0x100:
            data = data.lower()
        elif flags & 0x200:
            data = data.upper()
        if dstlen == 0:
            return len(data)
        emu.uc.mem_write(dst, data[:dstlen])
        return min(len(data), dstlen)

    @stdcall(6)
    def kernel32__LCMapStringW(self, emu, argp):
        flags, src, count, dst, dstlen = (emu.arg(argp, i) for i in range(1, 6))
        text = bytes(emu.uc.mem_read(src, 2 * count)).decode("utf-16-le") if count < 0x80000000 else emu.wstr(src) + "\0"
        if flags & 0x100:
            text = text.lower()
        elif flags & 0x200:
            text = text.upper()
        if dstlen == 0:
            return len(text)
        emu.uc.mem_write(dst, text.encode("utf-16-le")[:2 * dstlen])
        return min(len(text), dstlen)

    @stdcall(5)
    def kernel32__GetStringTypeA(self, emu, argp):
        src, count, out = emu.arg(argp, 2), emu.arg(argp, 3), emu.arg(argp, 4)
        data = bytes(emu.uc.mem_read(src, count)) if count < 0x80000000 else emu.cstr(src).encode("latin-1")
        emu.uc.mem_write(out, b"".join(struct.pack("<H", _ctype(b)) for b in data))
        return 1

    @stdcall(4)
    def kernel32__GetStringTypeW(self, emu, argp):
        src, count, out = emu.arg(argp, 1), emu.arg(argp, 2), emu.arg(argp, 3)
        text = bytes(emu.uc.mem_read(src, 2 * count)).decode("utf-16-le") if count < 0x80000000 else emu.wstr(src)
        emu.uc.mem_write(out, b"".join(struct.pack("<H", _ctype(ord(c) if ord(c) < 256 else 0)) for c in text))
        return 1

    @stdcall(6)
    def kernel32__CompareStringA(self, emu, argp):
        flags = emu.arg(argp, 1)
        a = _counted(emu, emu.arg(argp, 2), emu.arg(argp, 3))
        b = _counted(emu, emu.arg(argp, 4), emu.arg(argp, 5))
        if flags & 1:
            a, b = a.lower(), b.lower()
        return 1 if a < b else 3 if a > b else 2

    @stdcall(6)
    def kernel32__CompareStringW(self, emu, argp):
        flags = emu.arg(argp, 1)
        a = _wcounted(emu, emu.arg(argp, 2), emu.arg(argp, 3))
        b = _wcounted(emu, emu.arg(argp, 4), emu.arg(argp, 5))
        if flags & 1:
            a, b = a.lower(), b.lower()
        return 1 if a < b else 3 if a > b else 2

    # -- directories, drives -------------------------------------------------
    @stdcall(2)
    def kernel32__GetCurrentDirectoryA(self, emu, argp):
        size, out = emu.arg(argp, 0), emu.arg(argp, 1)
        data = emu.cwd.encode()
        if size <= len(data):
            return len(data) + 1
        emu.uc.mem_write(out, data + b"\0")
        return len(data)

    @stdcall(1)
    def kernel32__SetCurrentDirectoryA(self, emu, argp):
        path = emu.absolute_guest(emu.cstr(emu.arg(argp, 0))).rstrip("\\")
        host = emu.resolve_host(path)
        emu.trace.log.append(f"SetCurrentDirectory {path} -> {host}")
        if host is None or not host.is_dir():
            emu.last_error = 3
            return 0
        emu.cwd = path if len(path) > 2 else path + "\\"
        return 1

    @stdcall(1)
    def kernel32__GetDriveTypeA(self, emu, argp):
        root = emu.cstr(emu.arg(argp, 0)).upper()
        if root.startswith(CD_DRIVE):
            return 5  # DRIVE_CDROM
        if root.startswith("C"):
            return 3
        return 1  # DRIVE_NO_ROOT_DIR

    @stdcall(8)
    def kernel32__GetVolumeInformationA(self, emu, argp):
        root = emu.cstr(emu.arg(argp, 0)).upper()
        if not root.startswith(CD_DRIVE):
            return 0
        label, size = emu.arg(argp, 1), emu.arg(argp, 2)
        if label and size:
            emu.uc.mem_write(label, CD_LABEL.encode()[:size - 1] + b"\0")
        for i, value in ((3, 0x2002_0806), (4, 255), (5, 0)):
            p = emu.arg(argp, i)
            if p:
                emu.write_u32(p, value)
        fs = emu.arg(argp, 6)
        if fs:
            emu.uc.mem_write(fs, b"CDFS\0")
        return 1

    # -- files ------------------------------------------------------------------
    @stdcall(7)
    def kernel32__CreateFileA(self, emu, argp):
        name = emu.cstr(emu.arg(argp, 0))
        access, disposition = emu.arg(argp, 1), emu.arg(argp, 4)
        guest = emu.absolute_guest(name)
        host = emu.resolve_host(guest)
        tag = emu.relative_tag(name)
        writable = bool(access & GENERIC_WRITE)
        if writable:
            # Saves never touch the real game folder: keep them in memory.
            key = guest.lower()
            if disposition in (2, 4):  # CREATE_ALWAYS / OPEN_ALWAYS
                data = self.saved_files.setdefault(key, bytearray())
                if disposition == 2:
                    data.clear()
            elif key in self.saved_files:
                data = self.saved_files[key]
            elif host is not None and host.is_file():
                data = self.saved_files.setdefault(key, bytearray(host.read_bytes()))
            elif disposition == 1:  # CREATE_NEW
                data = self.saved_files.setdefault(key, bytearray())
            else:
                emu.last_error = 2
                return INVALID_HANDLE
            emu.trace.files.append(("write", tag))
            return emu.new_handle(FileHandle(None, data, True, tag))
        key = guest.lower()
        if key in self.saved_files:
            emu.trace.files.append(("read", tag))
            return emu.new_handle(FileHandle(None, bytearray(self.saved_files[key]), False, tag))
        if host is None or not host.is_file():
            emu.trace.files.append(("missing", tag))
            emu.trace.log.append(f"CreateFile missing {name!r}")
            emu.last_error = 2
            return INVALID_HANDLE
        emu.trace.files.append(("read", tag))
        return emu.new_handle(FileHandle(host, bytearray(host.read_bytes()), False, tag))

    @stdcall(5)
    def kernel32__ReadFile(self, emu, argp):
        handle = emu.handles.get(emu.arg(argp, 0))
        buf, count, done = emu.arg(argp, 1), emu.arg(argp, 2), emu.arg(argp, 3)
        if not isinstance(handle, FileHandle):
            emu.last_error = 6
            return 0
        chunk = bytes(handle.data[handle.pos:handle.pos + count])
        if handle.pos == 0:
            emu.buffer_sources[buf] = handle.tag  # for BINKFROMMEMORY opens
        handle.pos += len(chunk)
        emu.uc.mem_write(buf, chunk)
        if done:
            emu.write_u32(done, len(chunk))
        return 1

    @stdcall(5)
    def kernel32__WriteFile(self, emu, argp):
        handle = emu.handles.get(emu.arg(argp, 0))
        buf, count, done = emu.arg(argp, 1), emu.arg(argp, 2), emu.arg(argp, 3)
        if not isinstance(handle, FileHandle) or not handle.writable:
            emu.last_error = 6
            return 0
        data = bytes(emu.uc.mem_read(buf, count))
        end = handle.pos + len(data)
        if end > len(handle.data):
            handle.data.extend(b"\0" * (end - len(handle.data)))
        handle.data[handle.pos:end] = data
        handle.pos = end
        if done:
            emu.write_u32(done, len(data))
        return 1

    @stdcall(4)
    def kernel32__SetFilePointer(self, emu, argp):
        handle = emu.handles.get(emu.arg(argp, 0))
        dist, method = emu.arg(argp, 1), emu.arg(argp, 3)
        if dist & 0x80000000:
            dist -= 1 << 32
        if not isinstance(handle, FileHandle):
            emu.last_error = 6
            return 0xFFFFFFFF
        base = {0: 0, 1: handle.pos, 2: len(handle.data)}[method]
        handle.pos = max(0, base + dist)
        return handle.pos

    @stdcall(1)
    def kernel32__SetEndOfFile(self, emu, argp):
        handle = emu.handles.get(emu.arg(argp, 0))
        del handle.data[handle.pos:]
        return 1

    kernel32__FlushFileBuffers = staticmethod(ret(1, 1))

    @stdcall(1)
    def kernel32__CloseHandle(self, emu, argp):
        emu.handles.pop(emu.arg(argp, 0), None)
        return 1

    # -- resources ----------------------------------------------------------------
    @stdcall(3)
    def kernel32__FindResourceA(self, emu, argp):
        module, name, kind = (emu.arg(argp, i) for i in range(3))
        entry = self._resource(emu, kind, name)
        if entry is None:
            emu.trace.log.append(f"FindResource missing type={kind:#x} name={name:#x}")
            return 0
        return emu.new_handle(entry)

    @stdcall(2)
    def kernel32__LoadResource(self, emu, argp):
        return emu.arg(argp, 1)

    @stdcall(1)
    def kernel32__LockResource(self, emu, argp):
        entry = emu.handles.get(emu.arg(argp, 0))
        return emu.image_base + entry[0] if entry else 0

    @stdcall(2)
    def kernel32__SizeofResource(self, emu, argp):
        entry = emu.handles.get(emu.arg(argp, 1))
        return entry[1] if entry else 0

    def _resource(self, emu, kind, name):
        base = emu.image_base + emu.resource_dir[0]

        def find(directory, key):
            named, ids = struct.unpack("<HH", bytes(emu.uc.mem_read(directory + 12, 4)))
            for i in range(named + ids):
                ident, offset = struct.unpack("<II", bytes(emu.uc.mem_read(directory + 16 + 8 * i, 8)))
                if ident & 0x80000000:
                    at = base + (ident & 0x7FFFFFFF)
                    length = struct.unpack("<H", bytes(emu.uc.mem_read(at, 2)))[0]
                    label = bytes(emu.uc.mem_read(at + 2, 2 * length)).decode("utf-16-le").upper()
                    match = isinstance(key, str) and key.upper() == label
                else:
                    match = key == ident
                if match or key is None:
                    return offset
            return None

        def key_of(value):
            return value if value < 0x10000 else emu.cstr(value)

        off = find(base, key_of(kind))
        if off is None:
            return None
        off = find(base + (off & 0x7FFFFFFF), key_of(name))
        if off is None:
            return None
        off = find(base + (off & 0x7FFFFFFF), None)
        rva, size = struct.unpack("<II", bytes(emu.uc.mem_read(base + off, 8)))
        return (rva, size)

    # ================================================================ USER32
    user32__GetSystemMetrics = None

    @stdcall(1)
    def user32__GetSystemMetrics(self, emu, argp):  # noqa: F811
        return {0: 1024, 1: 768, 4: 19, 5: 1, 6: 1, 7: 3, 8: 3, 15: 19, 32: 4, 33: 4}.get(emu.arg(argp, 0), 0)

    @stdcall(2)
    def user32__FindWindowA(self, emu, argp):
        return 0

    @stdcall(1)
    def user32__RegisterClassExA(self, emu, argp):
        cls = emu.arg(argp, 0)
        emu.wndproc = emu.read_u32(cls + 8)
        return 0xC001

    user32__LoadCursorA = staticmethod(ret(0x30001, 2))
    user32__LoadIconA = staticmethod(ret(0x30002, 2))
    user32__LoadMenuA = staticmethod(ret(0x30003, 2))
    user32__LoadAcceleratorsA = staticmethod(ret(0x30004, 2))
    user32__SetMenu = staticmethod(ret(1, 2))
    user32__GetMenu = staticmethod(ret(0, 1))

    @stdcall(12)
    def user32__CreateWindowExA(self, emu, argp):
        emu.hwnd = 0x00010010
        emu.trace.log.append(f"CreateWindowEx '{emu.cstr(emu.arg(argp, 2))}'")
        return emu.hwnd

    @stdcall(2)
    def user32__ShowWindow(self, emu, argp):
        # Shown and focused: the restored client size, then activation (which
        # acquires DirectInput once WM_SIZE has set the active-frame flag).
        emu.messages += [(WM_SIZE, 0, (480 << 16) | 640), (WM_ACTIVATE, 1, 0)]
        return 0
    user32__UpdateWindow = staticmethod(ret(1, 1))
    user32__SetWindowPos = staticmethod(ret(1, 7))
    user32__DestroyWindow = staticmethod(ret(1, 1))
    user32__SetCursor = staticmethod(ret(0, 1))
    user32__SetWindowLongA = staticmethod(ret(0, 3))
    user32__GetWindowLongA = staticmethod(ret(0x10CF0000, 2))
    user32__PostMessageA = staticmethod(ret(1, 4))
    user32__SystemParametersInfoA = staticmethod(ret(1, 4))
    user32__GetKeyboardLayout = staticmethod(ret(0x04090409, 1))
    user32__TranslateAcceleratorA = staticmethod(ret(0, 3))
    user32__TranslateMessage = staticmethod(ret(0, 1))
    @stdcall(1)
    def user32__DispatchMessageA(self, emu, argp):
        msg = emu.arg(argp, 0)
        hwnd, message, wparam, lparam = struct.unpack("<IIII", bytes(emu.uc.mem_read(msg, 16)))
        if not emu.wndproc or hwnd != emu.hwnd:
            return 0
        # Replace this stdcall(1) frame by WndProc(hwnd,msg,wparam,lparam),
        # which returns straight to DispatchMessage's caller.
        esp = argp - 4
        ret_addr = emu.read_u32(esp)
        new_esp = esp + 8 - 20
        emu.uc.mem_write(new_esp, struct.pack("<5I", ret_addr, hwnd, message, wparam, lparam))
        return Jump(emu.wndproc, new_esp)
    user32__UnhookWindowsHookEx = staticmethod(ret(1, 1))
    user32__CallNextHookEx = staticmethod(ret(0, 4))
    user32__SetWindowsHookExA = staticmethod(ret(0x40001, 4))
    user32__EndDialog = staticmethod(ret(1, 2))

    @stdcall(1)
    def user32__PostQuitMessage(self, emu, argp):
        emu.quit_posted = True
        return None

    @stdcall(4)
    def user32__DefWindowProcA(self, emu, argp):
        return 0

    def _next_message(self, emu, msg, remove):
        if emu.messages:
            message, wparam, lparam = emu.messages[0]
            if remove:
                emu.messages.pop(0)
        elif getattr(emu, "quit_posted", False):
            message, wparam, lparam = WM_QUIT, 0, 0
        else:
            return False
        emu.uc.mem_write(msg, struct.pack("<IIIIIii", emu.hwnd, message, wparam, lparam, emu.clock_ms, 320, 240))
        return message

    @stdcall(5)
    def user32__PeekMessageA(self, emu, argp):
        return int(self._next_message(emu, emu.arg(argp, 0), emu.arg(argp, 4) & 1) is not False)

    @stdcall(4)
    def user32__GetMessageA(self, emu, argp):
        message = self._next_message(emu, emu.arg(argp, 0), True)
        if message is False:
            raise RuntimeError("GetMessage would block forever: no queued input")
        return 0 if message == WM_QUIT else 1

    @stdcall(0)
    def user32__WaitMessage(self, emu, argp):
        if not emu.messages:
            raise RuntimeError("WaitMessage would block forever: game window inactive")
        return 1

    @stdcall(1)
    def user32__GetKeyState(self, emu, argp):
        return 0

    @stdcall(1)
    def user32__GetKeyboardState(self, emu, argp):
        emu.uc.mem_write(emu.arg(argp, 0), bytes(256))
        return 1

    @stdcall(3)
    def user32__MapVirtualKeyExA(self, emu, argp):
        code, kind = emu.arg(argp, 0), emu.arg(argp, 1)
        if kind in (1, 3):  # MAPVK_VSC_TO_VK(_EX): US layout scan -> VK
            return DIK_TO_VK.get(code, 0)
        if kind == 0:       # MAPVK_VK_TO_VSC
            return VK_TO_DIK.get(code, 0)
        if kind == 2:       # MAPVK_VK_TO_CHAR
            return code if 0x30 <= code <= 0x5A or code == 0x20 else 0
        return 0

    @stdcall(6)
    def user32__ToAsciiEx(self, emu, argp):
        vk, out = emu.arg(argp, 0), emu.arg(argp, 3)
        state = bytes(emu.uc.mem_read(emu.arg(argp, 2), 256)) if emu.arg(argp, 2) else bytes(256)
        shift = bool(state[0x10] & 0x80)
        if 0x41 <= vk <= 0x5A:
            emu.uc.mem_write(out, struct.pack("<H", vk if shift else vk + 32))
            return 1
        if 0x30 <= vk <= 0x39 or vk in (0x20, 0x08, 0x0D):
            emu.uc.mem_write(out, struct.pack("<H", vk))
            return 1
        return 0

    @stdcall(2)
    def user32__GetClientRect(self, emu, argp):
        emu.uc.mem_write(emu.arg(argp, 1), struct.pack("<4i", 0, 0, 640, 480))
        return 1

    @stdcall(2)
    def user32__GetWindowRect(self, emu, argp):
        emu.uc.mem_write(emu.arg(argp, 1), struct.pack("<4i", 0, 0, 646, 499))
        return 1

    @stdcall(2)
    def user32__ClientToScreen(self, emu, argp):
        return 1

    @stdcall(4)
    def user32__AdjustWindowRectEx(self, emu, argp):
        rect = emu.arg(argp, 0)
        l, t, r, b = struct.unpack("<4i", bytes(emu.uc.mem_read(rect, 16)))
        emu.uc.mem_write(rect, struct.pack("<4i", l - 3, t - 22, r + 3, b + 3))
        return 1

    @stdcall(5)
    def user32__SetRect(self, emu, argp):
        emu.uc.mem_write(emu.arg(argp, 0), struct.pack("<4I", *(emu.arg(argp, i) for i in range(1, 5))))
        return 1

    @stdcall(1)
    def user32__IsRectEmpty(self, emu, argp):
        l, t, r, b = struct.unpack("<4i", bytes(emu.uc.mem_read(emu.arg(argp, 0), 16)))
        return int(r <= l or b <= t)

    @stdcall(3)
    def user32__IntersectRect(self, emu, argp):
        a = struct.unpack("<4i", bytes(emu.uc.mem_read(emu.arg(argp, 1), 16)))
        b = struct.unpack("<4i", bytes(emu.uc.mem_read(emu.arg(argp, 2), 16)))
        r = (max(a[0], b[0]), max(a[1], b[1]), min(a[2], b[2]), min(a[3], b[3]))
        empty = r[2] <= r[0] or r[3] <= r[1]
        emu.uc.mem_write(emu.arg(argp, 0), struct.pack("<4i", *((0, 0, 0, 0) if empty else r)))
        return int(not empty)

    @stdcall(4)
    def user32__MessageBoxA(self, emu, argp):
        text, caption = emu.cstr(emu.arg(argp, 1)), emu.cstr(emu.arg(argp, 2))
        emu.trace.log.append(f"MessageBox [{caption}] {text}")
        raise RuntimeError(f"game showed MessageBox [{caption}] {text!r}")

    @stdcall(1)
    def user32__GetDC(self, emu, argp):
        return self.com.gdi.new_dc(window=True)

    @stdcall(2)
    def user32__ReleaseDC(self, emu, argp):
        return 1

    @stdcall(6)
    def user32__LoadImageA(self, emu, argp):
        return self.com.gdi.load_image(emu.cstr(emu.arg(argp, 1)), emu.arg(argp, 2), emu.arg(argp, 5))

    # ================================================================ others
    @stdcall(5)
    def advapi32__RegOpenKeyExA(self, emu, argp):
        root, sub = emu.arg(argp, 0), emu.cstr(emu.arg(argp, 1))
        path = self.reg_keys.get(root, "") + "\\" + sub if root in self.reg_keys else sub
        if root == 0x80000002:
            path = "HKLM\\" + sub
        emu.trace.log.append(f"RegOpenKeyEx {path}")
        if not any(k.lower().startswith(path.lower()) for k in REGISTRY):
            return 2
        handle = emu.new_handle(("reg", path))
        self.reg_keys[handle] = path
        emu.write_u32(emu.arg(argp, 4), handle)
        return 0

    @stdcall(6)
    def advapi32__RegQueryValueExA(self, emu, argp):
        key, name = self.reg_keys.get(emu.arg(argp, 0), ""), emu.cstr(emu.arg(argp, 1))
        value = next((v for k, v in REGISTRY.items() if k.lower() == f"{key}\\{name}".lower()), None)
        emu.trace.log.append(f"RegQueryValueEx {key}\\{name} -> {value!r}")
        if value is None:
            return 2
        data = value.encode("latin-1") + b"\0"
        kind, out, size = emu.arg(argp, 3), emu.arg(argp, 4), emu.arg(argp, 5)
        if kind:
            emu.write_u32(kind, 1)  # REG_SZ
        have = emu.read_u32(size) if size else 0
        if size:
            emu.write_u32(size, len(data))
        if out:
            if have < len(data):
                return 234  # ERROR_MORE_DATA
            emu.uc.mem_write(out, data)
        return 0
    advapi32__RegCloseKey = staticmethod(ret(0, 1))

    @stdcall(0)
    def winmm__timeGetTime(self, emu, argp):
        return emu.clock_ms


def _ctype(b: int) -> int:
    c = chr(b)
    value = 0
    if c.isupper():
        value |= 0x1
    if c.islower():
        value |= 0x2
    if c.isdigit():
        value |= 0x4
    if c in " \t\r\n\v\f":
        value |= 0x8
    if 33 <= b <= 47 or 58 <= b <= 64 or 91 <= b <= 96 or 123 <= b <= 126:
        value |= 0x10
    if b < 32 or b == 127:
        value |= 0x20
    if c == " ":
        value |= 0x40
    if c in "0123456789abcdefABCDEF":
        value |= 0x80
    if c.isalpha():
        value |= 0x100
    return value


def _counted(emu, addr, count):
    if count >= 0x80000000:
        return emu.cstr(addr).encode("latin-1")
    return bytes(emu.uc.mem_read(addr, count))


def _wcounted(emu, addr, count):
    if count >= 0x80000000:
        return emu.wstr(addr)
    return bytes(emu.uc.mem_read(addr, 2 * count)).decode("utf-16-le")
