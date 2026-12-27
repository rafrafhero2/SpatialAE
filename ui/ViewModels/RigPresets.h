#pragma once

// Camera rig presets (.spae files, core/Camera/RigPreset.h) for the UI: the
// library folder the preset browser lists, saving a rig, and putting a
// preset into the open comp as a new rig (one undo step).

#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QUrl>
#include <QtCore/QVariantMap>
#include <QtQml/qqmlregistration.h>

namespace spatialae::ui {

class CameraRigs;
class SceneViewModel;

class RigPresets final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("RigPresets is provided by ViewportController.")

    // The library's presets, by name: {file (url), fileName, name, author,
    // mode, duration, comp ("1920 x 1080"), aspect ("16:9"), animated, shake,
    // problem (why it cannot be used, or empty)}. refresh() reads them.
    Q_PROPERTY(QVariantList presets READ presets NOTIFY presetsChanged)
    // The library folder (created by the first save); empty in test runs.
    Q_PROPERTY(QUrl folder READ folder NOTIFY folderChanged)

public:
    RigPresets(SceneViewModel &scene, CameraRigs &rigs, QObject *parent = nullptr);

    void setFolder(const QString &path);
    [[nodiscard]] QUrl folder() const;
    [[nodiscard]] QVariantList presets() const { return m_presets; }

    Q_INVOKABLE void refresh();
    // Whether the rig can be saved (one made of old layers cannot).
    Q_INVOKABLE bool canSave(const QString &rigId) const;
    // Where the library would keep a preset of this name: a free file name.
    Q_INVOKABLE QUrl libraryFile(const QString &name) const;
    // Saves a rig; .spae is added when missing. {ok, message}.
    Q_INVOKABLE QVariantMap save(const QString &rigId, const QUrl &file, const QString &name, const QString &author);
    // Adds the file's rig to the open comp from the playhead, or the comp's
    // start, and selects it. {ok, message, rigId}.
    Q_INVOKABLE QVariantMap load(const QUrl &file, bool atPlayhead);
    Q_INVOKABLE static bool isPresetFile(const QUrl &file);

signals:
    void presetsChanged();
    void folderChanged();

private:
    SceneViewModel &m_scene;
    CameraRigs &m_rigs;
    QString m_folder;
    QVariantList m_presets;
};

} // namespace spatialae::ui
