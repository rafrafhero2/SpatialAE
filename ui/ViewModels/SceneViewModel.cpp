#include "SceneViewModel.h"

#include "AeCompReader.h"
#include "AeCompWriter.h"
#include "AeCompWatcher.h"
#include "AeLink.h"
#include "AeRouter.h"
#include "Protocol.h"
#include "Assets/ModelAssets.h"
#include "Sync/AeSync.h"
#include "Sync/AeTimeSampling.h"
#include "Sync/AeTransformEdits.h"
#include "Math/Transform.h"
#include "Camera/CameraMath.h"
#include "SceneTreeModel.h"
#include "Selection/ScenePicking.h"
#include "ViewportController.h"

#include "Serialization/DamagedFile.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QLoggingCategory>

#include <algorithm>
#include <array>
#include <map>
#include <cmath>

Q_LOGGING_CATEGORY(lcScene, "spatialae.scene")

namespace spatialae::ui {

namespace {
constexpr int kRecoverySaveMs = 500;   // after the last change
constexpr int kRecoveryRetryMs = 5000; // after a failed save
} // namespace

using math::Vec3;
using namespace spatialae::scene;
using sync::AeEditProperty;
using sync::AeLayer;
using sync::AeProperty;
using sync::AeTarget;

namespace {

// --- Formatting -----------------------------------------------------------------

QString number(double v, int decimals = 2)
{
    if (!std::isfinite(v))
        return QStringLiteral("?");
    QString s = QString::number(v, 'f', decimals);
    if (s.contains(QLatin1Char('.'))) {
        while (s.endsWith(QLatin1Char('0')))
            s.chop(1);
        if (s.endsWith(QLatin1Char('.')))
            s.chop(1);
    }
    if (s == QLatin1String("-0"))
        s = QStringLiteral("0");
    return s;
}

QString values(const QList<double> &v, int count, int decimals = 2)
{
    QStringList parts;
    for (int i = 0; i < std::min<int>(count, static_cast<int>(v.size())); ++i)
        parts << number(v[i], decimals);
    return parts.join(QStringLiteral(", "));
}

QString vec(const Vec3 &v)
{
    return QStringLiteral("%1, %2, %3").arg(number(v.x), number(v.y), number(v.z));
}

// AE-style timecode, H:MM:SS:FF (non-drop-frame), for `fps` frames a second.
QString timecode(double seconds, double fps)
{
    if (!(fps > 0.0) || !std::isfinite(seconds))
        return number(seconds, 3) + QStringLiteral(" s");
    const int base = std::max(1, static_cast<int>(std::lround(fps)));
    const qint64 totalFrames = std::llround(seconds * fps);
    const qint64 frames = std::abs(totalFrames);
    const qint64 f = frames % base;
    const qint64 s = (frames / base) % 60;
    const qint64 m = (frames / base / 60) % 60;
    const qint64 h = frames / base / 3600;
    return QStringLiteral("%1%2:%3:%4:%5")
        .arg(totalFrames < 0 ? QStringLiteral("-") : QString())
        .arg(h)
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'))
        .arg(f, 2, 10, QLatin1Char('0'));
}

QString colorHex(const QList<double> &rgb)
{
    if (rgb.size() < 3)
        return QStringLiteral("?");
    QString s = QStringLiteral("#");
    for (int i = 0; i < 3; ++i)
        s += QStringLiteral("%1").arg(std::clamp(static_cast<int>(std::lround(rgb[i] * 255.0)), 0, 255), 2, 16,
                                      QLatin1Char('0'));
    return s.toUpper();
}

QVariantMap row(const QString &label, const QString &value, const QStringList &badges = {},
                const QString &tone = {})
{
    return {{QStringLiteral("label"), label},
            {QStringLiteral("value"), value},
            {QStringLiteral("badges"), badges},
            {QStringLiteral("tone"), tone}};
}

QVariantMap section(const QString &title, const QVariantList &rows)
{
    return {{QStringLiteral("title"), title}, {QStringLiteral("rows"), rows}};
}

QStringList badgesFor(const AeProperty &p)
{
    QStringList b;
    if (p.keys > 0)
        b << (p.keys == 1 ? QStringLiteral("1 key") : QStringLiteral("%1 keys").arg(p.keys));
    if (p.hasExpression)
        b << (p.expressionEnabled ? QStringLiteral("expression") : QStringLiteral("expression off"));
    if (p.expressionTruncated)
        b << QStringLiteral("expression cut");
    if (p.separated)
        b << QStringLiteral("separated");
    return b;
}

// One AE property as a row (skipped when the layer has no such property).
void addProperty(QVariantList &rows, const QString &label, const AeProperty &p, int count, int decimals = 2,
                 const QString &unit = {})
{
    if (!p.present)
        return;
    QString text = p.value.isEmpty() ? QStringLiteral("(no value)") : values(p.value, count, decimals);
    if (!unit.isEmpty() && !p.value.isEmpty())
        text += unit;
    rows << row(label, text, badgesFor(p), p.animated() ? QStringLiteral("muted") : QString());
}

QString onOff(bool v)
{
    return v ? QStringLiteral("On") : QStringLiteral("Off");
}

} // namespace

// On After Effects layers of a rig that a later commit replaced: only After
// Effects' Undo shows them again.
static constexpr char kReplacedTag[] = "spatialae:replaced";

// --- SceneViewModel --------------------------------------------------------------

SceneViewModel::SceneViewModel(ae::AeRouter *router, StatusSink status, QObject *parent)
    : QObject(parent),
      m_router(router),
      m_status(std::move(status)),
      m_tree(std::make_unique<SceneTreeModel>())
{
    m_view = std::make_unique<ViewportController>(*this);
    m_keys = std::make_unique<KeyframeEditor>(*this, *m_view->rigs());
    m_assets = std::make_unique<ViewportAssets>(*this, router);
    m_solids = std::make_unique<ImageSolids>(*this);
    connect(this, &SceneViewModel::selectionChanged, m_solids.get(), &ImageSolids::selectionChanged);
    m_focus = std::make_unique<FocusTools>(*this);
    connect(m_assets.get(), &ViewportAssets::texturesChanged, this, [this] {
        if (!m_hasScene)
            return;
        stampTextures();
        m_scene.takeChanges();
        m_assets->sceneShown();
        rebuildDrawing();
    });
    connect(m_assets.get(), &ViewportAssets::texturedChanged, this, [this] { rebuildDrawing(); });
    connect(m_assets.get(), &ViewportAssets::itemsChanged, this, [this] { rebuildDrawing(); });
    connect(this, &SceneViewModel::editsChanged, this, &SceneViewModel::undoChanged);
    m_playTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_playTimer, &QTimer::timeout, this, [this] {
        // Real time: frames are skipped when showing one takes longer.
        const double fd = frameDuration();
        const qint64 count = frameCount();
        if (!m_hasScene || !(fd > 0.0) || count <= 1) {
            setPlaying(false);
            return;
        }
        const qint64 elapsed = static_cast<qint64>(std::floor(m_playClock.elapsed() / 1000.0 / fd));
        showFrame((m_playStartFrame + elapsed) % count); // loops
    });
    connect(m_view->rigs(), &CameraRigs::undoChanged, this, &SceneViewModel::undoChanged);
    connect(m_view->rigs(), &CameraRigs::selectedRigChanged, this, &SceneViewModel::selectedItemsChanged);
    connect(this, &SceneViewModel::selectionChanged, this, &SceneViewModel::selectedItemsChanged);
    connect(m_view->rigs(), &CameraRigs::rigsChanged, this, [this] {
        const QSet<ObjectId> before = m_hiddenObjects;
        recomputeHiddenObjects();
        if (m_hasScene && before != m_hiddenObjects) {
            m_tree->reset(&m_scene, m_treeWarned, m_treeEdited, m_hiddenObjects);
            m_treeHidden = m_hiddenObjects;
            rebuildDrawing();
            rebuildTimeline();
            emit sceneChanged();
        }
        emit editsChanged();
    });
    m_nativeSaveTimer.setSingleShot(true);
    m_nativeSaveTimer.setInterval(400);
    connect(&m_nativeSaveTimer, &QTimer::timeout, this, &SceneViewModel::flushNative);
    m_scrubTimer.setSingleShot(true);
    m_scrubTimer.setInterval(kScrubPreviewMs);
    connect(&m_scrubTimer, &QTimer::timeout, this, [this] {
        // The newest delta of the last interval.
        if (m_scrub.active && m_scrub.pending != m_scrub.applied) {
            applyScrub(m_scrub.pending);
            m_scrubTimer.start();
        }
    });
    m_tree->reset(&m_scene, {});
    m_compFrame = viewport::drawCompFrame(m_scene.settings());
    m_grid = viewport::drawGrid(m_scene.settings());
    if (m_router) {
        m_reader = std::make_unique<ae::AeCompReader>(m_router.data());
        connect(m_reader.get(), &ae::AeCompReader::finished, this, &SceneViewModel::onReadFinished);
        connect(m_reader.get(), &ae::AeCompReader::failed, this, &SceneViewModel::onReadFailed);
        m_writer = std::make_unique<ae::AeCompWriter>(m_router.data());
        connect(m_writer.get(), &ae::AeCompWriter::finished, this, &SceneViewModel::onWriteFinished);
        connect(m_writer.get(), &ae::AeCompWriter::failed, this, &SceneViewModel::onWriteFailed);
        m_watcher = std::make_unique<ae::AeCompWatcher>(m_router.data(), [this]() -> const sync::AeCompSnapshot * {
            return m_edits.hasBase() ? &m_edits.base() : nullptr;
        });
        connect(m_watcher.get(), &ae::AeCompWatcher::stateRead, this, &SceneViewModel::onSyncState);
        connect(m_watcher.get(), &ae::AeCompWatcher::updated, this, &SceneViewModel::onSyncUpdated);
        connect(m_watcher.get(), &ae::AeCompWatcher::fullReadNeeded, this, &SceneViewModel::onSyncFullRead);
        connect(m_watcher.get(), &ae::AeCompWatcher::failed, this, [](const QString &code, const QString &message) {
            qCInfo(lcScene, "sync poll failed (%s): %s", qUtf8Printable(code), qUtf8Printable(message));
        });
        connect(m_router.data(), &ae::AeRouter::changed, this, &SceneViewModel::onLinkState);
    }
    m_recoveryTimer = new QTimer(this);
    m_recoveryTimer->setSingleShot(true);
    connect(m_recoveryTimer, &QTimer::timeout, this, &SceneViewModel::saveRecovery);
    connect(this, &SceneViewModel::editsChanged, m_recoveryTimer, [this] { m_recoveryTimer->start(kRecoverySaveMs); });
    rebuildInspector();
}

SceneViewModel::~SceneViewModel()
{
    flushNative(); // SpatialAe's own layers are never left unsaved
}

QString SceneViewModel::compName() const
{
    return m_hasScene ? m_scene.settings().name : QString();
}

QString SceneViewModel::compSummary() const
{
    if (!m_hasScene)
        return {};
    const SceneSettings &s = m_scene.settings();
    QString text = QStringLiteral("%1 \u00d7 %2").arg(s.width).arg(s.height);
    if (s.pixelAspect != 1.0)
        text += QStringLiteral(" (PAR %1)").arg(number(s.pixelAspect, 4));
    text += QStringLiteral(", %1 fps, %2").arg(number(s.frameRate, 3), timecode(s.duration, s.frameRate));
    return text;
}

int SceneViewModel::warningCount() const
{
    return static_cast<int>(std::count_if(m_issues.begin(), m_issues.end(), [](const sync::AeImportIssue &i) {
        return i.severity == sync::AeImportIssue::Severity::Warning;
    }));
}

bool SceneViewModel::reading() const
{
    return m_reader && m_reader->busy();
}

bool SceneViewModel::canRead() const
{
    return m_router && m_router->canRequest(QString::fromLatin1(ipc::method::kReadComp)) && !reading() &&
           !committing();
}

int SceneViewModel::commitCount() const
{
    const CameraRigs *rigs = m_view ? m_view->rigs() : nullptr;
    const int rigCount =
        rigs ? static_cast<int>(rigs->pendingCommitRigs().size() + rigs->pendingDeletedRigs().size()) : 0;
    return m_edits.editCount() + m_edits.committableNativeCount() + rigCount;
}

bool SceneViewModel::canCommit() const
{
    return commitCount() > 0 && m_writer && m_router &&
           m_router->canRequest(QString::fromLatin1(ipc::method::kApplyEdits)) && !reading() && !committing() &&
           !m_edits.hasConflicts() && m_stale.isEmpty();
}

qint64 SceneViewModel::selectedId() const
{
    const QList<ObjectId> &sel = m_scene.selection();
    return sel.isEmpty() ? 0 : static_cast<qint64>(sel.last().value);
}

double SceneViewModel::defaultCameraDistance() const
{
    if (m_hasScene && m_snapshot.comp.defaultCameraDistance)
        return *m_snapshot.comp.defaultCameraDistance;
    // Only before a comp was read (the Bridge sends AE's own value): 2666.67 px
    // was measured for a 1920 wide comp; scaling with the width is an
    // approximation for the empty editor's initial view.
    const SceneSettings &s = m_scene.settings();
    return 2666.67 * s.width * s.pixelAspect / 1920.0;
}

void SceneViewModel::onLinkState()
{
    emit canReadChanged();
    emit editsChanged();
    emit syncChanged();
    const bool canReadNow = m_router && m_router->canRequest(QString::fromLatin1(ipc::method::kReadComp));
    if (!canReadNow) {
        if (m_commitPhase != CommitPhase::None) {
            // The transaction may or may not have run: the edits stay
            // pending, and the next read (rebase) shows what AE holds.
            m_reader->cancel();
            setCommitPhase(CommitPhase::None);
            emit readingChanged();
            setCommitReport({QStringLiteral("The connection to After Effects was lost during the commit: it may or may "
                                            "not have been applied. Reconnect and refresh to see what AE holds.")},
                            false);
            return;
        }
        if (m_reader && m_reader->busy()) {
            m_reader->cancel();
            emit readingChanged();
        }
        if (m_hasScene)
            setReadStatus(m_edits.hasEdits()
                              ? QStringLiteral("After Effects disconnected: showing the last read; %1 pending edit%2 "
                                               "kept")
                                    .arg(m_edits.editCount())
                                    .arg(m_edits.editCount() == 1 ? QString() : QStringLiteral("s"))
                              : QStringLiteral("After Effects disconnected: showing the last read"),
                          true);
        updateWatcher();
        return;
    }
    // Read once per connection (and per adapter), so the editor shows the
    // comp right away; with edits pending this is the rebase that finds what
    // changed in AE meanwhile.
    if (m_autoReadEpoch != m_router->readEpoch()) {
        m_autoReadEpoch = m_router->readEpoch();
        readActiveComp();
    }
    updateWatcher();
    requestActiveCamera();
}

void SceneViewModel::readActiveComp()
{
    if (!m_reader || !m_router || !m_router->canRequest(QString::fromLatin1(ipc::method::kReadComp))) {
        setReadStatus(QStringLiteral("Not connected to After Effects"), true);
        return;
    }
    if (committing())
        return;
    // With edits pending, refresh the comp they belong to, whichever comp
    // is active in AE.
    const qint64 comp = m_edits.hasEdits() ? m_edits.base().comp.id : 0;
    startRead(comp);
    setReadStatus(comp != 0 ? QStringLiteral("Reading \u201c%1\u201d\u2026").arg(m_edits.base().comp.name)
                            : QStringLiteral("Reading the active composition\u2026"),
                  false);
}

void SceneViewModel::onReadFinished(const QJsonObject &data)
{
    updateWatcher();
    emit readingChanged();
    emit canReadChanged();
    emit editsChanged();
    if (m_rawSink)
        m_rawSink(data);
    const bool verifyingCommit = m_commitPhase == CommitPhase::Verifying;
    if (!loadAeComp(data))
        return;
    if (verifyingCommit) { // the status bar keeps the commit's result
        m_readStatus = m_commitReport.value(0);
        m_readFailed = !m_commitReportOk;
        emit readStatusChanged();
        return;
    }
    if (std::exchange(m_refreshTexturesAfterRead, false) && m_assets->textured())
        m_assets->refreshTextures();
    QString text = QStringLiteral("Read \u201c%1\u201d: %2 layers at %3 (After Effects %4 ms, total %5 ms)")
                       .arg(m_scene.settings().name)
                       .arg(m_snapshot.layers.size())
                       .arg(timecode(m_sampleTime, m_scene.settings().frameRate))
                       .arg(number(data.value(QStringLiteral("readMs")).toDouble(), 0))
                       .arg(number(data.value(QStringLiteral("elapsedMs")).toDouble(), 0));
    if (const int w = warningCount())
        text += QStringLiteral("; %1 warning%2").arg(w).arg(w == 1 ? QString() : QStringLiteral("s"));
    setReadStatus(text, false);
}

void SceneViewModel::onReadFailed(const QString &code, const QString &message)
{
    updateWatcher();
    emit readingChanged();
    emit canReadChanged();
    if (m_commitPhase == CommitPhase::Verifying) {
        setCommitPhase(CommitPhase::None);
        setCommitReport({QStringLiteral("After Effects answered the commit, but reading the comp back failed (%1: %2): "
                                        "the result is not verified. Refresh to check.")
                             .arg(code, message)},
                        false);
    }
    emit editsChanged();
    QString text;
    if (code == QLatin1String("not_found"))
        text = message.isEmpty() ? QStringLiteral("No composition is active in After Effects") : message;
    else if (code == QLatin1String("host_busy"))
        text = QStringLiteral("After Effects is busy (%1); try again").arg(message);
    else
        text = QStringLiteral("Reading the composition failed (%1): %2").arg(code, message);
    if (code == QLatin1String("not_found") && m_edits.hasEdits())
        setStale(QStringLiteral("\u201c%1\u201d is no longer in After Effects: the %2 pending edit%3 cannot be "
                                "committed. Undo the deletion in After Effects, or discard the edits.")
                     .arg(m_edits.base().comp.name)
                     .arg(m_edits.editCount())
                     .arg(m_edits.editCount() == 1 ? QString() : QStringLiteral("s")));
    // Keep showing the last scene; it is still a valid (older) snapshot.
    setReadStatus(text, true);
}

bool SceneViewModel::loadAeComp(const QJsonObject &data)
{
    // A read that lands during a scrub: keep what the user dragged to so
    // far, as one step, before the edits are rebased.
    if (m_scrub.active)
        endScrub(m_scrub.pending);
    sync::AeParseResult parsed = sync::parseAeComp(data, m_edits.hasBase() ? &m_edits.base() : nullptr);
    if (!parsed.snapshot) {
        qCWarning(lcScene, "comp data rejected: %s", qUtf8Printable(parsed.error));
        setReadStatus(QStringLiteral("After Effects sent composition data SpatialAe cannot use: %1").arg(parsed.error),
                      true);
        if (m_commitPhase == CommitPhase::Verifying) {
            setCommitPhase(CommitPhase::None);
            setCommitReport({QStringLiteral("The commit could not be verified: %1").arg(parsed.error)}, false);
        }
        return false;
    }
    // Keep the view and selection when the same comp is read again. Ids
    // are unique only inside a project: the project must match too.
    const auto projectA = m_edits.hasBase() ? sync::projectOf(m_edits.base().comp) : std::nullopt;
    const auto projectB = sync::projectOf(parsed.snapshot->comp);
    // Within one connection, a new project name or path with the same comp
    // (id and name) is the project being saved (Save, Save As): AE keeps
    // one project open per session, and opening another closes this one
    // and its comps' ids would rarely line up with the same names.
    const bool savedAs = m_edits.hasBase() && m_router && m_baseEpoch == m_router->readEpoch() &&
                         m_edits.base().comp.id == parsed.snapshot->comp.id &&
                         m_edits.base().comp.name == parsed.snapshot->comp.name;
    const bool sameProject = (!projectA && !projectB) || sync::sameProject(projectA, projectB) || savedAs;
    if (savedAs && projectA && projectB && !sync::sameProject(projectA, projectB))
        qCInfo(lcScene, "sync: the project was saved as \"%s\" (%s)", qUtf8Printable(projectB->name),
               qUtf8Printable(projectB->path));
    const bool sameComp = m_hasScene && m_edits.hasBase() && m_edits.base().comp.id == parsed.snapshot->comp.id &&
                          sameProject;
    const QList<qint64> reselectLayers = sameComp ? selectedLayerIds() : QList<qint64>{};
    if (!sameComp && m_edits.hasEdits() && m_commitPhase == CommitPhase::None) {
        // Pending edits pin their comp: never drop them for another read.
        setStale(QStringLiteral("After Effects shows \u201c%1\u201d%2, but the %3 pending edit%4 belong to "
                                "\u201c%5\u201d: open it in After Effects, or discard the edits.")
                     .arg(parsed.snapshot->comp.name,
                          sameProject ? QString() : QStringLiteral(" of another project"))
                     .arg(m_edits.editCount())
                     .arg(m_edits.editCount() == 1 ? QString() : QStringLiteral("s"))
                     .arg(m_edits.base().comp.name));
        return false;
    }

    if (!sameComp)
        flushNative(); // the comp being left keeps its own layers
    if (m_commitPhase == CommitPhase::Verifying) {
        finishVerification(*parsed.snapshot);
    } else if (sameComp && m_edits.hasEdits()) {
        // Edits are pending: conflicts where AE changed what they touch.
        reportRebase(m_edits.rebase(*parsed.snapshot));
    } else {
        m_edits.setBase(*parsed.snapshot);
    }
    if (!sameComp)
        loadNative();
    if (!sameComp) {
        // Another comp: the playhead starts at AE's time.
        setPlaying(false);
        m_frame.reset();
        m_edits.setEditTime(std::nullopt);
        m_activeCameraFromAe = false;
        m_aeActiveCameraLayer = -1;
        m_lastSyncChange.clear();
    }
    setStale({});
    if (m_router)
        m_baseEpoch = m_router->readEpoch();
    if (m_watcher)
        m_watcher->knownChanged();
    if (!showPreview(sameComp, reselectLayers))
        return false;
    reconcileCommittedRigs();
    emit editsChanged();
    emit syncChanged();
    requestActiveCamera();
    return true;
}

QList<qint64> SceneViewModel::selectedLayerIds() const
{
    QList<qint64> ids;
    for (const ObjectId id : m_scene.selection()) {
        if (const qint64 layer = layerIdOf(static_cast<qint64>(id.value)); layer != 0)
            ids.append(layer);
    }
    return ids;
}

// --- Playhead -------------------------------------------------------------------

double SceneViewModel::readTime() const
{
    return m_edits.hasBase() ? m_edits.base().comp.currentTime : 0.0;
}

double SceneViewModel::frameDuration() const
{
    if (!m_edits.hasBase())
        return 0.0;
    const sync::AeComp &c = m_edits.base().comp;
    if (c.frameDurationExact && c.frameDurationExact->value > 0)
        return c.frameDurationExact->seconds();
    if (c.frameDuration > 0.0)
        return c.frameDuration;
    return c.frameRate > 0.0 ? 1.0 / c.frameRate : 0.0;
}

qint64 SceneViewModel::frameCount() const
{
    const double fd = frameDuration();
    if (!m_edits.hasBase() || !(fd > 0.0))
        return 0;
    return std::max<qint64>(1, static_cast<qint64>(std::llround(m_edits.base().comp.duration / fd)));
}

