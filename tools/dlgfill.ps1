# Fills the standard file dialog and presses Open using window messages only.
# No SendKeys / SendInput / foreground focus is involved: WM_SETTEXT writes the path straight into
# the edit controls, WM_GETTEXT reads it back for verification, and BM_CLICK presses the button.
#
# Usage: pwsh -NoProfile -File tools/dlgfill.ps1 -Path "D:\...\quad_single.obj"
param(
    [Parameter(Mandatory = $true)][string]$Path,
    [string]$Title = 'Choose a file'
)

$sig = @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class DlgFill {
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string title);
    [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr p, EnumProc f, IntPtr l);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, string l);
    [DllImport("user32.dll", EntryPoint="SendMessageW")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
'@
if (-not ('DlgFill' -as [type])) { Add-Type -TypeDefinition $sig }

function Get-Caption([IntPtr]$h) {
    $buf = [System.Runtime.InteropServices.Marshal]::AllocHGlobal(2048)
    try {
        [void][DlgFill]::SendMessage($h, 0x000D, [IntPtr]1024, $buf)   # WM_GETTEXT
        return [System.Runtime.InteropServices.Marshal]::PtrToStringUni($buf)
    } finally {
        [System.Runtime.InteropServices.Marshal]::FreeHGlobal($buf)
    }
}

$dlg = [DlgFill]::FindWindow([NullString]::Value, $Title)
if ($dlg -eq [IntPtr]::Zero) { Write-Output 'DIALOG_NOT_FOUND'; exit 2 }

$script:edits = New-Object System.Collections.ArrayList
$script:combos = New-Object System.Collections.ArrayList
$script:buttons = New-Object System.Collections.ArrayList
$cb = [DlgFill+EnumProc]{
    param($h, $l)
    $cn = New-Object System.Text.StringBuilder 128
    [void][DlgFill]::GetClassNameW($h, $cn, 128)
    switch ($cn.ToString()) {
        'Edit'          { [void]$script:edits.Add($h) }
        'ComboBox'      { [void]$script:combos.Add($h) }
        'ComboBoxEx32'  { [void]$script:combos.Add($h) }
        'Button'        { [void]$script:buttons.Add($h) }
    }
    return $true
}
[void][DlgFill]::EnumChildWindows($dlg, $cb, [IntPtr]::Zero)
Write-Output ("EDITS={0} COMBOS={1} BUTTONS={2}" -f $script:edits.Count, $script:combos.Count, $script:buttons.Count)

# Write the path into every edit and combo: the file-name field is a combo box whose inner edit
# must agree with the combo text for the dialog to accept it.
foreach ($h in $script:edits) { [void][DlgFill]::SendMessageW([IntPtr]$h, 0x000C, [IntPtr]::Zero, $Path) }
foreach ($h in $script:combos) { [void][DlgFill]::SendMessageW([IntPtr]$h, 0x000C, [IntPtr]::Zero, $Path) }
Start-Sleep -Milliseconds 300

$filled = 0
foreach ($h in $script:edits) {
    $text = Get-Caption([IntPtr]$h)
    if ($text -eq $Path) { ++$filled }
    Write-Output ("EDIT {0} = '{1}'" -f $h, $text)
}
Write-Output ("FILLED={0}" -f $filled)
if ($filled -eq 0) { Write-Output 'NO_EDIT_FILLED'; exit 4 }

$BM_CLICK = 0x00F5
$pressed = 0
foreach ($h in $script:buttons) {
    $text = Get-Caption([IntPtr]$h)
    if ($text) { Write-Output ("BUTTON '{0}'" -f $text) }
    if ($text -and $text.StartsWith('打开')) {
        [void][DlgFill]::PostMessage([IntPtr]$h, $BM_CLICK, [IntPtr]::Zero, [IntPtr]::Zero)
        Write-Output ("BM_CLICK -> '{0}'" -f $text)
        ++$pressed
    }
}
Start-Sleep -Milliseconds 1500
Write-Output ("PRESSED={0}" -f $pressed)
exit 0
