<#
.SYNOPSIS
    Makes dist\SpatialAe-Setup-v<version>.exe: everything a user needs in one
    file (docs/installer.md).

.DESCRIPTION
    1. Builds Release (the After Effects SDK folder has to be known:
       SPATIALAE_AE_SDK_DIR).
    2. Collects the files in dist\stage: app\ (cmake --install, with Qt, the
       Visual C++ runtime, licenses and the uninstaller), plugin\, cep\.
    3. Checks them: every DLL a program or DLL needs is in there or part of
       Windows; nothing is missing, licensing rules hold.
    4. Packs them into the setup program.
    5. Installs that setup into a test folder and starts the installed
       SpatialAe from there without Qt or any other tool on the PATH.

.PARAMETER NoBuild
    Uses the Release build as it is.
#>
param([switch] $NoBuild)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'build\windows-msvc'
$bin = Join-Path $build 'bin\Release'
$dist = Join-Path $root 'dist'
$stage = Join-Path $dist 'stage'
$app = Join-Path $stage 'app'

function Invoke-Tool([string] $what, [scriptblock] $command) {
    Write-Host "== $what"
    $old = $ErrorActionPreference
    $ErrorActionPreference = 'Continue' # what a tool writes to stderr is not a failure
    & $command 2>&1 | ForEach-Object { "$_" } | Out-Host
    $ErrorActionPreference = $old
    if ($LASTEXITCODE -ne 0) { throw "$what failed (exit $LASTEXITCODE)." }
}

