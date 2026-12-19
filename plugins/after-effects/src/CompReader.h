#pragma once

#include "BridgeCommon.h"
#include "Json.h"

namespace raf3d::bridge {

// ae.readComp (docs/ipc-protocol.md): reads one composition, default the
// active one, at its current time. Read-only.
//
// params: {"compId": item id, 0 or absent = the active composition,
//          "startIndex": first layer (0-based), absent = 0}
// Layers come in pages bounded in size and main-thread time; "nextIndex"
// says where the next page starts (null after the last layer). Every page
// repeats the comp record so the caller can see a change between pages.
//
// Main thread only. Throws ParamsError, NotFound or HostFailure.
ipc::Json readComp(const ipc::Json &params);

} // namespace raf3d::bridge
