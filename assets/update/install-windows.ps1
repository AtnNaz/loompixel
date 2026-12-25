# Installs an MSI after the program has ended and starts it again. The values come in
# the environment, so that no path has to be quoted.
$id = [int]$env:LOOM_UPDATE_PROCESS
Wait-Process -Id $id -Timeout 120 -ErrorAction SilentlyContinue
if (Get-Process -Id $id -ErrorAction SilentlyContinue) { exit 1 }
$quote = [string][char]34
$package = $quote + $env:LOOM_UPDATE_PACKAGE + $quote
$log = $quote + $env:LOOM_UPDATE_PACKAGE + '.log' + $quote
Start-Process msiexec.exe -Wait -ArgumentList '/i', $package, '/passive', '/norestart', '/l*v', $log
Start-Process -FilePath $env:LOOM_UPDATE_PROGRAM
