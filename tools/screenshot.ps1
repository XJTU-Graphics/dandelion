# Captures the Dandelion main window to a PNG file.
# Usage: pwsh -NoProfile -File tools/screenshot.ps1 -Out shot.png [-ProcName dandelion] [-WaitSeconds 10]
param(
    [Parameter(Mandatory = $true)][string]$Out,
    [string]$ProcName = 'dandelion',
    [int]$WaitSeconds = 10,
    [switch]$WholeScreen
)

Add-Type -AssemblyName System.Windows.Forms, System.Drawing

$signature = @'
using System;
using System.Runtime.InteropServices;
public class Win32Shot {
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT lpRect);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
'@
Add-Type -TypeDefinition $signature -ErrorAction SilentlyContinue

$deadline = (Get-Date).AddSeconds($WaitSeconds)
$hwnd = [IntPtr]::Zero
while ((Get-Date) -lt $deadline) {
    $p = Get-Process -Name $ProcName -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
    if ($p) { $hwnd = $p.MainWindowHandle; break }
    Start-Sleep -Milliseconds 400
}

if ($hwnd -eq [IntPtr]::Zero) {
    Write-Output "NO_WINDOW"
    exit 2
}

[void][Win32Shot]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 900

if ($WholeScreen) {
    $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    $rect = New-Object System.Drawing.Rectangle($b.X, $b.Y, $b.Width, $b.Height)
} else {
    $r = New-Object Win32Shot+RECT
    if (-not [Win32Shot]::GetWindowRect($hwnd, [ref]$r)) { Write-Output "GETRECT_FAILED"; exit 3 }
    $w = $r.Right - $r.Left; $h = $r.Bottom - $r.Top
    if ($w -le 0 -or $h -le 0) { Write-Output "BAD_RECT"; exit 4 }
    $rect = New-Object System.Drawing.Rectangle($r.Left, $r.Top, $w, $h)
}

$bmp = New-Object System.Drawing.Bitmap($rect.Width, $rect.Height)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($rect.Location, [System.Drawing.Point]::Empty, $rect.Size)
$dir = Split-Path -Parent $Out
if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
Write-Output ("SAVED {0} {1}x{2}" -f $Out, $rect.Width, $rect.Height)
exit 0