if (-not $NoBuild) {
    Invoke-Tool 'Build' { powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build.ps1') -Config Release }
}
$version = [regex]::Match([IO.File]::ReadAllText((Join-Path $root 'CMakeLists.txt')), 'VERSION (\d+\.\d+\.\d+)').Groups[1].Value
$plugin = Join-Path $bin 'ae-plugins\SpatialAe_Bridge.aex'
if (-not (Test-Path $plugin)) { throw "The After Effects plug-in was not built: set SPATIALAE_AE_SDK_DIR ($plugin)." }
foreach ($panelFile in 'CSXS\manifest.xml', 'js\panel.js') {
    if (-not [IO.File]::ReadAllText((Join-Path $root "integration\cep\$panelFile")).Contains($version)) {
        throw "integration\cep\$panelFile does not say version $version."
    }
}

# --- Collect ---------------------------------------------------------------
if (Test-Path $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
New-Item -ItemType Directory -Force $app, "$stage\plugin", "$stage\cep" | Out-Null
$cmake = [regex]::Match([IO.File]::ReadAllText("$build\CMakeCache.txt"), 'CMAKE_COMMAND:INTERNAL=(.+)').Groups[1].Value.Trim()
Invoke-Tool 'App and Qt' { & $cmake --install $build --config Release --prefix $app }
Invoke-Tool 'License rules' {
    powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'check-deployment-licenses.ps1') `
        -DeployDir $app -Allowlist (Join-Path $root 'docs\licensing\gpl-only-allowlist.txt')
}
Copy-Item $plugin "$stage\plugin"
Copy-Item (Join-Path $root 'integration\cep\*') "$stage\cep" -Recurse
Copy-Item (Join-Path $bin 'SpatialAe-Setup-empty.exe') "$app\Uninstall SpatialAe.exe"
Copy-Item (Join-Path $root 'LICENSE') "$app\LICENSE.txt"
Copy-Item (Join-Path $root 'NOTICE') "$app\NOTICE.txt"

# The Visual C++ runtime beside the app, so that nothing else has to be installed.
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$crt = Get-ChildItem "$vs\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT" -Directory | Sort-Object FullName | Select-Object -Last 1
if (-not $crt) { throw 'The Visual C++ runtime to ship was not found in Visual Studio.' }
Copy-Item "$($crt.FullName)\*.dll" $app

# --- Check -----------------------------------------------------------------
Write-Host '== Every DLL that is needed'
$dumpbin = Get-ChildItem "$vs\VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe" | Select-Object -Last 1
$programs = Get-ChildItem $stage -Recurse -File | Where-Object { $_.Extension -in '.exe', '.dll', '.aex' }
$shipped = @{}
Get-ChildItem $app -Filter *.dll | ForEach-Object { $shipped[$_.Name.ToLowerInvariant()] = $true }
$missing = @()
foreach ($program in $programs) {
    $needs = & $dumpbin.FullName /nologo /dependents $program.FullName |
        Where-Object { $_ -match '^\s+(\S+\.dll)\s*$' } | ForEach-Object { $_.Trim().ToLowerInvariant() }
    foreach ($dll in $needs) {
        if ($shipped[$dll] -or $dll -like 'api-ms-win-*' -or $dll -like 'ext-ms-*') { continue }
        # The plug-in runs inside After Effects, which has the C++ runtime loaded.
        # Anything else has to be Windows' own (icuuc.dll is, since Windows 10 1703).
        if ($dll -notmatch '^(msvcp|vcruntime|concrt|vcomp|mfc|qt6|dxcompiler)' -and (Test-Path "$env:SystemRoot\System32\$dll")) { continue }
        $missing += "$($program.Name) needs $dll"
    }
}
if ($missing) { throw "Missing:`n$($missing -join "`n")" }
Write-Host "$($programs.Count) programs and DLLs: complete"

# --- Pack ------------------------------------------------------------------
$setup = Join-Path $dist "SpatialAe-Setup-v$version.exe"
Invoke-Tool 'Pack' { & "$bin\spatialae_setup_pack.exe" $stage "$bin\SpatialAe-Setup-empty.exe" $setup }

# --- Try it ----------------------------------------------------------------
Write-Host '== Install into a test folder and start it from there'
$test = Join-Path ([IO.Path]::GetTempPath()) "SpatialAe package test $PID"
New-Item -ItemType Directory -Force "$test\Adobe\Adobe After Effects 2026\Support Files\Plug-ins" | Out-Null
New-Item -ItemType File "$test\Adobe\Adobe After Effects 2026\Support Files\AfterFX.exe" | Out-Null
$oldPath = $env:PATH
try {
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    foreach ($name in 'QT_PLUGIN_PATH', 'QML_IMPORT_PATH', 'QML2_IMPORT_PATH', 'QTDIR') { Remove-Item "env:$name" -ErrorAction SilentlyContinue }
    $p = Start-Process $setup -ArgumentList "/quiet /test `"$test`"" -Wait -PassThru
    if ($p.ExitCode -ne 0) { throw "The setup failed (exit $($p.ExitCode)); see %TEMP%\SpatialAe-Setup.log." }
    $installed = "$test\Program Files\SpatialAe"
    $before = Get-ChildItem $app -Recurse -File
    foreach ($file in $before) {
        $copy = $installed + $file.FullName.Substring($app.Length)
        if ((Get-FileHash -LiteralPath $copy).Hash -ne (Get-FileHash -LiteralPath $file.FullName).Hash) { throw "Not the same: $copy" }
    }
    foreach ($file in "$test\Adobe\Adobe After Effects 2026\Support Files\Plug-ins\SpatialAe\SpatialAe_Bridge.aex",
                      "$test\extensions\com.spatialae.cep\CSXS\manifest.xml", "$test\extensions\com.spatialae.cep\install-path.txt") {
        if (-not (Test-Path -LiteralPath $file)) { throw "Not installed: $file" }
    }
    $p = Start-Process "$installed\SpatialAe.exe" -PassThru -ArgumentList "--smoke-test --log-dir `"$test\log`" --smoke-screenshot `"$dist\installed.png`""
    $null = $p.Handle # keeps the exit code
    # Which DLLs it really uses: none from this computer's development tools.
    $foreign = @()
    while (-not $p.WaitForExit(300)) {
        try { $p.Refresh(); $foreign += $p.Modules.FileName | Where-Object { $_ -match 'Qt6|qwindows|msvcp\d|vcruntime\d' -and -not $_.StartsWith($installed) } } catch { }
    }
    if ($p.ExitCode -ne 0) { throw "The installed SpatialAe did not start (exit $($p.ExitCode))." }
    if ($foreign) { throw "Loaded from elsewhere: $(($foreign | Select-Object -Unique) -join ', ')" }
    $p = Start-Process "$installed\Uninstall SpatialAe.exe" -ArgumentList "/uninstall /quiet /test `"$test`"" -Wait -PassThru
    for ($i = 0; $i -lt 100 -and (Test-Path $installed); $i++) { Start-Sleep -Milliseconds 200 } # its copy does the work
    if (Test-Path $installed) { throw 'Uninstalling left the app behind.' }
    if (Test-Path "$test\extensions\com.spatialae.cep") { throw 'Uninstalling left the panel behind.' }
}
finally {
    $env:PATH = $oldPath
    Remove-Item 'HKCU:\Software\SpatialAeSetupTest' -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $test -Recurse -Force -ErrorAction SilentlyContinue
}
$hash = (Get-FileHash $setup).Hash.ToLowerInvariant()
Write-Host ("{0}  ({1:N1} MB, SHA-256 {2})" -f $setup, ((Get-Item $setup).Length / 1MB), $hash) -ForegroundColor Green
