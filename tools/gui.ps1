# GUI driver for the Dandelion window.
# Input is delivered with PostMessage/WM_* directly to the window, so it does not depend on the
# calling console being able to steal the foreground.
#
# Actions:
#   info                     print window/client geometry
#   move    -W -H            move+resize the window to (0,0,W,H)
#   click   -X -Y            left click at client coordinates
#   dclick  -X -Y            double click at client coordinates
#   drag    -X -Y -X2 -Y2    press at (X,Y), move to (X2,Y2), release
#   keys    -Text -Enter     type text into the foreground dialog (SendKeys fallback)
#   shot    -Out file.png    capture the window to PNG
param(
    [Parameter(Mandatory = $true)][string]$Action,
    [int]$X = 0, [int]$Y = 0, [int]$X2 = 0, [int]$Y2 = 0,
    [int]$W = 1400, [int]$H = 900,
    [string]$Text = '', [switch]$Enter,
    [string]$Title = '',
    [string]$Out = '',
    [long]$Hwnd = 0,
    [string]$ProcName = 'dandelion'
)

Add-Type -AssemblyName System.Windows.Forms, System.Drawing

function Ensure-Types {
    if (-not ('GuiDrive' -as [type])) {
        $sig = @'
using System;
using System.Runtime.InteropServices;
public class GuiDrive {
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int ht, bool repaint);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr SetActiveWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string title);
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
'@
        Add-Type -TypeDefinition $sig
    }
    # Make this process DPI aware, otherwise every coordinate is silently scaled by the system and
    # clicks land far away from the screenshots.
    [void][GuiDrive]::SetProcessDpiAwarenessContext([IntPtr](-4))   # PER_MONITOR_AWARE_V2
}

Ensure-Types

$proc = Get-Process -Name $ProcName -ErrorAction SilentlyContinue |
        Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $proc) { Write-Output 'NO_WINDOW'; exit 2 }
# A dialog owned by the process is passed in explicitly, because the main window keeps its own
# handle while a modal dialog is up.
$hwnd = if ($Hwnd -ne 0) { [IntPtr]$Hwnd } else { $proc.MainWindowHandle }

# Posts a left click (with a preceding move so the UI updates its hovered position).
# ImGui reads the cursor position from glfwGetCursorPos, i.e. the *real* cursor, so the physical
# cursor is moved to the target first; the click itself is posted to the window so that it works
# even when this console cannot take the foreground.
function Post-Click([int]$cx, [int]$cy) {
    [void][GuiDrive]::ShowWindow($hwnd, 9)
    [void][GuiDrive]::BringWindowToTop($hwnd)
    [void][GuiDrive]::SetForegroundWindow($hwnd)
    Start-Sleep -Milliseconds 200
    $pt = New-Object GuiDrive+POINT
    $pt.X = $cx; $pt.Y = $cy
    [void][GuiDrive]::ClientToScreen($hwnd, [ref]$pt)
    [void][GuiDrive]::SetCursorPos($pt.X, $pt.Y)
    Start-Sleep -Milliseconds 180
    $lp = [IntPtr](($cy -shl 16) -bor ($cx -band 0xFFFF))
    [void][GuiDrive]::PostMessage($hwnd, 0x0200, [IntPtr]::Zero, $lp)      # WM_MOUSEMOVE
    Start-Sleep -Milliseconds 140
    [GuiDrive]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)               # LEFTDOWN
    Start-Sleep -Milliseconds 110
    [GuiDrive]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)               # LEFTUP
    Start-Sleep -Milliseconds 500
}

