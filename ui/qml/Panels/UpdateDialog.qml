import QtQuick
import QtQuick.Controls

// Help > Check for Updates, and what the update notice opens. Updater (C++)
// does the work; closing the dialog leaves a download running.
StyledDialog {
    id: root

    required property Updater updater
    // The user (or the finished download) wants SpatialAe closed to update.
    signal restartRequested()

    readonly property string status: root.updater.status
    readonly property bool offered: root.updater.latestVersion.length > 0
                                    && ["available", "downloading", "ready"].includes(root.status)

    function checkNow() {
        root.open()
        root.updater.check()
    }

    title: qsTr("Software Update")
    width: 500

    component Line: Text {
        width: parent.width
        wrapMode: Text.Wrap
        color: Theme.textSecondary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeMd
    }

    contentItem: Column {
        spacing: Theme.spacingMd

        Row {
            spacing: Theme.spacingSm
            StyledBusyIndicator {
                visible: root.status === "checking"
                running: visible
                anchors.verticalCenter: parent.verticalCenter
            }
            Icon {
                visible: root.status === "current"
                anchors.verticalCenter: parent.verticalCenter
                name: "check"
                size: 18
                color: Theme.success
            }
            Text {
                text: root.status === "checking" ? qsTr("Checking for updates\u2026")
                    : root.status === "failed" ? qsTr("The update did not work")
                    : root.offered ? qsTr("SpatialAe %1 is available").arg(root.updater.latestVersion)
                                   : qsTr("SpatialAe is up to date")
                color: Theme.textPrimary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeLg
                font.weight: Font.DemiBold
                Accessible.role: Accessible.AlertMessage
                Accessible.name: text
            }
        }
        Line {
            text: root.status === "failed" ? root.updater.error
                                           : qsTr("You have version %1.").arg(root.updater.currentVersion)
        }
        StyledScrollView {
            visible: root.offered && root.updater.notes.length > 0
            width: parent.width
            height: 200
            StyledTextArea {
                readOnly: true
                text: root.updater.notes
                Accessible.name: qsTr("What is new")
            }
        }
        Column {
            visible: root.status === "downloading"
            width: parent.width
            spacing: Theme.spacingXs
            Line { text: qsTr("Downloading\u2026 %1 %").arg(Math.round(root.updater.progress * 100)) }
            Rectangle {
                width: parent.width
                height: 6
                radius: 3
                color: Theme.surfaceSunken
                Accessible.role: Accessible.ProgressBar
                Accessible.name: qsTr("Download")
                Rectangle {
                    width: Math.max(height, parent.width * root.updater.progress)
                    height: parent.height
                    radius: 3
                    color: Theme.accent
                }
            }
        }
        Line {
            visible: root.offered
            text: root.status === "ready"
                  ? qsTr("The update is ready. SpatialAe closes, updates itself with the After Effects plug-in and panel, and starts again.")
                  : qsTr("After the download SpatialAe closes, updates itself with the After Effects plug-in and panel, and starts again. Windows asks for permission, and After Effects has to be closed.")
        }
    }

    footer: StyledButtonBox {
        StyledButton {
            visible: ["available", "ready"].includes(root.status)
            primary: true
            text: root.status === "ready" ? qsTr("Restart and Update") : qsTr("Update Now")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: {
                if (root.status === "ready")
                    root.restartRequested()
                else
                    root.updater.download()
            }
        }
        StyledButton {
            visible: ["current", "failed", "idle"].includes(root.status)
            primary: root.status === "failed"
            text: root.status === "failed" ? qsTr("Try Again") : qsTr("Check Again")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: root.updater.check()
        }
        StyledButton {
            visible: root.status === "downloading"
            text: qsTr("Cancel Download")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: root.updater.cancel()
        }
        StyledButton {
            text: root.offered && root.status !== "downloading" ? qsTr("Later") : qsTr("Close")
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            onClicked: root.close()
        }
    }
}
