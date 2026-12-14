# Launches dandelion.exe for GUI testing with a deterministic ImGui layout.
#
# ImGui persists widget/window positions in build/imgui.ini. A previous run - or an accidental drag
# of the Tools title bar - therefore changes where the panels sit, which silently invalidates every
# hard-coded client coordinate used by the test scripts. Deleting the file before launch restores
# the default layout and makes the coordinates reproducible.
#
# Usage: pwsh -NoProfile -File tools/launch.ps1 [-NoWait]
param(
    [switch]$NoWait,
    [string]$BuildDir = 'build',
    [string]$ExeName  = 'dandelion.exe'
)

$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root $BuildDir
$exe   = Join-Path $build $ExeName

if (-not (Test-Path $exe)) {
    Write-Output "MISSING $exe"
    exit 2
}

$ini = Join-Path $build 'imgui.ini'
if (Test-Path $ini) {
    Remove-Item $ini -Force
    Write-Output "REMOVED $ini"
} else {
    Write-Output "NO_INI (already default layout)"
}

# Any previous instance must exit first, otherwise the exe cannot be replaced/relaunched cleanly.
Get-Process -Name 'dandelion' -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800

Start-Process -FilePath $exe -WorkingDirectory $build
Write-Output "LAUNCHED $exe"

if (-not $NoWait) {
    Start-Sleep -Seconds 12
    $p = Get-Process -Name 'dandelion' -ErrorAction SilentlyContinue |
         Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
    if ($p) { Write-Output ("READY HWND={0}" -f $p.MainWindowHandle) }
    else { Write-Output 'NO_WINDOW'; exit 3 }
}
exit 0
