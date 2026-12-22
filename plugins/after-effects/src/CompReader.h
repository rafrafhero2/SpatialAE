#pragma once

#include "BridgeCommon.h"
#include "Json.h"

namespace spatialae::bridge {

// ae.readComp (docs/ipc-protocol.md): reads one composition, default the
// active one, at its current time. Read-only.
//
// params: {"compId": item id, 0 or absent = the active composition,
//          "startIndex": first layer (0-based), absent = 0,
//          "layerIds": [ids] instead of pages: only these layers (at most 100)}
// Layers come in pages bounded in size and main-thread time; "nextIndex"
// says where the next page starts (null after the last layer). Every page
// repeats the comp record so the caller can see a change between pages.
//
// Main thread only. Throws ParamsError, NotFound or HostFailure.
ipc::Json readComp(const ipc::Json &params);

// ae.compState: what changed, cheaply for the wire. Reads the comp like
// ae.readComp and returns only fingerprints ("fp", the same as in
// ae.readComp records), the project identity and the active comp:
// {"project": {"name", "path"} | null, "activeCompId": id | null,
//  "comp": {"id", "name", "fp", "layerCount"} | null, "layers": [{"id", "fp"}],
//  "readMs"}. "comp" is null when the comp (or, for compId 0, an active
// comp) does not exist. Main thread only. Read-only.
ipc::Json compState(const ipc::Json &params);

} // namespace spatialae::bridge
