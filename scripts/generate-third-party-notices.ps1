<#
.SYNOPSIS
    Generates THIRD_PARTY_NOTICES.txt and license-inventory.json for a deployed
    SpatialAe folder from the SPDX SBOMs that ship with Qt.

.DESCRIPTION
    Every Qt binary in the deployment folder is mapped to its SBOM package via
    the SBOM's CONTAINS relationships (./bin/X.dll, ./plugins/<type>/X.dll,
    ./qml/...). Bundled third-party code is found by following DEPENDS_ON
    edges into third-party packages. License texts come from the SBOM
    (LicenseRef-*) or from the vendored SPDX texts in -LicenseTextDir.

    Outputs (in -DeployDir):
      THIRD_PARTY_NOTICES.txt  human-readable notices shown in Help > About
      license-inventory.json   machine-readable inventory used by
                               scripts/check-deployment-licenses.ps1

    Windows PowerShell 5.1 compatible. Exit code 0 unless inputs are missing.
#>
param(
    [Parameter(Mandatory)] [string] $DeployDir,
    [Parameter(Mandatory)] [string] $QtSbomDir,
    [Parameter(Mandatory)] [string] $LicenseTextDir,
    [string] $ProductName = 'SpatialAe'
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3

if (-not (Test-Path $DeployDir -PathType Container)) { throw "DeployDir not found: $DeployDir" }
if (-not (Test-Path $QtSbomDir -PathType Container)) { throw "QtSbomDir not found: $QtSbomDir" }

# ConvertFrom-Json in PowerShell 5.1 is limited to ~2 MB; Qt's SBOMs are larger.
Add-Type -AssemblyName System.Web.Extensions
$serializer = New-Object System.Web.Script.Serialization.JavaScriptSerializer
$serializer.MaxJsonLength = [int]::MaxValue

function Read-Json([string] $path) {
    $serializer.DeserializeObject([IO.File]::ReadAllText($path, [Text.Encoding]::UTF8))
}

# ---------------------------------------------------------------------------
# Load every SBOM: packages, file -> package, package -> dependencies, LicenseRefs.
# ---------------------------------------------------------------------------
$packages = @{}          # SPDXID -> package dictionary
$packageRepo = @{}       # SPDXID -> repository (qtbase, qtquick3d, ...)
$fileOwner = @{}         # './bin/Qt6Core.dll' (lower case) -> package SPDXID
$dependsOn = @{}         # SPDXID -> list of SPDXIDs
$licenseRefTexts = @{}   # LicenseRef-* -> text
$sbomFiles = Get-ChildItem $QtSbomDir -Filter '*.spdx.json'
if (-not $sbomFiles) { throw "No *.spdx.json files in $QtSbomDir" }

foreach ($sbom in $sbomFiles) {
    $doc = Read-Json $sbom.FullName
    $repo = ($sbom.Name -split '-\d')[0]
    $fileNames = @{}
    foreach ($f in $doc['files']) { $fileNames[$f['SPDXID']] = $f['fileName'] }
    foreach ($p in $doc['packages']) {
        $packages[$p['SPDXID']] = $p
        $packageRepo[$p['SPDXID']] = $repo
    }
    foreach ($r in $doc['relationships']) {
        $a = $r['spdxElementId']; $b = $r['relatedSpdxElement']
        switch ($r['relationshipType']) {
            'CONTAINS' {
                if ($fileNames.ContainsKey($b) -and $packages.ContainsKey($a)) {
                    $fileOwner[$fileNames[$b].ToLowerInvariant()] = $a
                }
            }
            'DEPENDS_ON' {
                if (-not $dependsOn.ContainsKey($a)) { $dependsOn[$a] = New-Object System.Collections.Generic.List[string] }
                $dependsOn[$a].Add($b)
            }
        }
    }
    if ($doc.ContainsKey('hasExtractedLicensingInfos')) {
        foreach ($e in $doc['hasExtractedLicensingInfos']) { $licenseRefTexts[$e['licenseId']] = $e['extractedText'] }
    }
}

function Test-ThirdParty([string] $id) {
    $id -match '-qt-bundled-3rdparty-module-' -or $id -match '-qt-3rdparty-sources-'
}

function Get-PackageLicense($p) {
    $lic = $p['licenseDeclared']
    if (-not $lic -or $lic -eq 'NOASSERTION') { $lic = $p['licenseConcluded'] }
    if (-not $lic) { $lic = 'NOASSERTION' }
    $lic
}

function Get-DisplayName($p) {
    $comment = [string]$p['comment']
    $m = [regex]::Match($comment, '(?m)^\s*Name:\s*(.+?)\s*$')
    if ($m.Success) { return $m.Groups[1].Value }
    $p['name']
}

# A Qt module whose only open-source option is GPL (no LGPL), excluding tools
# that carry the Qt GPL exception.
function Test-GplOnly([string] $license) {
    ($license -match 'GPL-3\.0-only') -and ($license -notmatch 'LGPL') -and ($license -notmatch 'Qt-GPL-exception')
}

# ---------------------------------------------------------------------------
# Map deployed files to SBOM packages.
# ---------------------------------------------------------------------------
$deployRoot = (Resolve-Path $DeployDir).Path.TrimEnd('\')
$ownFiles = '^(SpatialAe.*\.exe|tst_.*\.exe|.*\.pdb|.*\.ilk|THIRD_PARTY_NOTICES\.txt|license-inventory\.json)$'
$entries = New-Object System.Collections.Generic.List[object]
$unmapped = New-Object System.Collections.Generic.List[string]

foreach ($file in Get-ChildItem $deployRoot -Recurse -File -Include '*.dll', '*.exe') {
    $rel = $file.FullName.Substring($deployRoot.Length + 1).Replace('\', '/')
    if ($rel -notmatch '/' -and $file.Name -match $ownFiles) { continue }
    if ($rel -match '^qml/') { $sbomName = "./$rel" }
    elseif ($rel -match '/') { $sbomName = "./plugins/$rel" }
    else { $sbomName = "./bin/$rel" }
    $owner = $fileOwner[$sbomName.ToLowerInvariant()]
    if (-not $owner) { $unmapped.Add($rel); continue }
    $p = $packages[$owner]
    $lic = Get-PackageLicense $p
    $entries.Add([pscustomobject][ordered]@{
        file = $rel; package = $p['name']; repository = $packageRepo[$owner]
        version = $p['versionInfo']; license = $lic; gplOnly = (Test-GplOnly $lic); spdxId = $owner
    })
}

# Transitive third-party dependencies of the deployed packages.
$thirdParty = @{}
$stack = New-Object System.Collections.Generic.Stack[string]
foreach ($e in $entries) { $stack.Push($e.spdxId) }
$visited = @{}
while ($stack.Count -gt 0) {
    $id = $stack.Pop()
    if ($visited.ContainsKey($id)) { continue }
    $visited[$id] = $true
    if ($dependsOn.ContainsKey($id)) {
        foreach ($dep in $dependsOn[$id]) {
            if ((Test-ThirdParty $dep) -and $packages.ContainsKey($dep)) {
                $thirdParty[$dep] = $true
                $stack.Push($dep)
            }
        }
    }
}

# ---------------------------------------------------------------------------
# License texts referenced by everything above.
# ---------------------------------------------------------------------------
$licenseIds = New-Object System.Collections.Generic.SortedSet[string]
$exceptionIds = New-Object System.Collections.Generic.SortedSet[string]
function Add-LicenseExpression([string] $expr) {
    if (-not $expr -or $expr -eq 'NOASSERTION' -or $expr -eq 'NONE') { return }
    $tokens = ($expr -replace '[()]', ' ') -split '\s+' | Where-Object { $_ }
    $afterWith = $false
    foreach ($t in $tokens) {
        if ($t -in 'AND', 'OR') { $afterWith = $false; continue }
        if ($t -eq 'WITH') { $afterWith = $true; continue }
        if ($afterWith) { [void]$exceptionIds.Add($t); $afterWith = $false } else { [void]$licenseIds.Add($t) }
    }
}
$qtModules = $entries | Group-Object package | ForEach-Object { $_.Group[0] } | Sort-Object package
foreach ($m in $qtModules) { Add-LicenseExpression $m.license }
$tpPackages = $thirdParty.Keys | ForEach-Object { $packages[$_] } | Sort-Object { Get-DisplayName $_ }
foreach ($p in $tpPackages) { Add-LicenseExpression (Get-PackageLicense $p) }

$missingTexts = New-Object System.Collections.Generic.List[string]
function Get-LicenseText([string] $id, [bool] $isException) {
    if ($id.StartsWith('LicenseRef-') -and $licenseRefTexts.ContainsKey($id)) { return $licenseRefTexts[$id] }
    $path = if ($isException) { Join-Path $LicenseTextDir "exceptions\$id.txt" } else { Join-Path $LicenseTextDir "$id.txt" }
    if (Test-Path $path) { return [IO.File]::ReadAllText($path, [Text.Encoding]::UTF8) }
    $missingTexts.Add($id)
    $null
}

# ---------------------------------------------------------------------------
# Write THIRD_PARTY_NOTICES.txt
# ---------------------------------------------------------------------------
$sb = New-Object System.Text.StringBuilder
$rule = '=' * 78
function Line([string] $s = '') { [void]$sb.AppendLine($s) }

Line "$ProductName - third-party software notices"
Line $rule
Line "$ProductName uses the following third-party software. Each component is"
Line "distributed under its own license, reproduced in the last section."
Line 'Generated from the SPDX SBOMs shipped with Qt; do not edit by hand.'
Line ''
Line 'PART 1 - Qt libraries and plugins'
Line $rule
Line 'Qt is Copyright (C) The Qt Company Ltd. and other contributors.'
Line 'Source code of Qt: https://download.qt.io/official_releases/qt/'
Line 'The applicable license option for each module is listed. Where several'
Line 'options are separated by OR, the module is used under one of them.'
Line ''
foreach ($m in $qtModules) {
    $files = ($entries | Where-Object { $_.package -eq $m.package } | ForEach-Object { $_.file }) -join ', '
    Line ("{0} {1} ({2})" -f $m.package, $m.version, $m.repository)
    Line "  License: $($m.license)"
    Line "  Files:   $files"
}
Line ''
Line 'PART 2 - Third-party code contained in the Qt libraries'
Line $rule
foreach ($p in $tpPackages) {
    Line ("{0} {1}" -f (Get-DisplayName $p), $p['versionInfo']).Trim()
    Line "  License: $(Get-PackageLicense $p)"
    $copyright = [string]$p['copyrightText']
    if ($copyright -and $copyright -ne 'NOASSERTION') {
        foreach ($c in ($copyright -split "`r?`n")) { if ($c.Trim()) { Line "  $($c.Trim())" } }
    }
    $loc = [string]$p['downloadLocation']
    if ($loc -and $loc -ne 'NOASSERTION') { Line "  Source:  $loc" }
    Line ''
}
Line 'PART 3 - License texts'
Line $rule
foreach ($id in $licenseIds) {
    $text = Get-LicenseText $id $false
    Line ''
    Line "----- $id -----"
    Line ($(if ($text) { $text.TrimEnd() } else { "[license text for $id not available in this build]" }))
}
foreach ($id in $exceptionIds) {
    $text = Get-LicenseText $id $true
    Line ''
    Line "----- $id (license exception) -----"
    Line ($(if ($text) { $text.TrimEnd() } else { "[exception text for $id not available in this build]" }))
}

$utf8 = New-Object System.Text.UTF8Encoding($false)
[IO.File]::WriteAllText((Join-Path $deployRoot 'THIRD_PARTY_NOTICES.txt'), $sb.ToString(), $utf8)

# ---------------------------------------------------------------------------
# Write license-inventory.json
# ---------------------------------------------------------------------------
$inventory = [ordered]@{
    generatedBy = 'scripts/generate-third-party-notices.ps1'
    qtSbomDir = $QtSbomDir
    files = @($entries | Sort-Object { $_.file } | ForEach-Object {
        [ordered]@{ file = $_.file; package = $_.package; repository = $_.repository; license = $_.license; gplOnly = $_.gplOnly } })
    thirdParty = @($tpPackages | ForEach-Object {
        [ordered]@{ name = (Get-DisplayName $_); version = $_['versionInfo']; license = (Get-PackageLicense $_) } })
    unmappedBinaries = @($unmapped | Sort-Object)
    missingLicenseTexts = @($missingTexts | Sort-Object -Unique)
}
[IO.File]::WriteAllText((Join-Path $deployRoot 'license-inventory.json'), ($inventory | ConvertTo-Json -Depth 5), $utf8)

Write-Host ("Third-party notices: {0} Qt modules, {1} third-party components, {2} license texts ({3} missing), {4} unmapped binaries" -f `
    @($qtModules).Count, @($tpPackages).Count, ($licenseIds.Count + $exceptionIds.Count), @($missingTexts | Sort-Object -Unique).Count, $unmapped.Count)
