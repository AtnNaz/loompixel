<#
.SYNOPSIS
    Builds, tests and optionally packages LoomPixel on Windows 10 or 11 (x64).

.DESCRIPTION
    Needs Visual Studio 2022 or newer with "Desktop development with C++", and
    Qt 6.8 or newer for MSVC 64-bit with the Qt Shader Tools and Qt Image Formats
    modules. -Package also needs the WiX Toolset; see docs/BUILDING.md.

    vcpkg builds OpenCV and libtiff from source; the first run takes a while.

.EXAMPLE
    ./scripts/build-windows.ps1 -QtDir C:\Qt\6.8.3\msvc2022_64 -Package
#>
[CmdletBinding()]
param(
    [string]$QtDir = $env:QT_ROOT_DIR,
    [string]$VcpkgDir = $(if ($env:VCPKG_ROOT) { $env:VCPKG_ROOT } else { $env:VCPKG_INSTALLATION_ROOT }),
    [ValidateSet("release", "debug", "ci")]
    [string]$Preset = "release",
    [switch]$SkipTests,
    [switch]$Package
)

$ErrorActionPreference = "Stop"
Set-Location (Join-Path $PSScriptRoot "..")

function Invoke-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE" }
}

if (-not $QtDir) {
    # The newest Qt 6 in the installer's default folder.
    $QtDir = Get-ChildItem "C:\Qt\6.*\msvc*_64" -Directory -ErrorAction SilentlyContinue |
        Sort-Object { [version]$_.Parent.Name } | Select-Object -Last 1 -ExpandProperty FullName
}
if (-not $QtDir -or -not (Test-Path (Join-Path $QtDir "bin\qmake.exe"))) {
    throw "Qt was not found. Pass its folder, for example -QtDir C:\Qt\6.8.3\msvc2022_64"
}

if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    # Load the Visual C++ environment, which also provides CMake and Ninja.
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { throw "Visual Studio was not found." }
    $studio = & $vswhere -latest -products * `
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $studio) { throw "Visual Studio has no C++ tools. Add 'Desktop development with C++'." }
    Import-Module (Join-Path $studio "Common7\Tools\Microsoft.VisualStudio.DevShell.dll")
    Enter-VsDevShell -VsInstallPath $studio -SkipAutomaticLocation -DevCmdArguments "-arch=x64 -host_arch=x64"
}

$env:CMAKE_PREFIX_PATH = $QtDir
$env:PATH = "$(Join-Path $QtDir 'bin');$env:PATH"

# The Visual Studio environment may bring its own copy of vcpkg.
if (-not $VcpkgDir) { $VcpkgDir = $env:VCPKG_ROOT }
$env:VCPKG_ROOT = $VcpkgDir
$configure = @("--preset", $Preset)
$toolchain = if ($VcpkgDir) { Join-Path $VcpkgDir "scripts\buildsystems\vcpkg.cmake" }
if ($toolchain -and (Test-Path $toolchain)) {
    $configure += "-DCMAKE_TOOLCHAIN_FILE=$toolchain", "-DVCPKG_TARGET_TRIPLET=x64-windows-static-md"
} else {
    throw "vcpkg was not found. Set VCPKG_ROOT or pass -VcpkgDir; see docs/BUILDING.md."
}

if (Get-Command ccache.exe -ErrorAction SilentlyContinue) {
    $configure += "-DCMAKE_CXX_COMPILER_LAUNCHER=ccache"
}

# More arguments, separated by semicolons.
if ($env:LOOM_CMAKE_ARGUMENTS) { $configure += $env:LOOM_CMAKE_ARGUMENTS -split ";" }

Invoke-Checked cmake $configure
# Keeps going after an error, so that one run shows all of them.
Invoke-Checked cmake @("--build", "--preset", $Preset, "--", "-k", "0")
if (-not $SkipTests) { Invoke-Checked ctest @("--preset", $Preset, "--parallel", "4") }
if ($Package) { Invoke-Checked cpack @("--config", "build/$Preset/CPackConfig.cmake", "-B", "dist") }
Write-Host "Built build\$Preset\src\application\LoomPixel.exe"
