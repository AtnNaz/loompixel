<#
.SYNOPSIS
    Installs an MSI, starts the installed program, and uninstalls it again.

.DESCRIPTION
    Meant for CI and disposable machines. Qt is taken off the PATH first, so a
    DLL missing from the package makes the program fail here as it would on a
    customer's computer. Saves a picture of the screen to dist\startup.png.
#>
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Msi)

$ErrorActionPreference = "Stop"

function Invoke-Msi([string]$Action) {
    $process = Start-Process msiexec.exe -Wait -PassThru `
        -ArgumentList $Action, "`"$Msi`"", "/qn", "/norestart", "/l*v", "`"$PWD\dist\msi$($Action.Trim('/')).log`""
    if ($process.ExitCode -ne 0) { throw "msiexec $Action failed with exit code $($process.ExitCode)" }
}

Invoke-Msi "/i"
$program = Join-Path $env:ProgramFiles "LoomPixel\bin\LoomPixel.exe"
if (-not (Test-Path $program)) { throw "$program was not installed" }
$version = (Get-Item $program).VersionInfo.ProductVersion
if (-not $version) { throw "The executable has no version information" }

$command = (Get-ItemProperty "Registry::HKEY_CLASSES_ROOT\LoomPixel.Project\shell\open\command")."(default)"
if ($command -notlike "*LoomPixel.exe*") { throw "Projects are not associated with LoomPixel: $command" }

$env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
Remove-Item Env:QT_PLUGIN_PATH, Env:QT_ROOT_DIR, Env:QTDIR -ErrorAction SilentlyContinue
$sample = Join-Path $PSScriptRoot "..\tests\data\format-1.0.loompixel" | Resolve-Path
$app = Start-Process $program -ArgumentList "`"$sample`"" -PassThru
Start-Sleep -Seconds 8
$app.Refresh()
if ($app.HasExited) { throw "LoomPixel exited with code $($app.ExitCode)" }
if ($app.MainWindowTitle -notlike "*LoomPixel*") { throw "No main window: '$($app.MainWindowTitle)'" }

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
$screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$bitmap = New-Object System.Drawing.Bitmap $screen.Width, $screen.Height
[System.Drawing.Graphics]::FromImage($bitmap).CopyFromScreen($screen.Location, [System.Drawing.Point]::Empty, $screen.Size)
$bitmap.Save("$PWD\dist\startup.png")

$log = Join-Path $env:LOCALAPPDATA "LoomPixel\LoomPixel\logs\loompixel.log"
Get-Content $log
if (-not (Select-String -Path $log -Pattern "drawing with D3D11" -Quiet)) { throw "The canvas does not use Direct3D 11" }

[void]$app.CloseMainWindow()
if (-not $app.WaitForExit(10000)) { $app.Kill(); throw "LoomPixel did not close" }
if ($app.ExitCode -ne 0) { throw "LoomPixel ended with code $($app.ExitCode)" }

Invoke-Msi "/x"
if (Test-Path $program) { throw "Uninstalling left $program behind" }
Write-Host "Package $version is good."
