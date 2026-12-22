<#
.SYNOPSIS
    Fails when a deployment folder breaks SpatialAe's licensing rules.

.DESCRIPTION
    Reads license-inventory.json (written by generate-third-party-notices.ps1)
    and checks that:
      1. no GPL-only Qt component is deployed unless it is listed in the
         allowlist (docs/licensing/gpl-only-allowlist.txt);
      2. files that must not ship are absent (Windows system ICU, DXC,
         QML debugging plugins);
      3. every deployed Qt binary was found in Qt's SBOM (known license);
      4. every referenced license text is present in THIRD_PARTY_NOTICES.txt.
    Exit code 0 = pass, 1 = violations (listed), 2 = missing inputs.
#>
param(
    [Parameter(Mandatory)] [string] $DeployDir,
    [Parameter(Mandatory)] [string] $Allowlist
)

$ErrorActionPreference = 'Stop'
$inventoryPath = Join-Path $DeployDir 'license-inventory.json'
$noticesPath = Join-Path $DeployDir 'THIRD_PARTY_NOTICES.txt'
foreach ($p in $inventoryPath, $noticesPath, $Allowlist) {
    if (-not (Test-Path $p)) { Write-Host "MISSING INPUT: $p"; exit 2 }
}

$inventory = [IO.File]::ReadAllText($inventoryPath, [Text.Encoding]::UTF8) | ConvertFrom-Json
$allowed = Get-Content $Allowlist | ForEach-Object { $_.Trim() } | Where-Object { $_ -and -not $_.StartsWith('#') }
$violations = New-Object System.Collections.Generic.List[string]

# 1. GPL-only components.
foreach ($f in @($inventory.files)) {
    if ($f.gplOnly -and ($allowed -notcontains $f.package)) {
        $violations.Add("GPL-only Qt component not allowlisted: $($f.file) (package $($f.package), $($f.license))")
    }
}
$gplAllowed = @($inventory.files | Where-Object { $_.gplOnly -and ($allowed -contains $_.package) })

# 2. Files that must not be shipped.
$forbidden = 'icuuc.dll', 'dxcompiler.dll', 'dxil.dll', 'qmltooling'
foreach ($name in $forbidden) {
    if (Test-Path (Join-Path $DeployDir $name)) { $violations.Add("Must not be deployed: $name") }
}

# 3. Binaries with unknown license.
foreach ($u in @($inventory.unmappedBinaries)) {
    if ($u) { $violations.Add("Binary not found in Qt SBOM (unknown license): $u") }
}

# 4. License texts.
foreach ($m in @($inventory.missingLicenseTexts)) {
    if ($m) { $violations.Add("License text missing from notices: $m (add third_party/license-texts/$m.txt)") }
}

Write-Host ("Checked {0} Qt binaries and {1} third-party components in {2}" -f @($inventory.files).Count, @($inventory.thirdParty).Count, $DeployDir)
if ($gplAllowed.Count -gt 0) {
    Write-Host ("NOTE: {0} allowlisted GPL-only file(s) deployed (Qt Quick 3D); closed-source distribution pending licensing decision D2." -f $gplAllowed.Count)
}
if ($violations.Count -gt 0) {
    Write-Host "FAILED: $($violations.Count) licensing violation(s):"
    $violations | ForEach-Object { Write-Host "  - $_" }
    exit 1
}
Write-Host 'PASSED: deployment licensing check'
exit 0
