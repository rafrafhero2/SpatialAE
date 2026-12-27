#pragma once

// Images made into extruded 3D objects (docs/image-to-3d.md), for the UI:
// converting the selected image layers, dropped image files, the settings of
// the Inspector's section, and the solids the viewport shows.
//
// The settings live in the layer's tag (assets::ExtrusionSettings), so undo,
// saving and the commit are those of SpatialAe's other layers. While a slider
// is dragged only the solid is made again, not the scene; letting go writes
// the tag, as one undo step.

#include "Math/Mat4.h"
#include "AssetItemModel.h"
#include "Assets/ImageExtrusion.h"
#include "Scene/ObjectId.h"

#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QSet>
#include <QtCore/QUrl>
#include <QtCore/QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <optional>

namespace spatialae::sync {
class AeEditSession;
struct AeLayer;
}

namespace spatialae::ui {

class SceneViewModel;

class ImageSolids final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("owned by SceneViewModel")
    // The solids to draw (roles objectId, file: the image).
    Q_PROPERTY(AssetItemModel *items READ items CONSTANT)
    Q_PROPERTY(int count READ count NOTIFY itemsChanged)
    // An image layer that can be converted is selected.
    Q_PROPERTY(bool canConvert READ canConvert NOTIFY selectionChanged)

public:
    explicit ImageSolids(SceneViewModel &scene);

    [[nodiscard]] AssetItemModel *items() const { return m_items; }
    [[nodiscard]] int count() const { return static_cast<int>(m_shown.size()); }
    [[nodiscard]] bool canConvert() const;
    [[nodiscard]] Q_INVOKABLE bool canConvertObject(qint64 objectId) const;

    // Convert to 3D: a solid in the place of each selected image layer,
    // which is hidden (one undo step). Returns why not, or empty.
    Q_INVOKABLE QString convertSelection();
    // Solids from image files, in the middle of the comp.
    Q_INVOKABLE QString importImages(const QList<QUrl> &files);
    Q_INVOKABLE static bool isImageFile(const QUrl &file);

    // The solid's settings: {available, editable, image, depth, bevel,
    // simplify, detectLines, stroke, strokeWidth, spin, shapes, points,
    // hasLines, problem}; available is false for other objects.
    Q_INVOKABLE QVariantMap settings(qint64 objectId) const;
    // live: a drag going on (shown, not yet an edit). Returns why not.
    Q_INVOKABLE QString setValue(qint64 objectId, const QString &field, const QVariant &value, bool live = false);

    // --- For the viewport ------------------------------------------------------
    struct Shown
    {
        std::shared_ptr<const assets::ExtrusionSolid> solid; // null: could not be made
        math::Vec3 fillColor, lineColor;
        bool centred = true; // SpatialAe's own: z = 0 in the middle
        double depth = 0.0;
        quint64 revision = 0;
    };
    [[nodiscard]] Shown shown(qint64 objectId) const;
    // The solid's world matrix with its spin at the playhead: the turn is
    // drawn only, so the gizmo and the values stay the layer's own.
    [[nodiscard]] std::optional<math::Mat4> spunWorld(scene::ObjectId id) const;

    // --- For SceneViewModel -------------------------------------------------------
    void sceneShown(); // after the scene was rebuilt
    [[nodiscard]] const QSet<scene::ObjectId> &shownObjects() const { return m_shown; }
    // A deleted solid's image layer is shown again, when only the
    // conversion had hidden it.
    void restoreSource(sync::AeEditSession &session, const QStringList &flags) const;
    // Shapes for the commit's new solids, by layer id; why they cannot be sent.
    QString commitShapes(const sync::AeEditSession &session, QHash<qint64, QJsonObject> *shapes) const;

signals:
    void itemsChanged();
    void selectionChanged();
    void solidChanged(qint64 objectId);

private:
    [[nodiscard]] const sync::AeLayer *layerOf(qint64 objectId) const;
    [[nodiscard]] std::optional<assets::ExtrusionSettings> settingsOf(const sync::AeLayer &layer) const;
    [[nodiscard]] QString whyNotConvertible(const sync::AeLayer &layer) const;

    SceneViewModel &m_scene;
    AssetItemModel *m_items; // child of this
    QSet<scene::ObjectId> m_shown;
    std::optional<std::pair<qint64, assets::ExtrusionSettings>> m_live; // layer id, being dragged
    struct Made
    {
        assets::ExtrusionSettings settings;
        const void *trace = nullptr;
        Shown shown;
    };
    mutable QHash<qint64, Made> m_made; // by layer id
    mutable quint64 m_revision = 0;
};

} // namespace spatialae::ui
