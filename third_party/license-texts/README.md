# License texts

Standard license texts used to build `THIRD_PARTY_NOTICES.txt`
(see `scripts/generate-third-party-notices.ps1`). Files are named by SPDX
identifier; license exceptions are in `exceptions/`. `LicenseRef-*` texts are
not stored here; they come from Qt's SBOM.

Source: SPDX License List data, release **v3.29.0**,
`https://raw.githubusercontent.com/spdx/license-list-data/v3.29.0/text/<id>.txt`,
downloaded 2026-12-19, unmodified.

Templates such as MIT or BSD contain placeholders (`<year> <copyright holders>`).
The actual copyright lines for each component are listed in part 2 of the
notices, taken from Qt's SBOM.

When `deployment_license_check` reports a missing text, add the file for that
SPDX identifier from the same release.
