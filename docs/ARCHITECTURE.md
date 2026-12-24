# Architecture

## Modules

Each directory in `src` is a static library that may use only those below it.

```
ui             main window, canvas widgets, dialogs; ui/features        Qt Widgets
feature modules  one directory each: selection, motifs, macros, ...    mostly no Qt
application    sessions, background files and operations, editor state  Qt Core/Gui
gpu            viewport on QRhi          fileio   projects, images     Qt Gui
rendering      layer blending, tile pyramid, view maths, CPU viewport  no Qt
tools          tool framework, basic tools                             no Qt
operations     described, parameterised commands on whole designs      no Qt
document       state, commands, undo, observers                        no Qt
rapport        geometry of repeats                                     no Qt
raster         tiled copy-on-write pixels                              no Qt
files          safe replacement of files                               Qt Core
colors   core  colours, palettes, geometry, units, threads, logging    no Qt
```

[EXTENDING.md](EXTENDING.md) explains how to add a feature module.

## From pointer to screen

1. `CanvasViewport` maps the pointer to a design pixel and passes it to the running
   `ToolInteraction`.
2. The tool writes through a `PixelEdit`. The document keeps the previous tiles and
   tells its observers which rectangle changed.
3. The viewport marks that rectangle stale in the `TilePyramid`.
4. When the surface paints, the pyramid recomputes only stale regions of visible
   tiles. The GPU surface uploads those regions; the CPU surface redraws the
   matching part of its frame.

## Decisions

**Tiles are 128 × 128 pixels, copy-on-write, and may be absent.** Undo steps,
snapshots for background saving and canvas resizes share unchanged tiles. A filled
background costs one tile however large the canvas is.

**The document is a plain value (`DocumentState`) inside a `Document`.** Copying the
value gives a consistent snapshot that a worker thread can save while the user goes
on drawing. `Document` adds history and notifications and is the only way to change
it. A saved snapshot remembers its history state, so edits made during a save remain
marked as unsaved.

**Menu commands are operations: state in, state out.** An operation gets a snapshot
and returns the next state. The runner executes it on a worker thread and applies the
result as one undo step, but only if the design has not changed meanwhile. Previews
use the same path and end in `Document::setPreview()`. Macros store operation ids and
parameters.

**The repeat preview draws the same tiles several times.** `RapportLayout` computes
where copies lie. Both viewports place the cached tiles there, so any number of
repeats costs no pixel memory. Only one direction may shift, because shifting both
would make copies overlap.

**Undo keeps tiles, bounded by memory** (512 MB) instead of a number of steps.

**8-bit sRGB with straight alpha.** Design colours must come back exactly as they
were drawn; premultiplied storage would lose them at low alpha. Tiles are
premultiplied only for display. Blending uses the encoded sRGB values, like most
design software. Image import converts RGB profiles
other than sRGB, such as Adobe RGB of scanners, and leaves all other values alone.

**Zoom counts device pixels.** At 100 % one design pixel is one screen pixel at any
Windows scaling factor, and the canvas origin is rounded to whole screen pixels.

**One pyramid, two presenters.** Layers are blended on the CPU, once, for both
viewports. The CPU viewport defines the correct picture, and a test compares the GPU
output with it. This keeps the GPU optional.

**QRhi through `QRhiWidget`** gives Direct3D 11 on Windows, Metal on macOS and OpenGL
on Linux from one code path. QRhi is only semi-public, so its API may change between
Qt minor versions. Its use is confined to `src/gpu`, `CanvasSurface.cpp` and one test.
If creating or drawing fails, the canvas switches to the CPU by itself.

**An own container format instead of ZIP or SQLite.** Tiles need a size check before
they are decompressed, a checksum each and early detection of truncation. A chunked
file does that in few lines without another dependency. See
[FILE_FORMAT.md](FILE_FORMAT.md).

**Menus contain only what works.** Each feature module adds its own commands; a
build without a module has no entries for it.

**Own helpers for saving and background work.** Files are written with `SaveFile`
(`src/files`), because Windows refuses to replace a file that a virus scanner or
cloud folder is reading. Background work goes through `runInBackground()`
(`src/application/Background.h`), because `QFuture::then()` calls its handler in the
middle of the caller when the work has finished already.
