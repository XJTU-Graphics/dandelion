# Fills and accepts the standard "Choose a file" dialog using UI Automation.
# Must run under Windows PowerShell 5.1 (powershell.exe), which ships the UIA client assemblies.
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File tools/uia-import.ps1 -Path "D:\x.obj"
param(
    [Parameter(Mandatory = $true)][string]$Path,
    [string]$Title = 'Choose a file'
)

Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes

$sig = @'
using System;
using System.Runtime.InteropServices;
public class UiaFind {
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string title);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
}
'@
if (-not ('UiaFind' -as [type])) { Add-Type -TypeDefinition $sig }

$hwnd = [UiaFind]::FindWindow([NullString]::Value, $Title)
if ($hwnd -eq [IntPtr]::Zero) { Write-Output 'DIALOG_NOT_FOUND'; exit 2 }
[void][UiaFind]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 500

$root = [System.Windows.Automation.AutomationElement]::FromHandle($hwnd)
if ($null -eq $root) { Write-Output 'NO_ROOT'; exit 3 }

# The file-name field is an Edit control; the search box is also an Edit, so prefer the one whose
# name mentions the file name, otherwise take the last Edit found.
$editCond = New-Object System.Windows.Automation.PropertyCondition(
    [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
    [System.Windows.Automation.ControlType]::Edit)
$edits = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants, $editCond)
Write-Output ("EDITS={0}" -f $edits.Count)

$target = $null
for ($i = 0; $i -lt $edits.Count; $i++) {
    $e = $edits.Item($i)
    Write-Output ("  edit[{0}] name='{1}' id='{2}' class='{3}'" -f $i, $e.Current.Name, $e.Current.AutomationId, $e.Current.ClassName)
    if ($e.Current.Name -match '文件名|File name') { $target = $e }
}
if ($null -eq $target) {
    for ($i = 0; $i -lt $edits.Count; $i++) { $target = $edits.Item($i) }
}
if ($null -eq $target) { Write-Output 'NO_EDIT'; exit 4 }

$valuePattern = $null
if ($target.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$valuePattern)) {
    $valuePattern.SetValue($Path)
    Write-Output ("SET_VALUE='{0}'" -f $valuePattern.Current.Value)
} else {
    Write-Output 'NO_VALUE_PATTERN'; exit 5
}
Start-Sleep -Milliseconds 400

# Invoke the Open button.
$btnCond = New-Object System.Windows.Automation.AndCondition(
    (New-Object System.Windows.Automation.PropertyCondition(
        [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
        [System.Windows.Automation.ControlType]::Button)),
    (New-Object System.Windows.Automation.PropertyCondition(
        [System.Windows.Automation.AutomationElement]::IsEnabledProperty, $true))
)
$buttons = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants, $btnCond)
Write-Output ("BUTTONS={0}" -f $buttons.Count)
$open = $null
for ($i = 0; $i -lt $buttons.Count; $i++) {
    $b = $buttons.Item($i)
    Write-Output ("  button[{0}] name='{1}' id='{2}'" -f $i, $b.Current.Name, $b.Current.AutomationId)
    if ($b.Current.Name -match '打开|Open') { $open = $b }
}
if ($null -eq $open) { Write-Output 'NO_OPEN_BUTTON'; exit 6 }
$invoke = $null
if ($open.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$invoke)) {
    $invoke.Invoke()
    Write-Output 'OPEN_INVOKED'
} else {
    Write-Output 'NO_INVOKE_PATTERN'; exit 7
}
Start-Sleep -Milliseconds 1500
Write-Output 'DONE'
exit 0
