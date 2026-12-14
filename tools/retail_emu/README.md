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

Both runners interpret the same state-driven script; `scripts.py` documents
the ops (`wait_state`, `wait`, `frames`, `move`, `click`, `key`, `hold`,
`release`, `char`, `mark`). Waiting on the 68-state dispatcher
(`0x0044DE14` / `dispatcher.current_state`) instead of frame numbers keeps
the two games aligned even though the original's frames stretch while it
spin-waits on Bink. Inside an activity, scripts anchor on its run state and
then count `frames`, so in-game input lands on the same game frame on both
sides.

Input timing follows the original: DirectInput is polled at the end of
`RunActiveGameFrame`, so the rebuild sees a script's input one frame later,
exactly as the original does.

## What the comparison checks

- the sequence of dispatcher states;
- every managed/backing/sample sound started, in order;
- `rand()` consumption per state visit (`randdiff.py <out>`), from the CRT
  LCG on both sides;
- the composed 640x480 frame at each `mark` (original: its own DirectDraw
  output; rebuild: its ordered draw list composed from the same BMPs).
  `PreparePlayAgainTransition` (0042CFD0) captures the back buffer and the
  play-again screen redraws it under keyed art; the rebuild records both
  events and the compositor repaints the captured frame.

Bink frames are not decoded on the original side, so screens that show a
movie are not pixel-compared. `compare.py --reuse` re-scores the traces
already in the output folder without running either game again;
`--rebuild-only` keeps the original trace and re-runs only the rebuild.

## Results

Every script below matches the original exactly: the same states, the same
sounds in the same order, the same `rand()` draws and identical pixels at
every mark.

| Script | Covers |
|---|---|
| `new_player`, `profile_screen` | profile signs, name entry, welcome voice |
| `dino` | Dinosaur Discovery |
| `squirrel` | Squirrel's Skyscraper |
| `park` | Park Designer |
| `fireworks` | Fireworks |
| `spud_maze` | Spud Skate (the script name predates the activity names) |
| `spud_skate` | Spud Maze, including walking and a repair |
| `spud_maze_pilchard` | Spud Maze left running until Pilchard spawns, roams and speaks |
| `adventure1` | the Adventure Playground maze |
| `maze_spud` | the Adventure Playground maze walked with the arrow keys while Spud roams and talks |
| `adventure2`, `golf_full` | Golf: five shots, end voices, the play-again prompt |
| `bobs_band` | Bob's Band editor |
| `herding`, `herding_full` | Pets Corner on Medium: mouse and arrow-key steering, a food pickup, a follower, the wrong-pen voice, Scruffty's patrol |
| `herding_complete` | Pets Corner on Easy played to the end: each food, all nine animals penned, the closing voice and the play-again state |

A match covers the paths a script exercises, not every branch of an
activity.

The sound table is positional: the SoundManager (00402B00) stores each
`binklist.txt` filename at its row, and the number on the row is never used
for playback. 43 rows list a different number (row 938 is `ZPC_PIC_06.wav`
but lists 939); `herding_full` caught the rebuild keying on that number.

## Behaviour of the original game

These are reproduced, not fixed, in the faithful build:

- `0x00406CB0` calls `fclose(NULL)` and crashes when `Exe\error.txt` is
  absent.
- The Maze and the Spud Maze share one block of globals, and neither init
  resets all of it: Bob's facing, previous position, movement axis, slide
  state and the roaming character's fields carry over between plays and
  between the two activities (`retail_maze_shared_globals.hpp`).
- Both mazes restart the hurry voice on every frame while the timer reads
  15 seconds.
- The Spud Maze's Pilchard repeat guards (`0x0051453C`, `0x00514548`) are
  tested but never written.
- Golf always gives five shots; the per-difficulty attempts in
  `golfdata.txt` are read and never used. The flight counter `0x0050AF08`
  is never reset, so the ball's step cadence carries over between games.
  The comment block in `golfdata.txt` mislabels the hole hot spot and the
  frame size.
- Pets Corner: windowed play forces Easy. The follower count `0x0050B31C`
  is only ever decremented. A follower that reaches its pen slot steers by
  a stale angle, an animal's direction is not wrapped after the fence
  pushes it back, a `rand()` is drawn and discarded on pen entry, and the
  animals' sprite left edge carries over between plays.
- Bob's Band reads the conductor positions and sizes from
  `machinedata.txt` and discards them; the executable's own table is used.
