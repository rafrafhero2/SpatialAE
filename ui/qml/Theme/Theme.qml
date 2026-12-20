pragma Singleton

import QtQuick

// Central design tokens. Components must read colors, spacing, typography and
// timing from here instead of hard-coding values.
QtObject {
    // --- Color: surfaces (darkest to lightest) ---------------------------
    readonly property color windowBackground: "#131416"
    readonly property color viewportBackground: "#101113"
    readonly property color panelBackground: "#1b1c1f"
    readonly property color panelHeader: "#1f2124"
    readonly property color toolbarBackground: "#1d1f22"
    readonly property color surfaceSunken: "#151619"
    readonly property color surfaceRaised: "#26282c"
    readonly property color surfaceHover: "#2d3035"
    readonly property color surfacePressed: "#363a40"
    readonly property color divider: "#2a2c31"
    readonly property color border: "#33363c"
    readonly property color overlay: "#e01b1c1f" // floating chips over the viewport
    readonly property color shadow: "#80000000"

    // --- Color: text ------------------------------------------------------
    readonly property color textPrimary: "#e4e6e9"
    readonly property color textSecondary: "#9a9fa7"
    readonly property color textDisabled: "#5a5f66"
    readonly property color textOnAccent: "#ffffff"

    // --- Color: accent and states ----------------------------------------
    readonly property color accent: "#4c8dff"
    readonly property color accentHover: "#649dff"
    readonly property color accentPressed: "#3b7af0"
    readonly property color accentMuted: "#2b4a80"
    readonly property color selection: "#1f3a66"       // selected row
    readonly property color selectionHover: "#25457a"
    readonly property color selectionMark: "#4c8dff"   // edge bar of a selected row
    readonly property color success: "#3fb97a"
    readonly property color warning: "#e0a63a"
    readonly property color error: "#e5534b"

    // After Effects' axes (the viewport's axis indicator).
    readonly property color axisX: "#e5534b"
    readonly property color axisY: "#57c26b"
    readonly property color axisZ: "#4c8dff"

    // Layer kinds (scene hierarchy, timeline). Keys of objectTypeName().
    function kindColor(kind) {
        switch (kind) {
        case "camera": return "#c9ced6"
        case "light": return "#e8c85a"
        case "null": return "#d46a5f"
        case "model": return "#a98ee0"
        default: return "#7f93ad"
        }
    }
    function kindIcon(kind) {
        switch (kind) {
        case "camera": return "camera"
        case "light": return "light"
        case "null": return "null"
        case "model": return "model"
        default: return "layer"
        }
    }

    // --- Spacing (4 px grid) --------------------------------------------
    readonly property int spacingXxs: 2
    readonly property int spacingXs: 4
    readonly property int spacingSm: 8
    readonly property int spacingMd: 12
    readonly property int spacingLg: 16
    readonly property int spacingXl: 24

    // --- Shape ----------------------------------------------------------
    readonly property int radiusSm: 4
    readonly property int radiusMd: 6
    readonly property int radiusLg: 8

    // --- Layout ---------------------------------------------------------
    readonly property int toolbarHeight: 44
    readonly property int statusBarHeight: 24
    readonly property int panelHeaderHeight: 30
    readonly property int rowHeight: 26
    readonly property int controlHeight: 28
    readonly property int sidePanelWidth: 270
    readonly property int sidePanelMinWidth: 200
    readonly property int timelineHeight: 210
    readonly property int timelineMinHeight: 110
    readonly property int timelineNameWidth: 210
    readonly property int iconSize: 16

    // --- Typography -----------------------------------------------------
    readonly property string fontFamily: "Segoe UI"
    readonly property string monoFamily: "Consolas"
    readonly property int fontSizeXs: 10
    readonly property int fontSizeSm: 11
    readonly property int fontSizeMd: 12
    readonly property int fontSizeLg: 14
    readonly property int fontSizeXl: 18

    // --- Motion ---------------------------------------------------------
    readonly property int durationFast: 120
    readonly property int durationNormal: 200
    readonly property int durationSlow: 320
}
