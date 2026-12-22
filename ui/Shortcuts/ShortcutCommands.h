#pragma once

#include <QtCore/QList>
#include <QtCore/QString>

namespace spatialae::shortcuts {

// Where a command's keys work. Application keys work everywhere; a panel's
// keys only while that panel has the keyboard, and there they win over an
// application key (as in After Effects).
enum class Scope { Application, Viewport, Timeline, GraphEditor, CameraRig };

struct Command
{
    QString id;       // stable; saved in preset files
    Scope scope = Scope::Application;
    QString category; // the group it is listed under
    QString label;
    bool fixed = false; // its keys cannot be changed (Escape)
};

// Every command that can have a key, in the order they are listed. This is
// the only place commands are declared; their keys are in the presets.
[[nodiscard]] const QList<Command> &commands();
// nullptr when unknown.
[[nodiscard]] const Command *findCommand(const QString &id);

[[nodiscard]] const QList<Scope> &allScopes();
// Stable name ("graphEditor") and the name shown ("Graph Editor").
[[nodiscard]] QString scopeId(Scope scope);
[[nodiscard]] QString scopeLabel(Scope scope);

} // namespace spatialae::shortcuts
