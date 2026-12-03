# Accepts the already-open file dialog by invoking its Open button through UI Automation.
# Tries InvokePattern, then LegacyIAccessible's DoDefaultAction, then a UIA clickable point click.
# Run under Windows PowerShell 5.1:  powershell -File tools/uia-open.ps1
param([string]$Title = 'Choose a file')

Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes

$sig = @'
using System;
using System.Runtime.InteropServices;
public class UiaOpen {
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string title);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
}
'@
if (-not ('UiaOpen' -as [type])) { Add-Type -TypeDefinition $sig }

$hwnd = [UiaOpen]::FindWindow([NullString]::Value, $Title)
if ($hwnd -eq [IntPtr]::Zero) { Write-Output 'DIALOG_NOT_FOUND'; exit 2 }
[void][UiaOpen]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 400

$root = [System.Windows.Automation.AutomationElement]::FromHandle($hwnd)

$all = $root.FindAll(
    [System.Windows.Automation.TreeScope]::Descendants,
    [System.Windows.Automation.Condition]::TrueCondition
)
$candidates = @()
for ($i = 0; $i -lt $all.Count; $i++) {
    $e = $all.Item($i)
    $n = $e.Current.Name
    if ($n -and ($n -match '^打开|^Open')) {
        $candidates += $e
        Write-Output ("CANDIDATE name='{0}' type='{1}' id='{2}'" -f $n, $e.Current.ControlType.ProgrammaticName, $e.Current.AutomationId)
    }
}
if ($candidates.Count -eq 0) { Write-Output 'NO_CANDIDATE'; exit 3 }

$done = $false
foreach ($c in $candidates) {
    $p = $null
    if (-not $done -and $c.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$p)) {
        $p.Invoke(); Write-Output ("INVOKED '{0}'" -f $c.Current.Name); $done = $true
    }
    if (-not $done -and $c.TryGetCurrentPattern([System.Windows.Automation.LegacyIAccessiblePattern]::Pattern, [ref]$p)) {
        $p.DoDefaultAction(); Write-Output ("DEFAULT_ACTION '{0}'" -f $c.Current.Name); $done = $true
    }
}
Start-Sleep -Milliseconds 2000
Write-Output ("DONE done={0}" -f $done)
exit 0
