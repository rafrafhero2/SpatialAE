import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Edit > Preferences: every application setting (AppSettings) and every
// keyboard shortcut (ShortcutRegistry). Changes apply and are saved at once.
Dialog {
    id: root

    required property AppSettings settings
    required property ShortcutRegistry shortcuts

    // Shortcuts tab state (UI only).
    property string capturingId
    property string conflictId
    property string conflictSequence
    property string shortcutError
    property string filter

    function capture(id) {
        root.shortcutError = ""
        root.conflictId = ""
        root.capturingId = id
        captureSink.forceActiveFocus()
    }
    function captured(sequence) {
        const id = root.capturingId
        root.capturingId = ""
        const why = root.shortcuts.setSequence(id, sequence, false)
        if (why.length === 0)
            return
        if (root.shortcuts.actionUsing(sequence, id).length > 0) {
            root.conflictId = id
            root.conflictSequence = sequence
        }
        root.shortcutError = qsTr("%1: %2").arg(root.shortcuts.label(id)).arg(why)
    }

    title: qsTr("Preferences")
    modal: true
    anchors.centerIn: Overlay.overlay
    width: Math.min(680, (parent ? parent.width : 680) - 80)
    height: Math.min(600, (parent ? parent.height : 600) - 80)
    padding: 0
    standardButtons: Dialog.Close
    onClosed: {
        root.capturingId = ""
        root.conflictId = ""
        root.shortcutError = ""
    }

    background: Rectangle {
        color: Theme.panelBackground
        radius: Theme.radiusMd
        border.width: 1
        border.color: Theme.divider
    }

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
            leftPadding: Theme.spacingLg
            TabButton { text: qsTr("General"); width: implicitWidth + 24 }
            TabButton { text: qsTr("Viewport"); width: implicitWidth + 24 }
            TabButton { text: qsTr("Shortcuts"); width: implicitWidth + 24 }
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
            CheckBox {
                text: qsTr("Live sync with After Effects")
                checked: root.settings.liveSync
                onToggled: root.settings.liveSync = checked
            }
            Note {
                text: qsTr("Follow the active comp and its changes as they happen (Sync menu). Saved as last chosen; applies when RAF 3D starts.")
            }
            Heading { text: qsTr("Parenting") }
            CheckBox {
                text: qsTr("Keep the layer's position when parenting")
                checked: root.settings.parentKeepsPosition
                onToggled: root.settings.parentKeepsPosition = checked
            }
            Note {
                text: qsTr("On: Position, Rotation and Scale change so the layer stays where it is, as After Effects' pick whip does. Off: the values stay and the layer moves with its new parent. Alt while dropping in the Scene panel does the other.")
            }
            Heading { text: qsTr("Animation") }
            CheckBox {
                text: qsTr("Offset nulls for moves between keys")
                checked: root.settings.offsetNulls
                onToggled: root.settings.offsetNulls = checked
            }
            Note {
                text: qsTr("On: moving a camera or null in the viewport at a time between two of its Position keys does not add a key to it. A new 3D null, parented above it, carries the move instead: eased keys at the two neighbouring keys (no offset) and at the playhead (the move). The layer's own animation stays as it is. Moving that null between its keys does the same again.")
            }
            Item { Layout.fillHeight: true }
            Note {
                text: root.settings.filePath.length > 0 ? qsTr("Saved in %1").arg(root.settings.filePath)
                                                        : qsTr("This session does not save preferences (test run).")
                color: Theme.textDisabled
            }
            Button {
                text: qsTr("Reset Settings to Defaults")
                onClicked: root.settings.resetAll()
            }
        }

        // --- Viewport --------------------------------------------------------
        ColumnLayout {
            spacing: Theme.spacingSm
            Heading { text: qsTr("Show") }
            CheckBox {
                text: qsTr("Grid and axes")
                checked: root.settings.showGrid
                onToggled: root.settings.showGrid = checked
            }
            CheckBox {
                text: qsTr("Parent links")
                checked: root.settings.showParentLinks
                onToggled: root.settings.showParentLinks = checked
            }
            CheckBox {
                text: qsTr("Camera and light names")
                checked: root.settings.showLabels
                onToggled: root.settings.showLabels = checked
            }
            Heading { text: qsTr("Transform gizmo") }
            CheckBox {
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

        // --- Shortcuts -------------------------------------------------------
        ColumnLayout {
            spacing: Theme.spacingSm
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingSm
                TextField {
                    Layout.fillWidth: true
                    placeholderText: qsTr("Search commands or keys")
                    onTextChanged: root.filter = text.toLowerCase()
                }
                Button {
                    text: qsTr("Reset All")
                    enabled: root.shortcuts.customCount > 0
                    onClicked: {
                        root.shortcuts.resetAll()
                        root.shortcutError = ""
                        root.conflictId = ""
                    }
                }
            }
            Note {
                text: qsTr("Click a shortcut, then press the new keys (Escape cancels). Escape itself is fixed: it cancels a drag or a rename and clears the viewport selection.")
            }

            // A refused shortcut, and the choice to take keys from another command.
            Rectangle {
                Layout.fillWidth: true
                visible: root.shortcutError.length > 0
                implicitHeight: errorRow.implicitHeight + Theme.spacingSm * 2
                radius: Theme.radiusSm
                color: Theme.surfaceRaised
                border.width: 1
                border.color: Theme.warning
                RowLayout {
                    id: errorRow
                    x: Theme.spacingSm
                    y: Theme.spacingSm
                    width: parent.width - Theme.spacingSm * 2
                    Text {
                        Layout.fillWidth: true
                        text: root.shortcutError
                        color: Theme.warning
                        wrapMode: Text.Wrap
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeSm
                    }
                    Button {
                        visible: root.conflictId.length > 0
                        text: qsTr("Use Here Instead")
                        onClicked: {
                            root.shortcuts.setSequence(root.conflictId, root.conflictSequence, true)
                            root.conflictId = ""
                            root.shortcutError = ""
                        }
                    }
                    Button {
                        text: qsTr("Dismiss")
                        onClicked: {
                            root.conflictId = ""
                            root.shortcutError = ""
                        }
                    }
                }
            }

            ListView {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                model: root.shortcuts.actions.filter(a => root.filter.length === 0
                    || a.label.toLowerCase().indexOf(root.filter) >= 0
                    || a.category.toLowerCase().indexOf(root.filter) >= 0
                    || a.text.toLowerCase().indexOf(root.filter) >= 0)
                section.property: "category"
                section.delegate: Text {
                    required property string section
                    topPadding: Theme.spacingMd
                    bottomPadding: 2
                    text: section
                    color: Theme.textSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeXs
                    font.weight: Font.DemiBold
                    font.capitalization: Font.AllUppercase
                    font.letterSpacing: 0.7
                }
                delegate: Rectangle {
                    id: entry
                    required property var modelData
                    readonly property bool capturing: root.capturingId === modelData.id
                    width: list.width - 12
                    height: 28
                    color: entryMouse.containsMouse ? Theme.surfaceHover : "transparent"
                    radius: Theme.radiusSm
                    MouseArea {
                        id: entryMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.NoButton
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.spacingSm
                        anchors.rightMargin: Theme.spacingSm
                        spacing: Theme.spacingSm
                        Text {
                            Layout.fillWidth: true
                            text: entry.modelData.label
                            elide: Text.ElideRight
                            color: Theme.textPrimary
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeMd
                        }
                        Text {
                            visible: entry.modelData.conflict.length > 0
                            text: qsTr("also %1").arg(entry.modelData.conflict)
                            color: Theme.warning
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSizeSm
                        }
                        // The keys; click to record new ones.
                        Rectangle {
                            Layout.preferredWidth: 150
                            Layout.preferredHeight: 22
                            radius: Theme.radiusSm
                            color: entry.capturing ? Theme.accentMuted : Theme.surfaceSunken
                            border.width: entry.capturing ? 1 : 0
                            border.color: Theme.accent
                            Text {
                                anchors.fill: parent
                                anchors.leftMargin: 6
                                verticalAlignment: Text.AlignVCenter
                                text: entry.capturing ? qsTr("Press keys\u2026")
                                    : entry.modelData.text.length > 0 ? entry.modelData.text : qsTr("None")
                                color: entry.capturing ? Theme.textPrimary
                                     : entry.modelData.text.length > 0 ? (entry.modelData.isDefault ? Theme.valueText : Theme.textPrimary)
                                     : Theme.textDisabled
                                font.family: Theme.monoFamily
                                font.pixelSize: Theme.fontSizeSm
                            }
                            MouseArea {
                                id: keysMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.capture(entry.modelData.id)
                                ToolTip.visible: containsMouse && !entry.capturing
                                ToolTip.delay: 600
                                ToolTip.text: entry.modelData.isDefault ? qsTr("Default")
                                    : qsTr("Default: %1").arg(entry.modelData.defaultText.length > 0
                                                              ? entry.modelData.defaultText : qsTr("None"))
                            }
                        }
                        ToolbarButton {
                            implicitHeight: 22
                            text: qsTr("Clear")
                            enabled: entry.modelData.sequence.length > 0
                            toolTipText: qsTr("No shortcut for this command")
                            onClicked: root.shortcuts.clearSequence(entry.modelData.id)
                        }
                        ToolbarButton {
                            implicitHeight: 22
                            text: qsTr("Reset")
                            enabled: !entry.modelData.isDefault
                            toolTipText: qsTr("Back to the default: %1").arg(entry.modelData.defaultText.length > 0
                                                                             ? entry.modelData.defaultText : qsTr("None"))
                            onClicked: root.shortcuts.resetToDefault(entry.modelData.id)
                        }
                    }
                }
            }
        }
    }

    // Receives the keys while a shortcut is recorded. Taking the shortcut
    // override keeps the window's shortcuts from firing meanwhile.
    Item {
        id: captureSink
        focus: root.capturingId.length > 0
        Keys.onShortcutOverride: event => event.accepted = root.capturingId.length > 0
        Keys.onPressed: event => {
            if (root.capturingId.length === 0)
                return
            event.accepted = true
            if (event.key === Qt.Key_Escape && event.modifiers === Qt.NoModifier) {
                root.capturingId = ""
                return
            }
            const seq = root.shortcuts.sequenceFromKey(event.key, event.modifiers, event.nativeScanCode)
            if (seq.length > 0)
                root.captured(seq)
        }
        onActiveFocusChanged: if (!activeFocus) root.capturingId = ""
    }
}
