#pragma once

namespace spatialae::ae {
class AeLink;
}

namespace spatialae::app {

// Compares the two After Effects adapters on the active comp: reads it
// through the native Bridge (`native`) and through the SpatialAe CEP panel
// (`cep`), and checks that both give the same comp, layers, hierarchy,
// values, keyframes and change-detection state. Also checks that the panel
// refuses writes, and reports AE's active camera (CEP only) against the rule
// SpatialAe derives. Logs PASS/FAIL lines (spatialae.app) and NOTE lines for the
// panel's documented gaps. Returns 0 when every check passed. Runs nested
// event loops; call it from the main thread before the UI exists.
int runAeCepSelfTest(ae::AeLink &native, ae::AeLink &cep);

} // namespace spatialae::app
