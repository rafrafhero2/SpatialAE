#include "Sync/NativeStore.h"

#include "Sync/AeSync.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QSaveFile>
#include <QtCore/QSet>
#include <QtCore/QUuid>

#include <algorithm>
#include <cmath>

namespace spatialae::sync {

namespace {

constexpr auto kFormat = "spatialae-native";

QString unsavedKey(const NativeCompFingerprint &f)
{
    return QStringLiteral("%1|%2|%3x%4|%5")
        .arg(f.projectName)
        .arg(f.compId)
        .arg(f.width)
        .arg(f.height)
        .arg(f.pixelAspect, 0, 'g', 12);
}

bool validUuid(const QString &uuid)
{
    return !QUuid::fromString(uuid).isNull() && uuid.size() == 36;
}

std::optional<QJsonObject> readJson(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.exists()) {
        *error = QStringLiteral("not found");
        return std::nullopt;
    }
    if (!f.open(QIODevice::ReadOnly)) {
        *error = f.errorString();
        return std::nullopt;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        *error = pe.error != QJsonParseError::NoError ? pe.errorString() : QStringLiteral("not a JSON object");
        return std::nullopt;
    }
    return doc.object();
}

int rigCountOf(const QList<AeLayer> &layers)
{
    QSet<QString> rigs;
    for (const AeLayer &l : layers)
        for (const QString &f : l.flags)
            if (f.startsWith(QLatin1String("spatialae:rig=")))
                rigs.insert(f);
    return static_cast<int>(rigs.size());
}

} // namespace

NativeCompFingerprint NativeCompFingerprint::of(const AeComp &comp)
{
    NativeCompFingerprint f;
    if (const std::optional<AeProjectIdentity> p = projectOf(comp)) {
        f.projectPath = p->path;
        f.projectName = p->name;
    }
    f.compId = comp.id;
    f.compName = comp.name;
    f.width = comp.width;
    f.height = comp.height;
    f.pixelAspect = comp.pixelAspect;
    f.frameRate = comp.frameRate;
    return f;
}

bool NativeCompFingerprint::matches(const NativeCompFingerprint &now) const
{
    // The name, frame rate and duration may change; the size and pixel
    // aspect would move every layer.
    return !projectPath.isEmpty() && projectPath.compare(now.projectPath, Qt::CaseInsensitive) == 0 &&
           compId == now.compId && compId != 0 && width == now.width && height == now.height &&
           std::abs(pixelAspect - now.pixelAspect) < 1e-9;
}

QJsonObject NativeCompFingerprint::toJson() const
{
    return {{QStringLiteral("projectPath"), projectPath}, {QStringLiteral("projectName"), projectName},
            {QStringLiteral("compId"), static_cast<double>(compId)}, {QStringLiteral("compName"), compName},
            {QStringLiteral("width"), width},       {QStringLiteral("height"), height},
            {QStringLiteral("pixelAspect"), pixelAspect}, {QStringLiteral("frameRate"), frameRate}};
}

NativeCompFingerprint NativeCompFingerprint::fromJson(const QJsonObject &o)
{
    NativeCompFingerprint f;
    f.projectPath = o.value(QStringLiteral("projectPath")).toString();
    f.projectName = o.value(QStringLiteral("projectName")).toString();
    f.compId = static_cast<qint64>(o.value(QStringLiteral("compId")).toDouble());
    f.compName = o.value(QStringLiteral("compName")).toString();
    f.width = o.value(QStringLiteral("width")).toInt();
    f.height = o.value(QStringLiteral("height")).toInt();
    f.pixelAspect = o.value(QStringLiteral("pixelAspect")).toDouble(1.0);
    f.frameRate = o.value(QStringLiteral("frameRate")).toDouble();
    return f;
}

QJsonObject nativeCompDataToJson(const NativeCompData &data)
{
    QJsonArray layers;
    for (const AeLayer &l : data.layers)
        layers.push_back(aeLayerToJson(l));
    QJsonObject aeTags;
    for (auto it = data.aeTags.cbegin(); it != data.aeTags.cend(); ++it)
        aeTags.insert(QString::number(it.key()), QJsonArray::fromStringList(it.value()));
    return {{QStringLiteral("aeTags"), aeTags},
            {QStringLiteral("format"), QLatin1String(kFormat)},
            {QStringLiteral("version"), kNativeStoreVersion},
            {QStringLiteral("uuid"), data.uuid},
            {QStringLiteral("comp"), data.fingerprint.toJson()},
            {QStringLiteral("nextId"), static_cast<double>(data.nextId)},
            {QStringLiteral("savedAt"), data.savedAt.toString(Qt::ISODate)},
            {QStringLiteral("layers"), layers}};
}

