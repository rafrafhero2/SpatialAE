import QtQuick
import QtQuick.Controls

// What live sync needs the user to decide (docs/sync.md): edits saved by an
// earlier session, pending edits whose comp is gone, and conflicts between
// pending edits and changes made in After Effects. State and actions live
// in SceneViewModel; this only presents them.
Column {
    id: root

    required property SceneViewModel sceneModel
    // Why the last "keep mine" was refused (UI state only).
    property string resolveError

    spacing: Theme.spacingSm

    component Notice: Rectangle {
        id: notice
        default property alias content: body.data
        property color accent: Theme.warning
        width: root.width
        implicitHeight: body.implicitHeight + Theme.spacingSm * 2
        radius: Theme.radiusSm
        color: Theme.surfaceRaised
        border.width: 1
        border.color: accent
        Column {
            id: body
            x: Theme.spacingSm
            y: Theme.spacingSm
            width: notice.width - Theme.spacingSm * 2
            spacing: 4
        }
    }
    component NoticeText: Text {
        width: parent ? parent.width : 0
        color: Theme.textPrimary
        wrapMode: Text.Wrap
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm
    }
    component NoticeButton: ToolbarButton {
        implicitHeight: 24
        background: Rectangle {
            radius: Theme.radiusSm
            color: !parent.enabled ? "transparent"
                 : parent.pressed ? Theme.surfacePressed
                 : parent.hovered ? Theme.surfaceHover
                 : Theme.panelBackground
            border.width: 1
            border.color: Theme.divider
        }
    }

    // Edits from an earlier session.
    Notice {
        visible: root.sceneModel.recoveryOffer.length > 0
        accent: Theme.accent
        NoticeText {
            text: qsTr("Recovered: %1").arg(root.sceneModel.recoveryOffer)
        }
        Row {
            spacing: Theme.spacingSm
            NoticeButton {
                text: qsTr("Restore")
                enabled: root.sceneModel.canRestoreRecovery
                toolTipText: qsTr("Bring the edits back as pending edits. What changed in After Effects meanwhile is checked first: edits it touched become conflicts.")
                onClicked: root.resolveError = root.sceneModel.restoreRecovery()
            }
            NoticeButton {
                text: qsTr("Discard")
                toolTipText: qsTr("Delete the saved edits. After Effects is not changed.")
                onClicked: root.sceneModel.discardRecovery()
            }
        }
    }

    // SpatialAe's own files: what is not saved, or could not be read.
    Repeater {
        model: [root.sceneModel.recoveryProblem, root.sceneModel.nativeProblem,
                root.sceneModel.view.rigs.storageProblem].filter(text => text.length > 0)
        delegate: Notice {
            id: storageNotice
            required property string modelData
            NoticeText {
                text: storageNotice.modelData
            }
        }
    }

    // The pending edits' comp cannot be reached.
    Notice {
        visible: root.sceneModel.staleReason.length > 0
        NoticeText {
            text: root.sceneModel.staleReason
        }
        NoticeButton {
            visible: root.sceneModel.editCount > 0
            text: qsTr("Discard Edits")
            onClicked: root.sceneModel.discardEdits()
        }
    }

    // Conflicts.
    Notice {
        visible: root.sceneModel.conflictCount > 0
        NoticeText {
            text: qsTr("%n edit(s) conflict with changes made in After Effects. Commit is blocked until each is resolved.",
                       "", root.sceneModel.conflictCount)
            font.weight: Font.DemiBold
        }
        Repeater {
            model: root.sceneModel.conflicts
            delegate: Column {
                id: conflictItem
                required property var modelData
                width: parent ? parent.width : 0
                spacing: 2
                NoticeText {
                    text: conflictItem.modelData.label
                    color: Theme.warning
                }
                NoticeText {
                    text: conflictItem.modelData.message
                    color: Theme.textSecondary
                }
                Row {
                    spacing: Theme.spacingSm
                    NoticeButton {
                        text: qsTr("Keep Mine")
                        toolTipText: qsTr("Keep the SpatialAe edit: it will replace After Effects' change when you commit.")
                        onClicked: root.resolveError = root.sceneModel.keepMine(conflictItem.modelData.index)
                    }
                    NoticeButton {
                        text: qsTr("Take AE's")
                        toolTipText: qsTr("Drop the SpatialAe edit and keep what After Effects has now.")
                        onClicked: {
                            root.resolveError = ""
                            root.sceneModel.takeAe(conflictItem.modelData.index)
                        }
                    }
                }
            }
        }
        Row {
            visible: root.sceneModel.conflictCount > 1
            spacing: Theme.spacingSm
            NoticeButton {
                text: qsTr("Keep All Mine")
                onClicked: root.resolveError = root.sceneModel.resolveAllConflicts(true)
            }
            NoticeButton {
                text: qsTr("Take All AE's")
                onClicked: root.resolveError = root.sceneModel.resolveAllConflicts(false)
            }
        }
        NoticeText {
            visible: root.resolveError.length > 0
            text: qsTr("Could not keep: %1").arg(root.resolveError)
            color: Theme.warning
        }
    }
}
