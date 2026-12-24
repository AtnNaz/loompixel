# Development status

Version 0.1.0, 24 December 2026. Windows x64 is the primary platform.

## Platforms

| Platform | State |
|---|---|
| Windows x64 | Built with MSVC 2022 and Qt 6.8.3 on GitHub's Windows Server 2022 runner. All tests pass there. The MSI is installed, started with Direct3D 11 (software device) and uninstalled on every push. Not yet tried by hand on Windows 10 or 11, nor on a real graphics card |
| macOS ARM64 | Built with Qt 6.12.1 on macOS 27. All tests pass, also under address, undefined-behaviour and thread sanitizers. Runs with Metal; the DMG builds |
| macOS Intel | CI job defined, never run |
| Linux x86_64 | CI job, DEB and RPM defined, never run. No AppImage |

## Completed

**Phase 0:** module structure, CMake presets, coding standards, logging, error
handling, automated tests, Windows CI.

**Phase 1:**

- Main window with native menus, tool bars, dockable panels, status bar, tabs for
  several documents, light, dark and system themes, saved layout, editable shortcuts
- Document model with layers, palette, physical properties and metadata; undo and
  redo limited by memory
- Tile-based raster engine up to 32768 × 32768 pixels
- Canvas on the GPU (Direct3D 11, Metal, OpenGL) with automatic CPU fallback, zoom
  from 0.8 % to 12800 %, pan, pixel grid, adjustable design grid
- Pencil and eraser (1 to 256 px, square or round), colour picker, hand
- Canvas size, palette editing, density and physical size in mm, cm, m and inches
- `.loompixel` projects, saved in the background and replaced atomically
- Import and export of PNG, JPEG, BMP and TIFF

## Incomplete

Known limits of what exists:

- Layers are stored, blended and edited, but there is no layer panel yet. A design
  gets several layers only from a project file.
- Colour profiles are ignored, and 16-bit images are reduced to 8 bits per channel.
- Graphics tablets work as a mouse, without pressure.
- The interface is in English only. All texts are prepared for translation.
- No autosave, crash recovery or backup copies.
- No code signing: Windows SmartScreen and macOS Gatekeeper will warn.
- Opening a project from Explorer while LoomPixel runs starts a second program.
- OpenCV, libvips and SQLite are not used yet; no finished feature needs them.

Not started: phases 2 to 8, that is selections and transforms, layer panel, fill and
shape tools, colour statistics and reduction, colourways, rapport, motifs, pattern
brushes, macros, production and reports, simulation, Jacquard, and plugins. Their
menus do not exist, so the program shows nothing that does not work.

## Known bugs

None open. A review of the whole code on 24 December 2026 reported 25 defects. The
22 that were confirmed are fixed, most with a regression test; the other three were
already solved by adding libtiff to the Windows build.

Not verified on a real system: the question about unsaved work when Windows signs out
or shuts down (follows Qt's documented behaviour), and 125 to 175 % display scaling
on Windows.

Builds without libtiff (currently the macOS packages from CI) use Qt's TIFF plugin,
which rounds semi-transparent colours and densities.

## Tests

| Suite | Tests | Windows | macOS ARM64 |
|---|---|---|---|
| Engine (GoogleTest, no Qt) | 60 | pass | pass |
| Files and GPU against CPU (GoogleTest) | 25 | pass | pass |
| Main window (Qt Test, CPU canvas) | 23 | pass | pass |

## Performance

Apple M5 Max, 18 threads, release build, `loom_benchmark`. No numbers from Windows
hardware or from a slower computer exist yet.

Design: 16384 x 16384, 2 layers, 2048 MB of tiles.

| Operation (viewport 3840 x 2160)                           | median ms |  worst ms |
|------------------------------------------------------------|-----------|-----------|
| Snapshot of the document for saving                        |     5.241 |     7.028 |
| Prepare all visible tiles, empty cache, 100 %              |     1.593 |     2.606 |
| CPU frame, tiles cached, 100 %                             |     1.109 |     1.204 |
| Prepare all visible tiles, empty cache, 50 %               |     7.254 |     8.419 |
| CPU frame, tiles cached, 50 %                              |     2.640 |     2.794 |
| Prepare all visible tiles, empty cache, 12.5 % (whole design) |    52.013 |    57.322 |
| CPU frame, tiles cached, 12.5 % (whole design)             |     1.579 |     1.677 |
| One pencil move of 40 px, 9 px round, incl. redraw, 100 %  |     0.008 |     0.039 |
| One pencil move of 40 px, 9 px round, incl. redraw, 12.5 % |     0.013 |     0.061 |
| Write a 4096 x 4096 project to memory                      |    18.402 |    18.776 |
| Read it back                                               |     9.269 |    10.722 |
| Flatten 4096 x 4096 for export                             |     3.085 |     6.805 |

Project size: 2.3 MB for 128.0 MB of tiles.

## Next

1. Try the MSI on a real Windows 10 or 11 computer with a graphics card.
2. Phase 2: layer panel, selections, transforms, fill, line, rectangle, ellipse,
   Bezier and spline.
3. Turkish translation of the interface.
