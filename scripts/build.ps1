<#
.SYNOPSIS
    Configures, builds and optionally tests SpatialAe with MSVC.

.DESCRIPTION
    Sets up a Visual Studio x64 developer environment (located with vswhere),
    finds Qt, then runs the CMake presets defined in CMakePresets.json.

.EXAMPLE
    ./scripts/build.ps1                      # Debug build
    ./scripts/build.ps1 -Config Release -Test
    ./scripts/build.ps1 -Config All -Test -QtDir C:/Qt/6.10.3/msvc2022_64
#>
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release', 'All')]
    [string] $Config = 'Debug',

    # Qt installation (the folder that contains bin/ and lib/cmake/Qt6).
    [string] $QtDir = $env:SPATIALAE_QT_ROOT,

    # Run CTest after building.
    [switch] $Test,

    # Delete the build directory first.
    [switch] $Clean
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $repoRoot 'build/windows-msvc'

function Import-MsvcEnvironment {
    if ($env:VSCMD_ARG_TGT_ARCH -eq 'x64' -and (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
        Write-Host 'Using the current MSVC x64 developer environment.'
        return
    }

    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
    if (-not (Test-Path $vswhere)) {
        throw 'vswhere.exe not found. Install Visual Studio 2022 (or Build Tools) with the "Desktop development with C++" workload.'
    }

    $vsPath = & $vswhere -latest -products * `
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
        -property installationPath
    if (-not $vsPath) {
        throw 'No Visual Studio installation with the MSVC x64 tools was found.'
    }

    $vcvars = Join-Path $vsPath 'VC/Auxiliary/Build/vcvars64.bat'
    Write-Host "Loading MSVC environment from $vcvars"
    # vcvars looks for vswhere on PATH; stderr is discarded because Windows
    # PowerShell 5.1 turns any native stderr output into a terminating error.
    $env:PATH = "$(Split-Path -Parent $vswhere);$env:PATH"
    $envDump = & cmd.exe /s /c "`"$vcvars`" >nul 2>nul && set"
    if ($LASTEXITCODE -ne 0) { throw "vcvars64.bat failed with exit code $LASTEXITCODE." }
    foreach ($line in $envDump) {
        if ($line -match '^([^=]+)=(.*)$') {
            [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process')
        }
    }
}

function Resolve-QtDir([string] $candidate) {
    if ($candidate) {
        if (-not (Test-Path (Join-Path $candidate 'lib/cmake/Qt6'))) {
            throw "Qt not found at '$candidate' (expected lib/cmake/Qt6 inside it)."
        }
        return (Resolve-Path $candidate).Path
    }
    $found = Get-ChildItem -Path 'C:/Qt' -Directory -Filter '6.*' -ErrorAction SilentlyContinue |
        Sort-Object { [version]($_.Name -replace '[^0-9.]', '') } -Descending |
        ForEach-Object { Join-Path $_.FullName 'msvc2022_64' } |
        Where-Object { Test-Path (Join-Path $_ 'lib/cmake/Qt6') } |
        Select-Object -First 1
    if (-not $found) {
        throw 'Qt 6 (msvc2022_64) not found. Pass -QtDir or set SPATIALAE_QT_ROOT.'
    }
    return $found
}

function Invoke-Checked([string] $exe, [string[]] $arguments) {
    Write-Host "> $exe $($arguments -join ' ')" -ForegroundColor DarkGray
    # Native tools write warnings to stderr; show them without treating them
    # as PowerShell errors. Success is decided by the exit code only.
    $ErrorActionPreference = 'Continue'
    & $exe @arguments 2>&1 | ForEach-Object {
        if ($_ -is [System.Management.Automation.ErrorRecord]) {
            $text = $_.Exception.Message
            if ($text -ne 'System.Management.Automation.RemoteException') { $text } else { '' }
        } else { "$_" }
    }
    $ErrorActionPreference = 'Stop'
    if ($LASTEXITCODE -ne 0) { throw "$exe failed with exit code $LASTEXITCODE." }
}

Push-Location $repoRoot
try {
    Import-MsvcEnvironment
    $env:SPATIALAE_QT_ROOT = Resolve-QtDir $QtDir
    Write-Host "Using Qt at $env:SPATIALAE_QT_ROOT"

    if ($Clean -and (Test-Path $buildDir)) {
        Write-Host "Removing $buildDir"
        Remove-Item -Recurse -Force $buildDir
    }

    Invoke-Checked cmake @('--preset', 'windows-msvc')

    $configs = if ($Config -eq 'All') { @('Debug', 'Release') } else { @($Config) }
    foreach ($c in $configs) {
        $preset = $c.ToLowerInvariant()
        Invoke-Checked cmake @('--build', '--preset', $preset)
        if ($Test) {
            Invoke-Checked ctest @('--preset', $preset)
        }
        Write-Host "Built $c -> $buildDir/bin/$c/SpatialAe.exe" -ForegroundColor Green
    }
}
finally {
    Pop-Location
}
