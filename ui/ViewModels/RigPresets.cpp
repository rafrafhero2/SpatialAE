#include "ViewModels/RigPresets.h"

#include "Camera/CameraSetup.h"
#include "Camera/RigPreset.h"
#include "ViewModels/CameraRigs.h"
#include "ViewModels/SceneViewModel.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QLoggingCategory>
#include <QtCore/QSaveFile>

#include <algorithm>
#include <cmath>
#include <numeric>

Q_LOGGING_CATEGORY(lcRigPresets, "spatialae.rigpresets")

namespace spatialae::ui {

namespace {

constexpr int kMaxListed = 500;

QString suffix()
{
    return QStringLiteral(".") + QLatin1String(camera::kRigPresetSuffix);
}

// "16:9" for simple ratios, else "1.85:1".
QString aspectText(const math::CompFrame &comp)
{
    const double ratio = comp.squareWidth() / comp.height;
    for (int h = 1; h <= 16; ++h) {
        const double w = ratio * h;
        if (std::abs(w - std::round(w)) < 0.004 && w >= 1.0 && w <= 32.0)
            return QStringLiteral("%1:%2").arg(std::lround(w)).arg(h);
    }
    return QStringLiteral("%1:1").arg(ratio, 0, 'f', 2);
}

camera::RigPresetParse readFile(const QString &path)
{
    camera::RigPresetParse out;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        out.error = RigPresets::tr("the file cannot be read (%1)").arg(file.errorString());
        return out;
    }
    if (file.size() > camera::kRigPresetMaxBytes) {
        out.error = RigPresets::tr("the file is too large to be a rig preset");
        return out;
    }
    return camera::rigPresetFromJson(file.readAll());
}

QVariantMap result(bool ok, const QString &message, const QString &rigId = {})
{
    return {{QStringLiteral("ok"), ok}, {QStringLiteral("message"), message}, {QStringLiteral("rigId"), rigId}};
}

// A file name from a preset's name: what Windows does not allow left out.
QString fileNameFor(const QString &name)
{
    QString out;
    for (const QChar c : name)
        out += c.unicode() < 0x20 || QStringLiteral("<>:\"/\\|?*").contains(c) ? QChar(u'_') : c;
    out = out.trimmed().left(80);
    while (out.endsWith(u'.') || out.endsWith(u' '))
        out.chop(1);
    static const QStringList reserved{QStringLiteral("con"), QStringLiteral("prn"), QStringLiteral("aux"),
                                      QStringLiteral("nul")};
    const QString base = out.section(u'.', 0, 0).toLower();
    const bool port = base.size() == 4 && (base.startsWith(u"com") || base.startsWith(u"lpt")) && base[3].isDigit();
    return out.isEmpty() || reserved.contains(base) || port ? QStringLiteral("Rig ") + out : out;
}

} // namespace

RigPresets::RigPresets(SceneViewModel &scene, CameraRigs &rigs, QObject *parent)
    : QObject(parent), m_scene(scene), m_rigs(rigs)
{
}

void RigPresets::setFolder(const QString &path)
{
    m_folder = path;
    emit folderChanged();
}

QUrl RigPresets::folder() const
{
    return m_folder.isEmpty() ? QUrl() : QUrl::fromLocalFile(m_folder);
}

bool RigPresets::isPresetFile(const QUrl &file)
{
    return file.isLocalFile() && file.toLocalFile().endsWith(suffix(), Qt::CaseInsensitive);
}

void RigPresets::refresh()
{
    QVariantList list;
    if (!m_folder.isEmpty()) {
        const QFileInfoList files =
            QDir(m_folder).entryInfoList({QStringLiteral("*") + suffix()}, QDir::Files | QDir::Readable, QDir::Name);
        for (const QFileInfo &f : files.first(std::min<qsizetype>(files.size(), kMaxListed))) {
            const camera::RigPresetParse read = readFile(f.absoluteFilePath());
            QVariantMap m{{QStringLiteral("file"), QUrl::fromLocalFile(f.absoluteFilePath())},
                          {QStringLiteral("fileName"), f.fileName()},
                          {QStringLiteral("name"), f.completeBaseName()},
                          {QStringLiteral("problem"), read.error}};
            if (read.preset) {
                const camera::RigPreset &p = *read.preset;
                if (!p.name.isEmpty())
                    m.insert(QStringLiteral("name"), p.name);
                m.insert(QStringLiteral("author"), p.author);
                m.insert(QStringLiteral("mode"), camera::rigModeName(p.rig.mode));
                m.insert(QStringLiteral("duration"), p.duration);
                m.insert(QStringLiteral("comp"), QStringLiteral("%1 \u00d7 %2").arg(p.comp.width).arg(p.comp.height));
                m.insert(QStringLiteral("aspect"), aspectText(p.comp));
                m.insert(QStringLiteral("motionLayers"), p.rig.motionLayers.size());
                m.insert(QStringLiteral("shake"), p.rig.shake.enabled);
            }
            list << m;
        }
        std::stable_sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value(QStringLiteral("name")).toString().localeAwareCompare(
                       b.toMap().value(QStringLiteral("name")).toString()) < 0;
        });
    }
    m_presets = list;
    emit presetsChanged();
}

