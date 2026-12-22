# Code style

## C++

- C++20, MSVC, warning level `/W4 /permissive-`. Code should compile without
  warnings; CI may enable `SPATIALAE_WARNINGS_AS_ERRORS`.
- Formatting is defined by `.clang-format` (4 spaces, 100 columns, braces on
  their own line for classes and functions). Run `clang-format -i` on changed
  files.
- Namespaces: `spatialae::<module>` (`spatialae::core` areas use their own
  sub-namespace, for example `spatialae::diagnostics`; `spatialae::ui`; `spatialae::app`).
- Naming:
  - Types: `PascalCase`. Functions and variables: `camelCase`.
  - Members: `m_name`. Constants: `kName`. Globals (avoid): `g_name`.
  - Files are named after the main class they contain: `ErrorReporter.h/.cpp`.
- Headers use `#pragma once`. Include Qt headers with their module prefix
  (`<QtCore/QString>`).
- Strings: `QT_NO_CAST_FROM_ASCII` is enabled. Use `QStringLiteral`,
  `QLatin1String` or `tr()`; never rely on implicit `const char *` conversion.
- Ownership: prefer `std::unique_ptr` for owned objects and QObject parenting
  only where Qt needs it. Make destruction order explicit when objects depend
  on each other.
- Logging: use `qCDebug/qCInfo/qCWarning/qCCritical` with a `spatialae.*` category.
  Do not use unqualified `qDebug()` in project code.
- Errors the user or developer must know about go through `ErrorReporter`.
  Never swallow a failure silently.

## QML

- QML is presentation only: no authoritative state, no business logic.
- Every component that needs application data declares a
  `required property` for its view model; avoid reaching into parents by id.
- Colors, spacing, sizes, fonts and durations come from `Theme`; no literal
  colors in panels or components.
- One component per file, `PascalCase.qml`. Reusable pieces go in
  `ui/qml/Components`, editor panels in `ui/qml/Panels`.
- Add every new QML file to `SPATIALAE_QML_FILES` in `ui/CMakeLists.txt`.
- User-visible text is wrapped in `qsTr()`.

## CMake

- Each module has its own `CMakeLists.txt` and a namespaced alias target
  (`spatialae::core`).
- Link `spatialae::compile_options` privately into every first-party target.
- No global `add_compile_options` / `include_directories`.

## Git

- Line endings are normalised by `.gitattributes`; editors follow
  `.editorconfig`.
- Build output (`build/`) and local presets (`CMakeUserPresets.json`) are not
  committed.
