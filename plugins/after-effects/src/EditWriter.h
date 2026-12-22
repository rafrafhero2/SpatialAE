#pragma once

#include "BridgeCommon.h"
#include "Json.h"

namespace spatialae::bridge {

// ae.applyEdits (docs/ipc-protocol.md): applies a list of transform,
// keyframe and parenting changes to one composition as a single After
// Effects undo step, then reads every change back.
//
// 1. Validate: every op is parsed and checked against the project before
//    anything is written: the comp and layers exist, layers are unlocked,
//    the property exists and is not driven by an enabled expression, values
//    are finite and in range, keyframes exist, parenting makes no cycle, and
//    the client's "expect" values still match (else Conflict). Any failure
//    throws and nothing is written.
// 2. Write inside AEGP_StartUndoGroup / AEGP_EndUndoGroup. If an SDK call
//    still fails, writing stops; the ops applied so far are in the undo
//    group (Edit > Undo in AE reverts them) and HostFailure says which.
// 3. Read back: each op's result is compared with what was asked.
//
// Main thread only. Throws ParamsError, NotFound, Conflict, Rejected, Busy
// or HostFailure.
ipc::Json applyEdits(const ipc::Json &params);

} // namespace spatialae::bridge