bool RigPresets::canSave(const QString &rigId) const
{
    return m_rigs.find(rigId) && !m_rigs.isNative(rigId);
}

QUrl RigPresets::libraryFile(const QString &name) const
{
    if (m_folder.isEmpty())
        return {};
    const QString base = fileNameFor(name);
    QString path = QDir(m_folder).filePath(base + suffix());
    for (int n = 2; QFileInfo::exists(path); ++n)
        path = QDir(m_folder).filePath(QStringLiteral("%1 %2").arg(base).arg(n) + suffix());
    return QUrl::fromLocalFile(path);
}

QVariantMap RigPresets::save(const QString &rigId, const QUrl &file, const QString &name, const QString &author)
{
    const camera::CameraRig *rig = m_rigs.find(rigId);
    if (!rig)
        return result(false, tr("There is no such camera rig."));
    if (m_rigs.isNative(rigId))
        return result(false, tr("This rig is a set of separate layers from an earlier version: it cannot be saved as a preset."));
    QString path = file.isLocalFile() ? file.toLocalFile() : QString();
    if (path.isEmpty())
        return result(false, tr("Choose a file on this computer."));
    if (!path.endsWith(suffix(), Qt::CaseInsensitive))
        path += suffix();
    const auto &settings = m_scene.scene().settings();
    camera::RigPreset preset = camera::makeRigPreset(*rig, m_rigs.targetPoint(camera::withoutMotionLayers(*rig)),
                                                     m_rigs.compFrame(), settings.duration, settings.frameRate);
    if (!name.trimmed().isEmpty())
        preset.name = name;
    preset.author = author;
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return result(false, tr("Not saved: the folder cannot be created."));
    QSaveFile out(path);
    const QByteArray data = camera::rigPresetToJson(preset);
    if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit())
        return result(false, tr("Not saved: %1").arg(out.errorString()));
    qCInfo(lcRigPresets).noquote() << "rig preset saved," << data.size() << "bytes";
    refresh();
    return result(true, tr("Saved \u201c%1\u201d").arg(QFileInfo(path).fileName()));
}

QVariantMap RigPresets::load(const QUrl &file, bool atPlayhead)
{
    const QString path = file.isLocalFile() ? file.toLocalFile() : QString();
    const QString shown = QFileInfo(path).fileName();
    if (path.isEmpty())
        return result(false, tr("Choose a preset file on this computer."));
    if (!m_scene.hasScene())
        return result(false, tr("Open a composition first: a rig preset goes into the comp that is open."));
    const camera::RigPresetParse read = readFile(path);
    if (!read.preset) {
        qCWarning(lcRigPresets).noquote() << "a rig preset was not loaded:" << read.error;
        return result(false, tr("\u201c%1\u201d was not loaded: %2.").arg(shown, read.error));
    }
    QStringList notes = read.problems;
    const auto &settings = m_scene.scene().settings();
    camera::CameraRig rig = camera::placeRigPreset(*read.preset, m_rigs.compFrame(), settings.duration,
                                                   atPlayhead ? m_scene.time() : 0.0, &notes);
    rig.name = read.preset->name;
    const QString id = m_rigs.insertRig(rig);
    if (id.isEmpty())
        return result(false, tr("\u201c%1\u201d was not loaded.").arg(shown));
    m_rigs.setSelectedRig(id);
    QString message = tr("Added camera rig \u201c%1\u201d").arg(m_rigs.find(id)->name);
    if (!notes.isEmpty())
        message += QStringLiteral(" (") + notes.join(QStringLiteral("; ")) + QStringLiteral(")");
    return result(true, message, id);
}

} // namespace spatialae::ui
