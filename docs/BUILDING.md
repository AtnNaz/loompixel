# Building LoomPixel

## Requirements

| Component | Version | Notes |
|---|---|---|
| CMake | 3.25+ | |
| Ninja | any | used by the presets |
| C++ compiler | C++20 | MSVC 2022, Apple Clang 15+, GCC 13+ or Clang 17+ |
| Qt | 6.8+ | Core, Gui, Widgets, Concurrent, Svg, Test and **Shader Tools** |
| libtiff | 4.x | optional, see "TIFF" |
| GoogleTest | 1.14+ | downloaded by CMake if it is not installed |

| OpenCV | 4.x | core, imgproc and photo; vcpkg builds a small static version |
libvips is not used: tiled storage and the own reducer cover what it would do.

## Windows

1. Install Visual Studio 2022 or newer with **Desktop development with C++**.
   It includes CMake and Ninja.
2. Install Qt 6.8 or newer for **MSVC 2022 64-bit** with the additional
   libraries **Qt Shader Tools** and **Qt Image Formats**.
3. Recommended: install [vcpkg](https://vcpkg.io) and set `VCPKG_ROOT`. The
   build script then builds libtiff with it and links it statically. The copy of
   vcpkg inside Visual Studio works too.
4. For the MSI, install the .NET SDK and WiX 5:

   ```powershell
   dotnet tool install --global wix --version 5.0.2
   wix extension add --global WixToolset.UI.wixext/5.0.2
   ```

5. Run `./scripts/build-windows.ps1 -QtDir C:\Qt\6.8.3\msvc2022_64 -Package`.
   The script loads the Visual C++ environment itself. The MSI appears in `dist`.

`scripts/test-windows-package.ps1` installs an MSI, starts the program without Qt
on the PATH and uninstalls it. Use it on a disposable machine.

The MSI and the executable are not code-signed, so SmartScreen warns about them.

## macOS

```sh
brew install cmake ninja qtbase qtshadertools qtsvg googletest libtiff
./scripts/build-unix.sh
cpack --config build/release/CPackConfig.cmake -B dist   # DMG
```

Homebrew libraries run only on the macOS version they were built for. Build
distributable packages with the Qt installer's Qt, as the CI does. The DMG is
signed ad hoc and not notarised.

## Linux

Install Qt 6.8+, Ninja and `libtiff-dev`, then run `./scripts/build-unix.sh`. DEB
and RPM definitions exist but have not been tested. There is no AppImage yet.

## Presets

`debug`, `release`, `asan` (address and undefined-behaviour sanitizers), `tsan`
(thread sanitizer) and `ci` (release with warnings as errors). Each one works with
`cmake --preset`, `cmake --build --preset` and `ctest --preset`.

## TIFF

With libtiff, LoomPixel reads and writes TIFF itself, exactly. Without it, it uses
Qt's TIFF plugin from Qt Image Formats, which rounds the colours of
semi-transparent pixels when reading. If neither exists, TIFF is not offered in the
file dialogs. Windows packages contain libtiff. The macOS packages built by the CI
use the plugin.

## Environment variables

- `LOOMPIXEL_RENDERER=cpu` starts without the GPU, for machines with a faulty
  graphics driver.
- `LOOM_REQUIRE_GPU=1` makes the GPU tests fail instead of skip when there is no
  graphics device.

## Reading a crash report

After a crash the log folder (`%LOCALAPPDATA%\LoomPixel\LoomPixel\logs` on Windows) holds
`loompixel.crash.log` from the next start on. It ends with the cause and the chain of calls
as addresses, such as `LoomPixel.exe+0x33440`. Every Windows run of the CI keeps the list of
functions of that very build as the artifact `LoomPixel-windows-x64-map`; with it

```sh
scripts/symbolize.py loompixel.crash.log LoomPixel.map
```

names the functions. The artifact is deleted after some time, so keep the map of a version
that is given to somebody.

## Publishing a version

Installed programs ask GitHub for the latest release of this repository. They take the
package named `LoomPixel-<version>-windows-x64.msi`, `-macos-arm64.dmg` or
`-macos-x86_64.dmg`, and only with the checksum that GitHub gives for it.

1. Set the version in `CMakeLists.txt`, describe it in `CHANGELOG.md`, commit and push.
2. For macOS and Linux packages, start the CI workflow by hand:
   `gh workflow run ci.yml -f platform=macos` and `-f platform=linux`.
   A push builds only the one for Windows.
3. `./scripts/publish-release.sh` shows what would be published from that commit, and with
   `--publish` it does so.

Drafts and pre-releases are not offered to users. CI has the new package installed over an
older one on Windows; `scripts/test-update-macos.sh` does the same on a Mac.
