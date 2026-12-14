# Clicks a button of the standard file dialog by text, using BM_CLICK (no focus needed).
# Usage: pwsh -File tools/dlgclick.ps1 [-Button "打开"] [-Title "Choose a file"]
param(
    [string]$Button = '打开',
    [string]$Title = 'Choose a file'
)

$sig = @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class DlgClick {
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string title);
    [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr p, EnumProc f, IntPtr l);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, string l);
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
'@
if (-not ('DlgClick' -as [type])) { Add-Type -TypeDefinition $sig }

$dlg = [DlgClick]::FindWindow([NullString]::Value, $Title)
if ($dlg -eq [IntPtr]::Zero) { Write-Output 'DIALOG_NOT_FOUND'; exit 2 }

$buttons = New-Object System.Collections.ArrayList
$cb = [DlgClick+EnumProc]{
    param($h, $l)
    $cn = New-Object System.Text.StringBuilder 128
    [void][DlgClick]::GetClassNameW($h, $cn, 128)
    if ($cn.ToString() -eq 'Button') { [void]$buttons.Add($h) }
    return $true
}
[void][DlgClick]::EnumChildWindows($dlg, $cb, [IntPtr]::Zero)
Write-Output ("BUTTONS={0}" -f $buttons.Count)

$BM_CLICK = 0x00F5
$clicked = 0
foreach ($b in $buttons) {
    # Read the caption by sending WM_GETTEXT into our own buffer instead of GetWindowText,
    # which does not work across processes for child controls.
    $buf = [System.Runtime.InteropServices.Marshal]::AllocHGlobal(512)
    [void][DlgClick]::SendMessage([IntPtr]$b, 0x000D, [IntPtr]512, $buf)
    $text = [System.Runtime.InteropServices.Marshal]::PtrToStringUni($buf)
    [System.Runtime.InteropServices.Marshal]::FreeHGlobal($buf)
    if ($text) { Write-Output ("  button '{0}'" -f $text) }
    if ($text -and $text.StartsWith($Button)) {
        [void][DlgClick]::PostMessage([IntPtr]$b, $BM_CLICK, [IntPtr]::Zero, [IntPtr]::Zero)
        Write-Output ("BM_CLICK sent to '{0}'" -f $text)
        ++$clicked
    }
}
Start-Sleep -Milliseconds 1200
Write-Output ("CLICKED={0}" -f $clicked)
exit 0
