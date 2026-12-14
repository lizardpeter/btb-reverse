"""DirectDraw7 / DirectInput8 / DirectSound8 / GDI / Bink / mmio providers.

Surfaces keep real RGB565 pixels host-side (numpy) so traces can include
actual rendered frames. Pixels are mirrored into guest memory only while a
surface is locked, which is the only time the game can address them.
"""
from __future__ import annotations

import struct

import numpy as np

from btb_emu import Draw

# ------------------------------------------------------------------ vtables
IDirectDraw7 = """QueryInterface AddRef Release Compact CreateClipper CreatePalette CreateSurface
DuplicateSurface EnumDisplayModes EnumSurfaces FlipToGDISurface GetCaps GetDisplayMode GetFourCCCodes
GetGDISurface GetMonitorFrequency GetScanLine GetVerticalBlankStatus Initialize RestoreDisplayMode
SetCooperativeLevel SetDisplayMode WaitForVerticalBlank GetAvailableVidMem GetSurfaceFromDC
RestoreAllSurfaces TestCooperativeLevel GetDeviceIdentifier StartModeTest EvaluateMode""".split()
IDirectDrawSurface7 = """QueryInterface AddRef Release AddAttachedSurface AddOverlayDirtyRect Blt BltBatch
BltFast DeleteAttachedSurface EnumAttachedSurfaces EnumOverlayZOrders Flip GetAttachedSurface GetBltStatus
GetCaps GetClipper GetColorKey GetDC GetFlipStatus GetOverlayPosition GetPalette GetPixelFormat
GetSurfaceDesc Initialize IsLost Lock ReleaseDC Restore SetClipper SetColorKey SetOverlayPosition
SetPalette Unlock UpdateOverlay UpdateOverlayDisplay UpdateOverlayZOrder GetDDInterface PageLock
PageUnlock SetSurfaceDesc SetPrivateData GetPrivateData FreePrivateData GetUniquenessValue
ChangeUniquenessValue SetPriority GetPriority SetLOD GetLOD""".split()
IDirectDrawClipper = "QueryInterface AddRef Release GetClipList GetHWnd Initialize IsClipListChanged SetClipList SetHWnd".split()
IDirectDrawPalette = "QueryInterface AddRef Release GetCaps GetEntries Initialize SetEntries".split()
IDirectInput8 = """QueryInterface AddRef Release CreateDevice EnumDevices GetDeviceStatus RunControlPanel
Initialize FindDevice EnumDevicesBySemantics ConfigureDevices""".split()
IDirectInputDevice8 = """QueryInterface AddRef Release GetCapabilities EnumObjects GetProperty SetProperty
Acquire Unacquire GetDeviceState GetDeviceData SetDataFormat SetEventNotification SetCooperativeLevel
GetObjectInfo GetDeviceInfo RunControlPanel Initialize CreateEffect EnumEffects GetEffectInfo
GetForceFeedbackState SendForceFeedbackCommand EnumCreatedEffectObjects Escape Poll SendDeviceData
EnumEffectsInFile WriteEffectToFile BuildActionMap SetActionMap GetImageInfo""".split()
IDirectSound8 = """QueryInterface AddRef Release CreateSoundBuffer GetCaps DuplicateSoundBuffer
SetCooperativeLevel Compact GetSpeakerConfig SetSpeakerConfig Initialize VerifyCertification""".split()
IDirectSoundBuffer8 = """QueryInterface AddRef Release GetCaps GetCurrentPosition GetFormat GetVolume GetPan
GetFrequency GetStatus Initialize Lock Play SetCurrentPosition SetFormat SetVolume SetPan SetFrequency
Stop Unlock Restore SetFX AcquireResources GetObjectInPath""".split()

GUID_SysMouse = bytes.fromhex("602b1d6fa0d5cf11bfc7444553540000")
GUID_SysKeyboard = bytes.fromhex("612b1d6fa0d5cf11bfc7444553540000")

DIERR_NOTACQUIRED = 0x8007000C
DDSCAPS_BACKBUFFER, DDSCAPS_PRIMARYSURFACE = 0x4, 0x200
DDBLT_COLORFILL, DDBLT_KEYSRC, DDBLT_KEYSRCOVERRIDE = 0x400, 0x8000, 0x10000
DDBLTFAST_SRCCOLORKEY = 0x1


def stdcall(n):
    def wrap(fn):
        fn.stdcall_args = n
        return fn
    return wrap


def rgb565(colorref: int) -> int:
    r, g, b = colorref & 0xFF, (colorref >> 8) & 0xFF, (colorref >> 16) & 0xFF
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def colorref(pixel: int) -> int:
    r, g, b = (pixel >> 11) & 0x1F, (pixel >> 5) & 0x3F, pixel & 0x1F
    return ((b << 3) | (b >> 2)) << 16 | ((g << 2) | (g >> 4)) << 8 | ((r << 3) | (r >> 2))


