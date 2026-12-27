#pragma once

#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QVariant>
#include <QtQml/qqmlregistration.h>

#include <memory>

class QSettings;

namespace spatialae::ui {

// The application's preferences (Edit > Preferences), saved as they change.
//
// Stored in an INI file (Application: %LOCALAPPDATA%\SpatialAe\settings.ini).
// With an empty path nothing is read or written: the defaults are used
// (smoke test, unit tests). Values out of range are clamped when set and
// when read, so a hand-edited file cannot break the editor.
//
// Created by C++ and handed to Main.qml; the application also applies the
// settings that C++ view models own (live sync, parent links, snapping).
class AppSettings final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("AppSettings is provided by the application.")

    // General
    // Live sync with After Effects when SpatialAe starts (and as last set).
    // Look for a newer version when SpatialAe starts.
    Q_PROPERTY(bool checkForUpdates READ checkForUpdates WRITE setCheckForUpdates NOTIFY changed)
    Q_PROPERTY(bool liveSync READ liveSync WRITE setLiveSync NOTIFY changed)
    // Parenting (Inspector, Scene panel drops): keep the layer where it is
    // (AE's pick whip) or keep its values.
    Q_PROPERTY(bool parentKeepsPosition READ parentKeepsPosition WRITE setParentKeepsPosition NOTIFY changed)
    // Animation: moving a camera or null between two of its Position keys
    // puts the move on a new offset null the layer is parented to.
    Q_PROPERTY(bool offsetNulls READ offsetNulls WRITE setOffsetNulls NOTIFY changed)
    // Viewport
    Q_PROPERTY(bool showGrid READ showGrid WRITE setShowGrid NOTIFY changed)
    Q_PROPERTY(bool showLabels READ showLabels WRITE setShowLabels NOTIFY changed)
    // Viewport shading: Cards (false, default) or Textured.
    Q_PROPERTY(bool texturedView READ texturedView WRITE setTexturedView NOTIFY changed)
    // 2D layers in the viewport (cards, or snapshots in the textured view).
    Q_PROPERTY(bool show2DLayers READ show2DLayers WRITE setShow2DLayers NOTIFY changed)
    // Textured view: the comp's After Effects lights light the models when it
    // has any (true, default), or always the studio light.
    Q_PROPERTY(bool useAeLights READ useAeLights WRITE setUseAeLights NOTIFY changed)
    // Framing guides over a camera view (SafeGuides.qml); never in AE.
    Q_PROPERTY(bool guideThirds READ guideThirds WRITE setGuideThirds NOTIFY changed)
    Q_PROPERTY(bool guideSafeAreas READ guideSafeAreas WRITE setGuideSafeAreas NOTIFY changed)
    Q_PROPERTY(bool guideCenter READ guideCenter WRITE setGuideCenter NOTIFY changed)
    // Who saved camera rig presets are by (the last one typed).
    Q_PROPERTY(QString presetAuthor READ presetAuthor WRITE setPresetAuthor NOTIFY changed)
    Q_PROPERTY(bool showParentLinks READ showParentLinks WRITE setShowParentLinks NOTIFY changed)
    Q_PROPERTY(bool localAxes READ localAxes WRITE setLocalAxes NOTIFY changed)
    // Gizmo snapping (Ctrl while dragging): px, degrees, percent.
    Q_PROPERTY(double snapMove READ snapMove WRITE setSnapMove NOTIFY changed)
    Q_PROPERTY(double snapRotate READ snapRotate WRITE setSnapRotate NOTIFY changed)
    Q_PROPERTY(double snapScale READ snapScale WRITE setSnapScale NOTIFY changed)
    // Where the settings are saved (empty: not saved).
    Q_PROPERTY(QString filePath READ filePath CONSTANT)

public:
    explicit AppSettings(const QString &filePath, QObject *parent = nullptr);
    ~AppSettings() override;

    [[nodiscard]] bool checkForUpdates() const { return m_checkForUpdates; }
    void setCheckForUpdates(bool on);
    [[nodiscard]] bool liveSync() const { return m_liveSync; }
    void setLiveSync(bool on);
    [[nodiscard]] bool parentKeepsPosition() const { return m_parentKeepsPosition; }
    void setParentKeepsPosition(bool on);
    [[nodiscard]] bool offsetNulls() const { return m_offsetNulls; }
    void setOffsetNulls(bool on);
    [[nodiscard]] bool showGrid() const { return m_showGrid; }
    void setShowGrid(bool on);
    [[nodiscard]] bool showLabels() const { return m_showLabels; }
    [[nodiscard]] bool texturedView() const { return m_texturedView; }
    void setTexturedView(bool on);
    void setShowLabels(bool on);
    [[nodiscard]] bool show2DLayers() const { return m_show2DLayers; }
    void setShow2DLayers(bool on);
    [[nodiscard]] bool useAeLights() const { return m_useAeLights; }
    void setUseAeLights(bool on);
    [[nodiscard]] bool guideThirds() const { return m_guideThirds; }
    void setGuideThirds(bool on);
    [[nodiscard]] bool guideSafeAreas() const { return m_guideSafeAreas; }
    void setGuideSafeAreas(bool on);
    [[nodiscard]] bool guideCenter() const { return m_guideCenter; }
    void setGuideCenter(bool on);
    [[nodiscard]] QString presetAuthor() const { return m_presetAuthor; }
    void setPresetAuthor(const QString &name);
    [[nodiscard]] bool showParentLinks() const { return m_showParentLinks; }
    void setShowParentLinks(bool on);
    [[nodiscard]] bool localAxes() const { return m_localAxes; }
    void setLocalAxes(bool on);
    [[nodiscard]] double snapMove() const { return m_snapMove; }
    void setSnapMove(double px);
    [[nodiscard]] double snapRotate() const { return m_snapRotate; }
    void setSnapRotate(double degrees);
    [[nodiscard]] double snapScale() const { return m_snapScale; }
    void setSnapScale(double percent);
    [[nodiscard]] QString filePath() const { return m_filePath; }

    // Every setting back to its default (shortcuts are separate).
    Q_INVOKABLE void resetAll();

    // Ranges (also used by the Preferences dialog).
    static constexpr double kSnapMoveMin = 0.01, kSnapMoveMax = 10000.0;
    static constexpr double kSnapRotateMin = 0.1, kSnapRotateMax = 180.0;
    static constexpr double kSnapScaleMin = 0.1, kSnapScaleMax = 1000.0;

signals:
    void changed();

private:
    void load();
    void save(const QString &key, const QVariant &value);
    template<typename T> void assign(T &field, T value, const char *key);

    QString m_filePath;
    std::unique_ptr<QSettings> m_store;
    bool m_checkForUpdates = true;
    bool m_liveSync = true;
    bool m_parentKeepsPosition = true;
    bool m_offsetNulls = true;
    bool m_showGrid = true;
    bool m_showLabels = true;
    bool m_texturedView = false;
    bool m_show2DLayers = true;
    bool m_useAeLights = true;
    bool m_guideThirds = false;
    QString m_presetAuthor;
    bool m_guideSafeAreas = false;
    bool m_guideCenter = false;
    bool m_showParentLinks = true;
    bool m_localAxes = false;
    double m_snapMove = 10.0;
    double m_snapRotate = 15.0;
    double m_snapScale = 10.0;
};

} // namespace spatialae::ui
