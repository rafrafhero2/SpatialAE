pragma Singleton

import QtQuick

// Central design tokens. Components must read colors, spacing, typography and
// timing from here instead of hard-coding values.
QtObject {
    // Colors are After Effects' own, measured from the pixels of After
    // Effects 26.3's dark UI (Windows, its darkest brightness setting) on
    // 2026-12-20; "derived" marks the few states that were not on screen,
    // mixed from the measured ones. docs/ui-colors.md lists where each was read.

    // --- Color: surfaces (darkest to lightest) ---------------------------
    readonly property color windowBackground: "#000000"   // AE: gaps between panels
    readonly property color viewportBackground: "#161616" // AE: timeline track area (darkest)
    readonly property color panelBackground: "#1d1d1d"    // AE: every panel and the tool bar
    readonly property color panelHeader: "#1d1d1d"        // AE: panel tab row
    readonly property color toolbarBackground: "#1d1d1d"  // AE: tool bar
    readonly property color surfaceSunken: "#0e0e0e"      // AE: search field and input wells
    readonly property color surfaceRaised: "#303030"      // AE: timeline layer row
    readonly property color menuBackground: "#232323"     // derived: menus and lists over the panels
    readonly property color surfaceHover: "#3c3c3c"       // derived: hovered buttons/controls
    readonly property color rowHover: "#252525"           // derived: subtle hover for timeline/hierarchy rows
    readonly property color surfacePressed: "#4b4b4b"     // AE: selected layer row
    readonly property color divider: "#0e0e0e"            // AE: lines inside panels
    readonly property color border: "#303030"             // AE: raised edges
    readonly property color overlay: "#eb1d1d1d"          // panel gray, for chips over the viewport
    readonly property color shadow: "#80000000"

    // --- Color: text ------------------------------------------------------
    readonly property color textPrimary: "#d0d0d0"   // AE: active tab and panel titles
    readonly property color textSecondary: "#b0b0b0" // AE: labels, layer names, menus
    readonly property color textDisabled: "#6b6b6b"  // derived: dimmed labels
    readonly property color textOnAccent: "#ffffff"

    // --- Color: accent and states ----------------------------------------
    readonly property color accent: "#2d8ceb"        // AE: Adobe blue (buttons, banners)
    readonly property color accentHover: "#4096f3"   // AE: current-time indicator, editable values
    readonly property color accentPressed: "#066ce7" // AE: the active tool's button
    readonly property color accentMuted: "#244f7a"   // derived: accent at 45 % over the panel gray
    readonly property color valueText: "#4096f3"     // AE: editable (scrubbable) numbers
    readonly property color playhead: "#4096f3"      // AE: current-time indicator
    readonly property color selection: "#4b4b4b"     // AE: selected layer row
    readonly property color selectionHover: "#555555" // derived
    readonly property color selectionMark: "#4096f3" // edge bar of a selected row
    readonly property color success: "#3fb97a"
    readonly property color warning: "#e0a63a"
    readonly property color error: "#e5534b"

    // After Effects' axes (gizmo, axis indicator, grid): red, green, blue.
    readonly property color axisX: "#e5534b"
    readonly property color axisY: "#57c26b"
    readonly property color axisZ: "#4096f3"
    // SpatialAe camera rigs (never AE cameras): viewport::kRigColor.
    readonly property color cameraRig: "#45d1bd"
    readonly property color cameraPath: "#fab847"
    // Focus aids (viewport only): plane (viewport::kFocusColor), peaking, and
    // the blur map in front of and behind the sharp range.
    readonly property color focusPlane: "#fa5c9e"
    readonly property color guideLine: "#a6ffffff"  // framing guides over the camera view
    readonly property color guideFrame: "#59ffffff" // the comp frame they belong to
    readonly property color focusPeaking: "#ff3d8b"
    readonly property color blurInFront: "#3f7bff"
    readonly property color blurBehind: "#ff9a2e"

    // Keyframes (timeline diamonds, Inspector key buttons, Graph Editor).
    readonly property color keyframe: "#b4b4b4"         // AE: unselected keyframe
    readonly property color keyframeSelected: "#4096f3" // AE: selected keyframe (blue)
    readonly property color keyframeAnimated: "#e0a63a" // a stopwatch that is on
    readonly property color graphBackground: "#1b1b1b"
    readonly property color graphGrid: "#2a2a2a"
    readonly property color graphGridStrong: "#3a3a3a"
    readonly property color graphSpeed: "#d9d9d9"       // a motion path's speed curve
    readonly property color graphW: "#c678dd"           // a fourth dimension
    readonly property color graphHandle: "#f2d16b"

    // Keyboard Shortcuts, as After Effects' own dialog draws it.
    readonly property color keyApplication: "#744ac4"
    readonly property color keyPanel: "#1fb58f"
    readonly property color keyHeld: "#0d66d0"
    readonly property color keyFree: "#6e6e6e"
    readonly property color keyModifier: "#4b4b4b"
    readonly property color keyName: "#101010"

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

    // Graph Editor: a dragged handle this close (px) to zero speed snaps to it.
    readonly property int graphSnapPx: 6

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
