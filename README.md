# LoomPixel

Native desktop CAD for carpet, rug, textile and Jacquard design. C++20 and Qt 6
Widgets, with its own tile-based raster engine. Windows is the primary platform;
macOS and Linux build from the same sources.

It draws and cleans designs, reduces and manages colours, repeats, motifs and colourways,
calculates yarn and costs, prints reports, simulates carpets and cloths, and makes lift
plans for shaft and Jacquard weaving with several layers, harness plans and pile frames.
It writes open formats only, none of a loom manufacturer.

Nothing has been woven with it yet. [DEVELOPMENT_STATUS.md](DEVELOPMENT_STATUS.md)
lists what works, what was not tried and what does not exist.

## Build

Windows (PowerShell, Visual Studio 2022, Qt 6.8 or newer):

```powershell
./scripts/build-windows.ps1 -QtDir C:\Qt\6.8.3\msvc2022_64 -Package
```

macOS and Linux:

```sh
./scripts/build-unix.sh
```

Prerequisites and packaging are described in [docs/BUILDING.md](docs/BUILDING.md).

## Documentation

- [Architecture and decisions](docs/ARCHITECTURE.md)
- [The .loompixel file format](docs/FILE_FORMAT.md)
- [Weaving: lift plans, harness, pile, yarns, export](docs/JACQUARD.md)
- [Adding features](docs/EXTENDING.md) and [plugins](docs/PLUGINS.md)
- [Building and packaging](docs/BUILDING.md)
- [Coding standards](docs/CODING_STANDARDS.md)

## Licence

The source code is published for reading only: it may not be changed, reused or published
elsewhere. The packages of the [releases](https://github.com/AtnNaz/loompixel/releases)
may be installed and used, also for commercial work. The terms are in
[LICENSE.txt](LICENSE.txt).
