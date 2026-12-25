# Development status

Version 0.5.0, 25 December 2026. Windows x64 is the primary platform.

## Platforms

| Platform | State |
|---|---|
| Windows x64 | Built with MSVC 2022 and Qt 6.8.3 on GitHub's Windows Server 2022 runner. All tests pass there. The MSI is installed, started with Direct3D 11 (software device), brought up to date from an older one and uninstalled on every push. On a real laptop the tests of 0.3.0 were run once: 448 of 452 passed, and the causes of the other four were fixed in 0.3.1. The windows added since have been looked at on macOS only |
| macOS ARM64 | Built with Qt 6.12.1 on macOS 27. All tests pass. Runs with Metal; the DMG builds |
| macOS Intel | CI job defined, never run |
| Linux x86_64 | CI job, DEB and RPM defined, never run. No AppImage |

## What works

**Drawing and design**

- Tile-based raster engine up to 32768 × 32768 pixels, canvas on the GPU (Direct3D 11,
  Metal, OpenGL) with automatic CPU fallback, several documents in tabs
- Layers with groups, blending, locks and metadata; undo limited by memory, not steps
- Pencil, soft, pattern, motif and symmetry brushes, shapes, polygon, Bezier, spline, flood
  fill, structures, weaves, patterns and gradients as fills, also with only the given colours
- Colours can be protected: drawing leaves them alone
- Selections by shape, colour and wand; free transform, skew, perspective, warp,
  kaleidoscope
- Resizing with smooth outlines but no new colours; size variants of a carpet that keep
  their borders pixel by pixel
- Cleaning of scans, colour reduction, colour statistics, palettes with a library,
  colourways, repeats with seam check, motif library, macros with batch processing, plugins
- Panels for the history, any step of which one click brings back, and for an overview of the
  whole design. A crash writes its cause to the log; one command collects all logs
- Projects are saved in the background with backups and recovery. PNG, JPEG, BMP and TIFF in
  and out. English and Turkish
- New versions are found on GitHub, downloaded, checked and installed on Windows and macOS

**Weaving** (details in [docs/JACQUARD.md](docs/JACQUARD.md))

- Weave editor and generator; up to 8 warp and 8 weft systems, compound weaves made and taken apart, face, back and
  cross-section
- Thread colours taken from the design, shown at the edges of the canvas
- Harness plans with selvedges and reserved hooks, looked up both ways and saved by name
- Floats checked on both sides and repaired by binding points, with a preview; single lift
  marks changed by hand
- Pile carpets with frames: frame of every tuft, dead yarn, capacity, face to face, cut pile
  and loops, creel list
- Yarn library, yarns measured and made into textures from scans
- Lift plans as PNG, BMP, CSV, text and WIF, data sheet as JSON; WIF is also read

**Production:** yarn consumption and costs, also with the dead yarn of the frames; reports as
PDF, print and Excel; profiles.

**Simulation:** cut pile, loops and flat weaves with light and materials; cloths as they are
woven, with all thread systems and the yarns of the library; carpets with their frames,
heights and mixed pile.

## Limits and gaps

- **Nothing has been woven with it.** The rules for weaving were tested against small
  examples calculated by hand. No file has been read by a loom controller.
- No format of a loom manufacturer (EP, JC5 and so on). They need published documentation or
  the owner's permission.
- The ground weave of pile carpets and the lifts of their pile threads are not calculated.
- Layers of compound cloths are not stitched automatically.
- The simulation is made for the eye. It does not predict shrinkage, crimp or wear.
- WIF was compared with open-source readers, not with the original specification, which could
  not be reached.
- RGB profiles of images are converted to sRGB; those of grey and CMYK images are ignored,
  as is the profile of the screen. 16-bit images are reduced to 8 bits per channel.
- No code signing: Windows SmartScreen and macOS Gatekeeper will warn. An update is trusted
  because it comes from the GitHub account of the project over HTTPS and has the checksum
  that GitHub gives; there is no signature of its own.
- Updating was not tried on a real Windows computer, where Windows asks for permission to
  install.

## Checked, and how

559 tests: the engine without Qt, files and exports, GPU against CPU, and the windows
themselves with simulated mouse and keyboard. Weaving functions have examples that were
worked out by hand in `tests/unit` (Compound, Harness, FloatRepair, Pile, Yarn, PlannedCloth,
WifReader). Damaged and hostile files are part of the tests. All tests also pass under the
address and undefined-behaviour sanitizers, and those of the engine under the thread sanitizer.
The thread sanitizer cannot judge the windows, because it does not see into Qt.

Every operation is run with each of its choices and limits in odd designs, such as one of a
single pixel. The windows are tested at 125 % scaling too, and moved between two simulated
screens of different scale.

Not verified on a real system: signing out of Windows with unsaved work, and 125 to 175 %
display scaling on a real Windows screen.

## Performance

Apple M5 Max, 18 threads, release build. No numbers from slower computers exist yet.

`loom_textile_benchmark`, design with eight colours. The memory is the peak so far.

| | 4096 × 4096 px | 12000 × 12000 px |
|---|---|---|
| Double cloth: plan, floats, checks (8192² and 24000² threads) | 0.04 s, 96 MB | 0.31 s, 739 MB |
| Repairing the hundred longest floats | 0.03 s, 97 MB | 0.20 s, 739 MB |
| Double cloth for the simulation | 0.03 s, 177 MB | refused: too many threads |
| Pile carpet: frames for 8 yarns, every tuft, dead yarn, consumption | 0.02 s, 178 MB | 0.09 s, 740 MB |

`loom_benchmark`, 16384 × 16384 px in two layers (2 GB of tiles), viewport 3840 × 2160:
all visible tiles in 2 ms at 100 %, the whole design in 52 ms at 12.5 %, a pencil move
with redraw in 0.01 ms.

## Next

1. Weave a sample from an exported plan and compare it with the check and the simulation.
2. Try the new windows on a real Windows computer.
3. Ask a weaver about the terms of the Turkish interface and about the pile weaves in use.
