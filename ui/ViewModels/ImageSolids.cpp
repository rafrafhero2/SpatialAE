#include "ViewModels/ImageSolids.h"

#include "Assets/ImageTraces.h"
#include "Math/AeCoordinates.h"
#include "Sync/AeSceneImport.h"
#include "ViewModels/SceneViewModel.h"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QLoggingCategory>
#include <QtGui/QImage>
#include <QtGui/QImageReader>

#include <cmath>

Q_LOGGING_CATEGORY(lcSolids, "spatialae.solids")

namespace spatialae::ui {

using assets::ExtrusionSettings;
using sync::AeEditProperty;
using sync::AeLayer;

namespace {

// 16000 x 16000 pixels is 1 GB decoded: refused before it is read.
constexpr qint64 kMaxPixels = 100'000'000;

assets::TraceImage loadImage(const QString &path, QString *error)
{
    const auto fail = [&](const QString &why) {
        if (error)
            *error = why;
        return assets::TraceImage{};
    };
    QImageReader reader(path);
    reader.setDecideFormatFromContent(true); // a .png that is a JPEG is read
    const QSize size = reader.size();
    if (size.isValid() && static_cast<qint64>(size.width()) * size.height() > kMaxPixels)
        return fail(ImageSolids::tr("the image is too large (%1 \u00d7 %2)").arg(size.width()).arg(size.height()));
    QImage image = reader.read();
    if (image.isNull())
        return fail(ImageSolids::tr("the image cannot be read (%1)").arg(reader.errorString()));
    image = image.convertToFormat(QImage::Format_RGBA8888);
    if (image.isNull())
        return fail(ImageSolids::tr("not enough memory for the image"));
    return assets::reduceForTrace(image.constBits(), image.width(), image.height(), image.bytesPerLine());
}

QString baseName(const QString &name)
{
    const QString base = QFileInfo(name).suffix().size() <= 4 ? QFileInfo(name).completeBaseName() : name;
    return base.trimmed().isEmpty() ? QStringLiteral("Image") : base.trimmed().left(200);
}

const QString kSpinExpression = QStringLiteral("effect(\"Spin Speed (deg/sec)\")(\"Slider\")");

} // namespace

ImageSolids::ImageSolids(SceneViewModel &scene) : m_scene(scene), m_items(new AssetItemModel(this))
{
    assets::setImageLoader(loadImage);
}

bool ImageSolids::isImageFile(const QUrl &file)
{
    return file.isLocalFile() && assets::isTraceableImage(file.toLocalFile());
}

const AeLayer *ImageSolids::layerOf(qint64 objectId) const
{
    return m_scene.layerOfObject(objectId);
}

std::optional<ExtrusionSettings> ImageSolids::settingsOf(const AeLayer &layer) const
{
    if (m_live && m_live->first == layer.id)
        return m_live->second;
    std::optional<ExtrusionSettings> s = assets::extrusionFromTags(layer.flags);
    if (s && !layer.isNative() && layer.extrusionDepth.present && layer.extrusionDepth.scalar() > 0.0)
        s->depth = layer.extrusionDepth.scalar(); // its sliders in After Effects decide now
    return s;
}

QString ImageSolids::whyNotConvertible(const AeLayer &layer) const
{
    if (assets::extrusionFromTags(layer.flags))
        return tr("\u201c%1\u201d is 3D already").arg(layer.displayName());
    if (layer.id <= 0 || !layer.source || layer.source->kind != QLatin1String("footage") || layer.source->path.isEmpty())
        return tr("\u201c%1\u201d is not an image layer").arg(layer.displayName());
    if (!assets::isTraceableImage(layer.source->path))
        return tr("\u201c%1\u201d: only PNG, JPG and BMP images can be made 3D").arg(layer.displayName());
    if (layer.source->missing || !QFileInfo::exists(layer.source->path))
        return tr("the file of \u201c%1\u201d is missing").arg(layer.displayName());
    if (layer.locked)
        return tr("\u201c%1\u201d is locked").arg(layer.displayName());
    return {};
}

bool ImageSolids::canConvertObject(qint64 objectId) const
{
    const AeLayer *l = layerOf(objectId);
    return l && whyNotConvertible(*l).isEmpty();
}

bool ImageSolids::canConvert() const
{
    for (const scene::ObjectId id : m_scene.scene().selection())
        if (canConvertObject(static_cast<qint64>(id.value)))
            return true;
    return false;
}

QString ImageSolids::convertSelection()
{
    struct New
    {
        AeLayer source;
        ExtrusionSettings settings;
        QSize image;
    };
    QList<New> todo;
    QString refused = tr("Select an image layer (PNG or JPG) first.");
    for (const scene::ObjectId id : m_scene.scene().selection()) {
        const AeLayer *l = layerOf(static_cast<qint64>(id.value));
        if (!l)
            continue;
        if (const QString why = whyNotConvertible(*l); !why.isEmpty()) {
            refused = why;
            continue;
        }
        New n{*l, {}, {}};
        n.settings.image = QDir::toNativeSeparators(l->source->path);
        n.settings.sourceLayer = l->id;
        const assets::TracedImage traced = assets::tracedImage(n.settings);
        const QString why = traced.trace ? assets::whyNotExtrudable(*traced.trace) : traced.error;
        if (!why.isEmpty()) {
            refused = tr("\u201c%1\u201d: %2").arg(l->displayName(), why);
            continue;
        }
        n.image = traced.trace->size;
        todo << n;
    }
    if (todo.isEmpty())
        return refused;
    QList<qint64> made;
    const QString why = m_scene.editOwnLayers([&](sync::AeEditSession &s, qint64 &nextId) -> QString {
        for (const New &n : std::as_const(todo)) {
            const AeLayer &from = n.source;
            const qint64 id = nextId--;
            const math::AeTransformValues v = sync::aeLayerTransformValues(from);
            // The shape's middle is the image's: where that is now, whatever
            // the layer's anchor. (Scale also takes in a source After Effects
            // shows at another size than the file has.)
            const double w = from.source->width > 0 ? from.source->width : n.image.width();
            const double h = from.source->height > 0 ? from.source->height : n.image.height();
            const math::Vec3 scale{v.scale.x * w / n.image.width(), v.scale.y * h / n.image.height(), v.scale.x};
            const math::Vec3 arm{(0.5 * w - v.anchorPoint.x) * v.scale.x / 100.0,
                                 (0.5 * h - v.anchorPoint.y) * v.scale.y / 100.0,
                                 from.is3D ? -v.anchorPoint.z * v.scale.z / 100.0 : 0.0};
            const math::Vec3 flatTurn{0.0, 0.0, v.rotation.z};
            const math::Quat turn = from.is3D ? math::aeOrientationRotationQuat(v.orientation, v.rotation)
                                              : math::aeOrientationRotationQuat({}, flatTurn);
            const math::Vec3 at = (from.is3D ? v.position : math::Vec3{v.position.x, v.position.y, 0.0}) + turn.rotate(arm);
            const auto set = [&](AeEditProperty p, const QList<double> &value) {
                return s.setValue({id, p, -1}, value);
            };
            QString e = s.createNativeLayer(sync::AeNewLayerKind::Null, baseName(from.displayName()) + QStringLiteral("_3D"),
                                            id, true, {assets::extrusionTag(n.settings)});
            if (e.isEmpty() && from.parentId != 0)
                e = s.setParent(id, from.parentId, sync::AeParentMode::KeepValues);
            if (e.isEmpty())
                e = set(AeEditProperty::Position, {at.x, at.y, at.z});
            if (e.isEmpty())
                e = set(AeEditProperty::Scale, {scale.x, scale.y, scale.z});
            if (e.isEmpty() && from.is3D)
                e = set(AeEditProperty::Orientation, {v.orientation.x, v.orientation.y, v.orientation.z});
            if (e.isEmpty() && from.is3D && v.rotation.x != 0.0)
                e = set(AeEditProperty::RotationX, {v.rotation.x});
            if (e.isEmpty() && from.is3D && v.rotation.y != 0.0)
                e = set(AeEditProperty::RotationY, {v.rotation.y});
            if (e.isEmpty() && v.rotation.z != 0.0)
                e = set(AeEditProperty::RotationZ, {v.rotation.z});
            if (e.isEmpty() && from.opacity.present && !from.opacity.value.isEmpty() && from.opacity.value[0] != 100.0)
                e = set(AeEditProperty::Opacity, {from.opacity.value[0]});
            if (e.isEmpty() && from.videoActive)
                e = s.setSwitch(from.id, sync::AeLayerSwitch::Video, false);
            if (!e.isEmpty())
                return e;
            made << id;
        }
        return {};
    });
    if (!why.isEmpty())
        return why;
    m_scene.selectLayers(made);
    qCInfo(lcSolids, "%d image layers made 3D", static_cast<int>(made.size()));
    return {};
}

QString ImageSolids::importImages(const QList<QUrl> &files)
{
    QList<ExtrusionSettings> todo;
    QString refused = tr("no image file");
    for (const QUrl &file : files) {
        if (!isImageFile(file))
            continue;
        ExtrusionSettings s;
        s.image = QDir::toNativeSeparators(QDir::cleanPath(file.toLocalFile()));
        const assets::TracedImage traced = assets::tracedImage(s);
        const QString why = traced.trace ? assets::whyNotExtrudable(*traced.trace) : traced.error;
        if (why.isEmpty())
            todo << s;
        else
            refused = QStringLiteral("%1: %2").arg(QFileInfo(s.image).fileName(), why);
    }
    if (todo.isEmpty())
        return refused;
    QList<qint64> made;
    const QString why = m_scene.editOwnLayers([&](sync::AeEditSession &s, qint64 &nextId) -> QString {
        for (const ExtrusionSettings &e : std::as_const(todo)) {
            const qint64 id = nextId--;
            const QString failed =
                s.createNativeLayer(sync::AeNewLayerKind::Null, baseName(QFileInfo(e.image).fileName()) + QStringLiteral("_3D"),
                                    id, true, {assets::extrusionTag(e)});
            if (!failed.isEmpty())
                return failed;
            made << id;
        }
        return {};
    });
    if (why.isEmpty())
        m_scene.selectLayers(made);
    return why;
}

QVariantMap ImageSolids::settings(qint64 objectId) const
{
    const AeLayer *l = layerOf(objectId);
    const auto s = l ? settingsOf(*l) : std::nullopt;
    if (!s)
        return {{QStringLiteral("available"), false}};
    const assets::TracedImage traced = assets::tracedImage(*s);
    const QString problem = traced.trace ? assets::whyNotExtrudable(*traced.trace) : traced.error;
    return {{QStringLiteral("available"), true},
            {QStringLiteral("editable"), l->isNative()},
            {QStringLiteral("image"), QFileInfo(s->image).fileName()},
            {QStringLiteral("depth"), s->depth},
            {QStringLiteral("bevel"), s->bevel},
            {QStringLiteral("simplify"), s->simplify},
            {QStringLiteral("detectLines"), s->detectLines},
            {QStringLiteral("stroke"), s->stroke},
            {QStringLiteral("strokeWidth"), s->strokeWidth},
            {QStringLiteral("spin"), s->spin},
            {QStringLiteral("shapes"), traced.trace ? traced.trace->loopCount() : 0},
            {QStringLiteral("points"), traced.trace ? traced.trace->pointCount() : 0},
            {QStringLiteral("hasLines"), traced.trace && !traced.trace->lines.isEmpty()},
            {QStringLiteral("problem"), problem}};
}

QString ImageSolids::setValue(qint64 objectId, const QString &field, const QVariant &value, bool live)
{
    const AeLayer *l = layerOf(objectId);
    if (!l || !assets::extrusionFromTags(l->flags))
        return tr("this is not an image made 3D");
    if (!l->isNative())
        return tr("it is an After Effects layer now: use its sliders in After Effects' Effect Controls");
    ExtrusionSettings s = *settingsOf(*l);
    const std::pair<const char *, double ExtrusionSettings::*> numbers[] = {
        {"depth", &ExtrusionSettings::depth},   {"bevel", &ExtrusionSettings::bevel},
        {"simplify", &ExtrusionSettings::simplify}, {"strokeWidth", &ExtrusionSettings::strokeWidth},
        {"spin", &ExtrusionSettings::spin}};
    bool known = false;
    for (const auto &[name, member] : numbers)
        if (field == QLatin1String(name)) {
            bool ok = false;
            const double v = value.toDouble(&ok);
            if (!ok || !std::isfinite(v))
                return tr("not a number");
            s.*member = v;
            known = true;
        }
    if (field == QLatin1String("detectLines"))
        s.detectLines = value.toBool(), known = true;
    if (field == QLatin1String("stroke"))
        s.stroke = value.toBool(), known = true;
    if (!known)
        return tr("unknown setting");
    assets::clampExtrusion(s);
    const qint64 layer = l->id;
    if (live) {
        m_live = {layer, s};
        emit solidChanged(objectId);
        return {};
    }
    m_live.reset();
    const QStringList flags = l->flags;
    if (const auto now = assets::extrusionFromTags(flags); now && *now == s) { // a click, or a drag taken back
        emit solidChanged(objectId);
        return {};
    }
    const QString why = m_scene.editOwnLayers(
        [&](sync::AeEditSession &session, qint64 &) {
            QStringList tags;
            for (const QString &f : flags)
                if (f.startsWith(QLatin1String(sync::AeEditSession::kNativeTagPrefix)))
                    tags << f;
            return session.setNativeTags(layer, assets::withExtrusionTag(tags, s));
        },
        QStringLiteral("solid:%1:%2").arg(layer).arg(field));
    // Objects are numbered again by the edit; the solid follows its layer.
    emit solidChanged(static_cast<qint64>(m_scene.objectForLayer(layer).value));
    return why;
}

ImageSolids::Shown ImageSolids::shown(qint64 objectId) const
{
    const AeLayer *l = layerOf(objectId);
    const auto s = l ? settingsOf(*l) : std::nullopt;
    if (!s)
        return {};
    const assets::TracedImage traced = assets::tracedImage(*s);
    Made &made = m_made[l->id];
    if (made.shown.revision != 0 && made.settings == *s && made.trace == traced.trace.get() &&
        made.shown.centred == l->isNative())
        return made.shown;
    made.settings = *s;
    made.trace = traced.trace.get();
    made.shown = {};
    made.shown.centred = l->isNative();
    made.shown.depth = s->depth;
    made.shown.revision = ++m_revision;
    if (traced.trace) {
        made.shown.fillColor = traced.trace->fillColor;
        made.shown.lineColor = traced.trace->lineColor;
        if (assets::whyNotExtrudable(*traced.trace).isEmpty())
            made.shown.solid = std::make_shared<const assets::ExtrusionSolid>(assets::extrudeTrace(*traced.trace, *s));
    }
    return made.shown;
}

std::optional<math::Mat4> ImageSolids::spunWorld(scene::ObjectId id) const
{
    const AeLayer *l = layerOf(static_cast<qint64>(id.value));
    const auto s = l ? settingsOf(*l) : std::nullopt;
    if (!s)
        return std::nullopt;
    double turn = 0.0;
    if (l->isNative())
        turn = s->spin * m_scene.time();
    else if (l->rotationY.hasExpression && l->rotationY.expressionEnabled &&
             l->rotationY.expression.contains(kSpinExpression)) // as read, at the read time
        turn = s->spin * (m_scene.time() - m_scene.readTime());
    if (turn == 0.0)
        return std::nullopt;
    const scene::SceneObject *o = m_scene.scene().object(id);
    const math::CompFrame comp = m_scene.scene().settings().compFrame();
    math::AeTransformValues v = sync::aeLayerTransformValues(*l);
    v.rotation.y += std::fmod(turn, 360.0);
    const math::Transform local = math::aeTransformToSpatial(
        comp, v, l->parentId != 0 ? math::AeParenting::Parented : math::AeParenting::TopLevel, nullptr);
    if (!o || !o->parent.isValid())
        return local.toMatrix();
    const auto parent = m_scene.scene().worldMatrix(o->parent);
    return parent ? std::optional<math::Mat4>(*parent * local.toMatrix()) : std::nullopt;
}

void ImageSolids::sceneShown()
{
    QList<AssetItemModel::Item> items;
    QSet<scene::ObjectId> shownIds;
    QSet<qint64> layers;
    for (const AeLayer &l : m_scene.shownComp().layers) {
        const auto s = assets::extrusionFromTags(l.flags);
        const scene::ObjectId id = m_scene.objectForLayer(l.id);
        const scene::SceneObject *o = m_scene.scene().object(id);
        if (!s || !o)
            continue;
        layers << l.id;
        if (!o->visible)
            continue;
        items.append({l.id, static_cast<qint64>(id.value), s->image, {}, 0});
        if (shown(static_cast<qint64>(id.value)).solid)
            shownIds << id;
    }
    if (m_live && !layers.contains(m_live->first))
        m_live.reset();
    m_made.removeIf([&](const auto &it) { return !layers.contains(it.key()); });
    const bool changed = shownIds != m_shown;
    m_shown = shownIds;
    if (m_items->sync(items) || changed)
        emit itemsChanged();
    for (const AssetItemModel::Item &i : std::as_const(items))
        emit solidChanged(i.objectId);
}

void ImageSolids::restoreSource(sync::AeEditSession &session, const QStringList &flags) const
{
    const auto s = assets::extrusionFromTags(flags);
    if (!s || s->sourceLayer <= 0 || !session.isSettingEdited(s->sourceLayer, sync::AeLayerSetting::Video) ||
        session.switchAfterEdits(s->sourceLayer, sync::AeLayerSwitch::Video))
        return;
    for (const AeLayer &l : session.nativeLayers()) // another solid still stands for it
        if (const auto other = assets::extrusionFromTags(l.flags); other && other->sourceLayer == s->sourceLayer)
            return;
    session.setSwitch(s->sourceLayer, sync::AeLayerSwitch::Video, true);
}

QString ImageSolids::commitShapes(const sync::AeEditSession &session, QHash<qint64, QJsonObject> *shapes) const
{
    for (const AeLayer &l : session.nativeLayers()) {
        const auto s = assets::extrusionFromTags(l.flags);
        if (!s)
            continue;
        const assets::TracedImage traced = assets::tracedImage(*s);
        const QString why = traced.trace ? assets::whyNotExtrudable(*traced.trace) : traced.error;
        if (!why.isEmpty())
            return tr("\u201c%1\u201d: %2").arg(l.displayName(), why);
        shapes->insert(l.id, sync::aeExtrusionShape(*traced.trace, *s));
    }
    return {};
}

} // namespace spatialae::ui
