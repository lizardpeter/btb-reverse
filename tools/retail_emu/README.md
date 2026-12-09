# Retail differential harness

Runs the **unmodified retail executable** (SHA-256 `c6e35972…`) headlessly in
Unicorn and compares it with the reconstruction, screen by screen.

Only the operating-system boundary is replaced: every Win32, DirectDraw7,
DirectInput8, DirectSound8, GDI, mmio and binkw32 import is a small
deterministic provider (`providers.py`, `com.py`) that records what the game
asked for. Surfaces hold real RGB565 pixels, so the original's frames are its
own rendering. Saves stay in memory; nothing is written to the game folder.

The game files are never bundled. Point the tools at an installed copy or the
CD contents (the folder that holds `Exe/`, `Data/` and `loaddata/`).

## Use

```bash
pip install unicorn numpy pillow capstone
cmake --build build --target btb_headless_game_trace

# One script through both games; writes report.md and side-by-side PNGs.
python tools/retail_emu/compare.py <game-root> tools/retail_emu/scripts/profile_screen.txt out/

# Original only, with periodic screenshots.
python tools/retail_emu/run.py <game-root> --frames 3000 --png-every 250 --out out/original
```

## Scripts

Both runners interpret the same state-driven script (`scripts.py` documents
the ops): `wait_state`, `wait`, `move`, `click`, `key`, `char`, `mark`.
Waiting on the 68-state dispatcher (`0x0044DE14` / `dispatcher.current_state`)
instead of frame numbers keeps the two games aligned even though the
original's frames stretch while it spin-waits on Bink.

## What the comparison checks

- the sequence of dispatcher states;
- every managed/backing/sample sound started, in order;
- the composed 640x480 frame at each `mark` (original: its own DirectDraw
  output; rebuild: its ordered draw list composed from the same BMPs).

Bink frames are not decoded on the original side, so screens that show a
movie are not pixel-compared.

## Findings so far

- The profile-screen welcome voice (`RunMainGameFlow` case 1, 0042A53D) and
  its click gate (sound-manager byte +0x7FB) were missing from the
  reconstruction; fixed and covered by `tests/profile_introduction_voice_test.cpp`.
- Retail `0x00406CB0` calls `fclose(NULL)` and crashes when `Exe\error.txt`
  is absent (recorded for the enhanced build).