std::optional<sync::AeTime> SceneViewModel::frameTime(qint64 frame) const
{
    if (!m_edits.hasBase() || !m_edits.base().comp.frameDurationExact)
        return std::nullopt;
    const sync::AeTime fd = *m_edits.base().comp.frameDurationExact;
    if (fd.value <= 0 || fd.scale <= 0)
        return std::nullopt;
    return sync::AeTime{frame * fd.value, fd.scale};
}

sync::AeCompSnapshot SceneViewModel::sampledAtPlayhead(const sync::AeCompSnapshot &snapshot)
{
    m_timeNote.clear();
    if (!m_frame) {
        // AE's layers are as read; SpatialAe's own are sampled from their keys.
        const bool native = std::any_of(snapshot.layers.cbegin(), snapshot.layers.cend(),
                                        [](const AeLayer &l) { return l.isNative(); });
        if (!native)
            return snapshot;
        return sync::aeSnapshotAtTime(snapshot, snapshot.comp.currentTime, snapshot.comp.currentTimeExact).snapshot;
    }
    sync::AeTimeSample s = sync::aeSnapshotAtTime(snapshot, static_cast<double>(*m_frame) * frameDuration(),
                                                  frameTime(*m_frame));
    QStringList notes;
    if (s.expressionsNotEvaluated > 0)
        notes << tr("%n expression(s) shown at their value at %1 (SpatialAe does not evaluate expressions)", "",
                    s.expressionsNotEvaluated)
                     .arg(timecode(readTime(), m_scene.settings().frameRate));
    if (s.keysNotListed > 0)
        notes << tr("%n animated propert(y/ies) shown as read: their keys were not read", "", s.keysNotListed);
    if (s.pathsWithoutTangents > 0)
        notes << tr("%n motion path(s) drawn straight: read again with the current Bridge for AE's curves", "",
                    s.pathsWithoutTangents);
    m_timeNote = notes.join(QStringLiteral("; "));
    return std::move(s.snapshot);
}

void SceneViewModel::showFrame(std::optional<qint64> frame)
{
    if (!m_hasScene || m_transforming || m_scrub.active || frame == m_frame)
        return;
    m_frame = frame;
    m_edits.setEditTime(m_frame ? frameTime(*m_frame) : std::nullopt);
    m_timeOnly = true;
    showPreview(true, selectedLayerIds());
    m_timeOnly = false;
}

void SceneViewModel::setTime(double seconds)
{
    const double fd = frameDuration();
    const qint64 count = frameCount();
    if (!(fd > 0.0) || count <= 0 || !std::isfinite(seconds))
        return;
    showFrame(std::clamp<qint64>(static_cast<qint64>(std::llround(seconds / fd)), 0, count - 1));
}

void SceneViewModel::stepFrames(int frames)
{
    const double fd = frameDuration();
    if (!(fd > 0.0))
        return;
    const qint64 now = m_frame ? *m_frame : static_cast<qint64>(std::llround(readTime() / fd));
    setTime(static_cast<double>(now + frames) * fd);
}

void SceneViewModel::goToReadTime()
{
    showFrame(std::nullopt);
}

void SceneViewModel::setPlaying(bool on)
{
    on = on && m_hasScene && frameCount() > 1 && !m_transforming && !m_scrub.active;
    if (on == m_playing)
        return;
    m_playing = on;
    if (on) {
        const double fd = frameDuration();
        m_playStartFrame = m_frame ? *m_frame : static_cast<qint64>(std::llround(readTime() / fd));
        if (m_playStartFrame >= frameCount() - 1)
            m_playStartFrame = 0; // at the end: play from the start
        m_playClock.start();
        m_playTimer.start(std::max(16, static_cast<int>(fd * 1000.0 * 0.8)));
    } else {
        m_playTimer.stop();
    }
    qCInfo(lcScene, "playback %s", on ? "started" : "stopped");
    emit playingChanged();
}

bool SceneViewModel::showPreview(bool keepView, const QList<qint64> &reselectLayers)
{
    if (!m_timeOnly) {
        m_unsampled = m_edits.preview();
        if (!m_nativeStore.directory().isEmpty() || !m_nativeUuid.isEmpty())
            m_nativeSaveTimer.start(); // SpatialAe's own layers may have changed
    }
    sync::AeCompSnapshot snapshot = sampledAtPlayhead(m_unsampled);
    sync::AeImportResult imported = sync::importAeComp(snapshot);
    if (!imported.ok()) {
        qCWarning(lcScene, "comp import failed: %s", qUtf8Printable(imported.error));
        setReadStatus(QStringLiteral("The composition could not be shown: %1").arg(imported.error), true);
        return false;
    }
    m_snapshot = std::move(snapshot);
    m_scene = std::move(imported.scene);
    m_hasScene = true;
    m_layerIndex.clear();
    for (int i = 0; i < m_snapshot.layers.size(); ++i)
        m_layerIndex.insert(imported.objectForLayer.value(m_snapshot.layers[i].id), i);
    m_matrixChecks = std::move(imported.matrixChecks);
    m_issues = std::move(imported.issues);
    m_activeCamera = imported.activeCamera;
    if (m_activeCameraFromAe && m_aeActiveCameraLayer >= 0) // After Effects said which (CEP panel)
        m_activeCamera = m_aeActiveCameraLayer == 0 ? ObjectId{} : imported.objectForLayer.value(m_aeActiveCameraLayer);
    m_sampleTime = imported.sampleTime;
    QList<ObjectId> reselect;
    for (const qint64 layer : reselectLayers) {
        if (imported.objectForLayer.contains(layer))
            reselect.append(imported.objectForLayer.value(layer));
    }
    if (!reselect.isEmpty())
        m_scene.select(reselect); // in the same order: the active object stays last
    // Snapshots go on the layers before the scene is shown (the tree reset
    // below compares against the previous import's map).
    const QHash<qint64, ObjectId> previousObjects = std::exchange(m_objectForLayer, imported.objectForLayer);
    if (previousObjects != m_objectForLayer && m_itemAnchor.startsWith(QLatin1String("obj:"))) {
        // Object ids belong to one import: the anchor follows its layer.
        const qint64 layer = previousObjects.key(ObjectId(m_itemAnchor.mid(4).toULongLong()), 0);
        const ObjectId now = m_objectForLayer.value(layer);
        m_itemAnchor = now.isValid() ? QStringLiteral("obj:%1").arg(now.value) : QString();
    }
    stampTextures();
    m_scene.takeChanges();

    QSet<ObjectId> warned, edited;
    for (const sync::AeImportIssue &i : m_issues) {
        if (i.layerId != 0)
            warned.insert(imported.objectForLayer.value(i.layerId));
    }
    for (const AeLayer &l : m_snapshot.layers) {
        if (m_edits.hasEdits(l.id))
            edited.insert(imported.objectForLayer.value(l.id));
    }
    if (!m_timeOnly) {
        // Ensure CameraRigs has loaded this comp before computing which generated AE layers to hide.
        m_view->sceneReplaced(keepView);
        recomputeHiddenObjects();
    }
    // A new playhead time over the same layers keeps the tree's rows.
    if (!m_timeOnly || imported.objectForLayer != previousObjects || warned != m_treeWarned
        || edited != m_treeEdited || m_hiddenObjects != m_treeHidden)
        m_tree->reset(&m_scene, warned, edited, m_hiddenObjects);
    m_treeWarned = warned;
    m_treeEdited = edited;
    m_treeHidden = m_hiddenObjects;
    if (m_timeOnly) {
        // Playhead-only update: avoid rebuilding static buffers, the full timeline model,
        // or emitting sceneChanged (which forces heavy QML/Canvas churn on every scrub frame).
        rebuildDrawing();
        m_view->refreshForTime();
        rebuildInspector();
        emit timeChanged();
        return true;
    }
    m_compFrame = viewport::drawCompFrame(m_scene.settings());
    m_grid = viewport::drawGrid(m_scene.settings());
    m_assets->sceneShown();
    m_solids->sceneShown();
    rebuildDrawing();
    qCInfo(lcScene, "showing comp \"%s\" (%lld): %d layers, %d edits pending, %d matrices checked, %d differ",
           qUtf8Printable(m_scene.settings().name), static_cast<long long>(m_scene.settings().hostCompId),
           static_cast<int>(m_snapshot.layers.size()), m_edits.editCount(), imported.matricesChecked,
           imported.matricesMismatched);
    for (const sync::AeImportIssue &i : m_issues)
        qCInfo(lcScene, "import note: %s", qUtf8Printable(i.message));
    rebuildTimeline();
    emit sceneChanged();
    emit selectionChanged();
    rebuildInspector();
    emit timeChanged();
    return true;
}

QString SceneViewModel::projectName() const
{
    const auto p = m_hasScene ? sync::projectOf(m_snapshot.comp) : std::nullopt;
    return p ? p->name : QString();
}

QString SceneViewModel::projectPath() const
{
    const auto p = m_hasScene ? sync::projectOf(m_snapshot.comp) : std::nullopt;
    return p ? p->path : QString();
}

QString SceneViewModel::timecodeAt(double seconds) const
{
    return timecode(seconds, m_hasScene ? m_scene.settings().frameRate : 0.0);
}

QVariantMap SceneViewModel::timelineInfo() const
{
    QVariantMap info = m_timeline;
    const QVariant tracks = info.take(QStringLiteral("tracks"));
    info.insert(QStringLiteral("trackCount"), tracks.toList().size());
    return info;
}

void SceneViewModel::rebuildTimeline()
{
    m_timeline.clear();
    if (!m_hasScene)
        return;
    QHash<qint64, ObjectId> objectOf;
    for (auto it = m_layerIndex.cbegin(); it != m_layerIndex.cend(); ++it)
        objectOf.insert(m_snapshot.layers[it.value()].id, it.key());
    QHash<qint64, const AeLayer *> baseOf;
    if (m_edits.hasBase()) {
        for (const AeLayer &b : m_edits.base().layers)
            baseOf.insert(b.id, &b);
    }

    struct Stream {
        const AeProperty AeLayer::*member;
        const char *name;
    };
    static const Stream streams[] = {
        {&AeLayer::anchorPoint, "Anchor Point"}, {&AeLayer::position, "Position"},
        {&AeLayer::scale, "Scale"},              {&AeLayer::orientation, "Orientation"},
        {&AeLayer::rotationX, "X Rotation"},     {&AeLayer::rotationY, "Y Rotation"},
        {&AeLayer::rotationZ, "Z Rotation"},     {&AeLayer::opacity, "Opacity"},
        {&AeLayer::zoom, "Zoom"},                {&AeLayer::focusDistance, "Focus Distance"},
        {&AeLayer::aperture, "Aperture"},        {&AeLayer::blurLevel, "Blur Level"},
        {&AeLayer::intensity, "Intensity"},      {&AeLayer::color, "Color"},
        {&AeLayer::coneAngle, "Cone Angle"},     {&AeLayer::coneFeather, "Cone Feather"},
    };
    static const char *const dimensionNames[] = {"X ", "Y ", "Z "};

    // A key differs from the base read when the base has none at that time
    // with the same value and interpolation (it is a pending edit).
    const auto sameKey = [](const QList<sync::AeKeyframe> &list, const sync::AeKeyframe &k) {
        return std::any_of(list.begin(), list.end(), [&](const sync::AeKeyframe &b) {
            return b.t == k.t && b.value == k.value && b.in == k.in && b.out == k.out;
        });
    };

    QVariantList tracks;
    for (const AeLayer &l : m_snapshot.layers) {
        const ObjectId object = objectOf.value(l.id);
        if (m_hiddenObjects.contains(object))
            continue;
        const SceneObject *o = m_scene.object(object);
        const AeLayer *base = baseOf.value(l.id);
        struct Key {
            QStringList props;
            QString interpolation;
            bool edited = false;
        };
        std::map<double, Key> keys; // by time
        bool expression = false;
        int unlisted = 0; // keys AE counted but whose times this read lacks
        const auto add = [&](const QList<sync::AeKeyframe> &list, const QList<sync::AeKeyframe> *baseList,
                             const QString &name) {
            for (const sync::AeKeyframe &k : list) {
                // Exact AE times can differ in the last digit between scales.
                const double t = std::round(k.t.seconds() * 1e6) / 1e6;
                Key &key = keys[t];
                key.props << name;
                const QString interp = k.in == k.out ? k.in : QStringLiteral("mixed");
                key.interpolation = key.interpolation.isEmpty() || key.interpolation == interp
                                        ? interp
                                        : QStringLiteral("mixed");
                if (!baseList || !sameKey(*baseList, k))
                    key.edited = true;
            }
        };
        for (const Stream &s : streams) {
            const AeProperty &p = l.*(s.member);
            if (!p.present)
                continue;
            expression = expression || (p.hasExpression && p.expressionEnabled);
            QString name = QString::fromLatin1(s.name);
            if (s.member == &AeLayer::anchorPoint && (l.isCamera() || l.isLight()))
                name = QStringLiteral("Point of Interest");
            const AeProperty *bp = base ? &(base->*(s.member)) : nullptr;
            qsizetype listed = p.keyframes.size();
            for (const sync::AeDimension &d : p.dimensions)
                listed += d.keyframes.size();
            unlisted += std::max(0, p.keys - static_cast<int>(listed));
            if (p.separated) {
                for (int d = 0; d < p.dimensions.size() && d < 3; ++d) {
                    const auto *bl = bp && d < bp->dimensions.size() ? &bp->dimensions[d].keyframes : nullptr;
                    add(p.dimensions[d].keyframes, bl, QString::fromLatin1(dimensionNames[d]) + name);
                    expression = expression || (p.dimensions[d].hasExpression && p.dimensions[d].expressionEnabled);
                }
            } else {
                add(p.keyframes, bp ? &bp->keyframes : nullptr, name);
            }
        }
        QVariantList keyList;
        for (const auto &[t, k] : keys) {
            keyList.append(QVariantMap{{QStringLiteral("time"), t},
                                       {QStringLiteral("props"), k.props},
                                       {QStringLiteral("interpolation"), k.interpolation},
                                       {QStringLiteral("edited"), k.edited}});
        }
        double in = l.inPoint;
        double out = l.inPoint + l.duration;
        if (out < in)
            std::swap(in, out);
        tracks.append(QVariantMap{
            {QStringLiteral("objectId"), static_cast<qint64>(object.value)},
            {QStringLiteral("layerId"), l.id},
            {QStringLiteral("index"), l.index + 1},
            {QStringLiteral("name"), o ? o->name : (l.name.isEmpty() ? l.sourceName : l.name)},
            {QStringLiteral("kind"), o ? objectTypeName(o->type) : QStringLiteral("layer")},
            {QStringLiteral("flat"), o && o->type == ObjectType::Layer && !o->is3D}, // a 2D layer
            {QStringLiteral("inPoint"), in},
            {QStringLiteral("outPoint"), out},
            {QStringLiteral("shown"), l.videoActive},
            {QStringLiteral("locked"), l.locked},
            {QStringLiteral("edited"), m_edits.hasEdits(l.id)},
            {QStringLiteral("expression"), expression},
            {QStringLiteral("keysUnlisted"), unlisted},
            {QStringLiteral("keys"), keyList},
        });
    }
    const SceneSettings &s = m_scene.settings();
    m_timeline = {
        {QStringLiteral("duration"), s.duration},
        {QStringLiteral("frameRate"), s.frameRate},
        {QStringLiteral("start"), m_snapshot.comp.displayStartTime},
        {QStringLiteral("time"), m_sampleTime},
        {QStringLiteral("tracks"), tracks},
    };
}

// --- Edits ----------------------------------------------------------------------

qint64 SceneViewModel::layerIdOf(qint64 objectId) const
{
    const AeLayer *l = objectId != 0 ? layerFor(ObjectId(static_cast<quint64>(objectId))) : nullptr;
    return l ? l->id : 0;
}

std::optional<AeTarget> SceneViewModel::targetOf(qint64 objectId, const QString &property, int dimension) const
{
    const qint64 layer = layerIdOf(objectId);
    const auto p = sync::aeEditPropertyFromName(property);
    if (layer == 0 || !p || dimension < -1 || dimension > 2)
        return std::nullopt;
    return AeTarget{layer, *p, dimension};
}

QString SceneViewModel::edited(const QString &error)
{
    if (!error.isEmpty()) {
        qCInfo(lcScene, "edit refused: %s", qUtf8Printable(error));
        return error;
    }
    showPreview(true, selectedLayerIds());
    emit editsChanged();
    return {};
}

QString SceneViewModel::setComponent(qint64 objectId, const QString &property, int dimension, int component,
                                     double value)
{
    if (const QString blocked = editBlocked(); !blocked.isEmpty())
        return blocked;
    const auto t = targetOf(objectId, property, dimension);
    const AeLayer *l = layerFor(ObjectId(static_cast<quint64>(objectId)));
    if (!t || !l)
        return QStringLiteral("nothing to edit");
    const AeProperty &p = sync::aeLayerProperty(*l, t->property);
    QList<double> v;
    if (t->dimension >= 0) {
        v = {value};
    } else {
        v = p.value;
        if (component < 0 || component >= v.size())
            return QStringLiteral("no such value");
        v[component] = value;
    }
    if (t->property == sync::AeEditProperty::Position && t->dimension < 0) {
        m_edits.beginGroup(); // an offset null is several edits: one undo step
        const QString why = applyLayerChanges(*l, {sync::AeValueChange{*t, v}});
        if (!why.isEmpty() && m_edits.groupChanged())
            m_edits.undo();
        m_edits.endGroup();
        return edited(why);
    }
    const bool depthOn = t->property == AeEditProperty::DepthOfField && value != 0.0 && p.value.value(0) == 0.0;
    const qint64 layer = l->id; // edited() reads the layers again
    const QString why = edited(m_edits.setValue(*t, v));
    if (depthOn && why.isEmpty())
        emit depthOfFieldSwitchedOn(layer);
    return why;
}

QString SceneViewModel::toggleKeyAtCurrentTime(qint64 objectId, const QString &property, int dimension)
{
    if (const QString blocked = editBlocked(); !blocked.isEmpty())
        return blocked;
    const auto t = targetOf(objectId, property, dimension);
    const AeLayer *l = layerFor(ObjectId(static_cast<quint64>(objectId)));
    if (!t || !l)
        return QStringLiteral("nothing to edit");
    // At the playhead.
    const std::optional<sync::AeTime> at = m_edits.editTime();
    if (!at)
        return QStringLiteral("keyframes need the comp's exact time: install the current SpatialAe Bridge");
    const sync::AeTime now = *at;
    for (const sync::AeKeyframe &k : m_edits.keyframes(*t)) {
        if (k.t == now)
            return edited(m_edits.deleteKey(*t, now));
    }
    const AeProperty &p = sync::aeLayerProperty(*l, t->property);
    QList<double> v = p.value;
    if (t->dimension >= 0) {
        if (t->dimension >= v.size())
            return QStringLiteral("no such dimension");
        v = {v[t->dimension]};
    }
    return edited(m_edits.setKey(*t, now, v));
}

QString SceneViewModel::deleteKey(qint64 objectId, const QString &property, int dimension, int keyIndex)
{
    if (const QString blocked = editBlocked(); !blocked.isEmpty())
        return blocked;
    const auto t = targetOf(objectId, property, dimension);
    if (!t)
        return QStringLiteral("nothing to edit");
    const QList<sync::AeKeyframe> keys = m_edits.keyframes(*t);
    if (keyIndex < 0 || keyIndex >= keys.size())
        return QStringLiteral("no such keyframe");
    return edited(m_edits.deleteKey(*t, keys[keyIndex].t));
}

QString SceneViewModel::setKeyInterpolation(qint64 objectId, const QString &property, int dimension, int keyIndex,
                                            const QString &in, const QString &out)
{
    if (const QString blocked = editBlocked(); !blocked.isEmpty())
        return blocked;
    const auto t = targetOf(objectId, property, dimension);
    if (!t)
        return QStringLiteral("nothing to edit");
    const QList<sync::AeKeyframe> keys = m_edits.keyframes(*t);
    if (keyIndex < 0 || keyIndex >= keys.size())
        return QStringLiteral("no such keyframe");
    sync::AeKeyInterpolation interp;
    interp.in = in;
    interp.out = out;
    return edited(m_edits.setInterpolation(*t, keys[keyIndex].t, interp));
}

QString SceneViewModel::easyEase(qint64 objectId, const QString &property, int dimension, int keyIndex)
{
    if (const QString blocked = editBlocked(); !blocked.isEmpty())
        return blocked;
    const auto t = targetOf(objectId, property, dimension);
    if (!t)
        return QStringLiteral("nothing to edit");
    const QList<sync::AeKeyframe> keys = m_edits.keyframes(*t);
    if (keyIndex < 0 || keyIndex >= keys.size())
        return QStringLiteral("no such keyframe");
    const sync::AeKeyframe &k = keys[keyIndex];
    const qsizetype dims = !k.inEase.isEmpty() ? k.inEase.size()
                                               : (t->property == AeEditProperty::Scale && t->dimension < 0 ? 3 : 1);
    sync::AeKeyInterpolation interp;
    interp.in = interp.out = QStringLiteral("bezier");
    // AE's Easy Ease (F9): speed 0, influence 33.33 %.
    interp.inEase = interp.outEase = QList<sync::AeEase>(dims, sync::AeEase{0.0, 100.0 / 3.0});
    return edited(m_edits.setInterpolation(*t, k.t, interp));
}

QVariantList SceneViewModel::parentChoices(qint64 objectId) const
{
    return parentChoicesFor({objectId});
}

QVariantList SceneViewModel::parentChoicesFor(const QVariantList &objectIds) const
{
    QVariantList list{QVariantMap{{QStringLiteral("id"), qint64(0)}, {QStringLiteral("name"), QStringLiteral("None")}}};
    const QList<qint64> children = layersOf(objectIds);
    if (children.isEmpty())
        return list;
    // Not the layer itself and none of its descendants (as previewed).
    QHash<qint64, qint64> parentOf;
    for (const AeLayer &l : m_snapshot.layers)
        parentOf.insert(l.id, l.parentId);
    for (const AeLayer &l : m_snapshot.layers) {
        bool below = false;
        for (qint64 p = l.id, guard = 0; p != 0 && guard <= m_snapshot.layers.size(); p = parentOf.value(p), ++guard) {
            if (children.contains(p)) {
                below = true;
                break;
            }
        }
        if (below)
            continue;
        const auto it = std::find_if(m_layerIndex.cbegin(), m_layerIndex.cend(),
                                     [&](int index) { return m_snapshot.layers[index].id == l.id; });
        if (it == m_layerIndex.cend())
            continue;
        list << QVariantMap{{QStringLiteral("id"), static_cast<qint64>(it.key().value)},
                            {QStringLiteral("name"), QStringLiteral("%1. %2").arg(l.index + 1).arg(l.displayName())}};
    }
    return list;
}

QString SceneViewModel::setParent(qint64 objectId, qint64 parentObjectId, bool keepPosition)
{
    if (const QString blocked = editBlocked(); !blocked.isEmpty())
        return blocked;
    const qint64 layer = layerIdOf(objectId);
    const qint64 parent = parentObjectId == 0 ? 0 : layerIdOf(parentObjectId);
    if (layer == 0 || (parentObjectId != 0 && parent == 0))
        return QStringLiteral("nothing to edit");
    return edited(m_edits.setParent(layer, parent,
                                    keepPosition ? sync::AeParentMode::KeepPosition : sync::AeParentMode::KeepValues));
}

