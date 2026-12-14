# Fills a standard Windows file dialog (class #32770) deterministically, without relying on
# foreground focus: it writes the path straight into the file-name edit control and posts IDOK.
#
# Usage: pwsh -NoProfile -File tools/filedlg.ps1 -Dialog 123456 -Path "D:\dir\file.obj"
param(
    [Parameter(Mandatory = $true)][long]$Dialog,
    [Parameter(Mandatory = $true)][string]$Path
)

$sig = @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class FileDlg {
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr p, EnumProc f, IntPtr l);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, string l);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint f);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
}
'@
if (-not ('FileDlg' -as [type])) { Add-Type -TypeDefinition $sig }

$dlg = [IntPtr]$Dialog

# Bring the dialog on top of the main window; otherwise it can sit behind it and never repaint.
$HWND_TOPMOST = [IntPtr](-1)
$SWP_NOMOVE = 0x0002; $SWP_NOSIZE = 0x0001; $SWP_SHOWWINDOW = 0x0040
[void][FileDlg]::SetWindowPos($dlg, $HWND_TOPMOST, 0, 0, 0, 0, $SWP_NOMOVE -bor $SWP_NOSIZE -bor $SWP_SHOWWINDOW)
[void][FileDlg]::ShowWindow($dlg, 5)

$edits = New-Object System.Collections.ArrayList
$combos = New-Object System.Collections.ArrayList
$buttons = New-Object System.Collections.ArrayList
$cb = [FileDlg+EnumProc]{
    param($h, $l)
    $cn = New-Object System.Text.StringBuilder 128
    [void][FileDlg]::GetClassNameW($h, $cn, 128)
    $cls = $cn.ToString()
    if ($cls -eq 'Edit') { [void]$edits.Add($h) }
    elseif ($cls -eq 'ComboBoxEx32' -or $cls -eq 'ComboBox') { [void]$combos.Add($h) }
    elseif ($cls -eq 'Button') {
        $tx = New-Object System.Text.StringBuilder 128
        [void][FileDlg]::GetWindowTextW($h, $tx, 128)
        [void]$buttons.Add([pscustomobject]@{ H = $h; Text = $tx.ToString() })
    }
    return $true
}
[void][FileDlg]::EnumChildWindows($dlg, $cb, [IntPtr]::Zero)

Write-Output ("EDITS={0} COMBOS={1} BUTTONS={2}" -f $edits.Count, $combos.Count, $buttons.Count)

# Write the path into every edit control of the dialog: the file-name field is the one that
# matters, and the other edit controls (e.g. the search box) are harmless to set as well.
foreach ($e in $edits) {
    [void][FileDlg]::SendMessageW([IntPtr]$e, 0x000C, [IntPtr]::Zero, $Path)
}
Start-Sleep -Milliseconds 300
$nonEmpty = 0
foreach ($e in $edits) {
    $buf = New-Object System.Text.StringBuilder 512
    [void][FileDlg]::GetWindowTextW([IntPtr]$e, $buf, 512)
    if ($buf.Length -gt 0) { ++$nonEmpty }
    Write-Output ("EDIT {0} TEXT='{1}'" -f $e, $buf.ToString())
}
if ($nonEmpty -eq 0) { Write-Output 'NO_EDIT_FILLED'; exit 4 }

# Press the default "Open" button: WM_COMMAND(BN_CLICKED) with IDOK = 1.
[void][FileDlg]::PostMessage($dlg, 0x0111, [IntPtr]1, [IntPtr]::Zero)
Start-Sleep -Milliseconds 600
Write-Output 'IDOK_POSTED'
exit 0
