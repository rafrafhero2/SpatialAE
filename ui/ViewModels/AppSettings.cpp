#include "ViewModels/AppSettings.h"

#include <QtCore/QSettings>

#include <algorithm>
#include <cmath>

namespace raf3d::ui {

namespace {

double clampFinite(double v, double lo, double hi, double fallback)
{
    return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
}

} // namespace

AppSettings::AppSettings(const QString &filePath, QObject *parent)
    : QObject(parent)
    , m_filePath(filePath)
{
    if (!m_filePath.isEmpty()) {
        m_store = std::make_unique<QSettings>(m_filePath, QSettings::IniFormat);
        load();
    }
}

AppSettings::~AppSettings() = default;

void AppSettings::load()
{
    const QSettings &s = *m_store;
    auto flag = [&](const char *key, bool def) { return s.value(QLatin1String(key), def).toBool(); };
    auto real = [&](const char *key, double def, double lo, double hi) {
        bool ok = false;
        const double v = s.value(QLatin1String(key), def).toDouble(&ok);
        return ok ? clampFinite(v, lo, hi, def) : def;
    };
    m_liveSync = flag("general/liveSync", true);
    m_parentKeepsPosition = flag("general/parentKeepsPosition", true);
    m_offsetNulls = flag("animation/offsetNulls", true);
    m_showGrid = flag("viewport/showGrid", true);
    m_showLabels = flag("viewport/showLabels", true);
    m_texturedView = flag("viewport/textured", false);
    m_focusPlane = flag("viewport/focusPlane", false);
    m_focusPeaking = flag("viewport/focusPeaking", false);
    m_blurMap = flag("viewport/blurMap", false);
    m_showParentLinks = flag("viewport/showParentLinks", true);
    m_localAxes = flag("viewport/localAxes", false);
    m_snapMove = real("viewport/snapMove", 10.0, kSnapMoveMin, kSnapMoveMax);
    m_snapRotate = real("viewport/snapRotate", 15.0, kSnapRotateMin, kSnapRotateMax);
    m_snapScale = real("viewport/snapScale", 10.0, kSnapScaleMin, kSnapScaleMax);
}

void AppSettings::save(const QString &key, const QVariant &value)
{
    if (m_store) {
        m_store->setValue(key, value);
        m_store->sync();
    }
}

template<typename T> void AppSettings::assign(T &field, T value, const char *key)
{
    if (field == value)
        return;
    field = value;
    save(QLatin1String(key), QVariant::fromValue(value));
    emit changed();
}

void AppSettings::setLiveSync(bool on) { assign(m_liveSync, on, "general/liveSync"); }
void AppSettings::setParentKeepsPosition(bool on) { assign(m_parentKeepsPosition, on, "general/parentKeepsPosition"); }
void AppSettings::setOffsetNulls(bool on) { assign(m_offsetNulls, on, "animation/offsetNulls"); }
void AppSettings::setShowGrid(bool on) { assign(m_showGrid, on, "viewport/showGrid"); }
void AppSettings::setShowLabels(bool on) { assign(m_showLabels, on, "viewport/showLabels"); }
void AppSettings::setTexturedView(bool on) { assign(m_texturedView, on, "viewport/textured"); }
void AppSettings::setFocusPlane(bool on) { assign(m_focusPlane, on, "viewport/focusPlane"); }
void AppSettings::setFocusPeaking(bool on) { assign(m_focusPeaking, on, "viewport/focusPeaking"); }
void AppSettings::setBlurMap(bool on) { assign(m_blurMap, on, "viewport/blurMap"); }
void AppSettings::setShowParentLinks(bool on) { assign(m_showParentLinks, on, "viewport/showParentLinks"); }
void AppSettings::setLocalAxes(bool on) { assign(m_localAxes, on, "viewport/localAxes"); }

void AppSettings::setSnapMove(double px)
{
    assign(m_snapMove, clampFinite(px, kSnapMoveMin, kSnapMoveMax, m_snapMove), "viewport/snapMove");
}

void AppSettings::setSnapRotate(double degrees)
{
    assign(m_snapRotate, clampFinite(degrees, kSnapRotateMin, kSnapRotateMax, m_snapRotate), "viewport/snapRotate");
}

void AppSettings::setSnapScale(double percent)
{
    assign(m_snapScale, clampFinite(percent, kSnapScaleMin, kSnapScaleMax, m_snapScale), "viewport/snapScale");
}

void AppSettings::resetAll()
{
    setLiveSync(true);
    setParentKeepsPosition(true);
    setOffsetNulls(true);
    setShowGrid(true);
    setShowLabels(true);
    setTexturedView(false);
    setFocusPlane(false);
    setFocusPeaking(false);
    setBlurMap(false);
    setShowParentLinks(true);
    setLocalAxes(false);
    setSnapMove(10.0);
    setSnapRotate(15.0);
    setSnapScale(10.0);
}

} // namespace raf3d::ui
