#pragma once

#include <QtCore/QString>

namespace spatialae {

// Moves a data file that cannot be read out of the way instead of letting
// the next save replace it: "<file>.damaged-<time>", the newest three kept.
// Returns the new path, or an empty string when it could not be moved (then
// nothing may be written to `path`).
[[nodiscard]] QString setAsideDamagedFile(const QString &path);

} // namespace spatialae