std::optional<NativeCompData> nativeCompDataFromJson(const QJsonObject &json, QString *error)
{
    const auto fail = [&](const QString &why) -> std::optional<NativeCompData> {
        if (error)
            *error = why;
        return std::nullopt;
    };
    if (json.value(QStringLiteral("format")).toString() != QLatin1String(kFormat))
        return fail(QStringLiteral("not a SpatialAe native layer file"));
    const int version = json.value(QStringLiteral("version")).toInt();
    if (version < 1 || version > kNativeStoreVersion)
        return fail(QStringLiteral("version %1 is not supported (this build reads 1-%2)")
                        .arg(version)
                        .arg(kNativeStoreVersion));
    NativeCompData d;
    d.uuid = json.value(QStringLiteral("uuid")).toString();
    if (!validUuid(d.uuid))
        return fail(QStringLiteral("invalid comp id"));
    d.fingerprint = NativeCompFingerprint::fromJson(json.value(QStringLiteral("comp")).toObject());
    d.savedAt = QDateTime::fromString(json.value(QStringLiteral("savedAt")).toString(), Qt::ISODate);
    const double next = json.value(QStringLiteral("nextId")).toDouble(static_cast<double>(kAeNativeIdMax));
    if (!std::isfinite(next) || next > static_cast<double>(kAeNativeIdMax) || next != std::floor(next))
        return fail(QStringLiteral("invalid next id"));
    d.nextId = static_cast<qint64>(next);
    QSet<qint64> ids;
    const QJsonArray layers = json.value(QStringLiteral("layers")).toArray();
    for (qsizetype i = 0; i < layers.size(); ++i) {
        QString why;
        std::optional<AeLayer> l = parseNativeLayer(layers[i].toObject(), &why);
        if (!l)
            return fail(QStringLiteral("layer %1: %2").arg(i).arg(why));
        if (ids.contains(l->id))
            return fail(QStringLiteral("layer id %1 appears twice").arg(l->id));
        if (l->id <= d.nextId) // never give out an id in use
            d.nextId = l->id - 1;
        ids.insert(l->id);
        d.layers.append(std::move(*l));
    }
    const QJsonObject aeTags = json.value(QStringLiteral("aeTags")).toObject();
    for (auto it = aeTags.constBegin(); it != aeTags.constEnd(); ++it) {
        bool ok = false;
        const qint64 id = it.key().toLongLong(&ok);
        if (!ok || id <= 0 || !it.value().isArray())
            return fail(QStringLiteral("invalid After Effects layer tags \"%1\"").arg(it.key()));
        QStringList tags;
        for (const QJsonValue &t : it.value().toArray()) {
            if (!t.isString() || !t.toString().startsWith(QLatin1String("spatialae:")))
                return fail(QStringLiteral("invalid tag of After Effects layer %1").arg(id));
            tags << t.toString();
        }
        if (!tags.isEmpty())
            d.aeTags.insert(id, tags);
    }
    // Native parents come first and exist.
    QSet<qint64> seen;
    for (const AeLayer &l : d.layers) {
        if (l.parentId < 0 && !seen.contains(l.parentId))
            return fail(QStringLiteral("layer %1's parent %2 is missing or after it").arg(l.id).arg(l.parentId));
        seen.insert(l.id);
    }
    return d;
}

NativeStore::NativeStore(QString directory) : m_dir(std::move(directory)) {}

QString NativeStore::pathOf(const QString &uuid) const
{
    return QDir(m_dir).filePath(uuid + QStringLiteral(".json"));
}

QString NativeStore::newUuid()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString NativeStore::find(const AeComp &comp) const
{
    const NativeCompFingerprint now = NativeCompFingerprint::of(comp);
    if (now.projectPath.isEmpty())
        return m_unsaved.value(unsavedKey(now));
    if (!enabled())
        return {};
    QString best;
    QDateTime bestTime;
    for (const NativeCompSummary &s : list()) {
        if (!s.fingerprint.matches(now))
            continue;
        // Two files for one comp only after an Attach from elsewhere: the newest wins.
        if (best.isEmpty() || s.savedAt > bestTime) {
            best = s.uuid;
            bestTime = s.savedAt;
        }
    }
    return best;
}

