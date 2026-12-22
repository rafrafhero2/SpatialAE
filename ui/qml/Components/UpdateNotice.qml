import QtQuick

// A newer version was found: update, read what is new, or put it away.
Rectangle {
    id: root

    required property Updater updater
    signal detailsRequested()

    width: Math.min(400, parent ? parent.width - Theme.spacingXl * 2 : 400)
    implicitHeight: content.implicitHeight + Theme.spacingMd * 2
    visible: root.updater.noticeVisible
    radius: Theme.radiusMd
    color: Theme.surfaceRaised
    border.width: 1
    border.color: Theme.accent

    Column {
        id: content
        x: Theme.spacingMd
        y: Theme.spacingMd
        width: parent.width - Theme.spacingMd * 2
        spacing: Theme.spacingSm

        Text {
            width: parent.width
            text: qsTr("SpatialAe %1 is available. You have %2.").arg(root.updater.latestVersion).arg(root.updater.currentVersion)
            wrapMode: Text.Wrap
            color: Theme.textPrimary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeMd
            Accessible.role: Accessible.AlertMessage
            Accessible.name: text
        }
        Row {
            anchors.right: parent.right
            spacing: Theme.spacingSm
            StyledButton {
                text: qsTr("Later")
                onClicked: root.updater.dismissNotice()
            }
            StyledButton {
                text: qsTr("What Is New")
                onClicked: root.detailsRequested()
            }
            StyledButton {
                primary: true
                text: qsTr("Update Now")
                onClicked: {
                    root.updater.download()
                    root.detailsRequested()
                }
            }
        }
    }
}
