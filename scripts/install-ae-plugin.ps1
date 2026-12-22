<#
.SYNOPSIS
    Installs the SpatialAe After Effects plug-in (SpatialAe_Bridge.aex).

.DESCRIPTION
    Copies the Release build of the plug-in to After Effects' Plug-ins\SpatialAe
    folder, which needs administrator rights: the script asks for them (UAC)
    for the copy only. The same plug-in under the app's earlier name is
    removed, or After Effects would load both. Close After Effects first.

.PARAMETER PlugIns
    After Effects' Plug-ins folder; by default the newest installed version's.
#>
param(
    [string]$PlugIns
)

$ErrorActionPreference = 'Stop'
$source = Join-Path (Split-Path -Parent $PSScriptRoot) 'build\windows-msvc\bin\Release\ae-plugins\SpatialAe_Bridge.aex'
if (-not (Test-Path -LiteralPath $source)) { throw "Not built yet: $source" }
if (Get-Process -Name AfterFX -ErrorAction SilentlyContinue) {
    throw 'After Effects is running: close it first (it keeps the plug-in locked).'
}
if (-not $PlugIns) {
    $PlugIns = Get-ChildItem "$env:ProgramFiles\Adobe\Adobe After Effects *\Support Files\Plug-ins" -Directory |
        Sort-Object FullName | Select-Object -Last 1 -ExpandProperty FullName
}
if (-not $PlugIns -or -not (Test-Path -LiteralPath $PlugIns)) {
    throw 'After Effects was not found. Pass its Plug-ins folder with -PlugIns.'
}

$target = Join-Path $PlugIns 'SpatialAe'
$copy = Join-Path $target 'SpatialAe_Bridge.aex'
$earlier = Join-Path $PlugIns 'RAF3D\RAF3D_Bridge.aex'
$quoted = { param($path) "'" + $path.Replace("'", "''") + "'" }
$command = "`$ErrorActionPreference = 'Stop'; " +
           "New-Item -ItemType Directory -Force -Path $(& $quoted $target) | Out-Null; " +
           "Copy-Item -LiteralPath $(& $quoted $source) -Destination $(& $quoted $copy) -Force; " +
           "if (Test-Path -LiteralPath $(& $quoted $earlier)) { Remove-Item -LiteralPath $(& $quoted $earlier) -Force }"
$encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($command))
$p = Start-Process powershell.exe -Verb RunAs -Wait -PassThru -ArgumentList "-NoProfile -EncodedCommand $encoded"
if ($p.ExitCode -ne 0) { throw "The copy failed (exit $($p.ExitCode))." }
if ((Get-FileHash -LiteralPath $copy).Hash -ne (Get-FileHash -LiteralPath $source).Hash) {
    throw 'The plug-in was not copied correctly.'
}
if (Test-Path -LiteralPath $earlier) { throw "Remove this yourself, or both load: $earlier" }

Write-Host "Installed $copy. Start After Effects, then SpatialAe."