switch ($Action) {
    'info' {
        $c = New-Object GuiDrive+RECT; [void][GuiDrive]::GetClientRect($hwnd, [ref]$c)
        $r = New-Object GuiDrive+RECT; [void][GuiDrive]::GetWindowRect($hwnd, [ref]$r)
        Write-Output ("HWND={0} CLIENT={1}x{2} WINDOW=({3},{4})-({5},{6})" -f $hwnd,
            ($c.Right - $c.Left), ($c.Bottom - $c.Top), $r.Left, $r.Top, $r.Right, $r.Bottom)
    }
    'move' {
        [void][GuiDrive]::ShowWindow($hwnd, 9)
        [void][GuiDrive]::MoveWindow($hwnd, 0, 0, $W, $H, $true)
        Start-Sleep -Milliseconds 800
        $c = New-Object GuiDrive+RECT; [void][GuiDrive]::GetClientRect($hwnd, [ref]$c)
        Write-Output ("MOVED CLIENT={0}x{1}" -f ($c.Right - $c.Left), ($c.Bottom - $c.Top))
    }
    'click' { Post-Click $X $Y; Write-Output ("CLICKED ({0},{1})" -f $X, $Y) }
    'dclick' {
        Post-Click $X $Y
        $lp = [IntPtr](($Y -shl 16) -bor ($X -band 0xFFFF))
        [void][GuiDrive]::PostMessage($hwnd, 0x0201, [IntPtr]1, $lp)
        [void][GuiDrive]::PostMessage($hwnd, 0x0202, [IntPtr]::Zero, $lp)
        Start-Sleep -Milliseconds 450
        Write-Output ("DCLICKED ({0},{1})" -f $X, $Y)
    }
    'drag' {
        $lp1 = [IntPtr](($Y -shl 16) -bor ($X -band 0xFFFF))
        [void][GuiDrive]::PostMessage($hwnd, 0x0200, [IntPtr]::Zero, $lp1)
        Start-Sleep -Milliseconds 80
        [void][GuiDrive]::PostMessage($hwnd, 0x0201, [IntPtr]1, $lp1)
        Start-Sleep -Milliseconds 120
        $steps = 24
        for ($i = 1; $i -le $steps; $i++) {
            $cx = [int]($X + ($X2 - $X) * $i / $steps)
            $cy = [int]($Y + ($Y2 - $Y) * $i / $steps)
            $lp = [IntPtr](($cy -shl 16) -bor ($cx -band 0xFFFF))
            [void][GuiDrive]::PostMessage($hwnd, 0x0200, [IntPtr]1, $lp)
            Start-Sleep -Milliseconds 30
        }
        $lp2 = [IntPtr](($Y2 -shl 16) -bor ($X2 -band 0xFFFF))
        [void][GuiDrive]::PostMessage($hwnd, 0x0202, [IntPtr]::Zero, $lp2)
        Start-Sleep -Milliseconds 500
        Write-Output ("DRAGGED ({0},{1})->({2},{3})" -f $X, $Y, $X2, $Y2)
    }
    'type' {
        # Types into whatever window currently has the keyboard focus, without stealing focus.
        if ($Text -ne '') { [System.Windows.Forms.SendKeys]::SendWait($Text); Start-Sleep -Milliseconds 400 }
        if ($Enter)       { [System.Windows.Forms.SendKeys]::SendWait('{ENTER}'); Start-Sleep -Milliseconds 900 }
        Write-Output ("TYPED '{0}' enter={1}" -f $Text, $Enter)
    }
    'keys' {
        # When a dialog is driving the interaction, focus it by title instead of the main window.
        $target = $hwnd
        if ($Title -ne '') {
            $found = [GuiDrive]::FindWindow($null, $Title)
            if ($found -ne [IntPtr]::Zero) { $target = $found }
            else { Write-Output ("WARN dialog '{0}' not found, using main window" -f $Title) }
        }
        [void][GuiDrive]::SetForegroundWindow($target)
        Start-Sleep -Milliseconds 500
        if ($Text -ne '') { [System.Windows.Forms.SendKeys]::SendWait($Text); Start-Sleep -Milliseconds 350 }
        if ($Enter)       { [System.Windows.Forms.SendKeys]::SendWait('{ENTER}'); Start-Sleep -Milliseconds 900 }
        Write-Output ("KEYS '{0}' enter={1} target={2}" -f $Text, $Enter, $target)
    }
    'shot' {
        if ($Out -eq '') { Write-Output 'NO_OUT'; exit 5 }
        # Raise the window first: another application may otherwise be covering the capture area.
        [void][GuiDrive]::ShowWindow($hwnd, 9)
        [void][GuiDrive]::BringWindowToTop($hwnd)
        [void][GuiDrive]::SetForegroundWindow($hwnd)
        Start-Sleep -Milliseconds 700
        $r = New-Object GuiDrive+RECT; [void][GuiDrive]::GetWindowRect($hwnd, [ref]$r)
        $w = $r.Right - $r.Left; $h = $r.Bottom - $r.Top
        if ($w -le 0 -or $h -le 0) { Write-Output 'BAD_RECT'; exit 4 }
        $bmp = New-Object System.Drawing.Bitmap($w, $h)
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $g.CopyFromScreen($r.Left, $r.Top, 0, 0, (New-Object System.Drawing.Size($w, $h)))
        $dir = Split-Path -Parent $Out
        if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
        $bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
        $g.Dispose(); $bmp.Dispose()
        Write-Output ("SAVED {0} {1}x{2}" -f $Out, $w, $h)
    }
}
exit 0
