#pragma once

#include "SceneTreeModel.h"
#include "ViewportController.h"
#include "Scene/SceneData.h"
#include "Scene/SceneDrawing.h"
#include "Sync/AeCompSnapshot.h"
#include "Sync/AeSceneImport.h"

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QVariantList>
#include <QtGui/QVector3D>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>

namespace raf3d::ae {
class AeLink;
class AeCompReader;
} // namespace raf3d::ae

namespace raf3d::ui {

// The scene the editor shows, and reading it from After Effects.
//
// Owns the SceneData (the authoritative scene in RAF 3D). Reading a comp
// replaces it with a new snapshot built by raf3d::sync::importAeComp; it is
// read-only in this version (nothing is written back to AE).
//
// Presents the scene to QML: the hierarchy (tree), the inspector content for
// the selection (sections of label / value rows), the viewport drawing and
// the viewport camera (view).
class SceneViewModel final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("SceneViewModel is provided by the application.")

    Q_PROPERTY(bool hasScene READ hasScene NOTIFY sceneChanged)
    Q_PROPERTY(QString compName READ compName NOTIFY sceneChanged)
    Q_PROPERTY(QString compSummary READ compSummary NOTIFY sceneChanged)
    Q_PROPERTY(int objectCount READ objectCount NOTIFY sceneChanged)
    Q_PROPERTY(int warningCount READ warningCount NOTIFY sceneChanged)
    Q_PROPERTY(bool reading READ reading NOTIFY readingChanged)
    Q_PROPERTY(bool canRead READ canRead NOTIFY canReadChanged)
    // Result of the last read: success summary or the error.
    Q_PROPERTY(QString readStatus READ readStatus NOTIFY readStatusChanged)
    Q_PROPERTY(bool readFailed READ readFailed NOTIFY readStatusChanged)
    Q_PROPERTY(SceneTreeModel *tree READ tree CONSTANT)
    Q_PROPERTY(ViewportController *view READ view CONSTANT)
    Q_PROPERTY(qint64 selectedId READ selectedId NOTIFY selectionChanged)
    Q_PROPERTY(QString inspectorTitle READ inspectorTitle NOTIFY inspectorChanged)
    Q_PROPERTY(QString inspectorSubtitle READ inspectorSubtitle NOTIFY inspectorChanged)
    // [{title, rows: [{label, value, badges: [string], tone}]}]; tone is
    // "", "muted", "good" or "warning".
    Q_PROPERTY(QVariantList inspectorSections READ inspectorSections NOTIFY inspectorChanged)

public:
    using StatusSink = std::function<void(const QString &)>;

    // `link` may be null (no After Effects connection in this process).
    explicit SceneViewModel(ae::AeLink *link, StatusSink status = {}, QObject *parent = nullptr);
    ~SceneViewModel() override;

    [[nodiscard]] bool hasScene() const { return m_hasScene; }
    [[nodiscard]] QString compName() const;
    [[nodiscard]] QString compSummary() const;
    [[nodiscard]] int objectCount() const { return m_scene.objectCount(); }
    [[nodiscard]] int warningCount() const;
    [[nodiscard]] bool reading() const;
    [[nodiscard]] bool canRead() const;
    [[nodiscard]] QString readStatus() const { return m_readStatus; }
    [[nodiscard]] bool readFailed() const { return m_readFailed; }
    [[nodiscard]] SceneTreeModel *tree() const { return m_tree.get(); }
    [[nodiscard]] ViewportController *view() const { return m_view.get(); }
    [[nodiscard]] qint64 selectedId() const;
    [[nodiscard]] QString inspectorTitle() const { return m_inspectorTitle; }
    [[nodiscard]] QString inspectorSubtitle() const { return m_inspectorSubtitle; }
    [[nodiscard]] QVariantList inspectorSections() const { return m_inspectorSections; }

    // Reads the comp that is active in After Effects.
    Q_INVOKABLE void readActiveComp();
    // Selects one object (0 clears the selection).
    Q_INVOKABLE void select(qint64 id);
    // Selects what the view ray hits (origin and a second point on the ray,
    // world space); clears the selection when nothing is hit.
    Q_INVOKABLE void pick(const QVector3D &rayOrigin, const QVector3D &rayPoint);

    // Replaces the scene with an AE comp (ae.readComp data). Public for the
    // application's self-tests; QML uses readActiveComp().
    bool loadAeComp(const QJsonObject &data);
    // Receives every comp read from AE as it arrived (to save fixtures).
    void setRawCompSink(std::function<void(const QJsonObject &)> sink) { m_rawSink = std::move(sink); }

    [[nodiscard]] const scene::SceneData &scene() const { return m_scene; }
    [[nodiscard]] const viewport::SceneDrawing &drawing() const { return m_drawing; }
    [[nodiscard]] const viewport::VertexList &compFrame() const { return m_compFrame; }
    [[nodiscard]] const viewport::VertexList &grid() const { return m_grid; }
    [[nodiscard]] double defaultCameraDistance() const;
    // World-space bounds of the selection's drawing (or of everything).
    bool selectionBounds(math::Vec3 *min, math::Vec3 *max) const;
    // The selected camera, else the active camera; invalid when none.
    [[nodiscard]] scene::ObjectId cameraToLookThrough() const;

signals:
    void sceneChanged();
    void readingChanged();
    void canReadChanged();
    void readStatusChanged();
    void selectionChanged();
    void inspectorChanged();
    void drawingChanged();

private:
    void onLinkState();
    void onReadFinished(const QJsonObject &data);
    void onReadFailed(const QString &code, const QString &message);
    void setReadStatus(const QString &text, bool failed);
    void rebuildDrawing();
    void rebuildInspector();
    [[nodiscard]] const sync::AeLayer *layerFor(scene::ObjectId id) const;

    QPointer<ae::AeLink> m_link;
    std::unique_ptr<ae::AeCompReader> m_reader;
    StatusSink m_status;
    std::function<void(const QJsonObject &)> m_rawSink;
    quint64 m_autoReadConnection = 0; // the AeLink connection that was auto-read

    scene::SceneData m_scene;
    bool m_hasScene = false;
    sync::AeCompSnapshot m_snapshot;
    QHash<scene::ObjectId, int> m_layerIndex; // object -> m_snapshot.layers index
    QHash<scene::ObjectId, sync::AeMatrixCheck> m_matrixChecks;
    QList<sync::AeImportIssue> m_issues;
    scene::ObjectId m_activeCamera;
    double m_sampleTime = 0.0;

    std::unique_ptr<SceneTreeModel> m_tree;
    std::unique_ptr<ViewportController> m_view;
    viewport::SceneDrawing m_drawing;
    viewport::VertexList m_compFrame;
    viewport::VertexList m_grid;

    QString m_readStatus;
    bool m_readFailed = false;
    QString m_inspectorTitle;
    QString m_inspectorSubtitle;
    QVariantList m_inspectorSections;
};

} // namespace raf3d::ui