def read_bmp(data: bytes) -> np.ndarray:
    """Decode an uncompressed 8/24-bit Windows BMP to RGB565 (top-down)."""
    if data[:2] != b"BM":
        raise ValueError("not a BMP")
    offset = struct.unpack_from("<I", data, 10)[0]
    header = struct.unpack_from("<I", data, 14)[0]
    width, height, _, bpp, compression = struct.unpack_from("<iiHHI", data, 18)
    if compression not in (0, 3):
        raise ValueError(f"compressed BMP ({compression}) unsupported")
    flip = height > 0
    height = abs(height)
    stride = ((width * bpp + 31) // 32) * 4
    rows = np.frombuffer(data, np.uint8, stride * height, offset).reshape(height, stride)
    if bpp == 8:
        colours = struct.unpack_from("<I", data, 46)[0] or 256
        palette = np.frombuffer(data, np.uint8, 4 * colours, 14 + header).reshape(colours, 4)
        bgr = palette[rows[:, :width]][..., :3]
    elif bpp == 24:
        bgr = rows[:, :width * 3].reshape(height, width, 3)
    elif bpp == 16:
        pix = rows[:, :width * 2].view("<u2").reshape(height, width)
        r, g, b = (pix >> 10) & 31, (pix >> 5) & 31, pix & 31
        out = (r.astype(np.uint16) << 11) | (g.astype(np.uint16) << 6) | b.astype(np.uint16)
        return out[::-1].copy() if flip else out.copy()
    else:
        raise ValueError(f"{bpp}-bit BMP unsupported")
    b = bgr[..., 0].astype(np.uint16)
    g = bgr[..., 1].astype(np.uint16)
    r = bgr[..., 2].astype(np.uint16)
    out = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
    return out[::-1].copy() if flip else out.copy()


class SurfaceObj:
    def __init__(self, ident, width, height, caps):
        self.ident = ident
        self.width, self.height, self.caps = width, height, caps
        self.pix = np.zeros((height, width), np.uint16)
        self.tag = ""
        self.color_key = None
        self.attached = None
        self.locked = 0
        self.dc = 0


class Gdi:
    def __init__(self, com):
        self.com = com
        self.emu = com.emu
        self.objects = {}  # handle -> dict
        self.next = 0x20000

    def _new(self, **obj):
        self.next += 4
        self.objects[self.next] = obj
        return self.next

    def new_dc(self, window=False, surface=None):
        return self._new(kind="dc", selected=None, window=window, surface=surface)

    def load_image(self, name, kind, flags):
        emu = self.emu
        if kind != 0 or not flags & 0x10:  # IMAGE_BITMAP + LR_LOADFROMFILE only
            emu.trace.log.append(f"LoadImageA unsupported {name} kind={kind} flags={flags:#x}")
            return 0
        host = emu.resolve_host(emu.absolute_guest(name))
        tag = emu.relative_tag(name)
        if host is None or not host.is_file():
            emu.trace.files.append(("missing", tag))
            return 0
        emu.trace.files.append(("read", tag))
        return self._new(kind="bitmap", pix=read_bmp(host.read_bytes()), tag=tag)

    @stdcall(1)
    def gdi32__CreateCompatibleDC(self, emu, argp):
        return self.new_dc()

    @stdcall(1)
    def gdi32__DeleteDC(self, emu, argp):
        self.objects.pop(emu.arg(argp, 0), None)
        return 1

    @stdcall(1)
    def gdi32__DeleteObject(self, emu, argp):
        self.objects.pop(emu.arg(argp, 0), None)
        return 1

    @stdcall(2)
    def gdi32__SelectObject(self, emu, argp):
        dc, obj = self.objects.get(emu.arg(argp, 0)), emu.arg(argp, 1)
        if dc is None:
            return 0
        previous = dc.get("selected") or 0x20001
        if obj in self.objects and self.objects[obj]["kind"] == "bitmap":
            dc["selected"] = obj
        return previous

    @stdcall(3)
    def gdi32__GetObjectA(self, emu, argp):
        obj, size, out = self.objects.get(emu.arg(argp, 0)), emu.arg(argp, 1), emu.arg(argp, 2)
        if obj is None or obj["kind"] != "bitmap":
            return 0
        h, w = obj["pix"].shape
        data = struct.pack("<iiiiHHI", 0, w, h, w * 2, 1, 16, 0)
        if out:
            emu.uc.mem_write(out, data[:size])
        return min(size, len(data)) if out else len(data)

    def _pixels(self, handle):
        dc = self.objects.get(handle)
        if dc is None:
            return None, None
        if dc.get("surface") is not None:
            surface = dc["surface"]
            return surface.pix, surface
        if dc.get("selected"):
            return self.objects[dc["selected"]]["pix"], self.objects[dc["selected"]]
        return None, None

    @stdcall(9)
    def gdi32__BitBlt(self, emu, argp):
        dst, x, y, w, h, src, sx, sy, rop = (emu.arg(argp, i) for i in range(9))
        x, y, sx, sy = (v - (1 << 32) if v & 0x80000000 else v for v in (x, y, sx, sy))
        dpix, dobj = self._pixels(dst)
        spix, sobj = self._pixels(src)
        if dpix is None or spix is None:
            return 1
        _copy(dpix, x, y, spix, sx, sy, w, h)
        if isinstance(dobj, SurfaceObj) and isinstance(sobj, dict):
            dobj.tag = sobj["tag"]
        return 1

    @stdcall(3)
    def gdi32__GetPixel(self, emu, argp):
        pix, _ = self._pixels(emu.arg(argp, 0))
        x, y = emu.arg(argp, 1), emu.arg(argp, 2)
        if pix is None or not (0 <= x < pix.shape[1] and 0 <= y < pix.shape[0]):
            return 0xFFFFFFFF
        return colorref(int(pix[y, x]))

    @stdcall(4)
    def gdi32__SetPixel(self, emu, argp):
        pix, _ = self._pixels(emu.arg(argp, 0))
        x, y, colour = emu.arg(argp, 1), emu.arg(argp, 2), emu.arg(argp, 3)
        if pix is None or not (0 <= x < pix.shape[1] and 0 <= y < pix.shape[0]):
            return 0xFFFFFFFF
        pix[y, x] = rgb565(colour)
        return colorref(int(pix[y, x]))

    @stdcall(1)
    def gdi32__CreatePalette(self, emu, argp):
        return self._new(kind="palette")

    @stdcall(3)
    def gdi32__SelectPalette(self, emu, argp):
        return 0x20002

    @stdcall(1)
    def gdi32__RealizePalette(self, emu, argp):
        return 0

    @stdcall(4)
    def gdi32__GetDIBColorTable(self, emu, argp):
        return 0

    @stdcall(7)
    def gdi32__GetDIBits(self, emu, argp):
        emu.trace.log.append("GetDIBits")
        return 0

    @stdcall(2)
    def gdi32__GetDeviceCaps(self, emu, argp):
        return {8: 640, 10: 480, 12: 16, 88: 96, 90: 96}.get(emu.arg(argp, 1), 0)

    @stdcall(2)
    def gdi32__SetStretchBltMode(self, emu, argp):
        return 1

    @stdcall(13)
    def gdi32__StretchDIBits(self, emu, argp):
        emu.trace.log.append("StretchDIBits (print)")
        return emu.arg(argp, 4)

    @stdcall(2)
    def gdi32__StartDocA(self, emu, argp):
        emu.trace.log.append("StartDoc")
        return 1

    @stdcall(1)
    def gdi32__StartPage(self, emu, argp):
        return 1

    @stdcall(1)
    def gdi32__EndPage(self, emu, argp):
        return 1

    @stdcall(1)
    def gdi32__EndDoc(self, emu, argp):
        return 1

    @stdcall(5)
    def gdi32__Escape(self, emu, argp):
        return 0

    @stdcall(1)
    def comdlg32__PrintDlgA(self, emu, argp):
        emu.trace.log.append("PrintDlg (cancelled)")
        return 0


def _copy(dst, x, y, src, sx, sy, w, h, key=None):
    """Clipped rectangle copy with optional source colour key."""
    if x < 0:
        sx, w, x = sx - x, w + x, 0
    if y < 0:
        sy, h, y = sy - y, h + y, 0
    if sx < 0:
        x, w, sx = x - sx, w + sx, 0
    if sy < 0:
        y, h, sy = y - sy, h + sy, 0
    w = min(w, dst.shape[1] - x, src.shape[1] - sx)
    h = min(h, dst.shape[0] - y, src.shape[0] - sy)
    if w <= 0 or h <= 0:
        return
    block = src[sy:sy + h, sx:sx + w]
    if key is None:
        dst[y:y + h, x:x + w] = block
    else:
        view = dst[y:y + h, x:x + w]
        mask = block != key
        view[mask] = block[mask]


def _stretch(dst, drect, src, srect, key=None):
    dl, dt, dr, db = drect
    sl, st, sr, sb = srect
    dw, dh, sw, sh = dr - dl, db - dt, sr - sl, sb - st
    if dw <= 0 or dh <= 0 or sw <= 0 or sh <= 0:
        return
    if (dw, dh) == (sw, sh):
        _copy(dst, dl, dt, src, sl, st, sw, sh, key)
        return
    xs = sl + (np.arange(dw) * sw) // dw
    ys = st + (np.arange(dh) * sh) // dh
    block = src[np.clip(ys, 0, src.shape[0] - 1)][:, np.clip(xs, 0, src.shape[1] - 1)]
    tmp = np.ascontiguousarray(block)
    _copy(dst, dl, dt, tmp, 0, 0, dw, dh, key)


class Bink:
    def __init__(self, com):
        self.com = com
        self.emu = com.emu
        self.movies = {}

    @stdcall(2)
    def binkw32__BinkSetSoundSystem(self, emu, argp):
        return 1

    @stdcall(1)
    def binkw32__BinkOpenDirectSound(self, emu, argp):
        return emu.thunk("binkw32!sound-open", None)

    @stdcall(1)
    def binkw32__BinkDDSurfaceType(self, emu, argp):
        return 10  # BINKSURFACE565

    @stdcall(2)
    def binkw32__BinkOpen(self, emu, argp):
        if emu.arg(argp, 1) & 0x04000000:  # BINKFROMMEMORY: arg is the file image
            data = emu.arg(argp, 0)
            head = bytes(emu.uc.mem_read(data, 44))
            tag = emu.buffer_sources.get(data, f"<memory {data:#x}>")
            return self._open(emu, tag, head)
        name = emu.cstr(emu.arg(argp, 0))
        host = emu.resolve_host(emu.absolute_guest(name))
        tag = emu.relative_tag(name)
        if host is None or not host.is_file():
            emu.trace.files.append(("missing", tag))
            emu.trace.log.append(f"BinkOpen missing {name!r} arg={emu.arg(argp,0):#x} flags={emu.arg(argp,1):#x} (cwd {emu.cwd})")
            return 0
        emu.trace.files.append(("read", tag))
        return self._open(emu, tag, host.open("rb").read(44))

    def _open(self, emu, tag, head):
        frames, width, height, rate, div = (struct.unpack_from("<I", head, o)[0] for o in (8, 20, 24, 28, 32))
        handle = emu.alloc(0x200)
        emu.uc.mem_write(handle, struct.pack("<7I", width, height, frames, 1, 0, rate, div))
        self.movies[handle] = {"tag": tag, "start": emu.clock_ms, "frames": frames, "rate": rate, "div": div or 1}
        emu.trace.movies.append((emu.frame, "open", tag, frames))
        return handle

    def _frame(self, emu, handle):
        return emu.read_u32(handle + 12)

    @stdcall(1)
    def binkw32__BinkWait(self, emu, argp):
        handle = emu.arg(argp, 0)
        movie = self.movies.get(handle)
        if movie is None:
            return 0
        due = movie["start"] + (self._frame(emu, handle) - 1) * 1000 * movie["div"] // movie["rate"]
        if emu.clock_ms < due:
            emu.clock_ms += 1  # the game spins on BinkWait; real time passes
            return 1
        return 0

    @stdcall(1)
    def binkw32__BinkDoFrame(self, emu, argp):
        handle = emu.arg(argp, 0)
        movie = self.movies.get(handle)
        if movie:
            emu.trace.movies.append((emu.frame, "frame", movie["tag"], self._frame(emu, handle)))
        return 0

    @stdcall(1)
    def binkw32__BinkNextFrame(self, emu, argp):
        handle = emu.arg(argp, 0)
        frame = self._frame(emu, handle)
        emu.write_u32(handle + 16, frame)
        emu.write_u32(handle + 12, frame + 1)
        return None

    @stdcall(3)
    def binkw32__BinkGoto(self, emu, argp):
        handle, frame = emu.arg(argp, 0), emu.arg(argp, 1)
        movie = self.movies.get(handle)
        emu.write_u32(handle + 12, frame)
        if movie:
            movie["start"] = emu.clock_ms - (frame - 1) * 1000 * movie["div"] // movie["rate"]
            emu.trace.movies.append((emu.frame, "goto", movie["tag"], frame))
        return None

    @stdcall(3)
    def binkw32__BinkGetKeyFrame(self, emu, argp):
        return emu.arg(argp, 1)

    @stdcall(7)
    def binkw32__BinkCopyToBuffer(self, emu, argp):
        handle = emu.arg(argp, 0)
        movie = self.movies.get(handle)
        if movie:
            emu.trace.movies.append((emu.frame, "copy", movie["tag"], self._frame(emu, handle)))
        return 0

    @stdcall(3)
    def binkw32__BinkSetVolume(self, emu, argp):
        return None

    @stdcall(2)
    def binkw32__BinkPause(self, emu, argp):
        return 0

    @stdcall(1)
    def binkw32__BinkClose(self, emu, argp):
        movie = self.movies.pop(emu.arg(argp, 0), None)
        if movie:
            emu.trace.movies.append((emu.frame, "close", movie["tag"], 0))
        return None


class Mmio:
    """Buffered mmio over whole-file guest buffers (DSUtil-style WAV reads)."""

    def __init__(self, com):
        self.com = com
        self.emu = com.emu
        self.files = {}

    @stdcall(3)
    def winmm__mmioOpenA(self, emu, argp):
        name = emu.cstr(emu.arg(argp, 0))
        info, flags = emu.arg(argp, 1), emu.arg(argp, 2)
        tag = emu.relative_tag(name)
        if flags & 0x3:  # write access
            data = bytearray()
        else:
            host = emu.resolve_host(emu.absolute_guest(name))
            if host is None or not host.is_file():
                emu.trace.files.append(("missing", tag))
                if info:
                    emu.write_u32(info + 12, 257)  # MMIOERR_FILENOTFOUND
                return 0
            data = bytearray(host.read_bytes())
        emu.trace.files.append(("read" if not flags & 3 else "write", tag))
        buf = emu.alloc(len(data) + 16)
        emu.uc.mem_write(buf, bytes(data))
        h = emu.new_handle({"tag": tag, "data": data, "buf": buf, "pos": 0, "write": bool(flags & 3)})
        self.files[h] = emu.handles[h]
        self.com.last_wave = tag
        return h

    @stdcall(2)
    def winmm__mmioClose(self, emu, argp):
        f = self.files.pop(emu.arg(argp, 0), None)
        if f:
            emu.free(f["buf"])
            emu.handles.pop(emu.arg(argp, 0), None)
        return 0

    @stdcall(3)
    def winmm__mmioRead(self, emu, argp):
        f = self.files.get(emu.arg(argp, 0))
        out, count = emu.arg(argp, 1), emu.arg(argp, 2)
        chunk = bytes(f["data"][f["pos"]:f["pos"] + count])
        emu.uc.mem_write(out, chunk)
        f["pos"] += len(chunk)
        return len(chunk)

    @stdcall(3)
    def winmm__mmioWrite(self, emu, argp):
        f = self.files.get(emu.arg(argp, 0))
        data = bytes(emu.uc.mem_read(emu.arg(argp, 1), emu.arg(argp, 2)))
        f["data"][f["pos"]:f["pos"] + len(data)] = data
        f["pos"] += len(data)
        return len(data)

    @stdcall(3)
    def winmm__mmioSeek(self, emu, argp):
        f = self.files.get(emu.arg(argp, 0))
        offset, origin = emu.arg(argp, 1), emu.arg(argp, 2)
        if offset & 0x80000000:
            offset -= 1 << 32
        f["pos"] = {0: 0, 1: f["pos"], 2: len(f["data"])}[origin] + offset
        return f["pos"]

    @stdcall(4)
    def winmm__mmioDescend(self, emu, argp):
        f = self.files.get(emu.arg(argp, 0))
        ck, parent, flags = emu.arg(argp, 1), emu.arg(argp, 2), emu.arg(argp, 3)
        want_id = emu.read_u32(ck)
        want_type = emu.read_u32(ck + 8)
        end = len(f["data"])
        if parent:
            end = emu.read_u32(parent + 12) + emu.read_u32(parent + 4)
        data = f["data"]
        while f["pos"] + 8 <= end:
            cid, size = struct.unpack_from("<II", data, f["pos"])
            start = f["pos"] + 8
            ctype = struct.unpack_from("<I", data, start)[0] if cid in (0x46464952, 0x5453494C) else 0
            hit = (not flags & 0x70 or
                   (flags & 0x20 and cid == 0x46464952 and ctype == want_type) or
                   (flags & 0x40 and cid == 0x5453494C and ctype == want_type) or
                   (flags & 0x10 and cid == want_id))
            if hit:
                emu.uc.mem_write(ck, struct.pack("<IIIII", cid, size, ctype, start, 0))
                f["pos"] = start + (4 if ctype else 0)
                return 0
            f["pos"] = start + size + (size & 1)
        return 265  # MMIOERR_CHUNKNOTFOUND

    @stdcall(3)
    def winmm__mmioAscend(self, emu, argp):
        f = self.files.get(emu.arg(argp, 0))
        ck = emu.arg(argp, 1)
        start, size = emu.read_u32(ck + 12), emu.read_u32(ck + 4)
        flags = emu.read_u32(ck + 16)
        if flags & 0x2:  # MMIO_DIRTY: fix up written chunk size
            size = f["pos"] - start
            struct.pack_into("<I", f["data"], start - 4, size)
        f["pos"] = start + size + (size & 1)
        return 0

    @stdcall(3)
    def winmm__mmioCreateChunk(self, emu, argp):
        f = self.files.get(emu.arg(argp, 0))
        ck, flags = emu.arg(argp, 1), emu.arg(argp, 2)
        cid = 0x46464952 if flags & 0x20 else 0x5453494C if flags & 0x40 else emu.read_u32(ck)
        header = struct.pack("<II", cid, 0) + (struct.pack("<I", emu.read_u32(ck + 8)) if flags & 0x60 else b"")
        f["data"][f["pos"]:f["pos"]] = header
        emu.uc.mem_write(ck, struct.pack("<IIIII", cid, 0, emu.read_u32(ck + 8), f["pos"] + 8, 2))
        f["pos"] += len(header)
        return 0

    def _sync_info(self, emu, f, info):
        emu.uc.mem_write(f["buf"], bytes(f["data"]))
        emu.write_u32(info + 20, len(f["data"]))
        emu.write_u32(info + 24, f["buf"])
        emu.write_u32(info + 28, f["buf"] + f["pos"])
        emu.write_u32(info + 32, f["buf"] + len(f["data"]))
        emu.write_u32(info + 36, f["buf"] + len(f["data"]))
        emu.write_u32(info + 40, 0)
        emu.write_u32(info + 44, len(f["data"]))

    @stdcall(3)
    def winmm__mmioGetInfo(self, emu, argp):
        f = self.files.get(emu.arg(argp, 0))
        info = emu.arg(argp, 1)
        emu.uc.mem_write(info, b"\0" * 72)
        self._sync_info(emu, f, info)
        emu.write_u32(info + 68, emu.arg(argp, 0))
        return 0

    @stdcall(3)
    def winmm__mmioSetInfo(self, emu, argp):
        f = self.files.get(emu.arg(argp, 0))
        f["pos"] = emu.read_u32(emu.arg(argp, 1) + 28) - f["buf"]
        return 0

    @stdcall(3)
    def winmm__mmioAdvance(self, emu, argp):
        f = self.files.get(emu.arg(argp, 0))
        info = emu.arg(argp, 1)
        f["pos"] = emu.read_u32(info + 28) - f["buf"]
        self._sync_info(emu, f, info)
        return 0


class Com:
    def __init__(self, emu):
        self.emu = emu
        self.gdi = Gdi(self)
        self.bink = Bink(self)
        self.mmio = Mmio(self)
        self.surfaces = {}
        self.next_surface = 1
        self.devices = {}
        self.acquired = set()
        self.buffers = {}
        self.last_wave = ""
        self.primary = None

    # ---------------------------------------------------------------- DDraw
    @stdcall(4)
    def ddraw__DirectDrawCreateEx(self, emu, argp):
        out = emu.arg(argp, 1)
        emu.write_u32(out, emu.new_object("IDirectDraw7", IDirectDraw7, self))
        return 0

    def _ok(n):
        @stdcall(n)
        def fn(self, emu, argp):
            return 0
        return fn

    IDirectDraw7_QueryInterface = _ok(3)
    IDirectDraw7_AddRef = stdcall(1)(lambda self, emu, argp: 1)
    IDirectDraw7_Release = stdcall(1)(lambda self, emu, argp: 0)
    IDirectDraw7_SetCooperativeLevel = _ok(3)
    IDirectDraw7_SetDisplayMode = _ok(6)
    IDirectDraw7_RestoreDisplayMode = _ok(1)
    IDirectDraw7_RestoreAllSurfaces = _ok(1)
    IDirectDraw7_TestCooperativeLevel = _ok(1)
    IDirectDraw7_WaitForVerticalBlank = _ok(3)
    IDirectDraw7_FlipToGDISurface = _ok(1)

    @stdcall(4)
    def IDirectDraw7_GetAvailableVidMem(self, emu, argp):
        for i in (2, 3):
            if emu.arg(argp, i):
                emu.write_u32(emu.arg(argp, i), 64 << 20)
        return 0

    @stdcall(3)
    def IDirectDraw7_GetCaps(self, emu, argp):
        for i in (1, 2):
            p = emu.arg(argp, i)
            if p:
                size = emu.read_u32(p)
                emu.uc.mem_write(p + 4, b"\0" * max(0, size - 4))
        return 0

    @stdcall(2)
    def IDirectDraw7_GetDisplayMode(self, emu, argp):
        self._write_desc(emu, emu.arg(argp, 1), SurfaceObj(0, 640, 480, 0))
        return 0

    @stdcall(4)
    def IDirectDraw7_CreateClipper(self, emu, argp):
        emu.write_u32(emu.arg(argp, 2), emu.new_object("IDirectDrawClipper", IDirectDrawClipper, self))
        return 0

    IDirectDrawClipper_SetHWnd = _ok(3)
    IDirectDrawClipper_Release = stdcall(1)(lambda self, emu, argp: 0)

    @stdcall(5)
    def IDirectDraw7_CreatePalette(self, emu, argp):
        emu.write_u32(emu.arg(argp, 3), emu.new_object("IDirectDrawPalette", IDirectDrawPalette, self))
        return 0

    IDirectDrawPalette_Release = stdcall(1)(lambda self, emu, argp: 0)

    def _surface(self, emu, obj):
        return self.surfaces.get(obj)

    def _new_surface(self, emu, width, height, caps):
        obj = emu.new_object("IDirectDrawSurface7", IDirectDrawSurface7, self)
        s = SurfaceObj(self.next_surface, width, height, caps)
        self.next_surface += 1
        self.surfaces[obj] = s
        return obj, s

    @stdcall(4)
    def IDirectDraw7_CreateSurface(self, emu, argp):
        desc, out = emu.arg(argp, 1), emu.arg(argp, 2)
        flags, height, width = struct.unpack("<III", bytes(emu.uc.mem_read(desc + 4, 12)))
        caps = emu.read_u32(desc + 104)
        if caps & DDSCAPS_PRIMARYSURFACE:
            width, height = 640, 480
        obj, s = self._new_surface(emu, width, height, caps)
        if caps & DDSCAPS_PRIMARYSURFACE:
            self.primary = s
            if flags & 0x20 and emu.read_u32(desc + 20):
                back, b = self._new_surface(emu, 640, 480, DDSCAPS_BACKBUFFER)
                s.attached = back
                b.tag = "<backbuffer>"
            s.tag = "<primary>"
        emu.write_u32(out, obj)
        return 0

    @stdcall(1)
    def IDirectDrawSurface7_AddRef(self, emu, argp):
        return 1

    @stdcall(1)
    def IDirectDrawSurface7_Release(self, emu, argp):
        self.surfaces.pop(emu.arg(argp, 0), None)
        return 0

    @stdcall(3)
    def IDirectDrawSurface7_GetAttachedSurface(self, emu, argp):
        s = self._surface(emu, emu.arg(argp, 0))
        if s is None or s.attached is None:
            return 0x887600FF
        emu.write_u32(emu.arg(argp, 2), s.attached)
        return 0

    @stdcall(2)
    def IDirectDrawSurface7_SetClipper(self, emu, argp):
        return 0

    @stdcall(2)
    def IDirectDrawSurface7_SetPalette(self, emu, argp):
        return 0

    @stdcall(1)
    def IDirectDrawSurface7_IsLost(self, emu, argp):
        return 0

    @stdcall(1)
    def IDirectDrawSurface7_Restore(self, emu, argp):
        return 0

    @stdcall(3)
    def IDirectDrawSurface7_SetColorKey(self, emu, argp):
        s = self._surface(emu, emu.arg(argp, 0))
        key = emu.arg(argp, 2)
        if s is not None and key:
            s.color_key = emu.read_u32(key) & 0xFFFF
        return 0

    @stdcall(2)
    def IDirectDrawSurface7_GetPixelFormat(self, emu, argp):
        emu.uc.mem_write(emu.arg(argp, 1), struct.pack("<8I", 32, 0x40, 0, 16, 0xF800, 0x07E0, 0x001F, 0))
        return 0

    def _write_desc(self, emu, desc, s, pointer=0):
        size = emu.read_u32(desc) or 124
        data = bytearray(size)
        struct.pack_into("<IIIIi", data, 0, size, 0x100F | (0x800 if pointer else 0), s.height, s.width, s.width * 2)
        struct.pack_into("<I", data, 36, pointer)
        struct.pack_into("<8I", data, 72, 32, 0x40, 0, 16, 0xF800, 0x07E0, 0x001F, 0)
        struct.pack_into("<I", data, 104, s.caps)
        emu.uc.mem_write(desc, bytes(data))

    @stdcall(2)
    def IDirectDrawSurface7_GetSurfaceDesc(self, emu, argp):
        s = self._surface(emu, emu.arg(argp, 0))
        desc = emu.arg(argp, 1)
        size = emu.read_u32(desc)
        emu.trace.log.append(f"GetSurfaceDesc dwSize={size:#x}") if size != 0x7C else None
        if size != 0x7C:
            return 0x80070057  # DDERR_INVALIDPARAMS: DirectDraw validates dwSize
        self._write_desc(emu, desc, s)
        return 0

    @stdcall(5)
    def IDirectDrawSurface7_Lock(self, emu, argp):
        s = self._surface(emu, emu.arg(argp, 0))
        desc = emu.arg(argp, 2)
        if not s.locked:
            s.locked = emu.alloc(s.width * s.height * 2, zero=False)
        emu.uc.mem_write(s.locked, s.pix.tobytes())
        self._write_desc(emu, desc, s, s.locked)
        return 0

    @stdcall(2)
    def IDirectDrawSurface7_Unlock(self, emu, argp):
        s = self._surface(emu, emu.arg(argp, 0))
        if s.locked:
            data = bytes(emu.uc.mem_read(s.locked, s.width * s.height * 2))
            s.pix[:] = np.frombuffer(data, np.uint16).reshape(s.height, s.width)
        return 0

    @stdcall(2)
    def IDirectDrawSurface7_GetDC(self, emu, argp):
        s = self._surface(emu, emu.arg(argp, 0))
        s.dc = self.gdi.new_dc(surface=s)
        emu.write_u32(emu.arg(argp, 1), s.dc)
        return 0

    @stdcall(2)
    def IDirectDrawSurface7_ReleaseDC(self, emu, argp):
        self.gdi.objects.pop(emu.arg(argp, 1), None)
        return 0

    def _rect(self, emu, ptr, s):
        if not ptr:
            return (0, 0, s.width, s.height)
        return struct.unpack("<4i", bytes(emu.uc.mem_read(ptr, 16)))

    @stdcall(6)
    def IDirectDrawSurface7_Blt(self, emu, argp):
        dst = self._surface(emu, emu.arg(argp, 0))
        drect_p, src_obj, srect_p, flags, fx = (emu.arg(argp, i) for i in range(1, 6))
        src = self._surface(emu, src_obj)
        drect = self._rect(emu, drect_p, dst)
        if flags & DDBLT_COLORFILL:
            colour = emu.read_u32(fx + 80) & 0xFFFF
            l, t, r, b = drect
            dst.pix[max(t, 0):max(b, 0), max(l, 0):max(r, 0)] = colour
            emu.trace.draws.append(Draw(emu.frame, "fill", dst.ident, 0, f"#{colour:04x}", None, drect, flags))
            return 0
        if src is None:
            return 0x80070057
        srect = self._rect(emu, srect_p, src)
        key = src.color_key if flags & DDBLT_KEYSRC else None
        if flags & DDBLT_KEYSRCOVERRIDE:
            key = emu.read_u32(fx + 0x64) & 0xFFFF  # ddckSrcColorkey.low
        _stretch(dst.pix, drect, src.pix, srect, key)
        emu.trace.draws.append(Draw(emu.frame, "blt", dst.ident, src.ident, src.tag, srect, drect, flags))
        return 0

    @stdcall(6)
    def IDirectDrawSurface7_BltFast(self, emu, argp):
        dst = self._surface(emu, emu.arg(argp, 0))
        x, y, src_obj, srect_p, trans = (emu.arg(argp, i) for i in range(1, 6))
        x, y = (v - (1 << 32) if v & 0x80000000 else v for v in (x, y))
        src = self._surface(emu, src_obj)
        if src is None:
            return 0x80070057
        srect = self._rect(emu, srect_p, src)
        key = src.color_key if trans & DDBLTFAST_SRCCOLORKEY else None
        w, h = srect[2] - srect[0], srect[3] - srect[1]
        _copy(dst.pix, x, y, src.pix, srect[0], srect[1], w, h, key)
        emu.trace.draws.append(Draw(emu.frame, "fast", dst.ident, src.ident, src.tag, srect, (x, y, x + w, y + h), trans))
        return 0

    @stdcall(3)
    def IDirectDrawSurface7_Flip(self, emu, argp):
        s = self._surface(emu, emu.arg(argp, 0))
        back = self.surfaces.get(s.attached)
        if back is not None:
            s.pix[:] = back.pix
        emu.trace.draws.append(Draw(emu.frame, "flip", s.ident, 0, "", None, None, 0))
        self.presented = s.pix.copy()
        return 0

    # ---------------------------------------------------------------- DInput
    @stdcall(5)
    def dinput8__DirectInput8Create(self, emu, argp):
        emu.write_u32(emu.arg(argp, 3), emu.new_object("IDirectInput8", IDirectInput8, self))
        return 0

    IDirectInput8_Release = stdcall(1)(lambda self, emu, argp: 0)

    @stdcall(4)
    def IDirectInput8_CreateDevice(self, emu, argp):
        guid = bytes(emu.uc.mem_read(emu.arg(argp, 1), 16))
        kind = "mouse" if guid == GUID_SysMouse else "keyboard" if guid == GUID_SysKeyboard else "other"
        obj = emu.new_object("IDirectInputDevice8", IDirectInputDevice8, self)
        self.devices[obj] = kind
        emu.write_u32(emu.arg(argp, 2), obj)
        return 0

    IDirectInputDevice8_Release = stdcall(1)(lambda self, emu, argp: 0)
    IDirectInputDevice8_SetDataFormat = _ok(2)
    IDirectInputDevice8_SetCooperativeLevel = _ok(3)
    IDirectInputDevice8_SetProperty = _ok(3)
    @stdcall(1)
    def IDirectInputDevice8_Acquire(self, emu, argp):
        self.acquired.add(emu.arg(argp, 0))
        return 0

    @stdcall(1)
    def IDirectInputDevice8_Unacquire(self, emu, argp):
        self.acquired.discard(emu.arg(argp, 0))
        return 0

    @stdcall(1)
    def IDirectInputDevice8_Poll(self, emu, argp):
        # Real devices refuse to poll until acquired; mouse/keyboard then
        # report DI_NOEFFECT because they are interrupt driven.
        return 1 if emu.arg(argp, 0) in self.acquired else DIERR_NOTACQUIRED
    IDirectInputDevice8_SetEventNotification = _ok(2)

    @stdcall(3)
    def IDirectInputDevice8_GetDeviceState(self, emu, argp):
        kind = self.devices.get(emu.arg(argp, 0))
        size, out = emu.arg(argp, 1), emu.arg(argp, 2)
        if emu.arg(argp, 0) not in self.acquired:
            return DIERR_NOTACQUIRED
        if kind == "keyboard":
            emu.uc.mem_write(out, bytes(emu.keyboard[:size]))
        else:
            dx, dy, dz, buttons = emu.mouse
            data = struct.pack("<iii", dx, dy, dz) + bytes(0x80 if buttons & (1 << i) else 0 for i in range(size - 12))
            emu.uc.mem_write(out, data[:size])
            emu.mouse[0] = emu.mouse[1] = emu.mouse[2] = 0
        return 0

    # ---------------------------------------------------------------- DSound
    @stdcall(3)
    def dsound__ord11(self, emu, argp):
        emu.write_u32(emu.arg(argp, 1), emu.new_object("IDirectSound8", IDirectSound8, self))
        return 0

    IDirectSound8_Release = stdcall(1)(lambda self, emu, argp: 0)
    IDirectSound8_SetCooperativeLevel = _ok(3)

    @stdcall(4)
    def IDirectSound8_CreateSoundBuffer(self, emu, argp):
        desc, out = emu.arg(argp, 1), emu.arg(argp, 2)
        flags, size, _, fmt = struct.unpack("<IIII", bytes(emu.uc.mem_read(desc + 4, 16)))
        obj = emu.new_object("IDirectSoundBuffer8", IDirectSoundBuffer8, self)
        avg = emu.read_u32(fmt + 8) if fmt else 0  # WAVEFORMATEX.nAvgBytesPerSec
        primary = bool(flags & 1)
        self.buffers[obj] = {"size": size, "avg": avg, "tag": "<primary>" if primary else self.last_wave,
                             "mem": 0 if primary else emu.alloc(size), "playing": False, "until": 0, "loop": False}
        emu.write_u32(out, obj)
        return 0

    @stdcall(3)
    def IDirectSound8_DuplicateSoundBuffer(self, emu, argp):
        src = self.buffers[emu.arg(argp, 1)]
        obj = emu.new_object("IDirectSoundBuffer8", IDirectSoundBuffer8, self)
        self.buffers[obj] = dict(src, playing=False, until=0, shared=True)
        src["shared"] = True  # duplicates share the sample memory
        emu.write_u32(emu.arg(argp, 2), obj)
        return 0

    @stdcall(1)
    def IDirectSoundBuffer8_Release(self, emu, argp):
        b = self.buffers.pop(emu.arg(argp, 0), None)
        if b and b["mem"] and not b.get("shared"):
            emu.free(b["mem"])
        return 0

    @stdcall(8)
    def IDirectSoundBuffer8_Lock(self, emu, argp):
        b = self.buffers[emu.arg(argp, 0)]
        offset, count = emu.arg(argp, 1), emu.arg(argp, 2)
        flags = emu.arg(argp, 7)
        if flags & 2:  # DSBLOCK_ENTIREBUFFER
            offset, count = 0, b["size"]
        emu.write_u32(emu.arg(argp, 3), b["mem"] + offset)
        emu.write_u32(emu.arg(argp, 4), min(count, b["size"] - offset))
        if emu.arg(argp, 5):
            emu.write_u32(emu.arg(argp, 5), 0)
        if emu.arg(argp, 6):
            emu.write_u32(emu.arg(argp, 6), 0)
        return 0

    IDirectSoundBuffer8_Unlock = _ok(5)
    IDirectSoundBuffer8_SetVolume = _ok(2)
    IDirectSoundBuffer8_SetPan = _ok(2)
    IDirectSoundBuffer8_SetFrequency = _ok(2)
    IDirectSoundBuffer8_SetFormat = _ok(2)
    IDirectSoundBuffer8_Restore = _ok(1)

    @stdcall(2)
    def IDirectSoundBuffer8_SetCurrentPosition(self, emu, argp):
        return 0

    @stdcall(4)
    def IDirectSoundBuffer8_Play(self, emu, argp):
        obj = emu.arg(argp, 0)
        b = self.buffers[obj]
        loop = bool(emu.arg(argp, 3) & 1)
        length_ms = b["size"] * 1000 // b["avg"] if b["avg"] else 0
        b.update(playing=True, loop=loop, until=emu.clock_ms + length_ms)
        emu.trace.sounds.append((emu.frame, "play", b["tag"], loop))
        return 0

    @stdcall(1)
    def IDirectSoundBuffer8_Stop(self, emu, argp):
        b = self.buffers.get(emu.arg(argp, 0))
        if b and b["playing"]:
            emu.trace.sounds.append((emu.frame, "stop", b["tag"], b["loop"]))
        if b:
            b["playing"] = False
        return 0

    @stdcall(2)
    def IDirectSoundBuffer8_GetStatus(self, emu, argp):
        b = self.buffers[emu.arg(argp, 0)]
        if b["playing"] and not b["loop"] and emu.clock_ms >= b["until"]:
            b["playing"] = False
        emu.write_u32(emu.arg(argp, 1), (1 | (4 if b["loop"] else 0)) if b["playing"] else 0)
        return 0

    @stdcall(3)
    def IDirectSoundBuffer8_GetCurrentPosition(self, emu, argp):
        for i in (1, 2):
            if emu.arg(argp, i):
                emu.write_u32(emu.arg(argp, i), 0)
        return 0

    @stdcall(4)
    def IDirectSoundBuffer8_GetFormat(self, emu, argp):
        return 0

    @stdcall(2)
    def IDirectSoundBuffer8_GetVolume(self, emu, argp):
        emu.write_u32(emu.arg(argp, 1), 0)
        return 0
