import QtQuick
import QtQuick.Controls

// Inspector: properties of the selection, or of the comp when nothing is
// selected. Content (sections of rows) is built in C++ (SceneViewModel).
//
// Rows of kind "values", "key" and "parent" are editable: edits are pending
// in SceneViewModel (shown in the scene as a preview) until Commit.
PanelFrame {
    id: root

    required property SceneViewModel sceneModel
    // Why the last edit was refused (UI state only).
    property string editError

    function report(error) {
        root.editError = error
    }

    Connections {
        target: root.sceneModel
        function onSelectionChanged() { root.editError = "" }
    }

    title: qsTr("Inspector")
    iconName: "info"

    Flickable {
        id: flick
        anchors.fill: parent
        visible: root.sceneModel.hasScene
        clip: true
        contentWidth: width
        contentHeight: content.implicitHeight + Theme.spacingLg
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        Column {
            id: content
            x: Theme.spacingMd
            y: Theme.spacingSm
            width: flick.width - Theme.spacingMd * 2
            spacing: Theme.spacingMd

            Column {
                width: parent.width
                spacing: 2
                Text {
                    width: parent.width
                    text: root.sceneModel.inspectorTitle
                    color: Theme.textPrimary
                    elide: Text.ElideRight
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeLg
                    font.weight: Font.DemiBold
                }
                Text {
                    width: parent.width
                    text: root.sceneModel.inspectorSubtitle
                    color: Theme.textSecondary
                    elide: Text.ElideRight
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                }
            }

            SyncNotices {
                width: parent.width
                sceneModel: root.sceneModel
            }

            // The last commit's result, and refused edits.
            Rectangle {
                width: parent.width
                visible: root.editError.length > 0 || root.sceneModel.commitReport.length > 0
                implicitHeight: notice.implicitHeight + Theme.spacingSm * 2
                radius: Theme.radiusSm
                color: Theme.surfaceRaised
                border.width: 1
                border.color: root.editError.length > 0 || !root.sceneModel.commitReportOk ? Theme.warning
                                                                                         : Theme.success
                Column {
                    id: notice
                    x: Theme.spacingSm
                    y: Theme.spacingSm
                    width: parent.width - Theme.spacingSm * 2 - 14
                    spacing: 3
                    Text {
                        width: parent.width
                        visible: root.editError.length > 0
                        text: qsTr("Not changed: %1").arg(root.editError)
                        color: Theme.warning
                        wrapMode: Text.Wrap
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeSm
                    }
                    Repeater {
                        model: root.editError.length > 0 ? [] : root.sceneModel.commitReport
                        delegate: Text {
                            required property string modelData
                            required property int index
                            width: notice.width
                            text: modelData
                            color: index === 0 ? Theme.textPrimary : Theme.textSecondary
                            wrapMode: Text.Wrap
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeSm
                        }
                    }
                }
                Icon {
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 5
                    name: "close"
                    size: 12
                    color: closeMouse.containsMouse ? Theme.textPrimary : Theme.textSecondary
                    MouseArea {
                        id: closeMouse
                        anchors.fill: parent
                        anchors.margins: -4
                        hoverEnabled: true
                        onClicked: {
                            root.editError = ""
                            root.sceneModel.clearCommitReport()
                        }
                    }
                }
            }

            Repeater {
                model: root.sceneModel.inspectorSections

                delegate: Column {
                    id: sectionItem
                    required property var modelData
                    width: content.width
                    spacing: 3

                    Rectangle {
                        width: parent.width
                        height: 1
                        color: Theme.divider
                    }
                    Text {
                        topPadding: Theme.spacingXs
                        bottomPadding: Theme.spacingXxs
                        text: sectionItem.modelData.title
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeXs
                        font.weight: Font.DemiBold
                        font.capitalization: Font.AllUppercase
                        font.letterSpacing: 0.7
                    }

                    Repeater {
                        model: sectionItem.modelData.rows

                        delegate: Item {
                            id: rowItem
                            required property var modelData
                            readonly property bool fullWidth: modelData.label.length === 0
                            readonly property color toneColor: modelData.tone === "warning" ? Theme.warning
                                                             : modelData.tone === "good" ? Theme.success
                                                             : modelData.tone === "muted" ? Theme.textSecondary
                                                             : Theme.textPrimary
                            width: content.width
                            implicitHeight: Math.max(labelText.implicitHeight, valueColumn.implicitHeight) + 2

                            Text {
                                id: labelText
                                visible: !rowItem.fullWidth
                                width: Math.min(110, rowItem.width * 0.42)
                                text: rowItem.modelData.label
                                color: Theme.textSecondary
                                elide: Text.ElideRight
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeSm
                            }

                            Column {
                                id: valueColumn
                                x: rowItem.fullWidth ? 0 : labelText.width + Theme.spacingSm
                                width: rowItem.width - x
                                spacing: 2

                                readonly property string kind: rowItem.modelData.kind || ""
                                readonly property bool editable: !!rowItem.modelData.editable

                                // After Effects changed what this edit touches.
                                Text {
                                    width: parent.width
                                    visible: !!rowItem.modelData.conflict
                                    text: qsTr("\u26a0 Conflict: changed in After Effects too")
                                    color: Theme.warning
                                    wrapMode: Text.Wrap
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeSm
                                }
                                Text {
                                    width: parent.width
                                    visible: text.length > 0 && valueColumn.kind !== "values"
                                             && valueColumn.kind !== "parent"
                                    text: rowItem.modelData.value
                                    color: rowItem.modelData.edited ? Theme.accent : rowItem.toneColor
                                    wrapMode: Text.Wrap
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeSm
                                }

                                // A property's values at the current time, and its key toggle.
                                Row {
                                    visible: valueColumn.kind === "values"
                                    width: parent.width
                                    spacing: 3
                                    Repeater {
                                        model: valueColumn.kind === "values" ? rowItem.modelData.numbers : []
                                        delegate: NumberField {
                                            required property real modelData
                                            required property int index
                                            width: (valueColumn.width - keyToggle.width - 3 * rowItem.modelData.numbers.length)
                                                   / Math.max(1, rowItem.modelData.numbers.length)
                                            value: modelData
                                            edited: !!rowItem.modelData.edited
                                            enabled: valueColumn.editable
                                            ToolTip.visible: hovered && !enabled && (rowItem.modelData.reason || "").length > 0
                                            ToolTip.delay: 500
                                            ToolTip.text: rowItem.modelData.reason
                                            onCommitted: v => root.report(root.sceneModel.setComponent(
                                                             rowItem.modelData.objectId, rowItem.modelData.property,
                                                             rowItem.modelData.dimension, index, v))
                                        }
                                    }
                                    Text {
                                        id: keyToggle
                                        width: 16
                                        height: 22
                                        text: rowItem.modelData.keyHere ? "\u25c6" : "\u25c7"
                                        color: !rowItem.modelData.canKey ? Theme.textDisabled
                                             : rowItem.modelData.keyed ? Theme.warning : Theme.textSecondary
                                        horizontalAlignment: Text.AlignHCenter
                                        verticalAlignment: Text.AlignVCenter
                                        font.pixelSize: Theme.fontSizeMd
                                        MouseArea {
                                            id: keyMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            enabled: !!rowItem.modelData.canKey
                                            onClicked: root.report(root.sceneModel.toggleKeyAtCurrentTime(
                                                           rowItem.modelData.objectId, rowItem.modelData.property,
                                                           rowItem.modelData.dimension))
                                        }
                                        ToolTip.visible: keyMouse.containsMouse
                                        ToolTip.delay: 500
                                        ToolTip.text: rowItem.modelData.keyHere
                                                      ? qsTr("Remove the keyframe at the current time")
                                                      : qsTr("Add a keyframe at the current time")
                                    }
                                }

                                // One keyframe: interpolation, Easy Ease, delete.
                                Row {
                                    visible: valueColumn.kind === "key"
                                    width: parent.width
                                    spacing: 3
                                    Repeater {
                                        model: valueColumn.kind === "key" ? ["in", "out"] : []
                                        delegate: ComboBox {
                                            required property string modelData
                                            readonly property string side: modelData
                                            width: (valueColumn.width - 3) / 2
                                            height: 22
                                            font.pixelSize: Theme.fontSizeSm
                                            enabled: valueColumn.editable
                                            model: ["linear", "bezier", "hold"]
                                            currentIndex: Math.max(0, model.indexOf(rowItem.modelData[side]))
                                            ToolTip.visible: hovered
                                            ToolTip.delay: 500
                                            ToolTip.text: side === "in" ? qsTr("Incoming interpolation")
                                                                        : qsTr("Outgoing interpolation")
                                            onActivated: i => root.report(root.sceneModel.setKeyInterpolation(
                                                              rowItem.modelData.objectId, rowItem.modelData.property,
                                                              rowItem.modelData.dimension, rowItem.modelData.keyIndex,
                                                              side === "in" ? model[i] : rowItem.modelData["in"],
                                                              side === "out" ? model[i] : rowItem.modelData["out"]))
                                        }
                                    }
                                }
                                Row {
                                    visible: valueColumn.kind === "key"
                                    spacing: 3
                                    ToolbarButton {
                                        implicitHeight: 22
                                        text: qsTr("Easy Ease")
                                        enabled: valueColumn.editable
                                        toolTipText: qsTr("Bezier in and out, speed 0, 33.33 % influence (AE's Easy Ease)")
                                        onClicked: root.report(root.sceneModel.easyEase(
                                                       rowItem.modelData.objectId, rowItem.modelData.property,
                                                       rowItem.modelData.dimension, rowItem.modelData.keyIndex))
                                    }
                                    ToolbarButton {
                                        implicitHeight: 22
                                        text: qsTr("Delete")
                                        enabled: valueColumn.editable
                                        toolTipText: qsTr("Delete this keyframe")
                                        onClicked: root.report(root.sceneModel.deleteKey(
                                                       rowItem.modelData.objectId, rowItem.modelData.property,
                                                       rowItem.modelData.dimension, rowItem.modelData.keyIndex))
                                    }
                                }

                                // The parent layer.
                                Column {
                                    visible: valueColumn.kind === "parent"
                                    width: parent.width
                                    spacing: 2
                                    ComboBox {
                                        id: parentBox
                                        width: parent.width
                                        height: 24
                                        font.pixelSize: Theme.fontSizeSm
                                        enabled: valueColumn.editable
                                        textRole: "name"
                                        valueRole: "id"
                                        model: valueColumn.kind === "parent"
                                               ? root.sceneModel.parentChoices(rowItem.modelData.objectId) : []
                                        Component.onCompleted: currentIndex = indexOfValue(rowItem.modelData.parentObjectId)
                                        onActivated: root.report(root.sceneModel.setParent(
                                                         rowItem.modelData.objectId, currentValue, keepPosition.checked))
                                    }
                                    CheckBox {
                                        id: keepPosition
                                        visible: valueColumn.editable
                                        text: qsTr("Keep position")
                                        checked: true
                                        padding: 0
                                        font.pixelSize: Theme.fontSizeSm
                                        ToolTip.visible: hovered
                                        ToolTip.delay: 500
                                        ToolTip.text: qsTr("On: also change Position, Rotation and Scale so the layer stays where it is (as AE's pick whip). Off: keep the values; the layer moves with its new parent.")
                                    }
                                    Text {
                                        width: parent.width
                                        visible: !!rowItem.modelData.edited
                                        text: qsTr("In After Effects: %1").arg(rowItem.modelData.baseParent || "")
                                        color: Theme.textSecondary
                                        elide: Text.ElideRight
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeSm
                                    }
                                }

                                Text {
                                    width: parent.width
                                    visible: (valueColumn.kind === "values" || valueColumn.kind === "parent")
                                             && !valueColumn.editable && (rowItem.modelData.reason || "").length > 0
                                    text: rowItem.modelData.reason || ""
                                    color: Theme.textDisabled
                                    wrapMode: Text.Wrap
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeSm - 1
                                }

                                Flow {
                                    width: parent.width
                                    spacing: 3
                                    visible: rowItem.modelData.badges.length > 0
                                    Repeater {
                                        model: rowItem.modelData.badges
                                        delegate: Rectangle {
                                            required property string modelData
                                            implicitWidth: badgeText.implicitWidth + 8
                                            implicitHeight: badgeText.implicitHeight + 2
                                            radius: Theme.radiusSm
                                            color: Theme.surfaceRaised
                                            Text {
                                                id: badgeText
                                                anchors.centerIn: parent
                                                text: parent.modelData
                                                color: parent.modelData.indexOf("expression") === 0 || parent.modelData.indexOf("key") > 0
                                                       ? Theme.warning : Theme.textSecondary
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeSm - 1
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    EmptyState {
        anchors.fill: parent
        visible: !root.sceneModel.hasScene
        iconName: "info"
        title: qsTr("Nothing to inspect")
        message: qsTr("Read a composition from After Effects to see its layers' properties.")
    }
}
