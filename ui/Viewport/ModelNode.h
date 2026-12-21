#pragma once

#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtQml/qqmlregistration.h>
#include <QtQuick3D/private/qquick3dnode_p.h>

namespace raf3d::ui {

// A local model file (.glb, .gltf, .obj, .fbx) in the textured view, with
// its own PBR materials and textures, fitted into a cube of `fitSize`
// pixels centred on this node.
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
    Q_PROPERTY(double fitSize READ fitSize WRITE setFitSize NOTIFY fitSizeChanged)
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString errorString READ errorString NOTIFY statusChanged)

public:
    enum class Status { Empty, Loading, Ready, Error };
    Q_ENUM(Status)

    explicit ModelNode(QQuick3DNode *parent = nullptr);
    ~ModelNode() override;

    [[nodiscard]] QString file() const { return m_file; }
    void setFile(const QString &file);
    [[nodiscard]] double fitSize() const { return m_fitSize; }
    void setFitSize(double size);
    [[nodiscard]] Status status() const { return m_status; }
    [[nodiscard]] QString errorString() const { return m_error; }

signals:
    void fileChanged();
    void fitSizeChanged();
    void statusChanged();
    // The model is shown (status Ready) or failed (Error).
    void finished(const QString &file, bool ok, const QString &error);

private:
    void setStatus(Status status, const QString &error = {});
    void clearContent();
    void watchBounds(QQuick3DNode *node);
    void refit();

    QString m_file;
    double m_fitSize = 200.0;
    Status m_status = Status::Empty;
    QString m_error;
    quint64 m_generation = 0;
    QQuick3DNode *m_fit = nullptr;     // scale and offset that fit the content
    QQuick3DNode *m_content = nullptr; // the imported nodes
    QTimer m_refitTimer;
};

} // namespace raf3d::ui
