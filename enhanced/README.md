# Enhanced edition: native Vulkan renderer

The faithful executable keeps the original DirectDraw 7 presentation.
`btb_game_enhanced` is a separate executable that renders natively with
Vulkan 1.3: it never creates DirectDraw and has no `ddraw.dll` import (CI
checks this). Gameplay, timing, sound and input are the same recovered code
as the faithful build.

## How a frame is drawn

The game produces the same rendering operations as always: bitmap blits with
a source rectangle, clip and magenta color key, black fills, saved and
restored frames (replay, help, movie and modal underlays), decoded Bink
frames, and the cursor. In the enhanced build each one is Vulkan work on a
640x480 image (`vulkan_scene.cpp`):

- each original BMP is decoded once into a GPU texture and drawn as a quad;
  the fragment shader fetches exact texels and discards `0xFF00FF`;
- saved frames are GPU image copies, so underlays and the last frame never
  leave the GPU;
- native Bink frames are uploaded as Y/U/V/A planes and converted with the
  original integer BT.601 math and alpha blend in a fragment shader, either
  straight into the frame (full-screen movies) or into a GPU movie surface
  that keeps its pixels between frames and is copied into the frame
  (Spud Skate, Fireworks, walkthrough clips);
- the frame is then scaled to the window by the presenter
  (`vulkan_presenter.cpp`).

There is no CPU frame composition and no per-frame frame upload. The CPU
only decodes (BMP files once, Bink streams per frame) and reads the frame
back when printing.

`include/btb/frame_scene.hpp` defines these operations;
`include/btb/cpu_frame_scene.hpp` is the CPU reference implementation. The
differential test `vulkan_scene_test.cpp` runs hundreds of random clears,
keyed/opaque/clipped blits, movie writes, alpha-blended Bink frames,
movie surfaces, saved-frame copies and the cursor overlay on both, and requires every pixel
to match. CI runs it on Mesa's software Vulkan driver with the validation
and synchronization layers enabled.

## Windows build

Install the Vulkan SDK (1.3 or later; it includes `slangc`) and a GPU driver
with Vulkan 1.3.

```powershell
cmake -S . -B build/enhanced -A x64 -DBTB_BUILD_ENHANCED=ON -DBTB_REQUIRE_VULKAN=ON -DBTB_REQUIRE_SLANG=ON
cmake --build build/enhanced --config Release --target btb_game_enhanced
build/enhanced/Release/btb_game_enhanced.exe --native-original "C:\Games\Bob Builds a Park"
```

The shaders are compiled from `shaders/scene.slang` and built into the
executable, so `btb_game_enhanced.exe` is the only file needed.
`Launch.cmd` sets a few defaults for the current session only.

## Window and display

A resizable 4:3 window with black bars as needed; F11 toggles borderless
fullscreen on the current monitor. By default the 640x480 picture is scaled
by whole numbers with nearest-neighbor, so pixels stay sharp at 1440p and 4K.

Settings (environment variables, read at start):

- `BTB_FRACTIONAL_SCALE=1`: fill as much of the window as possible.
- `BTB_LINEAR_FILTER=1`: smooth scaling instead of sharp pixels.
- `BTB_MAX_FPS`: presentation cap, default 240; `0` for none.
- `BTB_PRESENT_MODE`: `fifo` (default, vsync), `mailbox` or `immediate`.
  `BTB_UNCAPPED_PRESENT=1` requests `immediate` when no mode is set.
- `BTB_SHOW_FPS=1`: the title bar shows presents per second and game frames
  per second.
- `BTB_HARDWARE_CURSOR=0`: draw the arrow with Vulkan instead of a Windows
  cursor (see below).
- `BTB_DISABLE_LATE_CURSOR=1`: show the arrow where the game drew it.
- `BTB_DISCORD_APP_ID`, `BTB_DISCORD_LARGE_IMAGE`, `BTB_DISABLE_DISCORD`:
  Discord Rich Presence showing the current activity. A missing Discord
  client never affects the game.

The game still runs on its original 16 ms timer. Higher refresh rates only
make presentation and the pointer smoother.

## Cursor

The game draws its default arrow last in each frame. The renderer keeps the
frame without it, so the arrow can follow the pointer faster than the game
updates:

- by default Windows draws the arrow as a native cursor built from the
  original 19x19 bitmap, scaled to the picture, so moving the mouse costs no
  rendering at all;
- otherwise (or if the cursor cannot be created) the renderer redraws the
  arrow over the saved frame at the newest pointer position on each present.

Activity-specific cursors and dragged pieces stay exactly as the game drew
them.

## Not yet verified

Pixel equality is proven against the CPU reference on a software Vulkan
driver. Live play on real GPUs, and how often it presents on a given
display, have not been measured.
