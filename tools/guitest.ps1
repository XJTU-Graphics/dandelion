# One-shot GUI regression for the quad interaction change.
# Imports a model, enters modeling mode and exercises picking and moving, capturing a screenshot
# for every step into evidence/.
#
# Usage: pwsh -NoProfile -File tools/guitest.ps1 -Model "D:\...\quad_single.obj" -Tag quad
param(
    [Parameter(Mandatory = $true)][string]$Model,
    [Parameter(Mandatory = $true)][string]$Tag
)

$ErrorActionPreference = 'Stop'
$gui = Join-Path $PSScriptRoot 'gui.ps1'
$shotDir = Join-Path (Split-Path -Parent $PSScriptRoot) 'evidence'
if (-not (Test-Path $shotDir)) { New-Item -ItemType Directory -Force -Path $shotDir | Out-Null }

function Step([string]$name) {
    Write-Output "--- $name"
}
function Click([int]$x, [int]$y, [int]$delayMs = 500) {
    & pwsh -NoProfile -File $gui -Action click -X $x -Y $y | Out-Null
    Start-Sleep -Milliseconds $delayMs
}
function Shot([string]$name) {
    & pwsh -NoProfile -File $gui -Action shot -Out (Join-Path $shotDir $name) | Out-Null
}
function SendText([string]$t) {
    & pwsh -NoProfile -File $gui -Action type -Text $t | Out-Null
    Start-Sleep -Milliseconds 500
}
function SendEnter([int]$waitMs = 2500) {
    & pwsh -NoProfile -File $gui -Action type -Enter | Out-Null
    Start-Sleep -Milliseconds $waitMs
}

Step 'normalize window'
& pwsh -NoProfile -File $gui -Action move -W 1400 -H 900 | Out-Null
Start-Sleep -Milliseconds 600

Step 'import model'
Click 31 27 400          # File
Click 107 63 1800        # Import File as a Group
SendText $Model
SendEnter 2600
Shot "$Tag-01-imported.png"

Step 'select object and enter Model mode'
Click 89 202 500         # expand group
Click 169 237 500        # select object
Click 185 125 1200       # Model tab
Shot "$Tag-02-model.png"

Step 'pick face, side A of the diagonal'
Click 869 385 800
Shot "$Tag-03-faceA.png"

Step 'pick face, side B of the diagonal'
Click 759 275 800
Shot "$Tag-04-faceB.png"

Step 'pick the triangulation diagonal (must select the face, not an edge)'
Click 819 331 800
Shot "$Tag-05-diagonal.png"

Step 'pick the bottom logical edge'
Click 819 452 800
Shot "$Tag-06-edge.png"

Step 'pick the bottom-right vertex'
Click 945 461 800
Shot "$Tag-07-vertex.png"

Write-Output 'guitest done'
exit 0
