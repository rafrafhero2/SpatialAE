#pragma once

#include <QtCore/QtTypes>

namespace raf3d::undo {

// One numbering for every undo step in RAF 3D, whatever history holds it
// (pending After Effects edits, camera rigs), so Edit > Undo can undo the
// step that was made last. Increases with every call; never 0. Main thread.
quint64 nextUndoSerial();

} // namespace raf3d::undo
