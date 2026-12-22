#pragma once

#include "Assets/ModelScale.h"

#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtQml/qqmlregistration.h>
#include <QtQuick3D/private/qquick3dnode_p.h>

namespace spatialae::ui {

// A local model file (.glb, .gltf, .obj, .fbx) in the textured view, with
// its own PBR materials and textures, sized and placed on this node by
// assets::modelFit (glTF: After Effects' 512 px per unit).
//
// Loading uses Qt Quick 3D's asset importer (the same one as its
// RuntimeLoader), split in two: the file is parsed on a background thread
// (one model at a time), and only the resulting nodes are created on the UI
// thread. A file that cannot be read leaves the node empty with status
// Error and a message; the scene then shows the model's box instead.
class ModelNode : public QQuick3DNode
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString file READ file WRITE setFile NOTIFY fileChanged)
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    // The model's surface can be hit with View3D.pick(). Off by default: Qt
    // Quick 3D then builds a search tree of every mesh.
    Q_PROPERTY(bool surfacePicking READ surfacePicking WRITE setSurfacePicking NOTIFY surfacePickingChanged)
    Q_PROPERTY(QString errorString READ errorString NOTIFY statusChanged)

public:
    enum class Status { Empty, Loading, Ready, Error };
    Q_ENUM(Status)

    explicit ModelNode(QQuick3DNode *parent = nullptr);
    ~ModelNode() override;

    [[nodiscard]] QString file() const { return m_file; }
    void setFile(const QString &file);
    [[nodiscard]] bool surfacePicking() const { return m_surfacePicking; }
    void setSurfacePicking(bool on);
    [[nodiscard]] Status status() const { return m_status; }
    [[nodiscard]] QString errorString() const { return m_error; }

signals:
    void fileChanged();
    void statusChanged();
    void surfacePickingChanged();
    // The model is shown (status Ready) or failed (Error).
    void finished(const QString &file, bool ok, const QString &error);

private:
    void setStatus(Status status, const QString &error = {});
    void clearContent();
    void watchBounds(QQuick3DNode *node);
    void applyPicking();
    void refit();
    void logSize(const assets::ModelBox &loaded, const assets::ModelFit &fit);

    QString m_file;
    Status m_status = Status::Empty;
    QString m_error;
    quint64 m_generation = 0;
    bool m_surfacePicking = false;
    QQuick3DNode *m_fit = nullptr;     // scale and offset that fit the content
    QQuick3DNode *m_content = nullptr; // the imported nodes
    QTimer m_refitTimer;
    assets::ModelBox m_loggedBounds;
};

} // namespace spatialae::ui
