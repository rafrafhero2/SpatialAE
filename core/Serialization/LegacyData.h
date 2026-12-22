#pragma once

#include <QtCore/QString>

namespace spatialae {

// SpatialAe had another name until 2026-12-23. This is the only code that
// knows it: settings, camera rigs, bookmarks, recovery and shortcut presets
// saved under that name are taken over once.

// The folder the earlier version used, beside `folder` (".../SpatialAe").
[[nodiscard]] QString legacyFolderFor(const QString &folder);

// Copies what `from` holds of these into `to`, with the names inside the
// files updated, unless `to` has any of it already. `from` is not changed.
// Returns the number of files copied; `error` says what could not be.
int importLegacyData(const QString &from, const QString &to, QString *error = nullptr);

} // namespace spatialae
