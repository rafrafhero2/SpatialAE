#pragma once

namespace spatialae::ae {
class AeLink;
}

namespace spatialae::app {

// The name of the only comp the write self-test changes. It is built by
// tests/fixtures/ae-comps/build-write-test.jsx.
inline constexpr const char *kWriteTestCompName = "SpatialAe Write Test";

// Commits edits to the active After Effects comp through `link` and checks
// each by reading the comp back (ae.applyEdits, then ae.readComp): static
// values, keyframes, interpolation, parenting (keep values / keep position),
// a conflict, refused targets, atomicity. Refuses to run unless the active
// comp is named kWriteTestCompName. Logs PASS/FAIL lines (spatialae.app) and
// what AE did where SpatialAe has no rule of its own yet (MEASURED lines).
// Returns 0 when every check passed. Runs nested event loops; call it from
// the main thread before the UI exists.
int runAeWriteSelfTest(ae::AeLink &link, int connectTimeoutMs = 20000);

} // namespace spatialae::app