// --- Several layers, scene structure and layer settings -----------------------------

QList<qint64> SceneViewModel::layersOf(const QVariantList &objectIds) const
{
    QList<qint64> layers;
    for (const QVariant &v : objectIds) {
        const qint64 layer = layerIdOf(v.toLongLong());
        if (layer != 0 && !layers.contains(layer))
            layers << layer;
    }
    return layers;
}

QString SceneViewModel::forLayers(const QList<qint64> &layers, const std::function<QString(qint64)> &edit)
{
    if (const QString blocked = editBlocked(); !blocked.isEmpty())
        return blocked;
    if (m_transforming)
        return QStringLiteral("a viewport drag is in progress");
    if (m_scrub.active)
        return QStringLiteral("a value is being dragged");
    if (layers.isEmpty())
        return QStringLiteral("nothing to edit");
    const bool group = layers.size() > 1;
    if (group)
        m_edits.beginGroup();
    for (const qint64 layer : layers) {
        const QString why = edit(layer);
        if (why.isEmpty())
            continue;
        if (group) {
            if (m_edits.groupChanged())
                m_edits.undo(); // nothing of the call stays
            m_edits.endGroup();
        }
        QString name;
        for (const AeLayer &l : m_snapshot.layers)
            if (l.id == layer)
                name = l.displayName();
        return edited(group ? QStringLiteral("\"%1\": %2").arg(name, why) : why);
    }
    if (group)
        m_edits.endGroup();
    return edited({});
}

QString SceneViewModel::matchAeCamera(qint64 layerId, const sync::AeCameraPose &pose, bool *changed,
                                      bool *approximate)
{
    if (changed)
        *changed = false;
    if (approximate)
        *approximate = false;
    if (const QString blocked = editBlocked(); !blocked.isEmpty())
        return blocked;
    if (m_transforming)
        return QStringLiteral("a viewport drag is in progress");
    if (m_scrub.active)
        return QStringLiteral("a value is being dragged");
    const AeLayer *layer = nullptr;
    ObjectId object;
    for (auto it = m_layerIndex.cbegin(); it != m_layerIndex.cend(); ++it) {
        if (m_snapshot.layers[it.value()].id == layerId) {
            layer = &m_snapshot.layers[it.value()];
            object = it.key();
        }
    }
    if (!layer || !layer->isCamera())
        return QStringLiteral("that After Effects camera is no longer in the comp");
    if (const QString why = m_edits.whyNotEditableLayer(layerId); !why.isEmpty())
        return why;
    const sync::AeTransformEdit e = sync::aeMatchCamera(m_scene, object, *layer, pose);
    if (!e.ok())
        return e.error;
    // All or nothing: a camera that only partly matches would show another view.
    for (const sync::AeValueChange &c : e.changes) {
        if (const QString why = m_edits.whyNotEditable(c.target); !why.isEmpty())
            return why;
    }
    if (e.changes.isEmpty())
        return {};
    m_edits.beginGroup();
    for (const sync::AeValueChange &c : e.changes) {
        if (const QString why = m_edits.setValue(c.target, c.value); !why.isEmpty()) {
            if (m_edits.groupChanged())
                m_edits.undo();
            m_edits.endGroup();
            return edited(why);
        }
    }
    m_edits.endGroup();
    if (changed)
        *changed = true;
    if (approximate)
        *approximate = e.approximate;
    qCInfo(lcScene, "AE camera %lld matched: %d value(s)", static_cast<long long>(layerId),
           static_cast<int>(e.changes.size()));
    return edited({});
}

QString SceneViewModel::applyLayerChanges(const AeLayer &layer, const QList<sync::AeValueChange> &changes,
                                          bool *offsetNull)
{
    using sync::AeEditProperty;
    using sync::AeTarget;
    if (offsetNull)
        *offsetNull = false;
    const auto plain = [&] {
        QStringList problems;
        for (const sync::AeValueChange &c : changes)
            if (const QString why = m_edits.setValue(c.target, c.value); !why.isEmpty())
                problems.append(why);
        problems.removeDuplicates();
        return problems.join(QStringLiteral("; "));
    };
    // SpatialAe's own rig layers keep their chain (docs/decisions/0002, D2).
    if (!m_offsetNulls || !(layer.isCamera() || layer.isNull) || !layer.is3D || layer.isNative())
        return plain();
    const AeTarget posTarget{layer.id, AeEditProperty::Position, -1};
    const sync::AeValueChange *pos = nullptr;
    for (const sync::AeValueChange &c : changes)
        if (c.target == posTarget)
            pos = &c;
    const AeProperty &p = layer.position;
    if (!pos || pos->value.size() < 3 || p.value.size() < 3 || p.separated || (p.hasExpression && p.expressionEnabled))
        return plain();
    const std::optional<sync::AeTime> time = m_edits.editTime();
    if (!time)
        return plain();
    // Between two keys, none at the playhead.
    const sync::AeKeyframe *before = nullptr, *after = nullptr;
    const QList<sync::AeKeyframe> keys = m_edits.keyframes(posTarget);
    for (const sync::AeKeyframe &k : keys) {
        if (k.t == *time)
            return plain();
        if (k.t < *time)
            before = &k;
        else if (!after)
            after = &k;
    }
    if (!before || !after)
        return plain();
    const QList<double> delta{pos->value[0] - p.value[0], pos->value[1] - p.value[1], pos->value[2] - p.value[2]};
    // A two-node camera's move carries its Point of Interest along: the null
    // moves both. Any other change (a rotation) keys the layer as usual.
    for (const sync::AeValueChange &c : changes) {
        if (&c == pos)
            continue;
        const bool poiAlong = layer.isCamera() && c.target == AeTarget{layer.id, AeEditProperty::AnchorPoint, -1} &&
                              c.value.size() >= 3 && layer.anchorPoint.value.size() >= 3 &&
                              std::abs(c.value[0] - layer.anchorPoint.value[0] - delta[0]) < 1e-6 &&
                              std::abs(c.value[1] - layer.anchorPoint.value[1] - delta[1]) < 1e-6 &&
                              std::abs(c.value[2] - layer.anchorPoint.value[2] - delta[2]) < 1e-6;
        if (!poiAlong)
            return plain();
    }
    QString why;
    const qint64 null = m_edits.createLayer(sync::AeNewLayerKind::Null,
                                            QStringLiteral("%1 Offset").arg(layer.displayName()), &why);
    if (null == 0)
        return why;
    // At rest the null is the identity (Position = Anchor Point), so the
    // layer, parented with its values kept, stays exactly where it was.
    const QList<double> rest{m_edits.base().comp.width / 2.0, m_edits.base().comp.height / 2.0, 0.0};
    const AeTarget nullPos{null, AeEditProperty::Position, -1};
    if (why = m_edits.setValue({null, AeEditProperty::AnchorPoint, -1}, rest); !why.isEmpty())
        return why;
    if (layer.parentId != 0)
        if (why = m_edits.setParent(null, layer.parentId, sync::AeParentMode::KeepValues); !why.isEmpty())
            return why;
    if (why = m_edits.setParent(layer.id, null, sync::AeParentMode::KeepValues); !why.isEmpty())
        return why;
    const QList<double> moved{rest[0] + delta[0], rest[1] + delta[1], rest[2] + delta[2]};
    sync::AeKeyInterpolation ease;
    ease.in = ease.out = QStringLiteral("bezier");
    ease.inEase = ease.outEase = {sync::AeEase{0.0, 33.333333}};
    ease.inTangent = ease.outTangent = {0.0, 0.0, 0.0};
    ease.spatialContinuous = false;
    for (const auto &[t, v] : {std::pair{before->t, rest}, std::pair{*time, moved}, std::pair{after->t, rest}}) {
        if (why = m_edits.setKey(nullPos, t, v); !why.isEmpty())
            return why;
        if (why = m_edits.setInterpolation(nullPos, t, ease); !why.isEmpty())
            return why;
    }
    if (offsetNull)
        *offsetNull = true;
    return {};
}

QString SceneViewModel::applyCameraPath(qint64 layerId, const QString &newCameraName, const camera::PathKeys &keys,
                                        bool replaceInRange, qint64 *cameraId, QStringList *notes)
{
    if (cameraId)
        *cameraId = 0;
    if (const QString blocked = editBlocked(); !blocked.isEmpty())
        return blocked;
    if (m_transforming)
        return QStringLiteral("a viewport drag is in progress");
    if (m_scrub.active)
        return QStringLiteral("a value is being dragged");
    if (!m_edits.hasBase())
        return QStringLiteral("no composition has been read");
    using sync::AeEditProperty;
    using sync::AeTarget;
    m_edits.beginGroup();
    const auto rollBack = [&](const QString &why) {
        if (m_edits.groupChanged())
            m_edits.undo();
        m_edits.endGroup();
        showPreview(true, selectedLayerIds());
        emit editsChanged();
        qCInfo(lcScene, "camera path refused: %s", qUtf8Printable(why));
        return why;
    };
    qint64 camera = layerId;
    if (camera == 0) {
        QString why;
        camera = m_edits.createLayer(sync::AeNewLayerKind::Camera, newCameraName, &why);
        if (camera == 0)
            return rollBack(why);
    }
    const sync::AePathCommitPlan plan = sync::planPathOnCamera(m_edits, camera, keys, replaceInRange);
    if (!plan.ok())
        return rollBack(plan.error);
    for (const auto &[target, time] : plan.deletions)
        if (const QString why = m_edits.deleteKey(target, time); !why.isEmpty())
            return rollBack(why);
    for (const sync::AePathKeyEdit &k : plan.keys) {
        if (QString why = m_edits.setKey(k.target, k.time, k.value); !why.isEmpty())
            return rollBack(why);
        if (QString why = m_edits.setInterpolation(k.target, k.time, k.interpolation); !why.isEmpty())
            return rollBack(why);
    }
    // What the path does not animate: the preview used the path's zoom and
    // no rotation, so the camera gets those where it holds static values.
    std::optional<sync::AeLayer> cam;
    for (const sync::AeLayer &l : m_edits.preview().layers) // a temporary: copy the layer
        if (l.id == camera)
            cam = l;
    QStringList extra;
    if (cam) {
        const sync::AeLayer &c = *cam;
        const auto staticValue = [&](AeEditProperty p, const QList<double> &value, const QString &label) -> QString {
            const sync::AeProperty &prop = sync::aeLayerProperty(c, p);
            if (!prop.present)
                return {};
            bool same = prop.value.size() == value.size();
            for (qsizetype i = 0; same && i < value.size(); ++i)
                same = std::abs(prop.value[i] - value[i]) < 1e-6;
            if (same)
                return {};
            if (prop.animated()) {
                extra << QStringLiteral("%1 is animated in After Effects and was kept; the camera may not frame "
                                        "exactly what the preview showed.").arg(label);
                return {};
            }
            return m_edits.setValue(AeTarget{camera, p, -1}, value);
        };
        QString why;
        if (keys.zoom.isEmpty() && keys.zoomValue > 0)
            why = staticValue(AeEditProperty::Zoom, {keys.zoomValue}, QStringLiteral("Zoom"));
        if (why.isEmpty())
            why = staticValue(AeEditProperty::Orientation, {0, 0, 0}, QStringLiteral("Orientation"));
        if (why.isEmpty())
            why = staticValue(AeEditProperty::RotationX, {0}, QStringLiteral("X Rotation"));
        if (why.isEmpty())
            why = staticValue(AeEditProperty::RotationY, {0}, QStringLiteral("Y Rotation"));
        if (why.isEmpty() && keys.roll.isEmpty())
            why = staticValue(AeEditProperty::RotationZ, {keys.rollValue}, QStringLiteral("Z Rotation"));
        if (why.isEmpty() && keys.depthOfField)
            why = staticValue(AeEditProperty::DepthOfField, {1}, QStringLiteral("Depth of Field"));
        if (why.isEmpty() && keys.depthOfField && keys.focusDistance.isEmpty() && keys.focusValue > 0)
            why = staticValue(AeEditProperty::FocusDistance, {keys.focusValue}, QStringLiteral("Focus Distance"));
        if (why.isEmpty() && keys.depthOfField && keys.aperture.isEmpty())
            why = staticValue(AeEditProperty::Aperture, {keys.apertureValue}, QStringLiteral("Aperture"));
        if (!why.isEmpty())
            return rollBack(why);
    }
    m_edits.endGroup();
    if (cameraId)
        *cameraId = camera;
    if (notes)
        *notes = extra;
    qCInfo(lcScene, "camera path applied to layer %lld: %d key(s), %d AE key(s) replaced",
           static_cast<long long>(camera), static_cast<int>(plan.keys.size()), static_cast<int>(plan.deletions.size()));
    return edited({});
}

QString SceneViewModel::setComponents(const QVariantList &objectIds, const QString &property, int dimension,
                                      int component, double value)
{
    const auto prop = sync::aeEditPropertyFromName(property);
    if (!prop)
        return QStringLiteral("nothing to edit");
    QList<qint64> depthOn;
    const QString why = forLayers(layersOf(objectIds), [&](qint64 layer) -> QString {
        const AeLayer *l = nullptr;
        for (const AeLayer &x : m_snapshot.layers)
            if (x.id == layer)
                l = &x;
        if (!l)
            return QStringLiteral("nothing to edit");
        const AeTarget t{layer, *prop, dimension};
        const AeProperty &p = sync::aeLayerProperty(*l, *prop);
        QList<double> v;
        if (dimension >= 0) {
            v = {value};
        } else {
            v = p.value.mid(0, sync::aeEditValueCount(*prop, -1));
            if (component < 0 || component >= v.size())
                return QStringLiteral("no such value");
            v[component] = value;
        }
        if (*prop == AeEditProperty::DepthOfField && value != 0.0 && p.value.value(0) == 0.0)
            depthOn << layer;
        return m_edits.setValue(t, v);
    });
    if (why.isEmpty())
        for (const qint64 layer : std::as_const(depthOn))
            emit depthOfFieldSwitchedOn(layer);
    return why;
}

QString SceneViewModel::setColor(const QVariantList &objectIds, const QString &property, const QString &hex)
{
    const auto prop = sync::aeEditPropertyFromName(property);
    QString h = hex.trimmed();
    if (h.startsWith(QLatin1Char('#')))
        h.remove(0, 1);
    bool ok = h.size() == 6;
    const uint rgb = h.toUInt(&ok, 16) ;
    if (!prop || !ok || h.size() != 6)
        return QStringLiteral("type a color as #RRGGBB");
    const double r = ((rgb >> 16) & 0xff) / 255.0, g = ((rgb >> 8) & 0xff) / 255.0, b = (rgb & 0xff) / 255.0;
    return forLayers(layersOf(objectIds), [&](qint64 layer) -> QString {
        for (const AeLayer &l : m_snapshot.layers) {
            if (l.id != layer)
                continue;
            const AeProperty &p = sync::aeLayerProperty(l, *prop);
            const double alpha = p.value.size() >= 4 ? p.value[3] : 1.0;
            return m_edits.setValue({layer, *prop, -1}, {r, g, b, alpha});
        }
        return QStringLiteral("nothing to edit");
    });
}

QString SceneViewModel::setParents(const QVariantList &objectIds, qint64 parentObjectId, bool keepPosition)
{
    const qint64 parent = parentObjectId == 0 ? 0 : layerIdOf(parentObjectId);
    if (parentObjectId != 0 && parent == 0)
        return QStringLiteral("the new parent is not a layer of this comp");
    return forLayers(layersOf(objectIds), [&](qint64 layer) {
        return m_edits.setParent(layer, parent,
                                 keepPosition ? sync::AeParentMode::KeepPosition : sync::AeParentMode::KeepValues);
    });
}

QString SceneViewModel::setLayerSwitch(const QVariantList &objectIds, const QString &which, bool on)
{
    if (which != QLatin1String("video") && which != QLatin1String("locked"))
        return QStringLiteral("unknown switch");
    const sync::AeLayerSwitch w = which == QLatin1String("video") ? sync::AeLayerSwitch::Video : sync::AeLayerSwitch::Locked;
    return forLayers(layersOf(objectIds), [&](qint64 layer) { return m_edits.setSwitch(layer, w, on); });
}

QString SceneViewModel::renameObject(qint64 objectId, const QString &name)
{
    return forLayers(layersOf({objectId}), [&](qint64 layer) { return m_edits.setName(layer, name); });
}

QString SceneViewModel::moveObjectsTo(const QVariantList &objectIds, int aeIndex)
{
    const QList<qint64> layers = layersOf(objectIds);
    if (layers.isEmpty())
        return QStringLiteral("nothing to move");
    return forLayers({layers.front()}, [&](qint64) { return m_edits.moveLayers(layers, aeIndex); });
}

QString SceneViewModel::arrangeSelection(const QString &how)
{
    const QList<qint64> selected = selectedLayerIds();
    if (selected.isEmpty())
        return QStringLiteral("select layers to arrange");
    QList<qint64> order = m_edits.orderAfterEdits();
    if (how == QLatin1String("front"))
        return moveObjectsTo(selectedObjectIds(), 0);
    if (how == QLatin1String("back"))
        return moveObjectsTo(selectedObjectIds(), static_cast<int>(order.size()));
    const bool up = how == QLatin1String("forward");
    if (!up && how != QLatin1String("backward"))
        return QStringLiteral("unknown arrangement");
    for (const qint64 id : selected)
        if (const QString why = m_edits.whyNotEditableLayer(id); !why.isEmpty())
            return why;
    // As AE: each selected layer moves one step, unless a selected layer
    // already sits at the end it moves towards.
    if (up) {
        for (qsizetype i = 1; i < order.size(); ++i)
            if (selected.contains(order[i]) && !selected.contains(order[i - 1]))
                order.swapItemsAt(i, i - 1);
    } else {
        for (qsizetype i = order.size() - 2; i >= 0; --i)
            if (selected.contains(order[i]) && !selected.contains(order[i + 1]))
                order.swapItemsAt(i, i + 1);
    }
    return forLayers({selected.front()}, [&](qint64) { return m_edits.setOrder(order); });
}

QString SceneViewModel::dropObjects(const QVariantList &objectIds, qint64 targetObjectId, const QString &where,
                                    bool keepPosition)
{
    if (where == QLatin1String("root"))
        return setParents(objectIds, 0, keepPosition);
    if (where == QLatin1String("onto"))
        return setParents(objectIds, targetObjectId, keepPosition);
    const qint64 target = layerIdOf(targetObjectId);
    if (target == 0 || (where != QLatin1String("above") && where != QLatin1String("below")))
        return QStringLiteral("nothing to drop on");
    const QList<qint64> layers = layersOf(objectIds);
    if (layers.contains(target))
        return {}; // dropped next to itself: nothing changes
    const int index = static_cast<int>(m_edits.orderAfterEdits().indexOf(target)) + (where == QLatin1String("below") ? 1 : 0);
    return moveObjectsTo(objectIds, index);
}

// --- Scrubbing ----------------------------------------------------------------------

QString SceneViewModel::beginScrub(const QVariantList &objectIds, const QString &property, int dimension,
                                   int component)
{
    setPlaying(false);
    if (m_scrub.active)
        cancelScrub();
    if (const QString blocked = editBlocked(); !blocked.isEmpty())
        return blocked;
    if (m_transforming)
        return QStringLiteral("a viewport drag is in progress");
    const auto prop = sync::aeEditPropertyFromName(property);
    if (!prop || dimension < -1 || dimension > 2)
        return QStringLiteral("nothing to edit");
    if (sync::aeEditValueRange(*prop).integer)
        return QStringLiteral("an on/off value cannot be dragged");
    Scrub scrub;
    scrub.component = dimension >= 0 ? 0 : component;
    for (const qint64 layer : layersOf(objectIds)) {
        const AeLayer *l = nullptr;
        for (const AeLayer &x : m_snapshot.layers)
            if (x.id == layer)
                l = &x;
        if (!l)
            continue;
        const AeTarget t{layer, *prop, dimension};
        if (const QString why = m_edits.whyNotEditable(t); !why.isEmpty())
            return layersOf(objectIds).size() > 1 ? QStringLiteral("\"%1\": %2").arg(l->displayName(), why) : why;
        const AeProperty &p = sync::aeLayerProperty(*l, *prop);
        QList<double> start;
        if (dimension >= 0)
            start = {dimension < p.value.size() ? p.value[dimension] : qQNaN()};
        else
            start = p.value.mid(0, sync::aeEditValueCount(*prop, -1));
        if (scrub.component < 0 || scrub.component >= start.size() || !std::isfinite(start[scrub.component]))
            return QStringLiteral("no such value");
        scrub.targets.append({t, start});
    }
    if (scrub.targets.isEmpty())
        return QStringLiteral("nothing to edit");
    scrub.active = true;
    m_scrub = std::move(scrub);
    m_edits.beginGroup();
    return {};
}

QString SceneViewModel::applyScrub(double delta)
{
    // Each step is relative to the start of the drag: go back there first.
    if (m_edits.groupChanged())
        m_edits.undo();
    m_scrub.applied = delta;
    QString problem;
    if (delta != 0.0) {
        for (const auto &[t, start] : std::as_const(m_scrub.targets)) {
            const sync::AeValueRange range = sync::aeEditValueRange(t.property);
            QList<double> v = start;
            v[m_scrub.component] = std::clamp(start[m_scrub.component] + delta, range.min, range.max);
            if (const QString why = m_edits.setValue(t, v); !why.isEmpty() && problem.isEmpty())
                problem = why;
        }
    }
    m_scrub.problem = problem;
    showPreview(true, selectedLayerIds());
    emit editsChanged();
    return problem;
}

void SceneViewModel::scrubBy(double delta)
{
    if (!m_scrub.active || !std::isfinite(delta))
        return;
    m_scrub.pending = delta;
    // At most one preview per interval: the first step at once, then the
    // newest one when the interval ends.
    if (!m_scrubTimer.isActive()) {
        applyScrub(delta);
        m_scrubTimer.start();
    }
}

QString SceneViewModel::endScrub(double delta)
{
    if (!m_scrub.active)
        return {};
    m_scrubTimer.stop();
    if (std::isfinite(delta))
        m_scrub.pending = delta;
    // The exact final value, even if the last throttled step was older.
    const QString problem = m_scrub.pending != m_scrub.applied || m_scrub.pending == 0.0
                                ? applyScrub(m_scrub.pending)
                                : m_scrub.problem;
    const bool changed = m_edits.groupChanged();
    m_edits.endGroup();
    m_scrub = {};
    qCInfo(lcScene, "scrub ended: %s", changed ? "changed (one undo step)" : "no change");
    emit editsChanged();
    return problem;
}

void SceneViewModel::cancelScrub()
{
    if (!m_scrub.active)
        return;
    m_scrubTimer.stop();
    if (m_edits.groupChanged())
        m_edits.undo();
    m_edits.endGroup();
    m_scrub = {};
    showPreview(true, selectedLayerIds());
    emit editsChanged();
}

QVariantList SceneViewModel::selectedObjectIds() const
{
    QVariantList ids;
    for (const ObjectId id : m_scene.selection())
        ids << static_cast<qint64>(id.value);
    return ids;
}

bool SceneViewModel::selectionVisible() const
{
    const QList<qint64> layers = selectedLayerIds();
    return !layers.isEmpty() && std::all_of(layers.begin(), layers.end(), [&](qint64 l) {
        return m_edits.switchAfterEdits(l, sync::AeLayerSwitch::Video);
    });
}

