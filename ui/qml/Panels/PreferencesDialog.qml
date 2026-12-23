import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Edit > Preferences: every application setting (AppSettings). Changes apply
// and are saved at once. Shortcuts have a dialog of their own.
StyledDialog {
    id: root

    required property AppSettings settings
    // The Keyboard Shortcuts button.
    signal shortcutsRequested()

    title: qsTr("Preferences")
    width: Math.min(680, (parent ? parent.width : 680) - 80)
    height: Math.min(600, (parent ? parent.height : 600) - 80)
    padding: 0
    standardButtons: Dialog.Close

    header: Column {
        Text {
            text: root.title
            padding: Theme.spacingLg
            bottomPadding: Theme.spacingSm
            color: Theme.textPrimary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXl
            font.weight: Font.DemiBold
        }
        TabBar {
            id: tabs
            leftPadding: Theme.spacingXs
            background: null
            StyledTabButton { text: qsTr("General") }
            StyledTabButton { text: qsTr("Viewport") }
        }
    }

    component Heading: Text {
        topPadding: Theme.spacingMd
        color: Theme.textSecondary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeXs
        font.weight: Font.DemiBold
        font.capitalization: Font.AllUppercase
        font.letterSpacing: 0.7
    }
    component Note: Text {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.textSecondary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm
    }
    component Step: RowLayout {
        id: step
        property string label
        property string unit
        property real value
        property int decimals: 2
        signal committed(real value)
        spacing: Theme.spacingSm
        Text {
            Layout.preferredWidth: 150
            text: step.label
            color: Theme.textPrimary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeMd
        }
        NumberField {
            Layout.preferredWidth: 80
            value: step.value
            decimals: step.decimals
            onCommitted: v => step.committed(v)
        }
        Text {
            text: step.unit
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
    }

    StackLayout {
        anchors.fill: parent
        anchors.margins: Theme.spacingLg
        currentIndex: tabs.currentIndex

        // --- General ---------------------------------------------------------
        ColumnLayout {
            spacing: Theme.spacingSm
            Heading { text: qsTr("After Effects") }
            StyledCheckBox {
                text: qsTr("Live sync with After Effects")
                checked: root.settings.liveSync
                onToggled: root.settings.liveSync = checked
            }
            Note {
                text: qsTr("Follow the active comp and its changes as they happen (Sync menu). Saved as last chosen; applies when SpatialAe starts.")
            }
            Heading { text: qsTr("Parenting") }
            StyledCheckBox {
                text: qsTr("Keep the layer's position when parenting")
                checked: root.settings.parentKeepsPosition
                onToggled: root.settings.parentKeepsPosition = checked
            }
            Note {
                text: qsTr("On: Position, Rotation and Scale change so the layer stays where it is, as After Effects' pick whip does. Off: the values stay and the layer moves with its new parent. Alt while dropping in the Scene panel does the other.")
            }
            Heading { text: qsTr("Animation") }
            StyledCheckBox {
                text: qsTr("Offset nulls for moves between keys")
                checked: root.settings.offsetNulls
                onToggled: root.settings.offsetNulls = checked
            }
            Note {
                text: qsTr("On: moving a camera or null in the viewport at a time between two of its Position keys does not add a key to it. A new 3D null, parented above it, carries the move instead: eased keys at the two neighbouring keys (no offset) and at the playhead (the move). The layer's own animation stays as it is. Moving that null between its keys does the same again.")
            }
            Heading { text: qsTr("Updates") }
            StyledCheckBox {
                text: qsTr("Check for updates when SpatialAe starts")
                checked: root.settings.checkForUpdates
                onToggled: root.settings.checkForUpdates = checked
            }
            Heading { text: qsTr("Keyboard") }
            StyledButton {
                text: qsTr("Keyboard Shortcuts\u2026")
                onClicked: {
                    root.close()
                    root.shortcutsRequested()
                }
            }
            Item { Layout.fillHeight: true }
            Note {
                text: root.settings.filePath.length > 0 ? qsTr("Saved in %1").arg(root.settings.filePath)
                                                        : qsTr("This session does not save preferences (test run).")
                color: Theme.textDisabled
            }
            StyledButton {
                text: qsTr("Reset Settings to Defaults")
                onClicked: root.settings.resetAll()
            }
        }

        // --- Viewport --------------------------------------------------------
        ColumnLayout {
            spacing: Theme.spacingSm
            Heading { text: qsTr("Show") }
            StyledCheckBox {
                text: qsTr("Grid and axes")
                checked: root.settings.showGrid
                onToggled: root.settings.showGrid = checked
            }
            StyledCheckBox {
                text: qsTr("Parent links")
                checked: root.settings.showParentLinks
                onToggled: root.settings.showParentLinks = checked
            }
            StyledCheckBox {
                text: qsTr("Camera and light names")
                checked: root.settings.showLabels
                onToggled: root.settings.showLabels = checked
            }
            StyledCheckBox {
                text: qsTr("2D layers")
                checked: root.settings.show2DLayers
                onToggled: root.settings.show2DLayers = checked
            }
            StyledCheckBox {
                text: qsTr("Light 3D models with the comp's After Effects lights (textured view)")
                checked: root.settings.useAeLights
                onToggled: root.settings.useAeLights = checked
            }
            Heading { text: qsTr("Transform gizmo") }
            StyledCheckBox {
                text: qsTr("Local axes")
                checked: root.settings.localAxes
                onToggled: root.settings.localAxes = checked
            }
            Note { text: qsTr("Snapping steps, used while Ctrl is held during a gizmo drag:") }
            Step {
                label: qsTr("Move")
                unit: qsTr("px")
                value: root.settings.snapMove
                onCommitted: v => root.settings.snapMove = v
            }
            Step {
                label: qsTr("Rotate")
                unit: qsTr("degrees")
                value: root.settings.snapRotate
                onCommitted: v => root.settings.snapRotate = v
            }
            Step {
                label: qsTr("Scale")
                unit: qsTr("%")
                value: root.settings.snapScale
                onCommitted: v => root.settings.snapScale = v
            }
            Item { Layout.fillHeight: true }
        }
    }
}
