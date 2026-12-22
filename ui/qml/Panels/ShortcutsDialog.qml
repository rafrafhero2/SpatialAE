import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Edit > Keyboard Shortcuts, laid out as After Effects' own dialog: presets
// and scope on top, the keyboard, then every command with its keys (left)
// and what the selected key does with each modifier (right). Edits are a
// copy (ShortcutEditor) until OK.
Dialog {
    id: root

    required property ShortcutRegistry registry
    readonly property ShortcutEditor editor: editor

    ShortcutEditor {
        id: editor
        registry: root.registry
    }

    title: qsTr("Keyboard Shortcuts")
    modal: true
    anchors.centerIn: Overlay.overlay
    width: Math.min(1240, (parent ? parent.width : 1240) - 32)
    height: Math.min(860, (parent ? parent.height : 860) - 32)
    padding: Theme.spacingMd
    topPadding: Theme.spacingSm
    // While keys are recorded Escape only stops that.
    closePolicy: editor.capturingId.length > 0 ? Popup.NoAutoClose : Popup.CloseOnEscape

    onAboutToShow: {
        editor.begin()
        editor.scope = "all"
        searchField.clear()
        keyRow.current = -1
    }
    onOpened: searchField.forceActiveFocus()
    onClosed: editor.cancel()
    function finish() {
        if (editor.accept().length === 0)
            root.close()
    }

    background: Rectangle {
        color: Theme.panelBackground
        radius: Theme.radiusMd
        border.width: 1
        border.color: Theme.border
    }
    header: Item {
        implicitHeight: 38
        Text {
            anchors.left: parent.left
            anchors.leftMargin: Theme.spacingMd
            anchors.verticalCenter: parent.verticalCenter
            text: root.title
            color: Theme.textPrimary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeLg
            font.weight: Font.DemiBold
        }
        ToolbarButton {
            anchors.right: parent.right
            anchors.rightMargin: Theme.spacingSm
            anchors.verticalCenter: parent.verticalCenter
            iconName: "close"
            toolTipText: qsTr("Close without changing anything")
            onClicked: root.close()
        }
    }

    component Label: Text {
        color: Theme.textSecondary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeMd
        verticalAlignment: Text.AlignVCenter
    }
    component Heading: Text {
        color: Theme.textPrimary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm
        font.weight: Font.DemiBold
    }
    component Swatch: Row {
        id: swatch
        property color fill
        property color second: fill
        property string label
        spacing: Theme.spacingXs + 2
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: 12
            height: 12
            color: swatch.fill
            Rectangle {
                anchors.right: parent.right
                width: 6
                height: 12
                color: swatch.second
            }
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: swatch.label
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
    }

    contentItem: ColumnLayout {
        spacing: Theme.spacingSm

        // --- Presets and scope ----------------------------------------------
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingSm
            Label { text: qsTr("Preset:") }
            ComboBox {
                id: presetBox
                objectName: "presetBox"
                Layout.fillWidth: true
                Layout.minimumWidth: 110
                Layout.preferredWidth: 250
                Layout.maximumWidth: 250
                model: editor.presets
                textRole: "name"
                valueRole: "id"
                currentIndex: editor.presets.findIndex(p => p.id === editor.presetId)
                displayText: editor.presetName + (editor.modified ? qsTr(" (modified)") : "")
                onActivated: index => {
                    editor.selectPreset(editor.presets[index].id)
                    // Picking broke the binding.
                    currentIndex = Qt.binding(() => editor.presets.findIndex(p => p.id === editor.presetId))
                }
            }
            Button {
                text: qsTr("Save As\u2026")
                onClicked: nameDialog.ask(false)
            }
            Button {
                text: qsTr("Rename\u2026")
                enabled: !editor.presetBuiltIn
                opacity: enabled ? 1 : 0.4
                onClicked: nameDialog.ask(true)
            }
            Button {
                text: qsTr("Delete")
                enabled: !editor.presetBuiltIn
                opacity: enabled ? 1 : 0.4
                onClicked: deleteDialog.open()
            }
            Button {
                text: qsTr("Reset")
                enabled: editor.modified
                opacity: enabled ? 1 : 0.4
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("Back to %1 as it was saved").arg(editor.presetName)
                onClicked: editor.selectPreset(editor.presetId)
            }
            Button {
                text: qsTr("Copy to Clipboard")
                onClicked: editor.copyToClipboard()
            }
            Item { Layout.fillWidth: true; Layout.preferredWidth: 0 }
            Label { text: qsTr("Commands:") }
            ComboBox {
                Layout.preferredWidth: 124
                model: editor.scopes
                textRole: "label"
                valueRole: "id"
                currentIndex: editor.scopes.findIndex(s => s.id === editor.scope)
                onActivated: index => {
                    editor.scope = editor.scopes[index].id
                    currentIndex = Qt.binding(() => editor.scopes.findIndex(s => s.id === editor.scope))
                }
            }
        }

        // --- The keyboard ---------------------------------------------------
        ShortcutKeyboard {
            id: keyboard
            objectName: "keyboard"
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            editor: root.editor
            // Leaves the lists their room in a small window.
            rowHeight: Math.max(28, Math.min(unit, (root.height - 380) / rows))
        }
        Flow {
            Layout.fillWidth: true
            spacing: Theme.spacingLg
            Swatch { fill: Theme.keyApplication; label: qsTr("Application: works everywhere") }
            Swatch { fill: Theme.keyPanel; label: qsTr("Panel: wins while its panel is active") }
            Swatch { fill: Theme.keyApplication; second: Theme.keyPanel; label: qsTr("Both") }
            Swatch { fill: Theme.keyHeld; label: qsTr("Modifier held") }
        }

        // --- Commands and the selected key ----------------------------------
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: Theme.spacingMd

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 380
                Layout.preferredWidth: 700
                spacing: Theme.spacingXs
                TextField {
                    id: searchField
                    objectName: "searchField"
                    Layout.preferredWidth: 280
                    selectByMouse: true
                    placeholderText: qsTr("Search commands or keys")
                    onTextChanged: editor.search = text
                }
                RowLayout {
                    Layout.fillWidth: true
                    Heading { Layout.fillWidth: true; text: qsTr("Command") }
                    Heading { Layout.preferredWidth: list.keysWidth + 12; text: qsTr("Shortcut") }
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    color: Theme.surfaceSunken
                    Text {
                        anchors.centerIn: parent
                        visible: editor.commandCount === 0
                        text: qsTr("No command or key matches.")
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMd
                    }
                    ListView {
                        id: list
                        objectName: "commandList"
                        anchors.fill: parent
                        clip: true
                        model: editor
                        reuseItems: true
                        readonly property real keysWidth: Math.min(270, width * 0.5)
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                        delegate: Rectangle {
                            id: entry
                            required property string type
                            required property string rowId
                            required property string label
                            required property var keys
                            required property bool opened
                            required property int count
                            required property bool fixed
                            required property bool changed
                            readonly property real keysWidth: list.keysWidth
                            readonly property bool group: type === "group"
                            readonly property bool capturing: !group && editor.capturingId === rowId
                            width: list.width
                            height: 26
                            color: group ? Theme.panelBackground : entryHover.hovered ? Theme.rowHover : "transparent"
                            HoverHandler { id: entryHover }
                            Rectangle {
                                anchors.bottom: parent.bottom
                                width: parent.width
                                height: 1
                                color: Theme.divider
                            }

                            // A group's header.
                            Text {
                                visible: entry.group
                                x: Theme.spacingSm
                                anchors.verticalCenter: parent.verticalCenter
                                text: (entry.opened ? "\u25be  " : "\u25b8  ") + entry.label + "  (" + entry.count + ")"
                                color: Theme.textPrimary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMd
                                font.weight: Font.DemiBold
                            }
                            MouseArea {
                                anchors.fill: parent
                                enabled: entry.group
                                visible: entry.group
                                onClicked: {
                                    const y = list.contentY
                                    editor.toggleGroup(entry.rowId)
                                    list.contentY = Math.min(y, Math.max(0, list.contentHeight - list.height))
                                }
                            }

                            // A command.
                            Text {
                                visible: !entry.group
                                x: 30
                                width: parent.width - 30 - entry.keysWidth - 12
                                anchors.verticalCenter: parent.verticalCenter
                                text: entry.label
                                elide: Text.ElideRight
                                color: entry.changed ? Theme.textOnAccent : Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMd
                                font.weight: entry.changed ? Font.DemiBold : Font.Normal
                            }
                            MouseArea {
                                visible: !entry.group
                                x: parent.width - entry.keysWidth - 12
                                width: entry.keysWidth
                                height: parent.height
                                cursorShape: Qt.PointingHandCursor
                                // Beside the keys: one more (the first, when there are none).
                                onClicked: editor.capture(entry.rowId, -1)
                                Row {
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: Theme.spacingXs
                                    Repeater {
                                        model: entry.group ? [] : entry.keys
                                        delegate: Rectangle {
                                            id: chip
                                            required property var modelData
                                            required property int index
                                            readonly property bool recording: entry.capturing && editor.capturingIndex === index
                                            width: chipText.implicitWidth + 12 + (remove.visible ? 14 : 0)
                                            height: 20
                                            radius: Theme.radiusSm
                                            color: recording ? Theme.accentMuted : chipMouse.containsMouse ? Theme.surfaceHover : Theme.surfaceRaised
                                            border.width: recording ? 1 : 0
                                            border.color: Theme.accent
                                            Text {
                                                id: chipText
                                                x: 6
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: chip.recording ? qsTr("Press keys\u2026") : chip.modelData.text
                                                color: entry.fixed ? Theme.textDisabled : Theme.textPrimary
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeSm
                                            }
                                            MouseArea {
                                                id: chipMouse
                                                anchors.fill: parent
                                                hoverEnabled: true
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: editor.capture(entry.rowId, chip.index)
                                            }
                                            Icon {
                                                id: remove
                                                visible: !entry.fixed && !chip.recording && entryHover.hovered
                                                anchors.right: parent.right
                                                anchors.rightMargin: 4
                                                anchors.verticalCenter: parent.verticalCenter
                                                name: "close"
                                                size: 9
                                                color: Theme.textSecondary
                                                MouseArea {
                                                    anchors.fill: parent
                                                    anchors.margins: -4
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: editor.removeKeys(entry.rowId, chip.modelData.keys)
                                                }
                                            }
                                        }
                                    }
                                    Rectangle {
                                        visible: entry.capturing && editor.capturingIndex < 0
                                        width: moreText.implicitWidth + 12
                                        height: 20
                                        radius: Theme.radiusSm
                                        color: Theme.accentMuted
                                        border.width: 1
                                        border.color: Theme.accent
                                        Text {
                                            id: moreText
                                            anchors.centerIn: parent
                                            text: qsTr("Press keys\u2026")
                                            color: Theme.textPrimary
                                            font.family: Theme.fontFamily
                                            font.pixelSize: Theme.fontSizeSm
                                        }
                                    }
                                    Text {
                                        visible: entryHover.hovered && !entry.fixed && !entry.capturing
                                        height: 20
                                        verticalAlignment: Text.AlignVCenter
                                        text: entry.keys && entry.keys.length > 0 ? "+" : qsTr("Click to set")
                                        color: Theme.valueText
                                        font.family: Theme.fontFamily
                                        font.pixelSize: Theme.fontSizeSm
                                    }
                                }
                            }
                        }
                    }
                }
            }

            ColumnLayout {
                id: keyRow
                // The row picked for Clear.
                property int current: -1
                readonly property var picked: current >= 0 && current < editor.keyRows.length ? editor.keyRows[current] : null
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 280
                Layout.preferredWidth: 440
                spacing: Theme.spacingXs
                Heading {
                    Layout.preferredHeight: searchField.height
                    verticalAlignment: Text.AlignVCenter
                    text: editor.selectedKey.length > 0 ? qsTr("Key: %1").arg(editor.selectedKey.startsWith("Num+")
                                                                              ? qsTr("%1 (number pad)").arg(editor.selectedKey.slice(4))
                                                                              : editor.selectedKey)
                                                        : qsTr("Key: click one on the keyboard")
                }
                RowLayout {
                    Layout.fillWidth: true
                    Heading { Layout.preferredWidth: 110; text: qsTr("Modifiers") }
                    Heading { Layout.fillWidth: true; text: qsTr("Command") }
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    color: Theme.surfaceSunken
                    ListView {
                        id: keyList
                        anchors.fill: parent
                        clip: true
                        model: editor.keyRows
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                        delegate: Rectangle {
                            id: keyEntry
                            required property var modelData
                            required property int index
                            width: keyList.width
                            height: 26
                            color: keyRow.current === index ? Theme.selection : keyHover.hovered ? Theme.rowHover : "transparent"
                            HoverHandler { id: keyHover }
                            Rectangle {
                                anchors.bottom: parent.bottom
                                width: parent.width
                                height: 1
                                color: Theme.divider
                            }
                            Text {
                                x: Theme.spacingSm
                                anchors.verticalCenter: parent.verticalCenter
                                text: keyEntry.modelData.modifiers
                                color: Theme.textSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMd
                            }
                            Rectangle {
                                visible: keyEntry.modelData.command.length > 0
                                x: 110
                                width: 8
                                height: 8
                                anchors.verticalCenter: parent.verticalCenter
                                color: keyEntry.modelData.panel ? Theme.keyPanel : Theme.keyApplication
                            }
                            Text {
                                x: 126
                                width: parent.width - x - Theme.spacingSm
                                anchors.verticalCenter: parent.verticalCenter
                                elide: Text.ElideRight
                                text: keyEntry.modelData.command
                                      + (keyEntry.modelData.panel ? "  (" + keyEntry.modelData.scope + ")" : "")
                                      + (keyEntry.modelData.inherited ? qsTr("  (from the main key)") : "")
                                color: keyEntry.modelData.inherited ? Theme.textDisabled : Theme.textPrimary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeMd
                            }
                            TapHandler { onTapped: keyRow.current = keyEntry.index }
                        }
                    }
                }
                Connections {
                    target: editor
                    function onSelectedKeyChanged() { keyRow.current = -1 }
                }
            }

            ColumnLayout {
                Layout.alignment: Qt.AlignBottom
                Layout.fillWidth: false
                Layout.preferredWidth: 84
                Button {
                    Layout.fillWidth: true
                    text: qsTr("Undo")
                    enabled: editor.canUndo
                    opacity: enabled ? 1 : 0.4
                    onClicked: editor.undo()
                }
                Button {
                    Layout.fillWidth: true
                    text: qsTr("Clear")
                    enabled: !!keyRow.picked && keyRow.picked.commandId.length > 0
                             && !keyRow.picked.inherited && !keyRow.picked.fixed
                    opacity: enabled ? 1 : 0.4
                    ToolTip.visible: hovered
                    ToolTip.delay: 600
                    ToolTip.text: qsTr("Takes the key from the selected command")
                    onClicked: editor.removeKeys(keyRow.picked.commandId, keyRow.picked.keys)
                }
            }
        }

        // --- Status, OK and Cancel ------------------------------------------
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingSm
            Text {
                Layout.fillWidth: true
                Layout.preferredHeight: 32
                verticalAlignment: Text.AlignVCenter
                wrapMode: Text.Wrap
                elide: Text.ElideRight
                maximumLineCount: 2
                text: editor.message.length > 0 ? editor.message
                    : qsTr("Click in the Shortcut column to add keys, or on a key there to change it. Hold Ctrl, Shift or Alt to see what the keyboard does with it.")
                color: editor.messageIsProblem ? Theme.warning : Theme.textSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeMd
            }
            Button {
                objectName: "reassignButton"
                visible: editor.conflict.id !== undefined
                text: qsTr("Reassign")
                onClicked: editor.resolveConflict(true)
            }
            Button {
                visible: editor.conflict.id !== undefined
                text: qsTr("Keep as It Was")
                onClicked: editor.resolveConflict(false)
            }
            ToolbarButton {
                objectName: "okButton"
                primary: true
                implicitWidth: 76
                text: qsTr("OK")
                onClicked: root.finish()
            }
            Button {
                text: qsTr("Cancel")
                onClicked: root.close()
            }
        }
    }

    component SmallDialog: Dialog {
        modal: true
        anchors.centerIn: Overlay.overlay
        width: 380
        closePolicy: Popup.CloseOnEscape
        background: Rectangle {
            color: Theme.surfaceRaised
            radius: Theme.radiusMd
            border.width: 1
            border.color: Theme.border
        }
    }

    // Save As and Rename.
    SmallDialog {
        id: nameDialog
        property bool renaming: false
        property string why
        function ask(rename) {
            nameDialog.renaming = rename
            nameDialog.why = ""
            nameField.text = rename ? editor.presetName : ""
            nameDialog.open()
            nameField.forceActiveFocus()
            nameField.selectAll()
        }
        function save() {
            nameDialog.why = nameDialog.renaming ? editor.renamePreset(nameField.text) : editor.saveAs(nameField.text)
            if (nameDialog.why.length === 0)
                nameDialog.close()
        }
        title: nameDialog.renaming ? qsTr("Rename Preset") : qsTr("Save Preset As")
        contentItem: Column {
            spacing: Theme.spacingSm
            TextField {
                id: nameField
                width: parent.width
                selectByMouse: true
                placeholderText: qsTr("Preset name")
                onAccepted: nameDialog.save()
            }
            Text {
                visible: nameDialog.why.length > 0
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("Not saved: %1.").arg(nameDialog.why)
                color: Theme.warning
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
            }
        }
        footer: DialogButtonBox {
            background: null
            Button {
                text: nameDialog.renaming ? qsTr("Rename") : qsTr("Save")
                enabled: nameField.text.trim().length > 0
                opacity: enabled ? 1 : 0.4
                DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
                onClicked: nameDialog.save()
            }
            Button {
                text: qsTr("Cancel")
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                onClicked: nameDialog.close()
            }
        }
    }

    SmallDialog {
        id: deleteDialog
        title: qsTr("Delete Preset")
        contentItem: Text {
            text: qsTr("Delete \u201c%1\u201d? This cannot be undone. The keys go back to the built-in preset it was made from.").arg(editor.presetName)
            wrapMode: Text.Wrap
            color: Theme.textPrimary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeMd
        }
        footer: DialogButtonBox {
            background: null
            Button {
                text: qsTr("Delete")
                DialogButtonBox.buttonRole: DialogButtonBox.DestructiveRole
                onClicked: {
                    deleteDialog.close()
                    editor.deletePreset()
                }
            }
            Button {
                text: qsTr("Cancel")
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                onClicked: deleteDialog.close()
            }
        }
    }
}