bool SceneViewModel::selectionLocked() const
{
    const QList<qint64> layers = selectedLayerIds();
    return !layers.isEmpty() && std::all_of(layers.begin(), layers.end(), [&](qint64 l) {
        return m_edits.switchAfterEdits(l, sync::AeLayerSwitch::Locked);
    });
}

bool SceneViewModel::canRedoEdit() const
{
    const CameraRigs *rigs = m_view->rigs();
    return (rigs->canRedo() || m_edits.canRedo()) && !committing() && !m_transforming && !m_scrub.active;
}

void SceneViewModel::redoEdit()
{
    if (m_transforming || m_scrub.active || committing())
        return;
    // The step undone first of the two is redone first: the older one.
    CameraRigs *rigs = m_view->rigs();
    const auto linked = [this](quint64 serial, bool rig, quint64 other) {
        return other != 0 && m_undoLinks.contains(rig ? qMakePair(serial, other) : qMakePair(other, serial));
    };
    const bool rigFirst = rigs->canRedo() && (!m_edits.canRedo() || rigs->lastRedoSerial() < m_edits.lastRedoSerial());
    if (rigFirst) {
        const quint64 serial = rigs->lastRedoSerial();
        rigs->redo();
        if (!linked(serial, true, m_edits.canRedo() ? m_edits.lastRedoSerial() : 0) || !m_edits.redo())
            return;
    } else {
        const quint64 serial = m_edits.lastRedoSerial();
        if (!m_edits.redo())
            return;
        if (linked(serial, false, rigs->canRedo() ? rigs->lastRedoSerial() : 0))
            rigs->redo();
    }
    m_nativeMergeKey.clear();
    showPreview(true, selectedLayerIds());
    emit editsChanged();
}

bool SceneViewModel::canUndoEdit() const
{
    const CameraRigs *rigs = m_view->rigs();
    if (rigs->canUndo() && rigs->lastUndoSerial() > m_edits.lastUndoSerial())
        return true;
    return m_edits.canUndo() && !committing();
}

void SceneViewModel::undoEdit()
{
    if (m_transforming || m_scrub.active)
        return;
    // Whichever was changed last: a camera rig (SpatialAe's own) or a pending
    // After Effects edit; both when one action changed both.
    CameraRigs *rigs = m_view->rigs();
    const auto linked = [this](quint64 serial, bool rig, quint64 other) {
        return other != 0 && m_undoLinks.contains(rig ? qMakePair(serial, other) : qMakePair(other, serial));
    };
    if (rigs->canUndo() && rigs->lastUndoSerial() > m_edits.lastUndoSerial()) {
        const quint64 serial = rigs->lastUndoSerial();
        const bool both = linked(serial, true, m_edits.canUndo() ? m_edits.lastUndoSerial() : 0);
        if (both && committing())
            return;
        rigs->undo();
        if (!both || !m_edits.undo())
            return;
    } else {
        const quint64 serial = m_edits.lastUndoSerial();
        if (committing() || !m_edits.undo())
            return;
        if (linked(serial, false, rigs->canUndo() ? rigs->lastUndoSerial() : 0))
            rigs->undo();
    }
    m_nativeMergeKey.clear();
    showPreview(true, selectedLayerIds());
    emit editsChanged();
}

void SceneViewModel::discardEdits()
{
    if (committing() || m_transforming || m_scrub.active || !m_edits.hasEdits())
        return;
    m_edits.discard();
    showPreview(true, selectedLayerIds());
    setCommitReport({}, true);
    emit editsChanged();
}

void SceneViewModel::commitEdits()
{
    if (m_scrub.active || m_transforming) {
        setCommitReport({QStringLiteral("Not committed: finish the drag first.")}, false);
        return;
    }
    if (const QString why = m_edits.whyNotCommittable(); !why.isEmpty()) {
        setCommitReport({QStringLiteral("Not committed: %1.").arg(why)}, false);
        return;
    }
    if (!m_stale.isEmpty()) {
        setCommitReport({QStringLiteral("Not committed: %1").arg(m_stale)}, false);
        return;
    }
    if (!canCommit())
        return;
    const int count = commitCount();
    // Printable ASCII, at most 63 characters: AE's Edit menu shows it.
    m_commitLabel = QStringLiteral("SpatialAe Edit (%1 change%2)").arg(count).arg(count == 1 ? QString() : QStringLiteral("s"));
    // Unified camera rigs compile/expand into AE null hierarchies + cameras
    // ONLY at commit time. Inside SpatialAe they always stay single layers.
    sync::AeEditSession expanded = m_edits;
    m_commitRigs.clear();
    m_commitDeletedRigs.clear();
    m_commitChanges = count;
    m_commitExpandedNative.clear();
    m_commitExtraTags.clear();
    if (m_view && m_view->rigs()) {
        const math::CompFrame comp = m_view->rigs()->compFrame();
        const camera::PathContext pathCtx = m_view->rigs()->pathContext();
        qint64 tempNativeId = m_nativeNextId - 10000;
        sync::NativeRigWrite write;
        write.frameDuration = m_edits.base().comp.frameDurationExact;
        write.now = m_edits.editTime() ? m_edits.editTime() : m_edits.base().comp.currentTimeExact;
        write.nextId = &tempNativeId;
        QStringList expandNotes;
        write.notes = &expandNotes;
        const auto deleteOutput = [&](const camera::CameraRig &rig) -> bool {
            const QList<qint64> old = aeLayersForRig(rig.id);
            if (old.isEmpty())
                return true;
            for (const AeLayer &l : expanded.preview().layers)
                if (old.contains(l.parentId) && !old.contains(l.id))
                    expandNotes << QStringLiteral("\"%1\" was parented to the layers of rig \"%2\", which are replaced: "
                                                  "it keeps its place, unparented")
                                       .arg(l.displayName(), rig.name);
            const QString why = sync::deleteLayersWithRigs(expanded, old);
            if (!why.isEmpty())
                setCommitReport({QStringLiteral("Not committed: the After Effects layers of rig \"%1\" could not be "
                                                "deleted: %2")
                                     .arg(rig.name, why)},
                                false);
            return why.isEmpty();
        };
        for (const camera::CameraRig &rig : m_view->rigs()->pendingDeletedRigs()) {
            if (!deleteOutput(rig))
                return;
            m_commitDeletedRigs << rig.id;
        }
        for (const camera::CameraRig &rig : m_view->rigs()->pendingCommitRigs()) {
            // The layers of an earlier commit are deleted in the same
            // transaction and new ones made.
            if (!deleteOutput(rig))
                return;
            QString summary;
            qint64 pathCamId = 0;
            const QString why = sync::expandRigForCommit(
                expanded, rig, m_view->rigs()->targetPoint(camera::withoutMotionLayers(rig)), comp, write, pathCtx,
                &summary, &pathCamId);
            if (!why.isEmpty()) {
                setCommitReport({QStringLiteral("Not committed: %1").arg(why)}, false);
                return;
            }
            if (pathCamId != 0) {
                m_commitExtraTags.insert(pathCamId,
                                         {QStringLiteral("spatialae:rig=") + rig.id,
                                          QStringLiteral("spatialae:part=camera")});
            }
            m_commitRigs << rig;
            if (!summary.isEmpty())
                qCInfo(lcScene, "commit: %s", qUtf8Printable(summary));
        }
        if (!expandNotes.isEmpty() && m_status)
            m_status(expandNotes.join(QStringLiteral("; ")));
    }
    m_commitExpandedNative = expanded.nativeLayers();
    m_commitView = expanded.withNativeAsNew();
    const ae::AeLink *writeLink = m_router ? m_router->linkFor(QString::fromLatin1(ipc::method::kApplyEdits)) : nullptr;
    const auto bridgeTakes = [&](const char *op) { return writeLink && writeLink->supportsEdit(QLatin1String(op)); };
    if (m_commitView->hasWiggles() && !bridgeTakes("setWiggle")) {
        setCommitReport({QStringLiteral("Not committed: the SpatialAe Bridge in After Effects is too old to write "
                                        "wiggle() expressions. Install the current Bridge, or set the shake to Bake "
                                        "Keyframes.")},
                        false);
        return;
    }
    sync::AePlanOptions options{.bulkKeys = bridgeTakes("setKeys"), .extrusions = {}};
    if (const QString why = m_solids->commitShapes(expanded, &options.extrusions); !why.isEmpty()) {
        setCommitReport({QStringLiteral("Not committed: %1.").arg(why)}, false);
        return;
    }
    if (!options.extrusions.isEmpty() && !bridgeTakes("extrusion")) {
        setCommitReport({QStringLiteral("Not committed: an image made 3D becomes a shape layer, which needs the current "
                                        "SpatialAe Bridge in After Effects. Install it, or delete the 3D image to "
                                        "commit the rest.")},
                        false);
        return;
    }
    const sync::AeCommitPlan plan = m_commitView->plan(m_commitLabel, options);
    // The Bridge takes messages of up to 1 MB.
    if (!options.extrusions.isEmpty() && QJsonDocument(plan.params).toJson(QJsonDocument::Compact).size() > 900'000) {
        setCommitReport({QStringLiteral("Not committed: the shapes of the 3D images are too large for one commit. "
                                        "Raise Simplify, or commit them one at a time.")},
                        false);
        return;
    }
    if (plan.opCount > sync::kAeMaxOps) {
        setCommitReport({QStringLiteral("Not committed: this is %1 changes, and one commit can send %2.%3")
                             .arg(plan.opCount)
                             .arg(sync::kAeMaxOps)
                             .arg(bridgeTakes("setKeys") ? QString()
                                                         : QStringLiteral(" The current SpatialAe Bridge sends baked "
                                                                          "keyframes together: install it, or commit "
                                                                          "the shake as wiggle()."))},
                        false);
        return;
    }
    m_commitResult = {};
    m_commitUncertain = false;
    if (!m_writer->apply(plan.params)) {
        setCommitReport({QStringLiteral("Could not send the edits to After Effects")}, false);
        return;
    }
    setCommitPhase(CommitPhase::Writing);
    qCInfo(lcScene, "committing %d edits as %d ops", count, plan.opCount);
    setCommitReport({QStringLiteral("Committing %1 change%2 to After Effects\u2026")
                         .arg(count)
                         .arg(count == 1 ? QString() : QStringLiteral("s"))},
                    true);
    emit canReadChanged();
    emit editsChanged();
}

void SceneViewModel::onWriteFinished(const QJsonObject &result)
{
    if (m_commitPhase != CommitPhase::Writing)
        return;
    m_commitResult = result;
    // A successful answer is not proof: read the comp again and compare.
    setCommitPhase(CommitPhase::Verifying);
    m_reader->read(m_edits.base().comp.id);
    emit readingChanged();
    emit editsChanged();
}

void SceneViewModel::onWriteFailed(const QString &code, const QString &message)
{
    if (m_commitPhase != CommitPhase::Writing)
        return;
    const bool nothingWritten = code == QLatin1String("conflict") || code == QLatin1String("rejected") ||
                                code == QLatin1String("host_busy") || code == QLatin1String("invalid_params");
    if (nothingWritten) {
        m_commitRigs.clear();
        m_commitDeletedRigs.clear();
        m_commitExpandedNative.clear();
        m_commitExtraTags.clear();
        setCommitPhase(CommitPhase::None);
        QStringList lines;
        if (code == QLatin1String("conflict"))
            lines << QStringLiteral("Not committed: %1. Nothing was changed in After Effects; refresh to take AE's "
                                    "changes (edits that touch them are dropped).")
                         .arg(message);
        else if (code == QLatin1String("host_busy"))
            lines << QStringLiteral("Not committed: After Effects is busy (%1). Nothing was changed; try again.")
                         .arg(message);
        else
            lines << QStringLiteral("Not committed: After Effects refused the edits (%1). Nothing was changed.")
                         .arg(message);
        setCommitReport(lines, false);
        emit canReadChanged();
        emit editsChanged();
        if (code == QLatin1String("conflict"))
            readActiveComp(); // rebase on what AE holds now
        return;
    }
    // host_error (possibly partly written), timeout, disconnected: find out.
    m_commitUncertain = true;
    m_commitResult = {{QStringLiteral("error"), QStringLiteral("%1: %2").arg(code, message)}};
    if (m_router && m_router->canRequest(QString::fromLatin1(ipc::method::kReadComp))) {
        setCommitPhase(CommitPhase::Verifying);
        m_reader->read(m_edits.base().comp.id);
        emit readingChanged();
    } else {
        setCommitPhase(CommitPhase::None);
        setCommitReport({QStringLiteral("The commit failed (%1: %2); it may have been partly applied. Reconnect and "
                                        "refresh to see what After Effects holds.")
                             .arg(code, message)},
                        false);
        emit canReadChanged();
    }
    emit editsChanged();
}

QStringList SceneViewModel::editSummary() const
{
    QStringList out = m_edits.describe();
    QStringList rigs;
    QStringList solids;
    for (const sync::AeLayer &l : m_edits.nativeLayers())
        if (assets::extrusionFromTags(l.flags))
            solids << QStringLiteral("new 3D shape layer \"%1\" (the comp's renderer becomes Advanced 3D)").arg(l.name);
        else if (assets::modelPathFromTags(l.flags).isEmpty()) // model layers are never sent
            rigs << QStringLiteral("new %1 \"%2\"").arg(l.isCamera() ? QStringLiteral("camera") : QStringLiteral("3D null"),
                                                     l.name);
    out << solids;
    if (!rigs.isEmpty())
        out << QStringLiteral("camera rig layers to create (with their values and keys):") << rigs;
    if (m_view && m_view->rigs()) {
        QStringList unified;
        for (const camera::CameraRig &rig : m_view->rigs()->pendingCommitRigs()) {
            const bool replaces = !aeLayersForRig(rig.id).isEmpty();
            unified << QStringLiteral("rig \"%1\" (%2 \u2192 %3 AE %4 on commit)")
                           .arg(rig.name, camera::rigModeName(rig.mode),
                                replaces ? QStringLiteral("replaces previous") : QStringLiteral("expands to"),
                                rig.mode == camera::RigMode::Path ? QStringLiteral("camera")
                                                                  : QStringLiteral("null hierarchy + camera"));
        }
        for (const camera::CameraRig &rig : m_view->rigs()->pendingDeletedRigs())
            unified << QStringLiteral("rig \"%1\" (deleted: its After Effects layers are deleted)").arg(rig.name);
        if (!unified.isEmpty())
            out << QStringLiteral("camera rigs:") << unified;
    }
    return out;
}

void SceneViewModel::finishVerification(const sync::AeCompSnapshot &after)
{
    setCommitPhase(CommitPhase::None);
    // New layers: the ids After Effects gave them.
    QHash<qint64, qint64> created;
    for (const QJsonValue &c : m_commitResult.value(QStringLiteral("created")).toArray()) {
        const QJsonObject o = c.toObject();
        created.insert(static_cast<qint64>(o.value(QStringLiteral("tempId")).toDouble()),
                       static_cast<qint64>(o.value(QStringLiteral("layerId")).toDouble()));
    }
    const sync::AeEditSession view = m_commitView ? *m_commitView : m_edits.withNativeAsNew();
    m_commitView.reset();
    const sync::AeVerification v = view.verify(after, created);
    const int count = m_commitChanges;
    QStringList lines;
    bool ok = v.ok;
    if (m_commitUncertain) {
        const QString error = m_commitResult.value(QStringLiteral("error")).toString();
        if (v.unexpected.isEmpty() && v.notApplied.size() == v.checked) {
            // Nothing reached AE: keep the edits pending.
            m_commitRigs.clear();
            m_commitDeletedRigs.clear();
            m_commitExpandedNative.clear();
            m_commitExtraTags.clear();
            m_edits.rebase(after);
            setCommitReport({QStringLiteral("The commit failed (%1) and a new read shows nothing was changed; the "
                                            "edits are still pending.")
                                 .arg(error)},
                            false);
            return;
        }
        lines << QStringLiteral("The commit failed (%1).").arg(error);
        ok = false;
    }
    if (ok) {
        lines << QStringLiteral("Committed %1 change%2 as one After Effects undo step (\u201c%3\u201d); a new read "
                                "matches every change.")
                     .arg(count)
                     .arg(count == 1 ? QString() : QStringLiteral("s"))
                     .arg(m_commitLabel);
    } else if (!m_commitUncertain) {
        lines << QStringLiteral("Committed (\u201c%1\u201d), but a new read differs from what SpatialAe asked: Edit > Undo "
                                "in After Effects reverts the commit.")
                     .arg(m_commitLabel);
    }
    if (!m_commitUncertain && !m_commitResult.value(QStringLiteral("verified")).toBool(true))
        lines << QStringLiteral("The Bridge's own read-back also differed.");
    for (const QString &l : v.notApplied)
        lines << QStringLiteral("Not applied: %1").arg(l);
    for (const QString &l : v.unexpected)
        lines << QStringLiteral("Also changed: %1").arg(l);
    for (const QString &l : std::as_const(lines))
        qCInfo(lcScene, "commit: %s", qUtf8Printable(l));
    // AE now holds the result; SpatialAe shows exactly that. Rig layers AE
    // created are AE layers from now on: their tags move to them, and the
    // native copies go. Those AE did not create stay native.
    QList<sync::AeLayer> stillNative;
    const QList<sync::AeLayer> native = m_edits.nativeLayers();
    const QMap<qint64, QStringList> prevTags = m_edits.aeLayerTags();
    const QList<sync::AeLayer> expandedNative = m_commitExpandedNative;
    const QMap<qint64, QStringList> extraTags = m_commitExtraTags;
    m_commitExpandedNative.clear();
    m_commitExtraTags.clear();

    const QList<camera::CameraRig> committedRigs = std::exchange(m_commitRigs, {});
    const QStringList deletedRigs = std::exchange(m_commitDeletedRigs, {});
    const QString bakedTag = QString::fromLatin1(sync::kBakedOutputTag);
    const auto isCommittedRigTag = [&committedRigs](const QStringList &layerTags) {
        for (const camera::CameraRig &r : committedRigs) {
            if (layerTags.contains(QStringLiteral("spatialae:rig=") + r.id))
                return true;
        }
        return false;
    };

    // Collect tags from both pre-existing native layers and expanded unified rigs.
    QMap<qint64, QStringList> tags =
        sync::committedLayerTags(expandedNative, created, after, prevTags, nullptr);
    if (!native.isEmpty())
        sync::committedLayerTags(native, created, after, {}, &stillNative);
    // Attach tags for Path rig cameras (which use createLayer rather than native layers).
    const auto layerExistsInAfter = [&after](qint64 id) {
        return std::any_of(after.layers.cbegin(), after.layers.cend(),
                           [id](const AeLayer &l) { return l.id == id; });
    };
    for (auto it = extraTags.cbegin(); it != extraTags.cend(); ++it) {
        const qint64 aeId = created.value(it.key(), 0);
        if (aeId > 0 && layerExistsInAfter(aeId)) {
            QStringList t = it.value();
            if (!t.contains(bakedTag))
                t << bakedTag;
            tags.insert(aeId, t);
        }
    }
    // Tag all newly created AE camera/null layers expanded from unified rigs as baked output.
    for (const qint64 aeId : created) {
        if (aeId <= 0 || !layerExistsInAfter(aeId))
            continue;
        auto it = tags.find(aeId);
        if (it != tags.end() && isCommittedRigTag(it.value()) && !it.value().contains(bakedTag))
            it.value() << bakedTag;
    }
    // Tags of layers a commit replaced stay: After Effects' Undo brings those
    // layers back, and they are still the rig's output.
    // Marked as an older version, so the rig is not taken for committed then.
    for (auto it = prevTags.cbegin(); it != prevTags.cend(); ++it) {
        if (!it.value().contains(bakedTag) || (tags.contains(it.key()) && layerExistsInAfter(it.key())))
            continue;
        QStringList old = it.value();
        if (!old.contains(QLatin1String(kReplacedTag)))
            old << QLatin1String(kReplacedTag);
        tags.insert(it.key(), old);
    }

    const int moved = static_cast<int>(native.size() - stillNative.size());
    m_edits.setBase(after);
    m_edits.setNativeLayers(stillNative);
    m_edits.setAeLayerTags(tags);
    if (moved > 0 || tags != prevTags) {
        if (moved > 0)
            qCInfo(lcScene, "commit: %d camera rig layer%s are After Effects layers now", moved, moved == 1 ? "" : "s");
        flushNative();
        emit nativeChanged();
    }
    if (ok && m_view && m_view->rigs()) {
        m_view->rigs()->markCommitted(committedRigs);
        m_view->rigs()->forgetCommitted(deletedRigs);
    }
    // Model layers are never sent; only rig layers AE did not create count.
    const auto notCreated = std::count_if(stillNative.cbegin(), stillNative.cend(), [](const sync::AeLayer &l) {
        return assets::modelPathFromTags(l.flags).isEmpty();
    });
    if (notCreated > 0 && moved > 0)
        lines << QStringLiteral("%1 camera rig layer%2 were not created; they stay in SpatialAe.")
                     .arg(notCreated)
                     .arg(notCreated == 1 ? QString() : QStringLiteral("s"));
    setCommitReport(lines, ok);
}

// Every change of the commit phase goes through here: canRead, canCommit,
// committing and the Inspector's editable flags all depend on it.
void SceneViewModel::reportRebase(const sync::AeRebaseResult &r)
{
    if (r.empty() && !r.undoCleared)
        return;
    QStringList lines;
    const auto plural = [](qsizetype n) { return n == 1 ? QString() : QStringLiteral("s"); };
    if (!r.conflicts.isEmpty())
        lines << QStringLiteral("After Effects changed what %1 pending edit%2 touch%3: keep yours or take AE's in the "
                                "Inspector before committing.")
                     .arg(r.conflicts.size())
                     .arg(plural(r.conflicts.size()))
                     .arg(r.conflicts.size() == 1 ? QStringLiteral("es") : QString())
              << r.conflicts;
    if (!r.dropped.isEmpty())
        lines << QStringLiteral("%1 pending edit%2 dropped:").arg(r.dropped.size()).arg(plural(r.dropped.size()))
              << r.dropped;
    if (!r.alreadyInAe.isEmpty())
        lines << QStringLiteral("Already in After Effects, no longer pending:") << r.alreadyInAe;
    if (r.undoCleared)
        lines << QStringLiteral("SpatialAe's undo history was cleared: it named something After Effects changed.");
    for (const QString &l : std::as_const(lines))
        qCInfo(lcScene, "sync: %s", qUtf8Printable(l));
    setCommitReport(lines, r.conflicts.isEmpty() && r.dropped.isEmpty());
}

void SceneViewModel::setCommitPhase(CommitPhase phase)
{
    if (m_commitPhase == phase)
        return;
    m_commitPhase = phase;
    updateWatcher();
    emit canReadChanged();
    emit editsChanged();
}

void SceneViewModel::setCommitReport(QStringList lines, bool ok)
{
    m_commitReport = std::move(lines);
    m_commitReportOk = ok;
    if (m_status && !m_commitReport.isEmpty())
        m_status(m_commitReport.first());
    rebuildInspector(); // editable flags follow the commit state
    emit editsChanged();
}

void SceneViewModel::setReadStatus(const QString &text, bool failed)
{
    m_readStatus = text;
    m_readFailed = failed;
    emit readStatusChanged();
    if (m_status)
        m_status(text);
}

void SceneViewModel::select(qint64 id)
{
    selectObject(id, Replace);
}