std::optional<NativeCompData> NativeStore::load(const QString &uuid, QString *error) const
{
    QString why;
    if (!validUuid(uuid)) {
        if (error)
            *error = QStringLiteral("invalid comp id");
        return std::nullopt;
    }
    const QString path = pathOf(uuid);
    if (const std::optional<QJsonObject> json = readJson(path, &why)) {
        if (std::optional<NativeCompData> d = nativeCompDataFromJson(*json, &why); d && d->uuid == uuid)
            return d;
    }
    QString backupWhy;
    if (const std::optional<QJsonObject> json = readJson(path + QStringLiteral(".bak"), &backupWhy)) {
        if (std::optional<NativeCompData> d = nativeCompDataFromJson(*json, &backupWhy); d && d->uuid == uuid) {
            if (error)
                *error = QStringLiteral("%1 could not be read (%2); its backup was used").arg(path, why);
            return d;
        }
    }
    if (error)
        *error = QStringLiteral("%1: %2").arg(path, why);
    return std::nullopt;
}

QString NativeStore::save(const NativeCompData &data)
{
    if (!validUuid(data.uuid))
        return QStringLiteral("invalid comp id");
    if (data.fingerprint.projectPath.isEmpty())
        m_unsaved.insert(unsavedKey(data.fingerprint), data.uuid);
    if (!enabled())
        return {};
    if (!QDir().mkpath(m_dir))
        return QStringLiteral("cannot create %1").arg(m_dir);
    const QString path = pathOf(data.uuid);
    const QByteArray bytes = QJsonDocument(nativeCompDataToJson(data)).toJson(QJsonDocument::Indented);
    {
        QFile current(path);
        if (current.exists() && current.open(QIODevice::ReadOnly)) {
            const QByteArray old = current.readAll();
            current.close();
            if (old == bytes)
                return {};
            QSaveFile backup(path + QStringLiteral(".bak"));
            if (!backup.open(QIODevice::WriteOnly) || backup.write(old) < 0 || !backup.commit())
                return QStringLiteral("cannot keep the backup of %1: %2").arg(path, backup.errorString());
        }
    }
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) < 0 || !out.commit())
        return QStringLiteral("cannot write %1: %2").arg(path, out.errorString());
    return {};
}

QList<NativeCompSummary> NativeStore::list() const
{
    QList<NativeCompSummary> out;
    if (!enabled())
        return out;
    const QFileInfoList files = QDir(m_dir).entryInfoList({QStringLiteral("*.json")}, QDir::Files);
    for (const QFileInfo &fi : files) {
        const QString uuid = fi.completeBaseName();
        if (!validUuid(uuid))
            continue;
        std::optional<NativeCompData> d = load(uuid);
        if (!d)
            continue;
        out.append({d->uuid, d->fingerprint, static_cast<int>(d->layers.size()), rigCountOf(d->layers), d->savedAt});
    }
    std::sort(out.begin(), out.end(),
              [](const NativeCompSummary &a, const NativeCompSummary &b) { return a.savedAt > b.savedAt; });
    return out;
}

QString NativeStore::attach(const QString &uuid, const AeComp &comp)
{
    if (const QString own = find(comp); !own.isEmpty() && own != uuid) {
        const std::optional<NativeCompData> mine = load(own);
        if (mine && !mine->layers.isEmpty())
            return QStringLiteral("this comp has SpatialAe layers of its own");
    }
    QString why;
    std::optional<NativeCompData> d = load(uuid, &why);
    if (!d)
        return why;
    const NativeCompFingerprint now = NativeCompFingerprint::of(comp);
    if (now.width != d->fingerprint.width || now.height != d->fingerprint.height ||
        std::abs(now.pixelAspect - d->fingerprint.pixelAspect) > 1e-9)
        return QStringLiteral("the comp's size or pixel aspect differs from the one the layers were made in");
    d->fingerprint = now;
    d->savedAt = QDateTime::currentDateTimeUtc();
    return save(*d);
}

} // namespace spatialae::sync
