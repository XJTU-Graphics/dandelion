# Single-process GUI regression for the quad interaction change.
# Everything (DPI awareness, clicks, typing, screenshots, dialog handling) runs inside this one
# process, because spawning a child pwsh per action steals the foreground away from the dialog.
#
# Usage: pwsh -NoProfile -File tools/guitest2.ps1 -Model "D:\...\quad_single.obj" -Tag quad
param(
    [Parameter(Mandatory = $true)][string]$Model,
    [Parameter(Mandatory = $true)][string]$Tag,
    [string]$OutDir = 'evidence'
)

Add-Type -AssemblyName System.Drawing, System.Windows.Forms

$sig = @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class G {
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
    [DllImport("user32.dll")] public static extern IntPtr FindWindow(string c, string t);
    [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr p, EnumProc f, IntPtr l);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int ht, bool repaint);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint f);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
'@
if (-not ('G' -as [type])) { Add-Type -TypeDefinition $sig }
[void][G]::SetProcessDpiAwarenessContext([IntPtr](-4))

$root = Split-Path -Parent $PSScriptRoot
$shotDir = Join-Path $root $OutDir
if (-not (Test-Path $shotDir)) { New-Item -ItemType Directory -Force -Path $shotDir | Out-Null }

function Get-Main {
    $p = Get-Process -Name dandelion -ErrorAction SilentlyContinue |
         Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
    if (-not $p) { return [IntPtr]::Zero }
    return $p.MainWindowHandle
}

function Shot([string]$name) {
    $h = Get-Main
    if ($h -eq [IntPtr]::Zero) { return }
    $r = New-Object G+RECT
    [void][G]::GetWindowRect($h, [ref]$r)
    $w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
    if ($w -le 0 -or $ht -le 0) { return }
    $bmp = New-Object System.Drawing.Bitmap($w, $ht)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($r.Left, $r.Top, 0, 0, (New-Object System.Drawing.Size($w, $ht)))
    $bmp.Save((Join-Path $shotDir $name), [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose()
    Write-Output ("SHOT {0}" -f $name)
}

function Click([int]$cx, [int]$cy, [int]$waitMs = 450) {
    $h = Get-Main
    if ($h -eq [IntPtr]::Zero) { Write-Output 'NO_MAIN'; return }
    [void][G]::BringWindowToTop($h)
    [void][G]::SetForegroundWindow($h)
    Start-Sleep -Milliseconds 150
    $pt = New-Object G+POINT
    $pt.X = $cx; $pt.Y = $cy
    [void][G]::ClientToScreen($h, [ref]$pt)
    [void][G]::SetCursorPos($pt.X, $pt.Y)
    Start-Sleep -Milliseconds 120
    [G]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 90
    [G]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds $waitMs
}

function Drag([int]$x1, [int]$y1, [int]$x2, [int]$y2) {
    $h = Get-Main
    [void][G]::SetForegroundWindow($h)
    Start-Sleep -Milliseconds 150
    $p1 = New-Object G+POINT; $p1.X = $x1; $p1.Y = $y1
    [void][G]::ClientToScreen($h, [ref]$p1)
    $p2 = New-Object G+POINT; $p2.X = $x2; $p2.Y = $y2
    [void][G]::ClientToScreen($h, [ref]$p2)
    [void][G]::SetCursorPos($p1.X, $p1.Y)
    Start-Sleep -Milliseconds 150
    [G]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
    for ($i = 1; $i -le 25; $i++) {
        $cx = [int]($p1.X + ($p2.X - $p1.X) * $i / 25)
        $cy = [int]($p1.Y + ($p2.Y - $p1.Y) * $i / 25)
        [void][G]::SetCursorPos($cx, $cy)
        Start-Sleep -Milliseconds 25
    }
    Start-Sleep -Milliseconds 120
    [G]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 600
}

# Clicks the Open button of the dialog by posting BM_CLICK, which needs no focus.
function ConfirmDialog {
    $dlg = [G]::FindWindow([NullString]::Value, 'Choose a file')
    if ($dlg -eq [IntPtr]::Zero) { Write-Output 'NO_DIALOG'; return $false }
    [void][G]::SetWindowPos($dlg, [IntPtr](-1), 0, 0, 0, 0, 0x0003)
    [void][G]::ShowWindow($dlg, 5)
    Start-Sleep -Milliseconds 400
    $script:buttons = New-Object System.Collections.ArrayList
    $cb = [G+EnumProc]{
        param($h, $l)
        $cn = New-Object System.Text.StringBuilder 128
        [void][G]::GetClassNameW($h, $cn, 128)
        if ($cn.ToString() -eq 'Button') { [void]$script:buttons.Add($h) }
        return $true
    }
    [void][G]::EnumChildWindows($dlg, $cb, [IntPtr]::Zero)
    foreach ($b in $script:buttons) {
        $buf = [System.Runtime.InteropServices.Marshal]::AllocHGlobal(1024)
        [void][G]::SendMessage([IntPtr]$b, 0x000D, [IntPtr]512, $buf)
        $text = [System.Runtime.InteropServices.Marshal]::PtrToStringUni($buf)
        [System.Runtime.InteropServices.Marshal]::FreeHGlobal($buf)
        if ($text -and $text.StartsWith('打开')) {
            [void][G]::PostMessage([IntPtr]$b, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
            Write-Output ("BM_CLICK '{0}'" -f $text)
            Start-Sleep -Milliseconds 1800
            return $true
        }
    }
    Write-Output 'NO_OPEN_BUTTON'
    return $false
}

# ---------------------------------------------------------------- run
Start-Sleep -Seconds 1
$main = Get-Main
if ($main -eq [IntPtr]::Zero) { Write-Output 'MAIN_NOT_FOUND'; exit 2 }
[void][G]::ShowWindow($main, 9)
[void][G]::MoveWindow($main, 0, 0, 1400, 900, $true)
Start-Sleep -Milliseconds 900

Write-Output 'STEP open File menu'
Click 31 27 700
Shot "$Tag-00-menu.png"

Write-Output 'STEP click Import'
Click 107 63 2000
Shot "$Tag-01-dialog.png"

Write-Output 'STEP type path'
[System.Windows.Forms.SendKeys]::SendWait($Model)
Start-Sleep -Milliseconds 800
ConfirmDialog
Start-Sleep -Milliseconds 1500
Shot "$Tag-02-imported.png"

Write-Output 'STEP select object + Model mode'
Click 89 202 500
Click 169 237 500
Click 185 125 1300
Shot "$Tag-03-model.png"

Write-Output 'STEP pick face side A'
Click 869 385 800
Shot "$Tag-04-faceA.png"

Write-Output 'STEP pick face side B'
Click 759 275 800
Shot "$Tag-05-faceB.png"

Write-Output 'STEP click the diagonal'
Click 819 331 800
Shot "$Tag-06-diagonal.png"

Write-Output 'STEP pick bottom edge'
Click 819 452 800
Shot "$Tag-07-edge.png"

Write-Output 'STEP pick bottom-right vertex'
Click 945 461 800
Shot "$Tag-08-vertex.png"

Write-Output 'guitest2 done'
exit 0
