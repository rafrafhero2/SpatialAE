# ADR 0003: SpatialAe is released under GPL-3.0

- Status: **Accepted** (2026-12-23, by the project owner)

## Context

The viewport uses Qt Quick 3D, and importing models uses Qt's asset importer
and Qt Quick Timeline. With open-source Qt these are GPL-3.0 only
([licensing report](../licensing/licensing-report.md), section 6). A closed
SpatialAe would need a commercial Qt license or another renderer.

## Decision

SpatialAe is released under the GNU GPL, version 3 (`LICENSE`).

- `NOTICE` adds a permission under section 7 of the GPL to combine the After
  Effects plug-in with After Effects and its SDK, which are not free
  software. The plug-in contains no Qt and runs as a separate process from
  the app.
- The Adobe SDK is not in this repository and not in the installer.
- The installer puts `LICENSE.txt`, `NOTICE.txt` (with where to get the source
  of SpatialAe and of the exact Qt version) and `THIRD_PARTY_NOTICES.txt`
  beside the app.
- Every release has a tag `v<version>` whose source is what was built.

## Consequences

- Anybody may use, change and pass on SpatialAe, under the same license.
- Code from others can only be added if its license allows GPL-3.0.
- Going back to closed source needs a commercial Qt license (D1, D3, D5 in the
  report) and the consent of everyone who has contributed.
