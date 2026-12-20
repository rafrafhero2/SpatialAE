<#
.SYNOPSIS
    Installs the RAF 3D CEP panel (integration/cep) for After Effects.

.DESCRIPTION
    Copies the panel to the machine-wide CEP extensions folder
    (C:\Program Files (x86)\Common Files\Adobe\CEP\extensions\com.raf3d.cep),
    which needs administrator rights: the script asks for them (UAC) for the
    copy only. The panel is not signed yet, so CEP loads it only with
    PlayerDebugMode = 1 for the CSXS versions After Effects uses; the script
    sets that for the current user (HKCU\Software\Adobe\CSXS.<n>).

    Close After Effects first. Then open the panel with
    Window > Extensions > RAF 3D.

.PARAMETER Uninstall
    Removes the panel instead (PlayerDebugMode is left as it is).
#>
param(
    [switch]$Uninstall
)

$ErrorActionPreference = 'Stop'
$source = Join-Path (Split-Path -Parent $PSScriptRoot) 'integration\cep'
$target = Join-Path ${env:ProgramFiles(x86)} 'Common Files\Adobe\CEP\extensions\com.raf3d.cep'

if (Get-Process -Name AfterFX -ErrorAction SilentlyContinue) {
    throw 'After Effects is running: close it first (CEP reads extensions when it starts).'
}

if ($Uninstall) {
    if (Test-Path -LiteralPath $target) {
        $command = "Remove-Item -LiteralPath '$target' -Recurse -Force"
        $p = Start-Process powershell.exe -Verb RunAs -Wait -PassThru -ArgumentList "-NoProfile -Command $command"
        if ($p.ExitCode -ne 0 -or (Test-Path -LiteralPath $target)) { throw "Could not remove $target" }
    }
    Write-Host "Removed the RAF 3D panel."
    return
}

foreach ($file in 'CSXS\manifest.xml', 'index.html', 'js\panel.js', 'js\protocol.js', 'jsx\raf3d.jsx') {
    if (-not (Test-Path -LiteralPath (Join-Path $source $file))) { throw "Missing $file in $source" }
}

# Copy as administrator: replace the folder whole, so no stale file stays.
$command = "if (Test-Path -LiteralPath '$target') { Remove-Item -LiteralPath '$target' -Recurse -Force }; " +
           "New-Item -ItemType Directory -Force -Path '$target' | Out-Null; " +
           "Copy-Item -Path '$source\*' -Destination '$target' -Recurse -Force"
$p = Start-Process powershell.exe -Verb RunAs -Wait -PassThru -ArgumentList "-NoProfile -Command $command"
if ($p.ExitCode -ne 0) { throw "The copy failed (exit $($p.ExitCode))." }

# Check every file arrived unchanged.
Get-ChildItem -LiteralPath $source -Recurse -File | ForEach-Object {
    $relative = $_.FullName.Substring($source.Length + 1)
    $copy = Join-Path $target $relative
    if (-not (Test-Path -LiteralPath $copy) -or
        (Get-FileHash -LiteralPath $copy).Hash -ne (Get-FileHash -LiteralPath $_.FullName).Hash) {
        throw "$relative was not copied correctly."
    }
}

# Unsigned panels load only in debug mode.
foreach ($version in 9..13) {
    $key = "HKCU:\Software\Adobe\CSXS.$version"
    New-Item -Path $key -Force | Out-Null
    Set-ItemProperty -Path $key -Name PlayerDebugMode -Value '1' -Type String
}

Write-Host "Installed the RAF 3D panel to $target."
Write-Host 'Start After Effects and open it with Window > Extensions > RAF 3D.'
