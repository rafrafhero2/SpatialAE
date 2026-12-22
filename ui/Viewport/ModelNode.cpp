#include "ModelNode.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFileInfo>
#include <QtCore/QLoggingCategory>
#include <QtCore/QPointer>
#include <QtCore/QThreadPool>
#include <QtCore/QUrl>
#include <QtQuick3D/private/qquick3dmodel_p.h>

// Qt Quick 3D's asset import (private API, pinned to the Qt version SpatialAe
// builds with; docs/textured-view.md). QQuick3DRuntimeLoader does the same
// two steps on the UI thread.
#include <QtQuick3DAssetImport/private/qssgassetimportmanager_p.h>
#include <QtQuick3DAssetUtils/private/qssgrtutilities_p.h>
#include <QtQuick3DAssetUtils/private/qssgscenedesc_p.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>

namespace spatialae::ui {

Q_LOGGING_CATEGORY(lcModels, "spatialae.models")

namespace {

QThreadPool &importPool()
{
    // One import at a time: parsing a big model is CPU and memory heavy.
    static QThreadPool pool;
    pool.setMaxThreadCount(1);
    return pool;
}

struct Imported
{
    QSSGSceneDesc::Scene scene;
    QString error;
    bool ok = false;
    qint64 ms = 0;
    ~Imported()
    {
        // Scene::cleanup() dereferences the root, which a failed import has not.
        if (scene.root)
            scene.cleanup();
    }
};

} // namespace

ModelNode::ModelNode(QQuick3DNode *parent) : QQuick3DNode(parent)
{
    m_refitTimer.setSingleShot(true);
    m_refitTimer.setInterval(0);
    connect(&m_refitTimer, &QTimer::timeout, this, &ModelNode::refit);
}

ModelNode::~ModelNode() = default;

void ModelNode::setStatus(Status status, const QString &error)
{
    if (status == m_status && error == m_error)
        return;
    m_status = status;
    m_error = error;
    emit statusChanged();
}

void ModelNode::clearContent()
{
    if (m_fit) {
        m_fit->setParentItem(nullptr);
        m_fit->deleteLater();
    }
    m_fit = nullptr;
    m_content = nullptr;
}

void ModelNode::setFile(const QString &file)
{
    if (file == m_file)
        return;
    m_file = file;
    const quint64 generation = ++m_generation;
    emit fileChanged();
    clearContent();
    if (file.isEmpty()) {
        setStatus(Status::Empty);
        return;
    }
    if (!QFileInfo(file).isFile()) {
        setStatus(Status::Error, tr("the file is missing"));
        emit finished(file, false, m_error);
        return;
    }
    setStatus(Status::Loading);

    QPointer<ModelNode> self(this);
    importPool().start([self, file, generation] {
        auto result = std::make_shared<Imported>();
        QElapsedTimer clock;
        clock.start();
        {
            QSSGAssetImportManager importer;
            QString error;
            const auto state = importer.importFile(QUrl::fromLocalFile(file), result->scene, &error);
            result->ok = state == QSSGAssetImportManager::ImportState::Success && result->scene.root;
            result->error = result->ok ? QString()
                            : !error.isEmpty() ? error
                            : state == QSSGAssetImportManager::ImportState::Unsupported
                                ? QStringLiteral("this file type is not supported by the asset importer")
                                : QStringLiteral("the file could not be read");
        }
        result->ms = clock.elapsed();
        QMetaObject::invokeMethod(
            qApp, [self, file, generation, result] {
                if (!self || self->m_generation != generation)
                    return; // replaced or destroyed meanwhile
                if (!result->ok) {
                    qCWarning(lcModels, "cannot load %s: %s", qUtf8Printable(file), qUtf8Printable(result->error));
                    self->setStatus(Status::Error, result->error);
                    emit self->finished(file, false, result->error);
                    return;
                }
                QElapsedTimer build;
                build.start();
                self->m_fit = new QQuick3DNode(self);
                self->m_fit->setParentItem(self);
                self->m_content = QSSGRuntimeUtils::createScene(*self->m_fit, result->scene);
                if (!self->m_content) {
                    self->clearContent();
                    self->setStatus(Status::Error, tr("the model has no nodes Qt Quick 3D can show"));
                    emit self->finished(file, false, self->m_error);
                    return;
                }
                qCInfo(lcModels, "loaded %s: parsed in %lld ms (background), built in %lld ms (UI thread)",
                       qUtf8Printable(file), static_cast<long long>(result->ms),
                       static_cast<long long>(build.elapsed()));
                self->watchBounds(self->m_content);
                self->applyPicking();
                self->m_refitTimer.start();
                self->setStatus(Status::Ready);
                emit self->finished(file, true, {});
            },
            Qt::QueuedConnection);
    });
}

void ModelNode::setSurfacePicking(bool on)
{
    if (on == m_surfacePicking)
        return;
    m_surfacePicking = on;
    applyPicking();
    emit surfacePickingChanged();
}

void ModelNode::applyPicking()
{
    const std::function<void(QQuick3DNode *)> visit = [&](QQuick3DNode *node) {
        if (auto *model = qobject_cast<QQuick3DModel *>(node))
            model->setPickable(m_surfacePicking);
        for (QQuick3DObject *child : node->childItems())
            if (auto *n = qobject_cast<QQuick3DNode *>(child))
                visit(n);
    };
    if (m_content)
        visit(m_content);
}

void ModelNode::watchBounds(QQuick3DNode *node)
{
    if (auto *model = qobject_cast<QQuick3DModel *>(node))
        connect(model, &QQuick3DModel::boundsChanged, &m_refitTimer, qOverload<>(&QTimer::start));
    for (QQuick3DObject *child : node->childItems()) {
        if (auto *n = qobject_cast<QQuick3DNode *>(child))
            watchBounds(n);
    }
}

// Places the content by assets::modelFit. Mesh bounds arrive
// once Qt Quick 3D has loaded the meshes, so this runs again on each
// boundsChanged.
void ModelNode::refit()
{
    if (!m_fit || !m_content)
        return;
    // Bounds in the fit node's own space (before its scale and offset).
    const QMatrix4x4 toFit = m_fit->sceneTransform().inverted();
    constexpr float kInf = std::numeric_limits<float>::max();
    QVector3D lo(kInf, kInf, kInf), hi(-kInf, -kInf, -kInf);
    bool any = false;
    const std::function<void(QQuick3DNode *)> visit = [&](QQuick3DNode *node) {
        if (auto *model = qobject_cast<QQuick3DModel *>(node)) {
            const QQuick3DBounds3 bounds = model->bounds();
            const QVector3D bmin = bounds.minimum(), bmax = bounds.maximum();
            if (bmax.x() >= bmin.x() && bmax != bmin) {
                const QMatrix4x4 m = toFit * model->sceneTransform();
                for (int i = 0; i < 8; ++i) {
                    const QVector3D c((i & 1) ? bmax.x() : bmin.x(), (i & 2) ? bmax.y() : bmin.y(),
                                      (i & 4) ? bmax.z() : bmin.z());
                    const QVector3D p = m.map(c);
                    lo = QVector3D(std::min(lo.x(), p.x()), std::min(lo.y(), p.y()), std::min(lo.z(), p.z()));
                    hi = QVector3D(std::max(hi.x(), p.x()), std::max(hi.y(), p.y()), std::max(hi.z(), p.z()));
                    any = true;
                }
            }
        }
        for (QQuick3DObject *child : node->childItems()) {
            if (auto *n = qobject_cast<QQuick3DNode *>(child))
                visit(n);
        }
    };
    visit(m_content);
    if (!any)
        return;
    const assets::ModelBox loaded{{lo.x(), lo.y(), lo.z()}, {hi.x(), hi.y(), hi.z()}};
    if (!loaded.isValid())
        return;
    const assets::ModelFit fit = assets::modelFit(m_file, loaded);
    const float s = static_cast<float>(fit.scale);
    m_fit->setScale(QVector3D(s, s, s));
    m_fit->setPosition(QVector3D(static_cast<float>(fit.offset.x), static_cast<float>(fit.offset.y),
                                 static_cast<float>(fit.offset.z)));
    logSize(loaded, fit);
}

// The file's own bounds, what the importer made of them, and the multiplier:
// the numbers to compare with After Effects (docs/coordinate-systems.md).
void ModelNode::logSize(const assets::ModelBox &loaded, const assets::ModelFit &fit)
{
    if (loaded == m_loggedBounds)
        return;
    m_loggedBounds = loaded;
    const auto text = [](const math::Vec3 &v) {
        return QStringLiteral("%1 x %2 x %3").arg(v.x, 0, 'f', 4).arg(v.y, 0, 'f', 4).arg(v.z, 0, 'f', 4);
    };
    const std::optional<assets::ModelBox> raw = assets::readGltfBounds(m_file);
    qCInfo(lcModels).noquote() << QStringLiteral("size of %1: glTF bounds %2, loaded bounds %3 units, multiplier %4, "
                                                 "%5 px at 100 % scale")
                                      .arg(QFileInfo(m_file).fileName(), raw ? text(raw->size()) : QStringLiteral("-"),
                                           text(loaded.size()))
                                      .arg(fit.scale, 0, 'f', 4)
                                      .arg(text(fit.apply(loaded).size()));
}

} // namespace spatialae::ui