void SceneViewModel::selectObject(qint64 id, int mode)
{
    const ObjectId object(static_cast<quint64>(id));
    if (id != 0 && !m_scene.contains(object))
        return;
    if (mode == Range && id != 0 && !m_scene.selection().isEmpty()) {
        // Hierarchy order between the active object and this one.
        const QList<ObjectId> order = m_scene.depthFirstOrder();
        const qsizetype a = order.indexOf(m_scene.selection().last());
        const qsizetype b = order.indexOf(object);
        if (a >= 0 && b >= 0) {
            QList<ObjectId> range = order.mid(std::min(a, b), std::abs(b - a) + 1);
            if (b < a)
                std::reverse(range.begin(), range.end());
            range.removeAll(object);
            range.append(object); // the clicked object becomes the active one
            selectObjects(range, Add);
            return;
        }
    }
    if (mode != Range)
        m_selectAnchor = object;
    selectObjects(id == 0 ? QList<ObjectId>{} : QList<ObjectId>{object},
                  mode == Range ? Replace : static_cast<SelectMode>(mode));
}

void SceneViewModel::selectRange(qint64 id, const QVariantList &order, bool add)
{
    const ObjectId object(static_cast<quint64>(id));
    if (id == 0 || !m_scene.contains(object))
        return;
    QList<ObjectId> ids;
    for (const QVariant &v : order) {
        const ObjectId o(static_cast<quint64>(v.toLongLong()));
        if (m_scene.contains(o) && !ids.contains(o))
            ids << o;
    }
    ObjectId anchor = m_selectAnchor;
    if (!anchor.isValid() || !ids.contains(anchor))
        anchor = !m_scene.selection().isEmpty() && ids.contains(m_scene.selection().last()) ? m_scene.selection().last()
                                                                                           : ObjectId{};
    const qsizetype a = ids.indexOf(anchor), b = ids.indexOf(object);
    if (a < 0 || b < 0) {
        selectObject(id, add ? Add : Replace);
        return;
    }
    QList<ObjectId> range = ids.mid(std::min(a, b), std::abs(b - a) + 1);
    range.removeAll(object);
    range.append(object); // the clicked object becomes the active one
    m_selectAnchor = anchor;
    const QList<ObjectId> before = m_scene.selection();
    if (m_scene.select(range, add ? scene::SelectionMode::Add : scene::SelectionMode::Replace) != SceneError::None)
        return;
    m_scene.takeChanges();
    selectionUpdated(before);
}

namespace {

QString objectItem(ObjectId id)
{
    return QStringLiteral("obj:%1").arg(id.value);
}

} // namespace

QStringList SceneViewModel::selectedItems() const
{
    QStringList objects;
    for (const ObjectId id : m_scene.selection())
        objects << objectItem(id);
    QStringList rigs;
    for (const QString &id : m_view->rigs()->selectedRigs())
        rigs << QStringLiteral("rig:") + id;
    return m_rigActive ? objects + rigs : rigs + objects;
}

bool SceneViewModel::showsRig() const
{
    return !m_view->rigs()->selectedRig().isEmpty() && (m_rigActive || m_scene.selection().isEmpty());
}

void SceneViewModel::applyItems(const QStringList &items)
{
    QList<ObjectId> objects;
    QStringList rigs;
    for (const QString &item : items) {
        if (item.startsWith(QLatin1String("rig:"))) {
            rigs << item.mid(4);
        } else if (item.startsWith(QLatin1String("obj:"))) {
            const ObjectId id(item.mid(4).toULongLong());
            if (m_scene.contains(id) && !m_hiddenObjects.contains(id))
                objects << id;
        }
    }
    m_rigActive = !items.isEmpty() && items.last().startsWith(QLatin1String("rig:"));
    const QList<ObjectId> before = m_scene.selection();
    if (m_scene.select(objects) == SceneError::None)
        m_scene.takeChanges();
    m_view->rigs()->setSelectedRigs(rigs);
    selectionUpdated(before);
    emit selectedItemsChanged();
}

void SceneViewModel::clickItem(const QString &item, const QString &mode, const QStringList &order)
{
    const bool known = item.startsWith(QLatin1String("rig:"))
                           ? m_view->rigs()->find(item.mid(4)) != nullptr
                           : item.startsWith(QLatin1String("obj:")) && m_scene.contains(ObjectId(item.mid(4).toULongLong()));
    if (!known)
        return;
    m_keys->clearSelection(); // as After Effects does: Delete then deletes the layers
    QStringList items = selectedItems();
    const bool range = mode == QLatin1String("range") || mode == QLatin1String("rangeAdd");
    const QString anchor = order.contains(m_itemAnchor) ? m_itemAnchor
                           : !items.isEmpty() && order.contains(items.last()) ? items.last() : QString();
    const qsizetype a = order.indexOf(anchor), b = order.indexOf(item);
    if (range && !anchor.isEmpty() && b >= 0) {
        if (mode == QLatin1String("range"))
            items.clear();
        for (qsizetype i = std::min(a, b); i <= std::max(a, b); ++i)
            if (!items.contains(order[i]))
                items << order[i];
        items.removeAll(item);
        items << item;
        m_itemAnchor = anchor;
    } else {
        if (mode == QLatin1String("toggle") && items.contains(item)) {
            items.removeAll(item);
        } else {
            if (mode != QLatin1String("toggle") && mode != QLatin1String("rangeAdd"))
                items.clear();
            items << item;
        }
        m_itemAnchor = item;
    }
    if (item.startsWith(QLatin1String("obj:")))
        m_selectAnchor = ObjectId(item.mid(4).toULongLong());
    applyItems(items);
}

void SceneViewModel::clearSelection()
{
    m_keys->clearSelection();
    m_itemAnchor.clear();
    applyItems({});
}

bool SceneViewModel::anySelection() const
{
    return !m_scene.selection().isEmpty() || !m_view->rigs()->selectedRigs().isEmpty();
}

void SceneViewModel::rigSelected()
{
    m_itemAnchor = QStringLiteral("rig:") + m_view->rigs()->selectedRig();
    m_rigActive = true;
    const QList<ObjectId> before = m_scene.selection();
    if (!before.isEmpty() && m_scene.select(QList<ObjectId>{}) == SceneError::None) {
        m_scene.takeChanges();
        selectionUpdated(before);
    }
    emit selectedItemsChanged();
}

void SceneViewModel::selectAll()
{
    QList<ObjectId> visible;
    for (const ObjectId id : m_scene.depthFirstOrder()) {
        if (!m_hiddenObjects.contains(id))
            visible.append(id);
    }
    selectObjects(visible, Replace);
}

void SceneViewModel::selectObjects(const QList<ObjectId> &ids, SelectMode mode)
{
    // Selecting layers on their own deselects the rigs.
    const bool rigsToo = mode == Replace && !m_view->rigs()->selectedRigs().isEmpty();
    m_rigActive = false;
    if (!ids.isEmpty())
        m_itemAnchor = objectItem(ids.last());
    if (rigsToo)
        m_view->rigs()->setSelectedRigs({});
    const QList<ObjectId> before = m_scene.selection();
    scene::SelectionMode m = scene::SelectionMode::Replace;
    switch (mode) {
    case Toggle: m = scene::SelectionMode::Toggle; break;
    case Add:
    case Range: m = scene::SelectionMode::Add; break;
    case Replace: break;
    }
    if (ids.isEmpty() && mode != Replace)
        return;
    if (m_scene.select(ids, m) != SceneError::None)
        return;
    m_scene.takeChanges();
    selectionUpdated(before);
}

void SceneViewModel::selectionUpdated(const QList<ObjectId> &before)
{
    const QList<ObjectId> after = m_scene.selection();
    if (before == after)
        return;
    m_tree->selectionChanged(QSet<ObjectId>(before.begin(), before.end()), QSet<ObjectId>(after.begin(), after.end()));
    rebuildDrawing();
    emit selectionChanged();
    rebuildInspector();
}

void SceneViewModel::pick(const QVector3D &rayOrigin, const QVector3D &rayPoint)
{
    const Vec3 o{rayOrigin.x(), rayOrigin.y(), rayOrigin.z()};
    const Vec3 p{rayPoint.x(), rayPoint.y(), rayPoint.z()};
    const viewport::PickHit hit = viewport::pickObject(m_scene, {o, p - o}, drawOptions());
    select(hit.id.isValid() ? static_cast<qint64>(hit.id.value) : 0);
}

viewport::DrawOptions SceneViewModel::drawOptions() const
{
    viewport::DrawOptions options;
    const QList<ObjectId> &sel = m_scene.selection();
    options.selected = QSet<ObjectId>(sel.begin(), sel.end());
    options.hidden = m_hiddenObjects;
    if (!m_show2DLayers) {
        for (const ObjectId id : m_scene.depthFirstOrder()) {
            const SceneObject *o = m_scene.object(id);
            if (o && !o->is3D && (o->type == ObjectType::Layer || o->type == ObjectType::Null))
                options.hidden.insert(id);
        }
    }
    options.active = sel.isEmpty() ? ObjectId{} : sel.last();
    options.activeCamera = m_activeCamera;
    options.parentLinks = m_parentLinks;
    if (m_assets && m_assets->textured()) {
        options.textured = m_assets->texturedObjects();
        options.shownModels = m_assets->shownModels();
    }
    if (m_solids)
        options.shownModels += m_solids->shownObjects();
    return options;
}

void SceneViewModel::stampTextures()
{
    // Runs on every rebuild, also while scrubbing in Cards mode: one key for
    // the comp, then only lookups.
    const QString comp = m_assets->compKey();
    for (auto it = m_objectForLayer.cbegin(); it != m_objectForLayer.cend(); ++it) {
        const scene::SceneObject *o = m_scene.object(it.value());
        const auto *d = o ? std::get_if<scene::LayerData>(&o->data) : nullptr;
        if (!d)
            continue;
        const std::optional<scene::LayerTexture> t = m_assets->cache().entry(comp, it.key());
        const scene::LayerTexture want = t.value_or(scene::LayerTexture{});
        if (d->texture == want)
            continue;
        scene::LayerData next = *d;
        next.texture = want;
        m_scene.setData(it.value(), next);
    }
}

double SceneViewModel::layerOpacity(qint64 objectId) const
{
    const auto it = m_layerIndex.constFind(scene::ObjectId{static_cast<quint64>(objectId)});
    if (it == m_layerIndex.constEnd() || *it < 0 || *it >= m_snapshot.layers.size())
        return 1.0;
    const sync::AeProperty &p = m_snapshot.layers[*it].opacity;
    return p.present && !p.value.isEmpty() ? std::clamp(p.value[0] / 100.0, 0.0, 1.0) : 1.0;
}

void SceneViewModel::setTextureCache(const QString &directory)
{
    m_assets->setCacheDirectory(directory);
}

void SceneViewModel::refreshAll()
{
    m_refreshTexturesAfterRead = m_assets->textured();
    readActiveComp();
    if (!reading())
        m_refreshTexturesAfterRead = false;
}

const AeLayer *SceneViewModel::layerOfObject(qint64 objectId) const
{
    return objectId > 0 ? layerFor(ObjectId{static_cast<quint64>(objectId)}) : nullptr;
}

QString SceneViewModel::editOwnLayers(const std::function<QString(sync::AeEditSession &, qint64 &)> &edit,
                                      const QString &mergeKey)
{
    return editNative([&](sync::AeEditSession &s, sync::NativeRigWrite &w) { return edit(s, *w.nextId); }, mergeKey);
}

void SceneViewModel::selectLayers(const QList<qint64> &layerIds)
{
    int mode = Replace;
    for (const qint64 layer : layerIds)
        if (const ObjectId id = m_objectForLayer.value(layer); id.isValid())
            selectObject(static_cast<qint64>(id.value), std::exchange(mode, Toggle));
}

QString SceneViewModel::importModel(const QUrl &file)
{
    const QString path = file.isLocalFile() ? QDir::cleanPath(file.toLocalFile()) : QString();
    if (path.isEmpty() || !QFileInfo(path).isFile())
        return tr("choose a model file on this computer");
    if (!assets::isSupportedModelFile(path))
        return tr("%1 is not a supported model (%2)").arg(QFileInfo(path).fileName(), assets::modelFileFilter());
    QString name = QFileInfo(path).completeBaseName();
    if (name.isEmpty())
        name = tr("Model");
    qint64 created = 0;
    const QString why = editNative([&](sync::AeEditSession &s, sync::NativeRigWrite &w) -> QString {
        const qint64 id = (*w.nextId)--;
        if (const QString e = s.createNativeLayer(sync::AeNewLayerKind::Null, name, id, true,
                                                  {QLatin1String(assets::kModelTag) + QDir::toNativeSeparators(path)});
            !e.isEmpty())
            return e;
        created = id;
        return {};
    });
    if (!why.isEmpty())
        return why;
    qCInfo(lcScene, "model layer %lld shows %s", static_cast<long long>(created), qUtf8Printable(path));
    if (const ObjectId id = m_objectForLayer.value(created); id.isValid())
        select(static_cast<qint64>(id.value));
    return {};
}

void SceneViewModel::setParentLinks(bool on)
{
    if (m_parentLinks == on)
        return;
    m_parentLinks = on;
    rebuildDrawing();
    emit parentLinksChanged();
}

void SceneViewModel::setShow2DLayers(bool on)
{
    if (m_show2DLayers == on)
        return;
    m_show2DLayers = on;
    if (m_assets)
        m_assets->flatLayersToggled();
    rebuildDrawing();
    emit show2DLayersChanged();
}

bool SceneViewModel::isOutsideItsSpan(ObjectId id) const
{
    const AeLayer *l = layerFor(id);
    return l && !l->spans(m_sampleTime);
}

QSet<ObjectId> SceneViewModel::objectsOutsideTheirSpan() const
{
    QSet<ObjectId> out;
    for (auto it = m_layerIndex.cbegin(); it != m_layerIndex.cend(); ++it) {
        if (!m_snapshot.layers[it.value()].spans(m_sampleTime))
            out.insert(it.key());
    }
    return out;
}

void SceneViewModel::rebuildDrawing()
{
    m_drawing = viewport::drawScene(m_scene, drawOptions());
    emit drawingChanged();
}

bool SceneViewModel::selectionBounds(Vec3 *min, Vec3 *max) const
{
    viewport::DrawOptions options;
    options.hidden = drawOptions().hidden; // frames what is shown
    const QList<ObjectId> &sel = m_scene.selection();
    bool any = false;
    Vec3 lo, hi;
    const auto include = [&](const Vec3 &p) {
        if (!any) {
            lo = hi = p;
            any = true;
            return;
        }
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    };
    const QList<ObjectId> ids = sel.isEmpty() ? m_scene.depthFirstOrder() : sel;
    for (const ObjectId id : ids) {
        const SceneObject *o = m_scene.object(id);
        const auto world = m_scene.worldMatrix(id);
        if (!o || !world)
            continue;
        const viewport::ObjectShape shape = viewport::objectShape(m_scene, *o, options);
        include(world->translationPart());
        for (const Vec3 &p : shape.segments)
            include(world->mapPoint(p));
        if (shape.hasQuad)
            for (const Vec3 &p : shape.quad)
                include(world->mapPoint(p));
    }
    if (sel.isEmpty()) { // everything: include the comp frame
        const SceneSettings &s = m_scene.settings();
        include({-s.width * s.pixelAspect * 0.5, -s.height * 0.5, 0});
        include({s.width * s.pixelAspect * 0.5, s.height * 0.5, 0});
    }
    if (!any)
        return false;
    *min = lo;
    *max = hi;
    return true;
}

ObjectId SceneViewModel::cameraToLookThrough() const
{
    for (const ObjectId id : m_scene.selection()) {
        const SceneObject *o = m_scene.object(id);
        if (o && o->type == ObjectType::Camera)
            return id;
    }
    return m_activeCamera;
}

const AeLayer *SceneViewModel::layerFor(ObjectId id) const
{
    const auto it = m_layerIndex.constFind(id);
    return it == m_layerIndex.cend() ? nullptr : &m_snapshot.layers[*it];
}

// --- Inspector ------------------------------------------------------------------

