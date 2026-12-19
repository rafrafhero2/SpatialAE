pragma Singleton

import QtQuick

// Central design tokens. Components must read colors, spacing, typography and
// timing from here instead of hard-coding values.
QtObject {
    // --- Color -----------------------------------------------------------
    readonly property color windowBackground: "#16171a"
    readonly property color panelBackground: "#1d1f23"
    readonly property color panelHeader: "#22252a"
    readonly property color surfaceRaised: "#2a2d33"
    readonly property color surfaceHover: "#32363d"
    readonly property color surfacePressed: "#3a3f47"
    readonly property color divider: "#2c2f35"
    readonly property color viewportBackground: "#121315"

    readonly property color textPrimary: "#e6e8eb"
    readonly property color textSecondary: "#9aa0a8"
    readonly property color textDisabled: "#5c6168"

    readonly property color accent: "#4c8dff"
    readonly property color accentMuted: "#2b4a80"
    readonly property color success: "#3fb97a"
    readonly property color warning: "#e0a63a"
    readonly property color error: "#e5534b"

    // --- Spacing (4 px grid) --------------------------------------------
    readonly property int spacingXs: 4
    readonly property int spacingSm: 8
    readonly property int spacingMd: 12
    readonly property int spacingLg: 16
    readonly property int spacingXl: 24

    // --- Shape ----------------------------------------------------------
    readonly property int radiusSm: 4
    readonly property int radiusMd: 6

    // --- Layout ---------------------------------------------------------
    readonly property int toolbarHeight: 40
    readonly property int statusBarHeight: 26
    readonly property int panelHeaderHeight: 30
    readonly property int sidePanelWidth: 260
    readonly property int sidePanelMinWidth: 180
    readonly property int timelineHeight: 180
    readonly property int timelineMinHeight: 90

    // --- Typography -----------------------------------------------------
    readonly property string fontFamily: "Segoe UI"
    readonly property int fontSizeSm: 11
    readonly property int fontSizeMd: 12
    readonly property int fontSizeLg: 14
    readonly property int fontSizeXl: 18

    // --- Motion ---------------------------------------------------------
    readonly property int durationFast: 120
    readonly property int durationNormal: 200
    readonly property int durationSlow: 320
}
