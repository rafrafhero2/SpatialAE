#pragma once

#include <QtCore/QtTypes>

namespace spatialae::undo {

// One numbering for every undo step in SpatialAe, whatever history holds it
// (pending After Effects edits, camera rigs), so Edit > Undo can undo the
// step that was made last. Increases with every call; never 0. Main thread.
quint64 nextUndoSerial();

} // namespace spatialae::undo