void SceneViewModel::rebuildInspector()
{
    m_inspectorSections.clear();
    const SceneSettings &s = m_scene.settings();
    const double fps = s.frameRate;
    const ObjectId selected(static_cast<quint64>(selectedId()));
    const SceneObject *o = m_scene.object(selected);

    if (!m_hasScene) {
        m_inspectorTitle.clear();
        m_inspectorSubtitle.clear();
        emit inspectorChanged();
        return;
    }
    if (m_scene.selection().size() > 1) {
        rebuildMultiInspector();
        return;
    }

    if (!o) {
        // The composition.
        const sync::AeComp &c = m_snapshot.comp;
        m_inspectorTitle = s.name;
        m_inspectorSubtitle = QStringLiteral("Composition, read at %1").arg(timecode(m_sampleTime, fps));
        QVariantList comp;
        comp << row(QStringLiteral("Size"), QStringLiteral("%1 \u00d7 %2 px").arg(s.width).arg(s.height));
        comp << row(QStringLiteral("Pixel aspect"),
                    s.pixelAspect == 1.0 ? QStringLiteral("1 (square)") : number(s.pixelAspect, 4));
        comp << row(QStringLiteral("Frame rate"), number(fps, 3) + QStringLiteral(" fps"));
        comp << row(QStringLiteral("Duration"), timecode(s.duration, fps));
        comp << row(QStringLiteral("Start"), timecode(c.displayStartTime, fps));
        comp << row(QStringLiteral("Current time"), timecode(m_sampleTime, fps), {},
                    QStringLiteral("muted"));
        comp << row(QStringLiteral("Layers"), QString::number(m_snapshot.layers.size()));
        const QJsonArray bg = c.record.value(QStringLiteral("backgroundColor")).toArray();
        if (bg.size() >= 3)
            comp << row(QStringLiteral("Background"),
                        colorHex({bg[0].toDouble(), bg[1].toDouble(), bg[2].toDouble()}));
        comp << row(QStringLiteral("AE item id"), QString::number(c.id), {}, QStringLiteral("muted"));
        m_inspectorSections << section(QStringLiteral("Composition"), comp);

        QVariantList cam;
        if (const SceneObject *active = m_scene.object(m_activeCamera)) {
            const auto *d = std::get_if<CameraData>(&active->data);
            cam << row(QStringLiteral("Active camera"), active->name,
                       {QStringLiteral("derived")});
            if (d) {
                cam << row(QStringLiteral("Zoom"), number(d->zoom) + QStringLiteral(" px"));
                cam << row(QStringLiteral("Angle of view"),
                           number(camera::zoomToHorizontalFovDegrees(d->zoom, s.compFrame())) +
                               QStringLiteral("\u00b0"));
            }
        } else {
            cam << row(QStringLiteral("Active camera"), QStringLiteral("None: AE's default camera"));
        }
        cam << row(QStringLiteral("Default zoom"), number(defaultCameraDistance()) + QStringLiteral(" px"), {},
                   QStringLiteral("muted"));
        m_inspectorSections << section(QStringLiteral("Camera"), cam);

        QVariantList check;
        int checked = 0, mismatched = 0;
        for (const sync::AeMatrixCheck &m : m_matrixChecks) {
            checked += m.checked ? 1 : 0;
            mismatched += m.checked && !m.matches ? 1 : 0;
        }
        check << row(QStringLiteral("Placement"),
                     mismatched == 0 ? QStringLiteral("%1 of %1 layers match AE").arg(checked)
                                     : QStringLiteral("%1 of %2 layers differ from AE").arg(mismatched).arg(checked),
                     {}, mismatched == 0 ? QStringLiteral("good") : QStringLiteral("warning"));
        m_inspectorSections << section(QStringLiteral("Accuracy"), check);

        QVariantList notes;
        for (const sync::AeImportIssue &i : m_issues) {
            notes << row(QString(), i.message, {},
                         i.severity == sync::AeImportIssue::Severity::Warning ? QStringLiteral("warning")
                                                                               : QStringLiteral("muted"));
        }
        if (!notes.isEmpty())
            m_inspectorSections << section(QStringLiteral("Notes"), notes);
        emit inspectorChanged();
        return;
    }

    const AeLayer *l = layerFor(o->id);
    m_inspectorTitle = o->name;
    QString kind;
    switch (o->type) {
    case ObjectType::Camera: {
        const auto *d = std::get_if<CameraData>(&o->data);
        kind = d && d->twoNode ? QStringLiteral("Camera, two-node") : QStringLiteral("Camera, one-node");
        break;
    }
    case ObjectType::Light: {
        const auto *d = std::get_if<LightData>(&o->data);
        kind = QStringLiteral("%1 light").arg(d ? lightTypeName(d->type) : QString());
        kind[0] = kind[0].toUpper();
        break;
    }
    case ObjectType::Null: kind = QStringLiteral("Null"); break;
    case ObjectType::Model: kind = QStringLiteral("3D model"); break;
    case ObjectType::Layer: kind = o->is3D ? QStringLiteral("3D layer") : QStringLiteral("2D layer"); break;
    }
    m_inspectorSubtitle = l ? QStringLiteral("Layer %1, %2").arg(l->index + 1).arg(kind) : kind;
    if (!l) {
        emit inspectorChanged();
        return;
    }
    const bool cameraOrLight = l->isCamera() || l->isLight();
    const bool flat = !l->is3D && !cameraOrLight;

    const qint64 objectId = static_cast<qint64>(o->id.value);
    QVariantList layer;
    {
        QVariantMap r = row(QStringLiteral("Name"), l->displayName());
        const QString why = m_edits.whyNotEditableLayer(l->id);
        r.insert(QStringLiteral("kind"), QStringLiteral("name"));
        r.insert(QStringLiteral("action"), QStringLiteral("name"));
        r.insert(QStringLiteral("objectId"), objectId);
        r.insert(QStringLiteral("objectIds"), QVariantList{objectId});
        r.insert(QStringLiteral("editable"), why.isEmpty() && !committing());
        r.insert(QStringLiteral("reason"), why);
        r.insert(QStringLiteral("edited"), m_edits.isSettingEdited(l->id, sync::AeLayerSetting::Name));
        r.insert(QStringLiteral("conflict"), m_edits.isSettingConflicted(l->id, sync::AeLayerSetting::Name));
        for (const AeLayer &b : m_edits.base().layers)
            if (b.id == l->id)
                r.insert(QStringLiteral("baseName"), b.displayName());
        layer << r;
    }
    {
        QVariantMap r = row(QStringLiteral("AE layer"), QStringLiteral("%1 (id %2)").arg(l->index + 1).arg(l->id));
        if (m_edits.isSettingEdited(l->id, sync::AeLayerSetting::Order) || m_edits.isOrderEdited()) {
            for (const AeLayer &b : m_edits.base().layers)
                if (b.id == l->id && b.index != l->index)
                    r.insert(QStringLiteral("value"),
                             QStringLiteral("%1 (id %2), %3 in After Effects").arg(l->index + 1).arg(l->id).arg(b.index + 1));
        }
        r.insert(QStringLiteral("edited"), m_edits.isSettingEdited(l->id, sync::AeLayerSetting::Order));
        layer << r;
    }
    if (!l->name.isEmpty() && !l->sourceName.isEmpty() && l->name != l->sourceName)
        layer << row(QStringLiteral("Source name"), l->sourceName, {}, QStringLiteral("muted"));
    layer << parentRow(*l, *o);
    layer << switchRow(*l, objectId, sync::AeLayerSwitch::Video);
    layer << switchRow(*l, objectId, sync::AeLayerSwitch::Locked);
    if (!cameraOrLight)
        layer << row(QStringLiteral("3D layer"), l->is3D ? QStringLiteral("Yes") : QStringLiteral("No"));
    // An image made 3D is held as a null until it is committed: not said here.
    const auto solid = l->isNative() ? assets::extrusionFromTags(l->flags) : std::nullopt;
    QStringList flagBadges;
    for (const char *f : {"null", "adjustment", "guide", "shy", "solo", "autoOrientAlongPath", "lookAtCamera",
                          "timeRemapping", "motionBlur", "environment"}) {
        if (l->flags.contains(QLatin1String(f)) && !(solid && QLatin1String(f) == QLatin1String("null")))
            flagBadges << QString::fromLatin1(f);
    }
    if (!flagBadges.isEmpty())
        layer << row(QStringLiteral("Switches"), QString(), flagBadges);
    layer << row(QStringLiteral("In / out"), QStringLiteral("%1 \u2192 %2")
                                                 .arg(timecode(l->inPoint, fps), timecode(l->inPoint + l->duration, fps)));
    if (solid) {
        layer << row(QStringLiteral("Source"), solid->image, {QStringLiteral("image")});
    } else if (l->source) {
        QString src = l->source->name;
        if (l->source->width > 0)
            src += QStringLiteral(" (%1 \u00d7 %2)").arg(l->source->width).arg(l->source->height);
        layer << row(QStringLiteral("Source"), src,
                     l->source->missing ? QStringList{QStringLiteral("missing")} : QStringList{l->source->kind});
    }
    // Textured view: the snapshot, the model file, AE's extrusion.
    if (const auto *d = std::get_if<scene::LayerData>(&o->data)) {
        if (d->extrusionDepth > 0)
            layer << row(QStringLiteral("Extrusion"),
                         QStringLiteral("%1 px in After Effects; shown flat in SpatialAe").arg(number(d->extrusionDepth, 1)),
                         {QStringLiteral("extruded")}, QStringLiteral("muted"));
        if (!d->texture.isEmpty())
            layer << row(QStringLiteral("Snapshot"),
                         QStringLiteral("%1 \u00d7 %2, %3")
                             .arg(d->texture.pixelWidth)
                             .arg(d->texture.pixelHeight)
                             .arg(QDateTime::fromString(d->texture.takenAt, Qt::ISODate)
                                      .toString(QStringLiteral("d MMM HH:mm"))),
                         {}, QStringLiteral("muted"));
    } else if (const auto *m = std::get_if<scene::ModelData>(&o->data); m && !m->assetPath.isEmpty()) {
        layer << row(QStringLiteral("Model file"), QFileInfo(m->assetPath).fileName(),
                     {QFileInfo(m->assetPath).suffix().toLower()});
        const math::Vec3 size = m->box.size();
        layer << row(QStringLiteral("Size at 100 %"), QStringLiteral("%1 \u00d7 %2 \u00d7 %3 px")
                                                          .arg(size.x, 0, 'f', 0)
                                                          .arg(size.y, 0, 'f', 0)
                                                          .arg(size.z, 0, 'f', 0));
        if (l->id > 0)
            layer << row(QString(), assets::isGltfFile(m->assetPath)
                                        ? QStringLiteral("After Effects' size when Object Scale in its Model Settings is "
                                                         "1. After Effects does not tell plug-ins that setting.")
                                        : QStringLiteral("Fitted: not After Effects' size for this file type."),
                         {}, QStringLiteral("muted"));
        if (l->id < 0)
            layer << row(QString(), QStringLiteral("A SpatialAe model layer: shown in the Textured view; it stays in "
                                                   "SpatialAe (Commit does not send it to After Effects)."),
                         {}, QStringLiteral("muted"));
        if (const QString why = m_assets->layerInfo(objectId).value(QStringLiteral("modelProblem")).toString();
            !why.isEmpty())
            layer << row(QStringLiteral("Problem"), why, {}, QStringLiteral("warning"));
    }
    m_inspectorSections << section(QStringLiteral("Layer"), layer);

    QVariantList t = transformRows(*l, objectId);
    t << propertyRows(*l, objectId, AeEditProperty::Opacity);
    m_inspectorSections << section(QStringLiteral("Transform at %1").arg(timecode(m_sampleTime, fps)), t);
    const QVariantList keys = keyframeRows(*l, objectId);
    if (!keys.isEmpty())
        m_inspectorSections << section(QStringLiteral("Keyframes"), keys);

    if (l->isCamera()) {
        QVariantList c;
        c << row(QStringLiteral("Type"), l->lookAtPointOfInterest ? QStringLiteral("Two-node") : QStringLiteral("One-node"),
                 l->cameraType == QLatin1String("orthographic") ? QStringList{QStringLiteral("orthographic")}
                                                                 : QStringList{});
        c << propertyRows(*l, objectId, AeEditProperty::Zoom);
        if (const auto *d = std::get_if<CameraData>(&o->data))
            c << row(QStringLiteral("Angle of view"),
                     number(camera::zoomToHorizontalFovDegrees(d->zoom, s.compFrame())) + QStringLiteral("\u00b0"), {},
                     QStringLiteral("muted"));
        for (const AeEditProperty prop : {AeEditProperty::DepthOfField, AeEditProperty::FocusDistance,
                                          AeEditProperty::Aperture, AeEditProperty::BlurLevel})
            c << propertyRows(*l, objectId, prop);
        c << row(QStringLiteral("Active"), o->id == m_activeCamera ? QStringLiteral("Yes (renders the comp)")
                                                                   : QStringLiteral("No"),
                 o->id == m_activeCamera ? QStringList{m_activeCameraFromAe ? QStringLiteral("from AE (CEP)")
                                                                            : QStringLiteral("derived")}
                                         : QStringList{});
        m_inspectorSections << section(QStringLiteral("Camera options"), c);
    } else if (l->isLight()) {
        QVariantList c;
        QString type = l->lightType;
        if (!type.isEmpty())
            type[0] = type[0].toUpper();
        c << row(QStringLiteral("Light type"), type);
        for (const AeEditProperty prop : sync::kAeLightProperties)
            c << propertyRows(*l, objectId, prop);
        m_inspectorSections << section(QStringLiteral("Light options"), c);
    }

    QVariantList spatial;
    if (const auto world = m_scene.worldMatrix(o->id))
        spatial << row(QStringLiteral("World position"), vec(world->translationPart()), {}, QStringLiteral("muted"));
    const sync::AeMatrixCheck check = m_matrixChecks.value(o->id);
    if (check.checked) {
        spatial << row(QStringLiteral("Placement"),
                   check.matches ? QStringLiteral("Matches AE")
                                 : QStringLiteral("Off by up to %1 px").arg(number(check.positionError, 3)),
                   {}, check.matches ? QStringLiteral("good") : QStringLiteral("warning"));
        if (!check.matches && !check.likelyCause.isEmpty())
            spatial << row(QStringLiteral("Likely cause"), check.likelyCause, {}, QStringLiteral("warning"));
    } else {
        spatial << row(QStringLiteral("Placement"), QStringLiteral("Not checked (AE sent no matrix)"), {},
                   QStringLiteral("muted"));
    }
    if (flat && o->visible)
        spatial << row(QStringLiteral("Viewport"),
                   QStringLiteral("Drawn on the comp plane: AE composites 2D layers flat over the 3D scene"), {},
                   QStringLiteral("muted"));
    else if (!o->visible)
        spatial << row(QStringLiteral("Viewport"), QStringLiteral("Not drawn: video switch is off"), {},
                   QStringLiteral("muted"));
    m_inspectorSections << section(QStringLiteral("SpatialAe"), spatial);

    // What AE reported that SpatialAe does not model yet: kept, listed here.
    QVariantList kept;
    const QJsonObject &rec = o->sync.preservedHostData;
    const int effects = rec.value(QStringLiteral("effectCount")).toInt();
    const int masks = rec.value(QStringLiteral("maskCount")).toInt();
    if (effects > 0)
        kept << row(QStringLiteral("Effects"), QString::number(effects), {}, QStringLiteral("muted"));
    if (masks > 0)
        kept << row(QStringLiteral("Masks"), QString::number(masks), {}, QStringLiteral("muted"));
    const QJsonObject transfer = rec.value(QStringLiteral("transferMode")).toObject();
    if (!transfer.isEmpty())
        kept << row(QStringLiteral("Blending mode"), QStringLiteral("AE code %1").arg(transfer.value(QStringLiteral("mode")).toInt()), {},
                    QStringLiteral("muted"));
    kept << row(QStringLiteral("AE record"), QStringLiteral("%1 fields kept unchanged").arg(rec.size()), {},
                QStringLiteral("muted"));
    m_inspectorSections << section(QStringLiteral("Preserved from AE"), kept);

    QVariantList notes;
    for (const sync::AeImportIssue &i : m_issues) {
        if (i.layerId == l->id)
            notes << row(QString(), i.message, {},
                         i.severity == sync::AeImportIssue::Severity::Warning ? QStringLiteral("warning")
                                                                               : QStringLiteral("muted"));
    }
    if (!notes.isEmpty())
        m_inspectorSections << section(QStringLiteral("Notes"), notes);
    emit inspectorChanged();
}

namespace {

// The key a row is matched on across layers (multi-selection).
QString rowKey(const QVariantMap &r)
{
    return r.value(QStringLiteral("kind")).toString() + QLatin1Char('|') + r.value(QStringLiteral("action")).toString() +
           QLatin1Char('|') + r.value(QStringLiteral("property")).toString() + QLatin1Char('|') +
           QString::number(r.value(QStringLiteral("dimension")).toInt());
}

QString rowKind(AeEditProperty prop)
{
    using P = AeEditProperty;
    return prop == P::DepthOfField || prop == P::CastsShadows ? QStringLiteral("toggle")
           : prop == P::Color                                 ? QStringLiteral("color")
                                                              : QStringLiteral("values");
}

bool sameNumber(double a, double b)
{
    return std::fabs(a - b) <= 1e-9 * std::max({1.0, std::fabs(a), std::fabs(b)});
}

// Parent and switch rows shown for every selected layer: the first layer's
// rows that every other layer has too, with values that differ shown as
// mixed (properties: SceneViewModel::mergedPropertyRows).
QVariantList mergeRows(const QList<QVariantList> &perLayer)
{
    QVariantList out;
    if (perLayer.isEmpty())
        return out;
    QList<QHash<QString, QVariantMap>> byKey;
    for (const QVariantList &rows : perLayer) {
        QHash<QString, QVariantMap> h;
        for (const QVariant &v : rows)
            h.insert(rowKey(v.toMap()), v.toMap());
        byKey << h;
    }
    for (const QVariant &v : perLayer.front()) {
        QVariantMap r = v.toMap();
        const QString key = rowKey(r);
        const QString kind = r.value(QStringLiteral("kind")).toString();
        if (kind.isEmpty())
            continue;
        bool everywhere = true;
        for (const auto &h : byKey)
            everywhere = everywhere && h.contains(key);
        if (!everywhere)
            continue;
        QVariantList ids;
        bool editable = true, edited = false, conflict = false, mixed = false, checked = true, keyed = false;
        QString reason;
        for (const auto &h : byKey) {
            const QVariantMap o = h.value(key);
            ids << o.value(QStringLiteral("objectIds")).toList();
            editable = editable && o.value(QStringLiteral("editable")).toBool();
            if (reason.isEmpty() && !o.value(QStringLiteral("editable")).toBool())
                reason = o.value(QStringLiteral("reason")).toString();
            edited = edited || o.value(QStringLiteral("edited")).toBool();
            conflict = conflict || o.value(QStringLiteral("conflict")).toBool();
            keyed = keyed || o.value(QStringLiteral("keyed")).toBool();
            checked = checked && o.value(QStringLiteral("checked")).toBool();
            mixed = mixed || o.value(QStringLiteral("checked")) != r.value(QStringLiteral("checked")) ||
                    o.value(QStringLiteral("parentObjectId")) != r.value(QStringLiteral("parentObjectId"));
        }
        r.insert(QStringLiteral("objectIds"), ids);
        r.insert(QStringLiteral("objectId"), qint64(0));
        r.insert(QStringLiteral("numbers"), QVariantList{});
        r.insert(QStringLiteral("editable"), editable);
        r.insert(QStringLiteral("reason"), reason);
        r.insert(QStringLiteral("edited"), edited);
        r.insert(QStringLiteral("conflict"), conflict);
        r.insert(QStringLiteral("mixed"), mixed);
        r.insert(QStringLiteral("checked"), checked);
        r.insert(QStringLiteral("keyed"), keyed);
        r.insert(QStringLiteral("keyHere"), false);
        r.insert(QStringLiteral("canKey"), false); // keyframes: one layer at a time
        r.insert(QStringLiteral("badges"), keyed ? QStringList{QStringLiteral("keyframes")} : QStringList{});
        if (mixed)
            r.insert(QStringLiteral("value"), QStringLiteral("Mixed"));
        if (kind == QLatin1String("parent")) {
            r.remove(QStringLiteral("baseParent"));
            if (mixed)
                r.insert(QStringLiteral("parentObjectId"), qint64(-1));
        }
        out << r;
    }
    return out;
}

} // namespace

void SceneViewModel::rebuildMultiInspector()
{
    QList<const SceneObject *> objects;
    QList<const AeLayer *> layers;
    for (const ObjectId id : m_scene.selection()) {
        const SceneObject *o = m_scene.object(id);
        const AeLayer *l = o ? layerFor(id) : nullptr;
        if (o && l) {
            objects << o;
            layers << l;
        }
    }
    // The active object (selected last) leads: its rows decide the order.
    std::reverse(objects.begin(), objects.end());
    std::reverse(layers.begin(), layers.end());
    int cameras = 0, lights = 0;
    for (const AeLayer *l : std::as_const(layers)) {
        cameras += l->isCamera() ? 1 : 0;
        lights += l->isLight() ? 1 : 0;
    }
    const int n = static_cast<int>(layers.size());
    m_inspectorTitle = QStringLiteral("%1 layers").arg(n);
    QStringList kinds;
    if (cameras)
        kinds << (cameras == 1 ? QStringLiteral("1 camera") : QStringLiteral("%1 cameras").arg(cameras));
    if (lights)
        kinds << (lights == 1 ? QStringLiteral("1 light") : QStringLiteral("%1 lights").arg(lights));
    if (n - cameras - lights > 0)
        kinds << QStringLiteral("%1 other").arg(n - cameras - lights);
    m_inspectorSubtitle = kinds.join(QStringLiteral(", ")) +
                          QStringLiteral(" · editing changes all of them; mixed values show —");

    QList<QVariantList> settings;
    for (qsizetype i = 0; i < layers.size(); ++i) {
        const AeLayer &l = *layers[i];
        const qint64 id = static_cast<qint64>(objects[i]->id.value);
        settings << QVariantList{parentRow(l, *objects[i]), switchRow(l, id, sync::AeLayerSwitch::Video),
                                 switchRow(l, id, sync::AeLayerSwitch::Locked)};
    }
    m_inspectorSections << section(QStringLiteral("Layers"), mergeRows(settings));
    const QVariantList t = mergedPropertyRows(layers, objects, sync::kAeTransformProperties) +
                           mergedPropertyRows(layers, objects, std::array{AeEditProperty::Opacity});
    if (!t.isEmpty())
        m_inspectorSections << section(QStringLiteral("Transform at %1").arg(timecode(m_sampleTime, m_scene.settings().frameRate)), t);
    if (cameras == n)
        m_inspectorSections << section(QStringLiteral("Camera options"), mergedPropertyRows(layers, objects, sync::kAeCameraProperties));
    if (lights == n)
        m_inspectorSections << section(QStringLiteral("Light options"), mergedPropertyRows(layers, objects, sync::kAeLightProperties));
    emit inspectorChanged();
}

QVariantList SceneViewModel::mergedPropertyRows(const QList<const AeLayer *> &layers,
                                                const QList<const SceneObject *> &objects,
                                                std::span<const AeEditProperty> props) const
{
    QVariantList out;
    if (layers.isEmpty())
        return out;
    QVariantList ids;
    ids.reserve(objects.size());
    for (const SceneObject *o : objects)
        ids << static_cast<qint64>(o->id.value);
    for (const AeEditProperty prop : props) {
        // Only the rows shown are formatted; the other layers are compared.
        const QList<PropertyState> lead = propertyStates(*layers.front(), prop);
        if (lead.isEmpty())
            continue;
        QList<PropertyState> merged = lead;
        QList<bool> mixed(lead.size(), false), keyed;
        for (const PropertyState &s : lead)
            keyed << (s.keys > 0);
        bool everywhere = true;
        const QString kind = rowKind(prop);
        const bool toggle = kind == QLatin1String("toggle"), color = kind == QLatin1String("color");
        const auto on = [](const PropertyState &s) { return !s.values.isEmpty() && s.values[0] > 0.5; };
        for (qsizetype n = 1; n < layers.size() && everywhere; ++n) {
            const QList<PropertyState> other = propertyStates(*layers[n], prop);
            // A separated Position has other rows than one that is not.
            everywhere = other.size() == lead.size() && other.front().dimension == lead.front().dimension;
            for (qsizetype i = 0; i < other.size() && everywhere; ++i) {
                PropertyState &m = merged[i];
                const PropertyState &s = other[i];
                for (qsizetype k = 0; k < m.values.size(); ++k)
                    if (k >= s.values.size() || !sameNumber(m.values[k], s.values[k]))
                        m.values[k] = qQNaN();
                mixed[i] = mixed[i] || (toggle  ? on(s) != on(lead[i])
                                        : color ? colorHex(s.values) != colorHex(lead[i].values)
                                                : std::any_of(m.values.cbegin(), m.values.cend(),
                                                              [](double v) { return std::isnan(v); }));
                if (m.why.isEmpty())
                    m.why = s.why;
                m.edited = m.edited || s.edited;
                m.conflict = m.conflict || s.conflict;
                keyed[i] = keyed[i] || s.keys > 0;
            }
        }
        if (!everywhere)
            continue;
        const QVariantList rows = propertyRows(*layers.front(), ids.front().toLongLong(), prop);
        for (qsizetype i = 0; i < rows.size(); ++i) {
            QVariantMap r = rows[i].toMap();
            const PropertyState &m = merged[i];
            QVariantList numbers;
            for (const double v : m.values)
                numbers << v;
            r.insert(QStringLiteral("objectIds"), ids);
            r.insert(QStringLiteral("objectId"), qint64(0));
            r.insert(QStringLiteral("numbers"), numbers);
            r.insert(QStringLiteral("editable"), m.why.isEmpty() && !committing());
            r.insert(QStringLiteral("reason"), m.why);
            r.insert(QStringLiteral("edited"), m.edited);
            r.insert(QStringLiteral("conflict"), m.conflict);
            r.insert(QStringLiteral("mixed"), mixed[i]);
            if (toggle && mixed[i])
                r.insert(QStringLiteral("checked"), false);
            r.insert(QStringLiteral("keyed"), keyed[i]);
            r.insert(QStringLiteral("keyHere"), false);
            r.insert(QStringLiteral("canKey"), false); // keyframes: one layer at a time
            r.insert(QStringLiteral("badges"), keyed[i] ? QStringList{QStringLiteral("keyframes")} : QStringList{});
            if (mixed[i])
                r.insert(QStringLiteral("value"), QStringLiteral("Mixed"));
            out << r;
        }
    }
    return out;
}

// The properties SpatialAe edits, as AE shows them, one row per property (or
// per dimension of a separated Position).
QVariantList SceneViewModel::transformRows(const AeLayer &l, qint64 objectId) const
{
    QVariantList rows;
    for (const AeEditProperty prop : sync::kAeTransformProperties)
        rows << propertyRows(l, objectId, prop);
    return rows;
}

QVariantList SceneViewModel::editableRows(const AeLayer &l, qint64 objectId) const
{
    QVariantList rows = transformRows(l, objectId);
    rows << propertyRows(l, objectId, AeEditProperty::Opacity);
    for (const AeEditProperty prop : sync::kAeCameraProperties)
        rows << propertyRows(l, objectId, prop);
    for (const AeEditProperty prop : sync::kAeLightProperties)
        rows << propertyRows(l, objectId, prop);
    return rows;
}

QList<SceneViewModel::PropertyState> SceneViewModel::propertyStates(const AeLayer &l, AeEditProperty prop) const
{
    using P = AeEditProperty;
    const bool cameraOrLight = l.isCamera() || l.isLight();
    const bool flat = !l.is3D && !cameraOrLight;
    const AeProperty &p = sync::aeLayerProperty(l, prop);
    if (!p.present)
        return {};
    if (cameraOrLight && (prop == P::Scale || prop == P::Opacity))
        return {};
    if (flat && (prop == P::Orientation || prop == P::RotationX || prop == P::RotationY))
        return {};
    const std::optional<sync::AeTime> now = m_snapshot.comp.currentTimeExact;
    const bool spatial = prop == P::Position || prop == P::AnchorPoint || prop == P::Scale;
    const int shown = prop == P::Orientation ? 3 : spatial ? (flat ? 2 : 3) : sync::aeEditValueCount(prop, -1);
    QList<PropertyState> states;
    const int dims = p.separated && prop == P::Position ? std::min<int>(shown, 3) : 0;
    for (int d = dims > 0 ? 0 : -1; d < std::max(dims, 0); ++d) {
        const AeTarget target{l.id, prop, d};
        PropertyState s;
        s.dimension = d;
        if (d >= 0)
            s.values = {d < p.value.size() ? p.value[d] : qQNaN()};
        else
            s.values = p.value.mid(0, shown);
        const QList<sync::AeKeyframe> keys = m_edits.keyframes(target);
        s.keys = static_cast<int>(keys.size());
        if (now)
            for (const sync::AeKeyframe &k : keys)
                s.keyHere = s.keyHere || k.t == *now;
        s.why = m_edits.whyNotEditable(target);
        s.whyNoKeys = s.why.isEmpty() ? m_edits.whyNoKeyEdits(target) : s.why;
        if (s.why.isEmpty() && !keys.isEmpty() && !s.whyNoKeys.isEmpty())
            s.why = s.whyNoKeys; // a keyed property is edited through keyframes
        if (s.why.isEmpty() && keys.isEmpty() && p.keys > 0 && !s.whyNoKeys.isEmpty())
            s.why = s.whyNoKeys; // keyed in AE, but the read listed no keys
        s.edited = m_edits.isEdited(target);
        s.conflict = m_edits.isConflicted(target);
        states << s;
    }
    return states;
}

