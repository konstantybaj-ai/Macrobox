<#
.SYNOPSIS
    Move MacroBox out of the Unity project and turn it into its own git repo.

.DESCRIPTION
    Right now MacroBox lives inside an unrelated Unity project, in a path with
    spaces. That causes two real problems:

      * ESP-IDF refuses to build from a path containing spaces, which is why
        the console firmware currently needs a junction at C:\swremote
      * it is untracked inside somebody else's repository, so it cannot be
        published on its own

    This script fixes both: it copies the project to a space-free path,
    initialises a fresh repository there, and makes the first commit.

    It COPIES rather than moves. The original is left untouched until you are
    happy with the result and delete it yourself.

.PARAMETER Destination
    Where to put it. Must contain no spaces. Default C:\macrobox

.PARAMETER IncludeConsole
    Also include the console firmware (switch_bt.cpp/h and the tbeam-bt build).
    OFF by default - see the note printed at the end.

.EXAMPLE
    .\tools\publish.ps1
    .\tools\publish.ps1 -Destination D:\code\macrobox
    .\tools\publish.ps1 -IncludeConsole
#>

[CmdletBinding()]
param(
    [string] $Destination = "C:\macrobox",
    [switch] $IncludeConsole
)

$ErrorActionPreference = "Stop"

function Say([string]$m, [string]$c = "Gray") { Write-Host "  $m" -ForegroundColor $c }

$src = Split-Path -Parent $PSScriptRoot

Write-Host ""
Write-Host "  MacroBox -> git" -ForegroundColor Cyan
Write-Host "  ---------------" -ForegroundColor Cyan
Say "from  $src"
Say "to    $Destination"
Write-Host ""

# --- checks ------------------------------------------------------------------
if ($Destination -match '\s') {
    throw "Destination contains a space. ESP-IDF will refuse to build there. Pick another path."
}
if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
    throw "git is not installed. Get it from https://git-scm.com/download/win"
}
if (Test-Path $Destination) {
    $items = @(Get-ChildItem $Destination -Force -ErrorAction SilentlyContinue)
    if ($items.Count -gt 0) {
        throw "$Destination already exists and is not empty. Delete it or choose another path."
    }
}

# --- copy --------------------------------------------------------------------
# Build artifacts, merged images and node_modules are all rebuildable and would
# add hundreds of megabytes to the first commit.
$skipDirs = @(".pio", "node_modules", "factory", ".git")

Say "copying..."
New-Item -ItemType Directory -Force -Path $Destination | Out-Null

Get-ChildItem $src -Force | ForEach-Object {
    if ($skipDirs -contains $_.Name) { return }
    Copy-Item $_.FullName -Destination $Destination -Recurse -Force
}

# Generated sdkconfig files are per-machine and change on every build.
Get-ChildItem "$Destination\firmware" -Filter "sdkconfig.*" -ErrorAction SilentlyContinue |
    Remove-Item -Force -ErrorAction SilentlyContinue

# --- console firmware --------------------------------------------------------
if (-not $IncludeConsole) {
    Say "leaving out the console firmware" "Yellow"
    Remove-Item "$Destination\firmware\src\switch_bt.cpp" -Force -ErrorAction SilentlyContinue
    Remove-Item "$Destination\firmware\src\switch_bt.h"   -Force -ErrorAction SilentlyContinue

    # Strip the tbeam-bt environment, which no longer has anything to build,
    # along with the comment banner that introduces it - leaving the banner
    # behind would document an environment that is not there.
    $ini   = "$Destination\firmware\platformio.ini"
    $lines = Get-Content $ini
    $out   = New-Object System.Collections.Generic.List[string]
    $skip  = $false
    foreach ($line in $lines) {
        if ($line -match '^\s*\[env:tbeam-bt\]') {
            # walk back over the comment block directly above it
            while ($out.Count -gt 0 -and
                   ($out[$out.Count-1] -match '^\s*;' -or $out[$out.Count-1].Trim() -eq '')) {
                $out.RemoveAt($out.Count-1)
            }
            $skip = $true
            continue
        }
        if ($skip -and $line -match '^\s*\[') { $skip = $false }
        if (-not $skip) { $out.Add($line) }
    }
    Set-Content -Path $ini -Value $out -Encoding utf8

    if (Select-String -Path $ini -Pattern '\[env:tbeam-bt\]' -Quiet) {
        throw "failed to strip the tbeam-bt environment from platformio.ini"
    }
}

# --- git ---------------------------------------------------------------------
# git writes ordinary progress and line-ending notes to stderr. Under
# ErrorActionPreference=Stop PowerShell treats that as a fatal error and would
# abort before committing, so exit codes are checked explicitly instead.
Push-Location $Destination
try {
    $ErrorActionPreference = "Continue"

    Say "git init..."
    git init -q -b main
    if ($LASTEXITCODE -ne 0) { throw "git init failed" }

    git add -A
    if ($LASTEXITCODE -ne 0) { throw "git add failed" }

    $msg = @'
MacroBox: programmable Bluetooth input device

Keyboard, mouse and gamepad macros built on a phone, stored on an ESP32
and replayed over Bluetooth HID. Includes the block/Python editor served
by the device, a production flashing tool and a browser-based installer.
'@
    git commit -q -m $msg
    if ($LASTEXITCODE -ne 0) {
        throw "git commit failed - if this says 'please tell me who you are', run:`n" +
              "    git config --global user.name  ""Your Name""`n" +
              "    git config --global user.email ""you@example.com"""
    }

    $count = (git ls-files | Measure-Object).Count
    Say "committed $count files" "Green"
} finally {
    Pop-Location
    $ErrorActionPreference = "Stop"
}

# --- what next ---------------------------------------------------------------
Write-Host ""
Write-Host "  Done. Next:" -ForegroundColor Cyan
Write-Host ""
Say "1. Make an empty repo at https://github.com/new  (no README, no licence)"
Say "2. Then run:"
Write-Host ""
Write-Host "       cd $Destination" -ForegroundColor White
Write-Host "       git remote add origin https://github.com/YOU/macrobox.git" -ForegroundColor White
Write-Host "       git push -u origin main" -ForegroundColor White
Write-Host ""

if (-not $IncludeConsole) {
    Write-Host "  The console firmware was left out." -ForegroundColor Yellow
    Say "It is the part that carries another company's identifiers, so it is"
    Say "the part to decide about deliberately. Re-run with -IncludeConsole"
    Say "once you have taken advice, or publish it as a separate project."
    Write-Host ""
}

Say "The original is untouched at:"
Say "  $src"
Say "Delete it once you are happy - and remove the junction with:"
Say "  cmd /c rmdir C:\swremote"
Write-Host ""
