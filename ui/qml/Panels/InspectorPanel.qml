import QtQuick
import QtQuick.Controls

// Inspector: properties of the selection, or of the comp when nothing is
// selected. Content (sections of rows) is built in C++ (SceneViewModel).
//
// Rows with a kind ("values", "toggle", "color", "name", "key", "parent")
// are editable: edits are pending in SceneViewModel (shown in the scene as a
// preview) until Commit. With several layers selected the rows they share
// change all of them (objectIds); values that differ show as a dash.
PanelFrame {
    id: root

    required property SceneViewModel sceneModel
    // Asks the window for the Save Rig Preset dialog.
    signal savePreset(string rigId)
    required property AppSettings settings
    // Why the last edit was refused (UI state only).
    property string editError

    function report(error) {
        root.editError = error
    }

    // The active item (the one selected last) is a camera rig.
    readonly property bool showsRig: root.sceneModel.showsRig

    // The rows, converted from C++ once per change: reading the property in
    // every row's bindings converted the whole list each time.
    readonly property var sections: root.showsRig ? []
        : Array.from(root.sceneModel.inspectorSections, s => ({ title: s.title, rows: Array.from(s.rows) }))

    // The scene re-sends its selection after every rebuild: only a different
    // selection drops the message.
    property string lastSelection: ""
    Connections {
        target: root.sceneModel
        function onSelectionChanged() {
            const now = JSON.stringify(root.sceneModel.selectedIds)
            if (now === root.lastSelection)
                return
            root.lastSelection = now
            root.editError = ""
        }
    }

    // A button of a keyframe row. A keyed layer shows dozens of rows, made
    // on every selection: plain items instead of Controls, and one shared
    // menu instead of a drop-down each, keep selecting quick.
    component RowButton: Rectangle {
        id: rowButton
        property string text
        property string tip
        property bool menu: false
        signal clicked()
        implicitWidth: rowButtonText.implicitWidth + Theme.spacingSm * 2
        height: 22
        radius: Theme.radiusSm
        color: !enabled ? "transparent" : rowButtonMouse.containsMouse ? Theme.surfaceHover : Theme.surfaceRaised
        Text {
            id: rowButtonText
            x: Theme.spacingSm
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - x * 2
            text: rowButton.text + (rowButton.menu ? "  \u25be" : "")
            elide: Text.ElideRight
            color: rowButton.enabled ? Theme.textPrimary : Theme.textDisabled
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
        MouseArea {
            id: rowButtonMouse
            anchors.fill: parent
            hoverEnabled: true
            onClicked: rowButton.clicked()
        }
        ToolTip.visible: rowButtonMouse.containsMouse && rowButton.tip.length > 0
        ToolTip.delay: 500
        ToolTip.text: rowButton.tip
    }
    StyledMenu {
        id: interpolationMenu
        property var row: ({})
        property string side
        function openFor(item, row, side) {
            interpolationMenu.row = row
            interpolationMenu.side = side
            interpolationMenu.popup(item, 0, item.height)
        }
        function pick(name) {
            const row = interpolationMenu.row
            root.report(root.sceneModel.setKeyInterpolation(row.objectId, row.property, row.dimension, row.keyIndex,
                                                            side === "in" ? name : row["in"],
                                                            side === "out" ? name : row["out"]))
        }
        StyledMenuItem { text: qsTr("Linear"); onTriggered: interpolationMenu.pick("linear") }
        StyledMenuItem { text: qsTr("Bezier"); onTriggered: interpolationMenu.pick("bezier") }
        StyledMenuItem { text: qsTr("Hold"); onTriggered: interpolationMenu.pick("hold") }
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
        ScrollBar.vertical: StyledScrollBar {}

        Column {
            id: content
            x: Theme.spacingMd
            y: Theme.spacingSm
            width: flick.width - Theme.spacingMd * 2
            spacing: Theme.spacingMd

            Column {
                width: parent.width
                visible: !root.showsRig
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

            // A camera rig: its values, keys, motion path and the way to AE.
            Loader {
                width: parent.width
                active: root.showsRig
                visible: active
                sourceComponent: RigInspector {
                    width: content.width
                    sceneModel: root.sceneModel
                    onSavePreset: rigId => root.savePreset(rigId)
                }
            }

            // An image made 3D.
            SolidInspector {
                width: parent.width
                visible: !root.showsRig && !!solid.available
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

            // Sections and rows are repeated by count, not by the arrays
            // themselves: a new selection or edit then updates the existing
            // rows in place instead of destroying and re-creating them (that
            // re-creation was most of a selection's cost), and a field being
            // scrubbed survives the preview updates.
            Repeater {
                model: root.sections.length

                delegate: Column {
                    id: sectionItem
                    required property int index
                    readonly property var modelData: root.sections[index] || ({ title: "", rows: [] })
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
                        model: sectionItem.modelData.rows.length

                        delegate: Item {
                            id: rowItem
                            required property int index
                            readonly property var modelData: sectionItem.modelData.rows[index]
                                                             || ({ label: "", value: "", badges: [] })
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
                                    visible: text.length > 0 && ["values", "parent", "toggle", "color", "name"]
                                                                    .indexOf(valueColumn.kind) < 0
                                    text: rowItem.modelData.value
                                    color: rowItem.modelData.edited ? Theme.accent : rowItem.toneColor
                                    wrapMode: Text.Wrap
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeSm
                                }

                                // A property's values at the current time, and its key toggle.
                                Loader {
                                    active: valueColumn.kind === "values"
                                    visible: active
                                    width: parent.width
                                    sourceComponent: Row {
                                        width: parent.width
                                        spacing: 3
                                        Repeater {
                                            model: rowItem.modelData.numbers ? rowItem.modelData.numbers.length : 0
                                            delegate: NumberField {
                                                required property int index
                                                width: (valueColumn.width - keyToggle.width - 22 - 3 * rowItem.modelData.numbers.length)
                                                       / Math.max(1, rowItem.modelData.numbers.length)
                                                value: rowItem.modelData.numbers ? rowItem.modelData.numbers[index] : NaN
                                                edited: !!rowItem.modelData.edited
                                                enabled: valueColumn.editable
                                                ToolTip.visible: hovered && !enabled && (rowItem.modelData.reason || "").length > 0
                                                ToolTip.delay: 500
                                                ToolTip.text: rowItem.modelData.reason
                                                onCommitted: v => root.report(root.sceneModel.setComponents(
                                                                 rowItem.modelData.objectIds, rowItem.modelData.property,
                                                                 rowItem.modelData.dimension, index, v))
                                                // Drag to change, as in AE: one undo step per drag.
                                                // Y (the second of X/Y/Z, or a separated Y) drags up/down.
                                                vertical: rowItem.modelData.dimension === 1
                                                          || (rowItem.modelData.dimension < 0 && index === 1
                                                              && rowItem.modelData.numbers.length >= 2)
                                                onScrubStarted: {
                                                    const why = root.sceneModel.beginScrub(
                                                        rowItem.modelData.objectIds, rowItem.modelData.property,
                                                        rowItem.modelData.dimension, index)
                                                    if (why.length > 0) {
                                                        cancelScrub()
                                                        root.report(why)
                                                    }
                                                }
                                                minimum: rowItem.modelData.min !== undefined ? rowItem.modelData.min : -Infinity
                                                maximum: rowItem.modelData.max !== undefined ? rowItem.modelData.max : Infinity
                                                onScrubbed: d => root.sceneModel.scrubBy(d)
                                                onScrubFinished: d => root.report(root.sceneModel.endScrub(d))
                                                onScrubCanceled: root.sceneModel.cancelScrub()
                                            }
                                        }
                                        Text {
                                            width: implicitWidth
                                            height: 22
                                            visible: (rowItem.modelData.unit || "").length > 0
                                            text: rowItem.modelData.unit || ""
                                            color: Theme.textDisabled
                                            verticalAlignment: Text.AlignVCenter
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeSm - 1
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
                                }

                                // One keyframe: interpolation, Easy Ease, delete.
                                Loader {
                                    active: valueColumn.kind === "key"
                                    visible: active
                                    width: parent.width
                                    sourceComponent: Column {
                                        width: parent.width
                                        spacing: 2
                                        Row {
                                            width: parent.width
                                            spacing: 3
                                            RowButton {
                                                width: (valueColumn.width - 3) / 2
                                                text: rowItem.modelData["in"] || ""
                                                menu: true
                                                enabled: valueColumn.editable
                                                tip: qsTr("Incoming interpolation")
                                                onClicked: interpolationMenu.openFor(this, rowItem.modelData, "in")
                                            }
                                            RowButton {
                                                width: (valueColumn.width - 3) / 2
                                                text: rowItem.modelData["out"] || ""
                                                menu: true
                                                enabled: valueColumn.editable
                                                tip: qsTr("Outgoing interpolation")
                                                onClicked: interpolationMenu.openFor(this, rowItem.modelData, "out")
                                            }
                                        }
                                        Row {
                                            spacing: 3
                                            RowButton {
                                                text: qsTr("Easy Ease")
                                                enabled: valueColumn.editable
                                                tip: qsTr("Bezier in and out, speed 0, 33.33 % influence (AE's Easy Ease)")
                                                onClicked: root.report(root.sceneModel.easyEase(
                                                               rowItem.modelData.objectId, rowItem.modelData.property,
                                                               rowItem.modelData.dimension, rowItem.modelData.keyIndex))
                                            }
                                            RowButton {
                                                text: qsTr("Delete")
                                                enabled: valueColumn.editable
                                                tip: qsTr("Delete this keyframe")
                                                onClicked: root.report(root.sceneModel.deleteKey(
                                                               rowItem.modelData.objectId, rowItem.modelData.property,
                                                               rowItem.modelData.dimension, rowItem.modelData.keyIndex))
                                            }
                                        }
                                    }
                                }

                                // An on/off property or layer switch.
                                Loader {
                                    active: valueColumn.kind === "toggle"
                                    visible: active
                                    width: parent.width
                                    sourceComponent: StyledCheckBox {
                                        enabled: valueColumn.editable
                                        padding: 0
                                        height: 22
                                        font.pixelSize: Theme.fontSizeSm
                                        text: rowItem.modelData.mixed ? qsTr("Mixed") : (rowItem.modelData.checked ? qsTr("On") : qsTr("Off"))
                                        tristate: false
                                        checkState: rowItem.modelData.mixed ? Qt.PartiallyChecked
                                                  : rowItem.modelData.checked ? Qt.Checked : Qt.Unchecked
                                        textColor: rowItem.modelData.edited ? Theme.accent : Theme.textPrimary
                                        // Mixed or off turns it on.
                                        nextCheckState: () => rowItem.modelData.mixed || !rowItem.modelData.checked
                                                              ? Qt.Checked : Qt.Unchecked
                                        onClicked: {
                                            const on = checkState === Qt.Checked
                                            const a = rowItem.modelData.action
                                            root.report(a === "property"
                                                ? root.sceneModel.setComponents(rowItem.modelData.objectIds,
                                                      rowItem.modelData.property, rowItem.modelData.dimension, 0, on ? 1 : 0)
                                                : root.sceneModel.setLayerSwitch(rowItem.modelData.objectIds, a, on))
                                        }
                                    }
                                }

                                // A color (#RRGGBB; AE's alpha is kept).
                                Loader {
                                    active: valueColumn.kind === "color"
                                    visible: active
                                    width: parent.width
                                    sourceComponent: Row {
                                        spacing: Theme.spacingSm
                                        Rectangle {
                                            width: 22
                                            height: 22
                                            radius: Theme.radiusSm
                                            color: rowItem.modelData.mixed ? "transparent" : (rowItem.modelData.hex || "transparent")
                                            border.width: 1
                                            border.color: Theme.divider
                                        }
                                        StyledTextField {
                                            width: 84
                                            height: 22
                                            padding: 2
                                            leftPadding: 4
                                            enabled: valueColumn.editable
                                            font.family: Theme.monoFamily
                                            font.pixelSize: Theme.fontSizeSm
                                            color: rowItem.modelData.edited ? Theme.textPrimary : Theme.valueText
                                            text: rowItem.modelData.mixed ? "" : (rowItem.modelData.hex || "")
                                            placeholderText: rowItem.modelData.mixed ? qsTr("Mixed") : ""
                                            validator: RegularExpressionValidator { regularExpression: /#?[0-9A-Fa-f]{0,6}/ }
                                            onAccepted: focus = false
                                            onEditingFinished: {
                                                if (text.replace("#", "").toUpperCase() !== (rowItem.modelData.hex || "").replace("#", ""))
                                                    root.report(root.sceneModel.setColor(rowItem.modelData.objectIds,
                                                                                         rowItem.modelData.property, text))
                                            }
                                        }
                                    }
                                }

                                // The layer's name.
                                Loader {
                                    active: valueColumn.kind === "name"
                                    visible: active
                                    width: parent.width
                                    sourceComponent: Column {
                                        width: parent.width
                                        spacing: 2
                                        StyledTextField {
                                            id: nameField
                                            width: parent.width
                                            height: 24
                                            padding: 2
                                            leftPadding: 4
                                            enabled: valueColumn.editable
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeSm
                                            color: rowItem.modelData.edited ? Theme.textPrimary : Theme.textPrimary
                                            text: rowItem.modelData.value || ""
                                            selectByMouse: true
                                            onAccepted: focus = false
                                            onEditingFinished: {
                                                if (text !== rowItem.modelData.value) {
                                                    const why = root.sceneModel.renameObject(rowItem.modelData.objectId, text)
                                                    root.report(why)
                                                    if (why.length > 0)
                                                        text = rowItem.modelData.value
                                                }
                                            }
                                            Keys.onEscapePressed: {
                                                text = rowItem.modelData.value
                                                focus = false
                                            }
                                            background: Rectangle {
                                                color: nameField.activeFocus ? Theme.surfaceSunken
                                                     : rowItem.modelData.edited ? Theme.accentMuted : Theme.surfaceRaised
                                                radius: Theme.radiusSm
                                            }
                                        }
                                        Text {
                                            width: parent.width
                                            visible: !!rowItem.modelData.edited
                                            text: qsTr("In After Effects: %1").arg(rowItem.modelData.baseName || "")
                                            color: Theme.textSecondary
                                            elide: Text.ElideRight
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeSm
                                        }
                                    }
                                }

                                // The parent layer.
                                Loader {
                                    active: valueColumn.kind === "parent"
                                    visible: active
                                    width: parent.width
                                    sourceComponent: Column {
                                        width: parent.width
                                        spacing: 2
                                        StyledComboBox {
                                            id: parentBox
                                            width: parent.width
                                            height: 24
                                            font.pixelSize: Theme.fontSizeSm
                                            enabled: valueColumn.editable
                                            textRole: "name"
                                            valueRole: "id"
                                            model: root.sceneModel.parentChoicesFor(rowItem.modelData.objectIds)
                                            displayText: rowItem.modelData.mixed ? qsTr("Mixed") : currentText
                                            // From the model itself, so it follows both new choices
                                            // and a new row (rows are reused across selections).
                                            currentIndex: {
                                                const choices = model || []
                                                for (let i = 0; i < choices.length; ++i)
                                                    if (choices[i].id === rowItem.modelData.parentObjectId)
                                                        return i
                                                return -1
                                            }
                                            onActivated: root.report(root.sceneModel.setParents(
                                                             rowItem.modelData.objectIds, currentValue, keepPosition.checked))
                                        }
                                        StyledCheckBox {
                                            id: keepPosition
                                            visible: valueColumn.editable
                                            text: qsTr("Keep position")
                                            checked: root.settings.parentKeepsPosition
                                            padding: 0
                                            font.pixelSize: Theme.fontSizeSm
                                            ToolTip.visible: hovered
                                            ToolTip.delay: 500
                                            ToolTip.text: qsTr("On: also change Position, Rotation and Scale so the layer stays where it is (as AE's pick whip). Off: keep the values; the layer moves with its new parent.")
                                        }
                                        Text {
                                            width: parent.width
                                            visible: !!rowItem.modelData.edited && rowItem.modelData.baseParent !== undefined
                                            text: qsTr("In After Effects: %1").arg(rowItem.modelData.baseParent || "")
                                            color: Theme.textSecondary
                                            elide: Text.ElideRight
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeSm
                                        }
                                    }
                                }

                                Text {
                                    width: parent.width
                                    visible: valueColumn.kind.length > 0 && valueColumn.kind !== "key"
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