QVariantList SceneViewModel::propertyRows(const AeLayer &l, qint64 objectId, AeEditProperty prop) const
{
    using P = AeEditProperty;
    const AeProperty &p = sync::aeLayerProperty(l, prop);
    const bool angle = prop == P::Orientation || prop == P::RotationX || prop == P::RotationY ||
                       prop == P::RotationZ || prop == P::ConeAngle;
    const QString kind = rowKind(prop);
    QString unit;
    switch (prop) {
    case P::Scale:
    case P::Opacity:
    case P::BlurLevel:
    case P::Intensity:
    case P::ConeFeather:
    case P::ShadowDarkness: unit = QStringLiteral("%"); break;
    case P::Zoom:
    case P::FocusDistance:
    case P::Aperture:
    case P::ShadowDiffusion: unit = QStringLiteral("px"); break;
    default: unit = angle ? QStringLiteral("\u00b0") : QString(); break;
    }
    QVariantList rows;
    for (const PropertyState &s : propertyStates(l, prop)) {
        const int d = s.dimension;
        const AeTarget target{l.id, prop, d};
        const QList<double> &v = s.values;
        QVariantList numbers;
        for (const double x : v)
            numbers << x;
        QStringList badges;
        const int readKeys = d >= 0 ? (d < p.dimensions.size() ? p.dimensions[d].keys : 0) : p.keys;
        if (s.keys > 0 || readKeys > 0) {
            const int n = s.keys == 0 ? readKeys : s.keys;
            badges << (n == 1 ? QStringLiteral("1 key") : QStringLiteral("%1 keys").arg(n));
        }
        const bool hasExpression = d >= 0 && d < p.dimensions.size() ? p.dimensions[d].hasExpression : p.hasExpression;
        const bool expressionOn = d >= 0 && d < p.dimensions.size() ? p.dimensions[d].expressionEnabled
                                                                    : p.expressionEnabled;
        if (hasExpression)
            badges << (expressionOn ? QStringLiteral("expression") : QStringLiteral("expression off"));
        if (m_edits.previewApproximate(target))
            badges << QStringLiteral("approximate");
        const QString text = kind == QLatin1String("color")    ? colorHex(v)
                           : kind == QLatin1String("toggle") ? onOff(!v.isEmpty() && v[0] > 0.5)
                                                             : values(v, static_cast<int>(v.size()));
        QVariantMap r = row(sync::aeEditPropertyLabel(prop, l, d), text, badges,
                            (s.keys > 0 || p.animated()) ? QStringLiteral("muted") : QString());
        r.insert(QStringLiteral("kind"), kind);
        r.insert(QStringLiteral("numbers"), numbers);
        r.insert(QStringLiteral("checked"), !v.isEmpty() && v[0] > 0.5);
        r.insert(QStringLiteral("hex"), colorHex(v));
        r.insert(QStringLiteral("unit"), unit);
        const sync::AeValueRange range = sync::aeEditValueRange(prop);
        r.insert(QStringLiteral("min"), range.min); // what a drag stops at
        r.insert(QStringLiteral("max"), range.max);
        r.insert(QStringLiteral("objectId"), objectId);
        r.insert(QStringLiteral("objectIds"), QVariantList{objectId});
        r.insert(QStringLiteral("property"), sync::aeEditPropertyName(prop));
        r.insert(QStringLiteral("action"), QStringLiteral("property"));
        r.insert(QStringLiteral("dimension"), d);
        r.insert(QStringLiteral("editable"), s.why.isEmpty() && !committing());
        r.insert(QStringLiteral("reason"), s.why);
        r.insert(QStringLiteral("edited"), s.edited);
        r.insert(QStringLiteral("conflict"), s.conflict);
        r.insert(QStringLiteral("keyed"), s.keys > 0);
        r.insert(QStringLiteral("keyHere"), s.keyHere);
        r.insert(QStringLiteral("canKey"),
                 s.whyNoKeys.isEmpty() && m_snapshot.comp.currentTimeExact.has_value() && !committing());
        rows << r;
    }
    return rows;
}

QVariantMap SceneViewModel::switchRow(const AeLayer &l, qint64 objectId, sync::AeLayerSwitch which) const
{
    const bool video = which == sync::AeLayerSwitch::Video;
    const bool on = m_edits.switchAfterEdits(l.id, which);
    QVariantMap r = row(video ? QStringLiteral("Video") : QStringLiteral("Locked"), onOff(on));
    const QString why = video ? m_edits.whyNotEditableLayer(l.id) : QString();
    const sync::AeLayerSetting setting = video ? sync::AeLayerSetting::Video : sync::AeLayerSetting::Locked;
    r.insert(QStringLiteral("kind"), QStringLiteral("toggle"));
    r.insert(QStringLiteral("action"), video ? QStringLiteral("video") : QStringLiteral("locked"));
    r.insert(QStringLiteral("checked"), on);
    r.insert(QStringLiteral("objectId"), objectId);
    r.insert(QStringLiteral("objectIds"), QVariantList{objectId});
    r.insert(QStringLiteral("editable"), why.isEmpty() && !committing());
    r.insert(QStringLiteral("reason"), why);
    r.insert(QStringLiteral("edited"), m_edits.isSettingEdited(l.id, setting));
    r.insert(QStringLiteral("conflict"), m_edits.isSettingConflicted(l.id, setting));
    return r;
}

QVariantMap SceneViewModel::parentRow(const AeLayer &l, const SceneObject &o) const
{
    QString parent = QStringLiteral("None");
    if (l.parentId != 0) {
        if (const AeLayer *p = layerFor(m_objectForLayer.value(l.parentId)))
            parent = QStringLiteral("%1 (%2)").arg(p->displayName()).arg(p->index + 1);
    }
    QVariantMap r = row(QStringLiteral("Parent"), parent);
    const QString why = m_edits.whyNotEditableLayer(l.id);
    qint64 parentObject = 0;
    if (const SceneObject *po = m_scene.object(o.parent))
        parentObject = static_cast<qint64>(po->id.value);
    r.insert(QStringLiteral("kind"), QStringLiteral("parent"));
    r.insert(QStringLiteral("action"), QStringLiteral("parent"));
    r.insert(QStringLiteral("objectId"), static_cast<qint64>(o.id.value));
    r.insert(QStringLiteral("objectIds"), QVariantList{static_cast<qint64>(o.id.value)});
    r.insert(QStringLiteral("parentObjectId"), parentObject);
    r.insert(QStringLiteral("editable"), why.isEmpty() && !committing());
    r.insert(QStringLiteral("reason"), why);
    r.insert(QStringLiteral("edited"), m_edits.isParentEdited(l.id));
    r.insert(QStringLiteral("conflict"), m_edits.isParentConflicted(l.id));
    QString baseParent = QStringLiteral("None");
    if (const AeLayer *b = l.id > 0 ? m_edits.layer(l.id) : nullptr; b && b->parentId > 0) {
        if (const AeLayer *p = m_edits.layer(b->parentId))
            baseParent = QStringLiteral("%1 (%2)").arg(p->displayName()).arg(p->index + 1);
    }
    r.insert(QStringLiteral("baseParent"), baseParent);
    return r;
}

// Every keyframe of the edited properties, as it will be after the commit.
QVariantList SceneViewModel::keyframeRows(const AeLayer &l, qint64 objectId) const
{
    const double fps = m_scene.settings().frameRate;
    QVariantList rows;
    for (const QVariant &v : editableRows(l, objectId)) {
        const QVariantMap prop = v.toMap();
        const auto p = sync::aeEditPropertyFromName(prop.value(QStringLiteral("property")).toString());
        const int d = prop.value(QStringLiteral("dimension")).toInt();
        const AeTarget target{l.id, *p, d};
        const AeProperty &ap = sync::aeLayerProperty(l, *p);
        const QList<sync::AeKeyframe> keys = m_edits.keyframes(target);
        const QString whyNot = m_edits.whyNotEditable(target).isEmpty() ? m_edits.whyNoKeyEdits(target)
                                                                         : m_edits.whyNotEditable(target);
        if (keys.isEmpty()) {
            const int readKeys = d >= 0 ? (d < ap.dimensions.size() ? ap.dimensions[d].keys : 0) : ap.keys;
            if (readKeys > 0) // keyed, but the Bridge sent no list
                rows << row(prop.value(QStringLiteral("label")).toString(),
                            QStringLiteral("%1 keys: %2").arg(readKeys).arg(whyNot), {}, QStringLiteral("muted"));
            continue;
        }
        const int count = static_cast<int>(prop.value(QStringLiteral("numbers")).toList().size());
        for (int i = 0; i < keys.size(); ++i) {
            const sync::AeKeyframe &k = keys[i];
            const qint64 frame = fps > 0.0 ? std::llround(k.t.seconds() * fps) : 0;
            QVariantMap r = row(prop.value(QStringLiteral("label")).toString(),
                                QStringLiteral("Frame %1 \u00b7 %2").arg(frame).arg(values(k.value, count)));
            r.insert(QStringLiteral("kind"), QStringLiteral("key"));
            r.insert(QStringLiteral("objectId"), objectId);
            r.insert(QStringLiteral("property"), sync::aeEditPropertyName(*p));
            r.insert(QStringLiteral("dimension"), d);
            r.insert(QStringLiteral("keyIndex"), i);
            r.insert(QStringLiteral("in"), k.in);
            r.insert(QStringLiteral("out"), k.out);
            r.insert(QStringLiteral("edited"), m_edits.isKeyEdited(target, k.t));
            r.insert(QStringLiteral("editable"), whyNot.isEmpty() && !committing());
            r.insert(QStringLiteral("reason"), whyNot);
            rows << r;
        }
    }
    return rows;
}

// --- Live sync ----------------------------------------------------------------------

void SceneViewModel::startRead(qint64 compId)
{
    if (!m_reader)
        return;
    m_reader->read(compId);
    updateWatcher();
    emit readingChanged();
    emit canReadChanged();
    emit editsChanged();
}

void SceneViewModel::updateWatcher()
{
    if (!m_watcher)
        return;
    m_watcher->setPaused(reading() || committing());
    // Also before any comp was read: the first poll that finds an active
    // comp reads it (the user opened one after connecting).
    const bool enabled = m_liveSync;
    if (m_watcher->enabled() != enabled)
        m_watcher->setEnabled(enabled);
    emit syncChanged();
}

void SceneViewModel::setLiveSync(bool on)
{
    if (m_liveSync == on)
        return;
    m_liveSync = on;
    qCInfo(lcScene, "live sync %s", on ? "on" : "off");
    updateWatcher();
}

void SceneViewModel::setStale(const QString &reason)
{
    if (m_stale == reason)
        return;
    m_stale = reason;
    if (!reason.isEmpty())
        qCInfo(lcScene, "sync: stale: %s", qUtf8Printable(reason));
    else
        qCInfo(lcScene, "sync: the comp is reachable again");
    emit syncChanged();
    emit editsChanged();
}

QString SceneViewModel::syncStatus() const
{
    if (!m_router)
        return {};
    if (!m_stale.isEmpty())
        return QStringLiteral("Sync stopped: %1").arg(m_stale);
    const QString source = m_router->readSource();
    if (source.isEmpty())
        return m_hasScene ? QStringLiteral("Not syncing: After Effects is not connected") : QString();
    if (!m_liveSync)
        return QStringLiteral("Live sync off: use Refresh Comp to read After Effects");
    if (!m_watcher || !m_watcher->enabled())
        return {};
    if (committing())
        return QStringLiteral("Live sync paused during the commit");
    QString text = QStringLiteral("Live sync every %1 ms (After Effects %2 ms)")
                       .arg(m_watcher->intervalMs())
                       .arg(m_watcher->lastAeMs(), 0, 'f', 1);
    if (source == QLatin1String("cep"))
        text += QStringLiteral(" through the CEP panel: read-only");
    if (!m_lastSyncChange.isEmpty())
        text += QStringLiteral(". Last change: ") + m_lastSyncChange;
    return text;
}

void SceneViewModel::onSyncState(const sync::AeCompState &state, const sync::AeSyncPlan &plan)
{
    const int edits = m_edits.editCount();
    const QString pending = QStringLiteral("the %1 pending edit%2").arg(edits).arg(edits == 1 ? QString() : QStringLiteral("s"));
    const QString compName = m_edits.hasBase() ? m_edits.base().comp.name : QString();
    switch (plan.action) {
    case sync::AeSyncAction::ProjectChanged:
        // The project saved under a new name or path (same connection, the
        // comp still there under its name): read it; loadAeComp accepts it.
        if (m_router && m_baseEpoch == m_router->readEpoch() && state.hasComp && m_edits.hasBase() &&
            state.compId == m_edits.base().comp.id && state.compName == m_edits.base().comp.name) {
            if (!reading())
                startRead(m_edits.base().comp.id);
            return;
        }
        [[fallthrough]];
    case sync::AeSyncAction::NoProject:
    case sync::AeSyncAction::CompGone: {
        if (!m_edits.hasEdits() && state.activeCompId != 0 && !reading()) {
            // Nothing pending: follow After Effects to what it shows now.
            qCInfo(lcScene, "sync: %s; reading the active comp", qUtf8Printable(plan.reason));
            startRead(0);
            return;
        }
        QString reason;
        if (plan.action == sync::AeSyncAction::CompGone)
            reason = QStringLiteral("\u201c%1\u201d was deleted in After Effects").arg(compName);
        else if (plan.action == sync::AeSyncAction::ProjectChanged)
            reason = QStringLiteral("After Effects has another project open (%1)").arg(state.project.name);
        else
            reason = QStringLiteral("no project is open in After Effects");
        if (edits > 0)
            reason += QStringLiteral(": %1 cannot be committed. Bring the comp back in After Effects (undo, or reopen "
                                     "the project), or discard the edits.")
                          .arg(pending);
        else
            reason += QStringLiteral(": showing the last read");
        setStale(reason);
        return;
    }
    default:
        break;
    }
    if (!m_stale.isEmpty()) {
        setStale({});
        if (m_edits.hasEdits() && !reading())
            startRead(m_edits.base().comp.id); // rebase: find what changed while it was away
        return;
    }
    // Follow the comp the user activates in After Effects, unless edits pin
    // the current one.
    if (m_liveSync && !m_edits.hasEdits() && state.activeCompId != 0 && m_edits.hasBase() &&
        state.activeCompId != m_edits.base().comp.id && !reading()) {
        qCInfo(lcScene, "sync: After Effects activated another comp (%lld)", static_cast<long long>(state.activeCompId));
        startRead(state.activeCompId);
        return;
    }
    emit syncChanged();
}

void SceneViewModel::onSyncUpdated(const QJsonObject &data, const QString &reason)
{
    if (reading() || committing())
        return; // a full read or the commit's own read will show it
    const sync::AeCompSnapshot before = m_edits.base();
    if (!loadAeComp(data))
        return;
    const sync::AeSyncDelta delta = sync::diffSnapshots(before, m_edits.base());
    const QStringList lines = sync::describeDelta(delta, before, m_edits.base());
    const bool timeOnly = !delta.empty() && delta.changed.isEmpty() && !delta.structural() &&
                          !delta.compSettingsChanged;
    if (lines.isEmpty() || timeOnly) {
        qCDebug(lcScene, "sync: %s (%s)", qUtf8Printable(lines.join(QStringLiteral("; "))), qUtf8Printable(reason));
        emit syncChanged();
        return;
    }
    m_lastSyncChange = lines.join(QStringLiteral("; "));
    qCInfo(lcScene, "sync: After Effects changed: %s (%s, %.1f ms in AE)", qUtf8Printable(m_lastSyncChange),
           qUtf8Printable(reason), data.value(QStringLiteral("readMs")).toDouble());
    setReadStatus(QStringLiteral("After Effects: %1").arg(m_lastSyncChange), false);
    emit syncChanged();
}

void SceneViewModel::onSyncFullRead(qint64 compId, const QString &reason)
{
    if (reading() || committing())
        return;
    qCInfo(lcScene, "sync: reading the whole comp: %s", qUtf8Printable(reason));
    startRead(m_edits.hasEdits() ? m_edits.base().comp.id : compId);
}

void SceneViewModel::requestActiveCamera()
{
    const QString method = QString::fromLatin1(ipc::method::kActiveCamera);
    if (!m_router || !m_hasScene || !m_router->canRequest(method))
        return;
    ipc::Json params(ipc::Json::Object{});
    params.set("compId", static_cast<std::int64_t>(m_snapshot.comp.id));
    const qint64 compId = m_snapshot.comp.id;
    m_router->request(method, std::move(params), this, [this, compId](const ipc::Message &r, qint64) {
        if (r.isError() || compId != m_snapshot.comp.id)
            return;
        const auto layer = r.result["layerId"].asInteger(0, (std::int64_t{1} << 53));
        if (!layer)
            return;
        m_aeActiveCameraLayer = *layer;
        ObjectId fromAe;
        for (auto it = m_layerIndex.cbegin(); it != m_layerIndex.cend(); ++it)
            if (m_snapshot.layers.value(it.value()).id == *layer)
                fromAe = it.key();
        if (*layer != 0 && !fromAe.isValid())
            return;
        if (fromAe != m_activeCamera)
            qCInfo(lcScene, "sync: After Effects' active camera (CEP) is layer %lld; SpatialAe's rule picked object %llu",
                   static_cast<long long>(*layer), static_cast<unsigned long long>(m_activeCamera.value));
        const bool changed = fromAe != m_activeCamera || !m_activeCameraFromAe;
        m_activeCamera = fromAe;
        m_activeCameraFromAe = true;
        if (changed) {
            rebuildDrawing();
            rebuildInspector();
        }
    });
}

// --- Conflicts --------------------------------------------------------------------

QVariantList SceneViewModel::conflicts() const
{
    QVariantList out;
    int index = 0;
    for (const sync::AeConflict &c : m_edits.conflicts())
        out << QVariantMap{{QStringLiteral("index"), index++},
                           {QStringLiteral("label"), c.label},
                           {QStringLiteral("message"), c.message},
                           {QStringLiteral("parent"), c.parent}};
    return out;
}

QString SceneViewModel::keepMine(int index)
{
    const QList<sync::AeConflict> all = m_edits.conflicts();
    if (committing() || index < 0 || index >= all.size())
        return QStringLiteral("nothing to resolve");
    const QString why = m_edits.keepMine(all[index]);
    if (!why.isEmpty())
        return why;
    qCInfo(lcScene, "conflict resolved, keeping the SpatialAe edit: %s", qUtf8Printable(all[index].label));
    return edited({});
}

void SceneViewModel::takeAe(int index)
{
    const QList<sync::AeConflict> all = m_edits.conflicts();
    if (committing() || index < 0 || index >= all.size())
        return;
    m_edits.takeAe(all[index]);
    qCInfo(lcScene, "conflict resolved, taking After Effects' change: %s", qUtf8Printable(all[index].label));
    edited({});
}

QString SceneViewModel::resolveAllConflicts(bool keepMineAll)
{
    if (committing())
        return QStringLiteral("a commit is in progress");
    const QStringList failed = m_edits.resolveAll(keepMineAll);
    edited({});
    return failed.join(QLatin1Char('\n'));
}

QString SceneViewModel::editBlocked() const
{
    if (committing())
        return QStringLiteral("a commit is in progress");
    if (!m_recovery.isEmpty())
        return QStringLiteral("restore or discard the edits from your last session first");
    // Reads through the CEP panel lack exact keyframe times and AE's own
    // matrices, and the panel cannot write: edit only native reads.
    if (m_edits.hasBase() && m_edits.base().comp.record.value(QStringLiteral("adapter")).toString() == QLatin1String("cep"))
        return QStringLiteral("editing needs the SpatialAe plug-in: After Effects is connected only through the CEP "
                              "panel, which reads but does not write");
    if (!m_stale.isEmpty())
        return QStringLiteral("the pending edits' comp is not available in After Effects");
    return {};
}

// --- SpatialAe's own layers (docs/decisions/0002) ------------------------------------------

void SceneViewModel::recomputeHiddenObjects()
{
    // Only the layers a commit made of a rig, by their exact tag, and only
    // while SpatialAe shows that rig (or is about to delete them): never by
    // name or layer type.
    m_hiddenObjects.clear();
    const CameraRigs *rigs = m_view ? m_view->rigs() : nullptr;
    if (!rigs)
        return;
    const QSet<QString> shown = rigs->rigIds();
    for (const AeLayer &l : m_snapshot.layers) {
        if (l.id <= 0 || !sync::isBakedOutputLayer(l))
            continue;
        const QString rigId = sync::nativeRigOf(l);
        if (shown.contains(rigId) || rigs->isCommitted(rigId))
            if (const ObjectId obj = m_objectForLayer.value(l.id); obj.isValid())
                m_hiddenObjects.insert(obj);
    }
    QList<ObjectId> selected = m_scene.selection();
    if (selected.removeIf([&](ObjectId id) { return m_hiddenObjects.contains(id); }) > 0) {
        m_scene.select(selected);
        m_scene.takeChanges();
    }
}

QList<qint64> SceneViewModel::aeLayersForRig(const QString &rigId) const
{
    QList<qint64> out;
    if (rigId.isEmpty() || !m_edits.hasBase())
        return out;
    const QString needle = QStringLiteral("spatialae:rig=") + rigId;
    const QMap<qint64, QStringList> tags = m_edits.aeLayerTags();
    for (const AeLayer &l : m_edits.base().layers) {
        if (l.id <= 0)
            continue;
        if (tags.value(l.id).contains(needle))
            out.append(l.id);
    }
    return out;
}

void SceneViewModel::reconcileCommittedRigs()
{
    if (!m_edits.hasBase() || !m_view || !m_view->rigs())
        return;
    CameraRigs *rigs = m_view->rigs();
    if (rigs->adoptNativeRigs())
        showPreview(true, selectedLayerIds());
    if (m_nativeUnreadable)
        return; // which layers are whose is not known
    // A committed rig whose camera is gone from After Effects (deleted or
    // undone there) is pending again; a deleted rig whose layers are all gone
    // has nothing left to delete.
    const QMap<qint64, QStringList> tags = m_edits.aeLayerTags();
    QStringList gone;
    for (const QString &id : rigs->committedIds()) {
        const QList<qint64> layers = aeLayersForRig(id);
        const bool camera = std::any_of(layers.cbegin(), layers.cend(), [&](qint64 l) {
            const QStringList t = tags.value(l);
            return t.contains(QLatin1String("spatialae:part=camera")) && !t.contains(QLatin1String(kReplacedTag));
        });
        if (rigs->find(id) ? !camera : layers.isEmpty())
            gone << id;
    }
    if (gone.isEmpty())
        return;
    qCInfo(lcScene, "rig sync: %d committed rig(s) have no camera layer in After Effects any more",
           static_cast<int>(gone.size()));
    rigs->forgetCommitted(gone);
}

void SceneViewModel::replaceNativeLayers(const QSet<qint64> &removed, const QMap<qint64, QStringList> &aeTags)
{
    QList<AeLayer> kept = m_edits.nativeLayers();
    kept.removeIf([&](const AeLayer &l) { return removed.contains(l.id); });
    m_edits.setNativeLayers(kept);
    m_edits.setAeLayerTags(aeTags);
    m_nativeMergeKey.clear();
    flushNative();
    emit undoChanged();
}

void SceneViewModel::linkUndoSteps(quint64 rigSerial, quint64 editSerial)
{
    if (rigSerial == 0 || editSerial == 0)
        return;
    m_undoLinks.append({rigSerial, editSerial});
    if (m_undoLinks.size() > 200)
        m_undoLinks.removeFirst();
}

void SceneViewModel::setNativeStore(const QString &directory)
{
    flushNative();
    m_nativeStore = sync::NativeStore(directory);
    if (m_edits.hasBase()) {
        loadNative();
        showPreview(true, selectedLayerIds());
        reconcileCommittedRigs();
    }
    emit nativeChanged();
}

