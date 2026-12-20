#pragma once

namespace raf3d::ae {
class AeLink;
}

namespace raf3d::app {

// Compares the two After Effects adapters on the active comp: reads it
// through the native Bridge (`native`) and through the RAF 3D CEP panel
// (`cep`), and checks that both give the same comp, layers, hierarchy,
// values, keyframes and change-detection state. Also checks that the panel
// refuses writes, and reports AE's active camera (CEP only) against the rule
// RAF 3D derives. Logs PASS/FAIL lines (raf3d.app) and NOTE lines for the
// panel's documented gaps. Returns 0 when every check passed. Runs nested
// event loops; call it from the main thread before the UI exists.
int runAeCepSelfTest(ae::AeLink &native, ae::AeLink &cep);

} // namespace raf3d::app
