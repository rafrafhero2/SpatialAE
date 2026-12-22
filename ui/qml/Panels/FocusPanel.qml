import QtQuick
import QtQuick.Controls

// The focus tools of the viewport: the focused camera's values, click to
// focus, rack focus, and the viewport's focus aids. Everything here talks to
// FocusTools; edits are pending After Effects edits (or the rig's own).
//
// Two kinds of things are kept apart: values After Effects gets on Commit,
// and aids only this viewport shows (docs/focus.md).
Rectangle {
    id: root

    required property FocusTools focusTools
    property bool hasSelection: false
    property real maximumHeight: 600
    readonly property var cam: root.focusTools.state
    readonly property bool available: root.cam.available === true
    signal closed()

    width: 300
    height: Math.min(content.implicitHeight + Theme.spacingMd * 2, Math.max(120, root.maximumHeight))
    radius: Theme.radiusMd
    color: Theme.panelBackground
    border.width: 1
    border.color: Theme.border

    // Clicks and wheel on the panel are not the viewport's.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: wheel => wheel.accepted = true
    }

    component Label: Text {
        color: Theme.textSecondary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm
        verticalAlignment: Text.AlignVCenter
    }
    component Note: Text {
        width: content.width
        wrapMode: Text.Wrap
        color: Theme.textSecondary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeXs
    }
    component Section: Column {
        property string text
        width: content.width
        topPadding: Theme.spacingXs
        spacing: Theme.spacingXs
        Rectangle { width: parent.width; height: 1; color: Theme.divider }
        Text {
            text: parent.text
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXs
            font.weight: Font.DemiBold
            font.capitalization: Font.AllUppercase
            font.letterSpacing: 0.7
        }
    }
    component Toggle: StyledCheckBox {
        height: 22
        padding: 0
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm
        ToolTip.delay: 600
        ToolTip.visible: hovered && ToolTip.text.length > 0
    }
    component ValueRow: Item {
        id: valueRow
        property string label
        property string name
        property string unit: "px"
        property real step: 1
        property bool editable: true
        width: content.width
        height: 24
        Label { anchors.verticalCenter: parent.verticalCenter; text: valueRow.label }
        NumberField {
            anchors.right: unitText.left
            anchors.rightMargin: Theme.spacingXs
            anchors.verticalCenter: parent.verticalCenter
            width: 74
            decimals: 1
            step: valueRow.step
            minimum: valueRow.name === "focusDistance" ? 1 : 0
            enabled: root.available && valueRow.editable
            value: root.cam[valueRow.name] ?? NaN
            onCommitted: v => root.focusTools.setValue(valueRow.name, v)
            onScrubStarted: {
                if (root.focusTools.beginDrag(valueRow.name).length > 0)
                    cancelScrub()
            }
            onScrubbed: d => root.focusTools.dragBy(d)
            onScrubFinished: d => root.focusTools.endDrag(d)
            onScrubCanceled: root.focusTools.cancelDrag()
        }
        Label {
            id: unitText
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            width: 16
            text: valueRow.unit
        }
    }
    // One end of the rack: what it is on, and how to choose it.
    component RackEnd: Item {
        id: rackEnd
        property string label
        property string end
        property var info: ({})
        property bool optional: false
        width: content.width
        height: 26
        Label { id: endLabel; anchors.verticalCenter: parent.verticalCenter; width: 34; text: rackEnd.label }
        Text {
            anchors.left: endLabel.right
            anchors.right: endButtons.left
            anchors.rightMargin: Theme.spacingXs
            anchors.verticalCenter: parent.verticalCenter
            elide: Text.ElideRight
            text: rackEnd.info.set || rackEnd.optional
                  ? qsTr("%1, %2 px").arg(rackEnd.info.label || "").arg(Math.round(rackEnd.info.distance || 0))
                  : qsTr("not chosen")
            color: rackEnd.info.set ? Theme.textPrimary : Theme.textDisabled
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
        Row {
            id: endButtons
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            ToolbarButton {
                visible: rackEnd.info.set === true
                iconName: "close"
                toolTipText: qsTr("Clear")
                onClicked: root.focusTools.clearRackEnd(rackEnd.end)
            }
            ToolbarButton {
                iconName: "layer"
                enabled: root.available && root.hasSelection
                toolTipText: qsTr("Use the selected layer (its anchor point)")
                onClicked: root.focusTools.setRackEndToSelection(rackEnd.end)
            }
            ToolbarButton {
                iconName: "target"
                enabled: root.available
                checked: root.focusTools.pickMode === rackEnd.end
                toolTipText: qsTr("Click it in the viewport")
                onClicked: root.focusTools.pickMode = checked ? "" : rackEnd.end
            }
        }
    }

    Flickable {
        anchors.fill: parent
        anchors.margins: Theme.spacingMd
        anchors.rightMargin: 0 // the scroll bar is in the margin
        contentHeight: content.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height
        ScrollBar.vertical: StyledScrollBar { policy: parent.interactive ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }

        Column {
            id: content
            width: parent.width - Theme.spacingMd
            spacing: Theme.spacingXs

            Item {
                width: parent.width
                height: 26
                Text {
                    anchors.left: parent.left
                    anchors.right: closeButton.left
                    anchors.verticalCenter: parent.verticalCenter
                    elide: Text.ElideRight
                    text: root.available ? qsTr("Focus: %1").arg(root.cam.name) : qsTr("Focus")
                    color: root.cam.kind === "rig" ? Theme.cameraRig : Theme.textPrimary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMd
                    font.weight: Font.DemiBold
                }
                ToolbarButton {
                    id: closeButton
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    iconName: "close"
                    toolTipText: qsTr("Close%1").arg(Keymap.hint("camera.focusPanel"))
                    onClicked: root.closed()
                }
            }
            Note { visible: !root.available; text: root.cam.why || "" }

            // --- What After Effects gets ---
            Toggle {
                enabled: root.available
                text: root.cam.kind === "rig" ? qsTr("Depth of Field (rig, sent on Commit)")
                                              : qsTr("Depth of Field (After Effects camera)")
                checked: root.cam.depthOfField === true
                onToggled: {
                    root.focusTools.setValue("depthOfField", checked)
                    checked = Qt.binding(() => root.cam.depthOfField === true)
                }
            }
            Note {
                visible: root.available && !root.cam.depthOfField
                color: Theme.warning
                text: qsTr("Off: After Effects renders every depth sharp. Focus Distance has no effect until it is on.")
            }
            ValueRow { label: root.cam.keyed ? qsTr("Focus Distance (keyed)") : qsTr("Focus Distance"); name: "focusDistance"; step: 2 }
            ValueRow { label: qsTr("Aperture"); name: "aperture"; step: 0.5 }
            ValueRow {
                visible: root.cam.blurLevelEditable === true
                label: qsTr("Blur Level")
                name: "blurLevel"
                unit: "%"
            }
            Row {
                spacing: Theme.spacingXs
                ToolbarButton {
                    iconName: "target"
                    text: qsTr("Click to Focus")
                    enabled: root.available
                    checked: root.focusTools.pickMode === "focus"
                    toolTipText: qsTr("Click what should be sharp%1. Keyed Focus Distance gets a key at the playhead").arg(Keymap.hint("camera.clickToFocus"))
                    onClicked: root.focusTools.pickMode = checked ? "" : "focus"
                }
                ToolbarButton {
                    iconName: "layer"
                    text: qsTr("On Selection")
                    enabled: root.available && root.hasSelection
                    toolTipText: qsTr("Focus on the selected layer's anchor point")
                    onClicked: root.focusTools.focusOnSelection()
                }
            }

            // --- Focus animation ---
            Section { text: qsTr("Focus animation") }
            RackEnd { label: qsTr("From"); end: "from"; info: root.focusTools.rackFrom; optional: true }
            RackEnd { label: qsTr("To"); end: "to"; info: root.focusTools.rackTo }
            Item {
                width: parent.width
                height: 26
                Label { anchors.verticalCenter: parent.verticalCenter; width: 34; text: qsTr("Over") }
                NumberField {
                    id: durationField
                    x: 34
                    anchors.verticalCenter: parent.verticalCenter
                    width: 48
                    property real seconds: 1
                    value: seconds
                    minimum: 0.01
                    scrubbable: false
                    onCommitted: v => seconds = Math.max(0.01, v)
                }
                Label { x: 86; anchors.verticalCenter: parent.verticalCenter; text: qsTr("s from playhead") }
                StyledComboBox {
                    id: easeBox
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: 88
                    height: 24
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                    textRole: "name"
                    valueRole: "ease"
                    model: [{ name: qsTr("Easy Ease"), ease: "easyEase" }, { name: qsTr("Linear"), ease: "linear" },
                            { name: qsTr("Cut"), ease: "hold" }]
                }
            }
            Toggle {
                id: replaceKeys
                text: qsTr("Replace keys in between")
                ToolTip.text: qsTr("Otherwise a range that already has Focus Distance keys is refused")
            }
            Row {
                spacing: Theme.spacingXs
                ToolbarButton {
                    text: qsTr("Rack Focus")
                    iconName: "key"
                    enabled: root.available && root.focusTools.rackTo.set === true
                    toolTipText: qsTr("Two Focus Distance keys, each measured at its own time")
                    onClicked: root.focusTools.createRack(durationField.seconds, easeBox.currentValue, replaceKeys.checked)
                }
                ToolbarButton {
                    text: qsTr("Follow Selection")
                    iconName: "path"
                    enabled: root.available && root.hasSelection
                    toolTipText: qsTr("Keeps the selected layer in focus for that time, with as many keys as its movement needs")
                    onClicked: root.focusTools.followSelection(durationField.seconds, replaceKeys.checked)
                }
            }
            Note {
                visible: root.focusTools.message.length > 0
                text: root.focusTools.message
                color: root.focusTools.problem ? Theme.warning : Theme.textPrimary
            }

            // --- What only the viewport shows ---
            Section { text: qsTr("Viewport aids (not rendered)") }
            Toggle {
                text: qsTr("Focus plane and sharp range")
                enabled: root.available
                checked: root.focusTools.planeShown
                onToggled: root.focusTools.planeShown = checked
            }
            Toggle {
                text: qsTr("Focus peaking")
                enabled: root.available
                checked: root.focusTools.peakingShown
                onToggled: root.focusTools.peakingShown = checked
                ToolTip.text: qsTr("Colours edges estimated to be in focus. Most useful in the Textured view%1").arg(Keymap.hint("camera.focusPeaking"))
            }
            Toggle {
                text: qsTr("Blur map")
                enabled: root.available
                checked: root.focusTools.blurMapShown
                onToggled: root.focusTools.blurMapShown = checked
                ToolTip.text: qsTr("Tints what is estimated to blur, stronger with more blur: in front of the sharp range, and behind it")
            }
            Note {
                visible: root.available
                text: root.cam.sharpToInfinity
                      ? qsTr("Estimated sharp from %1 px to infinity.").arg(Math.round(root.cam.sharpNear || 0))
                      : qsTr("Estimated sharp from %1 to %2 px (under 1 px of blur); up to %3 px of blur far away.")
                            .arg(Math.round(root.cam.sharpNear || 0)).arg(Math.round(root.cam.sharpFar || 0))
                            .arg((root.cam.farBlur || 0).toFixed(1))
            }
            Note {
                text: qsTr("The plane's distance is exact. Blur is a lens estimate: SpatialAe does not show After Effects' "
                           + "depth of field, and Focus Area Width and Near / Far Blur Level cannot be read. Check the look in "
                           + "After Effects.")
            }
        }
    }
}
