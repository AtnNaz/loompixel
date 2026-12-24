# LoomPixel

Native desktop CAD for carpet, rug, textile and Jacquard design. C++20 and Qt 6
Widgets, with its own tile-based raster engine. Windows is the primary platform;
macOS and Linux build from the same sources.

LoomPixel is at an early stage. [DEVELOPMENT_STATUS.md](DEVELOPMENT_STATUS.md)
lists exactly what works and what does not exist yet.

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
- [Building and packaging](docs/BUILDING.md)
- [Coding standards](docs/CODING_STANDARDS.md)