void SceneViewModel::loadNative()
{
    m_nativeSaveTimer.stop();
    m_nativeUuid.clear();
    m_nativeNextId = sync::kAeNativeIdMax;
    m_nativeSaved.clear();
    m_nativeProblem.clear();
    m_nativeUnreadable = false;
    m_nativeSaveFailed = false;
    m_nativeMergeKey.clear();
    if (!m_edits.hasBase())
        return;
    const QString uuid = m_nativeStore.find(m_edits.base().comp);
    if (uuid.isEmpty() && !m_edits.nativeLayers().isEmpty())
        m_edits.setNativeLayers({}); // another comp's layers stay with it
    if (uuid.isEmpty())
        m_edits.setAeLayerTags({});
    if (!uuid.isEmpty()) {
        QString why;
        const std::optional<sync::NativeCompData> data = m_nativeStore.load(uuid, &why);
        if (data) {
            m_edits.setNativeLayers(data->layers);
            m_edits.setAeLayerTags(data->aeTags);
            m_nativeUuid = uuid;
            m_nativeNextId = data->nextId;
            m_nativeSaved = nativeBytes(nullptr);
            if (!why.isEmpty())
                m_nativeProblem = tr("SpatialAe's layers of this comp were restored from their backup: %1").arg(why);
            qCInfo(lcScene, "native: %d layers of comp %s loaded (%s)", static_cast<int>(data->layers.size()),
                   qUtf8Printable(m_edits.base().comp.name), qUtf8Printable(uuid));
        } else {
            m_edits.setNativeLayers({});
            m_edits.setAeLayerTags({});
            m_nativeUnreadable = true;
            m_nativeProblem = tr("SpatialAe's layers of this comp could not be read: %1").arg(why);
            qCWarning(lcScene, "native: %s", qUtf8Printable(m_nativeProblem));
        }
    }
    emit nativeChanged();
}

QByteArray SceneViewModel::nativeBytes(sync::NativeCompData *out) const
{
    sync::NativeCompData d;
    d.fingerprint = sync::NativeCompFingerprint::of(m_edits.base().comp);
    d.layers = m_edits.nativeLayers();
    d.aeTags = m_edits.aeLayerTags();
    d.nextId = m_nativeNextId;
    const QByteArray bytes = QJsonDocument(sync::nativeCompDataToJson(d)).toJson(QJsonDocument::Compact);
    if (out)
        *out = std::move(d);
    return bytes;
}

void SceneViewModel::flushNative()
{
    m_nativeSaveTimer.stop();
    if (!m_edits.hasBase())
        return;
    sync::NativeCompData d;
    const QByteArray bytes = nativeBytes(&d);
    if (bytes == m_nativeSaved || (d.layers.isEmpty() && d.aeTags.isEmpty() && m_nativeUuid.isEmpty()))
        return;
    // An unreadable stored file is kept as it is (m_nativeUuid stays empty):
    // new layers are saved as data of their own, which find() prefers.
    if (m_nativeUuid.isEmpty())
        m_nativeUuid = sync::NativeStore::newUuid();
    d.uuid = m_nativeUuid;
    d.savedAt = QDateTime::currentDateTimeUtc();
    const QString why = m_nativeStore.save(d);
    if (!why.isEmpty()) {
        m_nativeProblem = tr("SpatialAe's layers were not saved: %1").arg(why);
        m_nativeSaveFailed = true;
        qCWarning(lcScene, "native: %s", qUtf8Printable(why));
        emit nativeChanged();
        return;
    }
    m_nativeSaved = bytes;
    if (m_nativeSaveFailed) {
        m_nativeSaveFailed = false;
        m_nativeProblem.clear();
        emit nativeChanged();
    }
}

void SceneViewModel::settleNative()
{
    // Only when nothing but SpatialAe's own layers is pending: AE edits keep
    // their undo steps.
    if (m_edits.hasEdits())
        return;
    m_edits.setNativeLayers(m_edits.nativeLayers()); // clears the undo history
    m_nativeMergeKey.clear();
    flushNative();
    emit undoChanged();
}

QString SceneViewModel::editNative(const std::function<QString(sync::AeEditSession &, sync::NativeRigWrite &)> &edit,
                                   const QString &mergeKey)
{
    if (const QString blocked = editBlocked(); !blocked.isEmpty())
        return blocked;
    if (!m_edits.hasBase())
        return tr("open a composition first");
    if (m_transforming || m_scrub.active)
        return tr("finish the drag first");
    constexpr qint64 kMergeMs = 1000;
    const bool amend = !mergeKey.isEmpty() && mergeKey == m_nativeMergeKey && m_nativeMergeClock.isValid() &&
                       m_nativeMergeClock.elapsed() < kMergeMs && m_edits.canUndo() &&
                       m_edits.lastUndoSerial() == m_nativeMergeSerial;
    const quint64 before = m_edits.lastUndoSerial();
    // Everything an edit can change: native layers, AE edits (a rig on
    // After Effects layers is edited there) and the tags of AE layers.
    const auto layersNow = [this] {
        QJsonArray a;
        for (const AeLayer &l : m_edits.nativeLayers())
            a.append(sync::aeLayerToJson(l));
        QJsonObject tags;
        const QMap<qint64, QStringList> aeTags = m_edits.aeLayerTags();
        for (auto it = aeTags.cbegin(); it != aeTags.cend(); ++it)
            tags.insert(QString::number(it.key()), QJsonArray::fromStringList(it.value()));
        QJsonObject edits = m_edits.exportEdits();
        edits.remove(QStringLiteral("base"));
        return QJsonDocument(QJsonObject{{QStringLiteral("native"), a},
                                         {QStringLiteral("edits"), edits},
                                         {QStringLiteral("tags"), tags}})
            .toJson(QJsonDocument::Compact);
    };
    const QByteArray layersBefore = layersNow();
    if (!amend)
        m_nativeMergeStart = layersBefore;
    QStringList notes;
    sync::NativeRigWrite write;
    write.frameDuration = m_edits.base().comp.frameDurationExact;
    write.now = m_edits.editTime() ? m_edits.editTime() : m_edits.base().comp.currentTimeExact;
    write.nextId = &m_nativeNextId;
    write.notes = &notes;
    m_edits.beginGroup(amend);
    const QString why = edit(m_edits, write);
    m_edits.endGroup();
    if (!why.isEmpty() && !amend && m_edits.lastUndoSerial() != before)
        m_edits.dropLastStep();
    // A step (or a merged gesture) that ends where it started is no step.
    const bool pushed = amend || m_edits.lastUndoSerial() != before;
    if (why.isEmpty() && pushed && layersNow() == m_nativeMergeStart) {
        m_edits.dropLastStep();
        m_nativeMergeStart.clear();
    }
    if (!why.isEmpty())
        qCInfo(lcScene, "native edit refused: %s", qUtf8Printable(why));
    m_nativeMergeKey = why.isEmpty() ? mergeKey : QString();
    m_nativeMergeSerial = m_edits.lastUndoSerial();
    m_nativeMergeClock.restart();
    if (!notes.isEmpty() && m_status)
        m_status(notes.join(QStringLiteral("; ")));
    showPreview(true, selectedLayerIds());
    emit editsChanged();
    return why;
}

QString SceneViewModel::rigOfObject(qint64 objectId) const
{
    // Pending and SpatialAe layers are not linked (no hostLayerId): the
    // import's own table knows them.
    const qint64 layer = m_objectForLayer.key(ObjectId(objectId), 0);
    return layer != 0 ? m_view->rigs()->rigOfLayer(layer) : QString();
}

QString SceneViewModel::deleteSelected()
{
    QList<qint64> layers;
    for (const ObjectId id : m_scene.selection())
        if (const qint64 layer = m_objectForLayer.key(id, 0); layer != 0)
            layers << layer;
    CameraRigs *rigs = m_view->rigs();
    const QStringList rigIds = rigs->selectedRigs();
    if (layers.isEmpty() && rigIds.isEmpty())
        return m_scene.selection().isEmpty() ? tr("Nothing is selected.")
                                             : tr("Only composition layers can be deleted.");
    const auto deleteRigs = [&] {
        const bool committed = std::any_of(rigIds.cbegin(), rigIds.cend(),
                                           [&](const QString &id) { return rigs->isCommitted(id); });
        const int n = rigs->deleteRigs(rigIds);
        if (n > 0 && m_status)
            m_status(committed ? tr("%n rig(s) deleted: the After Effects layers go with the next Commit (Undo brings them back).",
                                    "", n)
                               : tr("%n rig(s) deleted (Undo brings them back).", "", n));
        return n > 0 ? rigs->lastUndoSerial() : 0;
    };
    if (layers.isEmpty()) {
        deleteRigs();
        return {};
    }
    QList<qint64> deleted;
    const QString why = editNative(
        [&](sync::AeEditSession &s, sync::NativeRigWrite &) {
            QList<QStringList> solids; // images made 3D: their image comes back
            for (const AeLayer &l : s.nativeLayers())
                if (layers.contains(l.id) && assets::extrusionFromTags(l.flags))
                    solids << l.flags;
            const QString why = sync::deleteLayersWithRigs(s, layers, &deleted);
            if (why.isEmpty())
                for (const QStringList &flags : std::as_const(solids))
                    m_solids->restoreSource(s, flags);
            return why;
        },
        QString());
    if (!why.isEmpty())
        return tr("Not deleted: %1").arg(why);
    if (!rigIds.isEmpty()) {
        const quint64 editSerial = m_edits.lastUndoSerial();
        linkUndoSteps(deleteRigs(), editSerial);
    }
    const qsizetype inAe = std::count_if(deleted.cbegin(), deleted.cend(), [](qint64 id) { return id > 0; });
    if (m_status)
        m_status(inAe > 0 ? tr("%n layer(s) deleted: pending until Commit (Undo brings them back).", "", static_cast<int>(deleted.size()))
                          : tr("%n layer(s) deleted (Undo brings them back).", "", static_cast<int>(deleted.size())));
    return {};
}

QVariantList SceneViewModel::unattachedNative() const
{
    QVariantList out;
    if (!m_edits.hasBase())
        return out;
    for (const sync::NativeCompSummary &s : m_nativeStore.list()) {
        if (s.uuid == m_nativeUuid || s.layerCount == 0)
            continue;
        out << QVariantMap{{QStringLiteral("uuid"), s.uuid},
                           {QStringLiteral("project"), s.fingerprint.projectPath.isEmpty()
                                                           ? s.fingerprint.projectName
                                                           : s.fingerprint.projectPath},
                           {QStringLiteral("comp"), s.fingerprint.compName},
                           {QStringLiteral("rigs"), s.rigCount},
                           {QStringLiteral("layers"), s.layerCount},
                           {QStringLiteral("savedAt"), s.savedAt.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"))},
                           {QStringLiteral("sameSize"), s.fingerprint.width == m_edits.base().comp.width &&
                                                            s.fingerprint.height == m_edits.base().comp.height &&
                                                            std::abs(s.fingerprint.pixelAspect -
                                                                     m_edits.base().comp.pixelAspect) < 1e-9}};
    }
    return out;
}

QString SceneViewModel::attachNative(const QString &uuid)
{
    if (!m_edits.hasBase())
        return tr("open a composition first");
    if (!m_edits.nativeLayers().isEmpty())
        return tr("this comp has SpatialAe layers of its own");
    if (const QString blocked = editBlocked(); !blocked.isEmpty())
        return blocked;
    flushNative();
    if (const QString why = m_nativeStore.attach(uuid, m_edits.base().comp); !why.isEmpty())
        return why;
    loadNative();
    showPreview(true, selectedLayerIds());
    reconcileCommittedRigs();
    emit editsChanged();
    emit undoChanged();
    return {};
}

// --- Recovery ----------------------------------------------------------------------

void SceneViewModel::setRecoveryFile(const QString &path)
{
    m_recoveryPath = path;
    m_recovery = {};
    m_recoveryProblem.clear();
    m_recoverySaveFailed = false;
    if (path.isEmpty())
        return;
    QFile file(path);
    if (!file.exists())
        return;
    QJsonParseError error{};
    const QJsonObject json = file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll(), &error).object()
                                                            : QJsonObject{};
    if (json.value(QStringLiteral("format")).toString() != QLatin1String("spatialae-ae-edits")) {
        file.close();
        const QString kept = setAsideDamagedFile(path);
        m_recoveryProblem = kept.isEmpty() ? tr("The edits saved by the last session cannot be read.")
                                           : tr("The edits saved by the last session are damaged and cannot be restored. "
                                                "The file is kept as %1.")
                                                 .arg(QFileInfo(kept).fileName());
        emit syncChanged();
        return;
    }
    m_recovery = json;
    qCInfo(lcScene, "recovery: %s", qUtf8Printable(recoveryOffer()));
    emit syncChanged();
    emit editsChanged();
}

QString SceneViewModel::recoveryOffer() const
{
    if (m_recovery.isEmpty())
        return {};
    const QJsonObject base = m_recovery.value(QStringLiteral("base")).toObject();
    const QJsonObject comp = base.value(QStringLiteral("comp")).toObject();
    const QString compName = comp.value(QStringLiteral("name")).toString();
    const QString project = comp.value(QStringLiteral("project")).toObject().value(QStringLiteral("name")).toString();
    const int n = static_cast<int>(m_recovery.value(QStringLiteral("values")).toArray().size() +
                                   m_recovery.value(QStringLiteral("keys")).toArray().size() +
                                   m_recovery.value(QStringLiteral("parents")).toArray().size());
    QString text = QStringLiteral("%1 uncommitted edit%2 to \u201c%3\u201d%4 from %5")
                       .arg(n)
                       .arg(n == 1 ? QString() : QStringLiteral("s"))
                       .arg(compName, project.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(project),
                            m_recovery.value(QStringLiteral("savedAt")).toString().isEmpty()
                                ? QStringLiteral("an earlier session")
                                : QStringLiteral("your session of %1")
                                      .arg(m_recovery.value(QStringLiteral("savedAt")).toString()));
    if (!canRestoreRecovery())
        text += QStringLiteral(". Open that comp in After Effects to restore them.");
    return text;
}

bool SceneViewModel::canRestoreRecovery() const
{
    if (m_recovery.isEmpty() || !m_hasScene || !m_edits.hasBase() || m_edits.hasEdits() || committing())
        return false;
    const QJsonObject comp =
        m_recovery.value(QStringLiteral("base")).toObject().value(QStringLiteral("comp")).toObject();
    sync::AeComp saved;
    saved.record = comp;
    return static_cast<qint64>(comp.value(QStringLiteral("id")).toDouble()) == m_edits.base().comp.id &&
           sync::sameProject(sync::projectOf(saved), sync::projectOf(m_edits.base().comp));
}

QString SceneViewModel::restoreRecovery()
{
    if (!canRestoreRecovery())
        return QStringLiteral("open the comp the edits belong to in After Effects first");
    sync::AeEditSession restored;
    QString error;
    const QStringList failed = restored.importEdits(m_recovery, &error);
    if (!error.isEmpty())
        return error;
    const sync::AeCompSnapshot current = m_edits.base();
    const QList<AeLayer> native = m_edits.nativeLayers(); // kept with their comp, not in the recovery file
    m_edits = std::move(restored);
    const sync::AeRebaseResult r = m_edits.rebase(current); // what AE changed while SpatialAe was closed
    if (!native.isEmpty())
        m_edits.setNativeLayers(native);
    m_recovery = {};
    qCInfo(lcScene, "recovery: restored %d edits (%d could not be)", m_edits.editCount(),
           static_cast<int>(failed.size()));
    QStringList lines{QStringLiteral("Restored %1 edit%2 from your last session.")
                          .arg(m_edits.editCount())
                          .arg(m_edits.editCount() == 1 ? QString() : QStringLiteral("s"))};
    if (!failed.isEmpty())
        lines << QStringLiteral("Not restored:") << failed;
    showPreview(true, selectedLayerIds());
    reportRebase(r);
    if (r.empty())
        setCommitReport(lines, failed.isEmpty());
    else
        setCommitReport(lines + m_commitReport, false);
    emit editsChanged();
    emit syncChanged();
    saveRecovery();
    return {};
}

void SceneViewModel::discardRecovery()
{
    if (m_recovery.isEmpty())
        return;
    m_recovery = {};
    QFile::remove(m_recoveryPath);
    qCInfo(lcScene, "recovery: discarded the edits from the last session");
    emit syncChanged();
    emit editsChanged();
}

void SceneViewModel::saveRecovery()
{
    if (m_recoveryPath.isEmpty() || !m_recovery.isEmpty())
        return; // disabled, or an offer from the last session is still open
    if (!m_edits.hasEdits()) {
        if (QFile::exists(m_recoveryPath) && !QFile::remove(m_recoveryPath))
            qCWarning(lcScene, "could not remove the recovery file %s", qUtf8Printable(m_recoveryPath));
        return;
    }
    QJsonObject json = m_edits.exportEdits();
    json.insert(QStringLiteral("savedAt"), QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")));
    QDir().mkpath(QFileInfo(m_recoveryPath).absolutePath());
    QSaveFile file(m_recoveryPath);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(json).toJson(QJsonDocument::Compact)) < 0 ||
        !file.commit()) {
        qCWarning(lcScene, "could not write the recovery file %s: %s", qUtf8Printable(m_recoveryPath),
                  qUtf8Printable(file.errorString()));
        m_recoveryProblem = tr("Pending edits are not being saved for recovery: %1. Commit them, or free the disk; "
                               "SpatialAe keeps trying.")
                                .arg(file.errorString());
        m_recoverySaveFailed = true;
        m_recoveryTimer->start(kRecoveryRetryMs);
        emit syncChanged();
        return;
    }
    if (std::exchange(m_recoverySaveFailed, false)) {
        m_recoveryProblem.clear();
        emit syncChanged();
    }
}

void SceneViewModel::prepareToClose(bool keepEdits)
{
    m_recoveryTimer->stop();
    flushNative();
    if (!keepEdits && m_edits.hasEdits()) {
        qCInfo(lcScene, "closing: discarding %d pending edits", m_edits.editCount());
        m_edits.discard();
    } else if (m_edits.hasEdits()) {
        qCInfo(lcScene, "closing: %d pending edits kept for the next session", m_edits.editCount());
    }
    saveRecovery();
}

// --- Viewport transforms -----------------------------------------------------------

std::optional<viewport::GizmoFrame> SceneViewModel::gizmoFrame(bool local, QString *why) const
{
    const QList<ObjectId> &sel = m_scene.selection();
    if (sel.isEmpty())
        return std::nullopt;
    const ObjectId id = sel.last();
    const scene::SceneObject *o = m_scene.object(id);
    const AeLayer *l = layerFor(id);
    const auto world = m_scene.worldMatrix(id);
    if (!o || !l || !world || !world->isFinite())
        return std::nullopt;
    if (const QString blocked = m_edits.whyNotEditableLayer(l->id); !blocked.isEmpty()) {
        if (why)
            *why = blocked;
        return std::nullopt;
    }
    viewport::GizmoFrame f;
    f.origin = world->mapPoint(o->transform.pivot);
    if (local) {
        // The object's own AE axes: its world rotation applied to AE's
        // (scale and any shear from parents removed).
        const math::DecomposeResult d = math::decompose(*world);
        if (d.ok) {
            const math::Quat q = d.transform.rotation.normalized();
            for (Vec3 &axis : f.axes)
                axis = q.rotate(axis).normalized();
        }
    }
    const bool cameraOrLight = l->isCamera() || l->isLight();
    if (!l->is3D && !cameraOrLight) { // a 2D layer: X and Y, and rotation about Z
        f.moveAxes = {true, true, false};
        f.rotateAxes = {false, false, true};
        f.scaleAxes = {true, true, false};
    }
    if (cameraOrLight)
        f.scaleAxes = {false, false, false};
    return f;
}

QString SceneViewModel::beginTransform()
{
    setPlaying(false);
    if (m_transforming)
        return {};
    if (const QString blocked = editBlocked(); !blocked.isEmpty())
        return blocked;
    m_dragTargets.clear();
    m_dragSkipped.clear();
    QStringList skipped;
    const QList<ObjectId> &sel = m_scene.selection();
    for (const ObjectId id : sel) {
        // A child of a selected object follows its parent.
        bool parentSelected = false;
        for (ObjectId p = m_scene.parentOf(id); p.isValid() && !parentSelected; p = m_scene.parentOf(p))
            parentSelected = sel.contains(p);
        const AeLayer *l = layerFor(id);
        if (parentSelected || !l)
            continue;
        if (const QString why = m_edits.whyNotEditableLayer(l->id); !why.isEmpty()) {
            skipped.append(why);
            continue;
        }
        m_dragTargets.append({id, l->id});
    }
    if (m_dragTargets.isEmpty())
        return skipped.isEmpty() ? QStringLiteral("nothing to transform") : skipped.first();
    if (!skipped.isEmpty())
        m_dragSkipped = skipped.size() == 1 ? skipped.first()
                                            : QStringLiteral("%1 (and %2 more left unchanged)")
                                                  .arg(skipped.first())
                                                  .arg(skipped.size() - 1);
    m_dragScene = m_scene;
    m_dragSnapshot = m_snapshot;
    m_edits.beginGroup();
    m_transforming = true;
    qCInfo(lcScene, "transform started: %d object(s)", static_cast<int>(m_dragTargets.size()));
    return m_dragSkipped;
}

QString SceneViewModel::updateTransform(viewport::GizmoTool tool, const viewport::GizmoDelta &delta)
{
    if (!m_transforming)
        return {};
    // Each update is relative to the start of the drag: go back there first.
    if (m_edits.groupChanged())
        m_edits.undo();
    QStringList problems;
    if (!m_dragSkipped.isEmpty())
        problems.append(m_dragSkipped);
    bool approximate = false;
    for (const auto &[object, layerId] : std::as_const(m_dragTargets)) {
        const AeLayer *layer = nullptr;
        for (const AeLayer &l : std::as_const(m_dragSnapshot.layers)) {
            if (l.id == layerId)
                layer = &l;
        }
        if (!layer)
            continue;
        sync::AeTransformEdit e;
        switch (tool) {
        case viewport::GizmoTool::Move:
            e = sync::aeMoveLayer(m_dragScene, object, *layer, delta.translation);
            break;
        case viewport::GizmoTool::Rotate:
            e = sync::aeRotateLayer(m_dragScene, object, *layer, delta.rotationAxis, delta.degrees);
            break;
        case viewport::GizmoTool::Scale:
            e = sync::aeScaleLayer(*layer, delta.scale);
            break;
        }
        if (!e.ok()) {
            problems.append(e.error);
            continue;
        }
        approximate = approximate || e.approximate;
        if (const QString why = applyLayerChanges(*layer, e.changes); !why.isEmpty())
            problems.append(why);
    }
    if (approximate)
        problems.append(QStringLiteral("a parent is scaled unevenly, so the rotation is the closest one After "
                                       "Effects' Rotation can give"));
    showPreview(true, selectedLayerIds());
    emit editsChanged();
    problems.removeDuplicates();
    return problems.join(QStringLiteral("; "));
}

void SceneViewModel::endTransform()
{
    if (!m_transforming)
        return;
    const bool changed = m_edits.groupChanged();
    m_edits.endGroup();
    m_transforming = false;
    m_dragTargets.clear();
    m_dragScene = {};
    m_dragSnapshot = {};
    qCInfo(lcScene, "transform ended: %s", changed ? "changed" : "no change");
    emit editsChanged();
}

void SceneViewModel::cancelTransform()
{
    if (!m_transforming)
        return;
    if (m_edits.groupChanged())
        m_edits.undo();
    m_edits.endGroup();
    m_transforming = false;
    m_dragTargets.clear();
    m_dragScene = {};
    m_dragSnapshot = {};
    showPreview(true, selectedLayerIds());
    emit editsChanged();
    qCInfo(lcScene, "transform cancelled");
}

} // namespace spatialae::ui
