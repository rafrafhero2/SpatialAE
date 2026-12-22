import QtQuick
import QtQuick.Controls

// Shown at the first start after a crash, until it is reported or dismissed.
Rectangle {
    id: root

    required property AppViewModel appModel
    signal reportRequested()

    width: Math.min(400, parent ? parent.width - Theme.spacingXl * 2 : 400)
    implicitHeight: content.implicitHeight + Theme.spacingMd * 2
    visible: root.appModel.crashNotice.length > 0
    radius: Theme.radiusMd
    color: Theme.surfaceRaised
    border.width: 1
    border.color: Theme.warning

    Column {
        id: content
        x: Theme.spacingMd
        y: Theme.spacingMd
        width: parent.width - Theme.spacingMd * 2
        spacing: Theme.spacingSm

        Text {
            width: parent.width
            text: root.appModel.crashNotice
            wrapMode: Text.Wrap
            color: Theme.textPrimary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
            Accessible.role: Accessible.AlertMessage
            Accessible.name: text
        }
        Row {
            anchors.right: parent.right
            spacing: Theme.spacingSm
            ToolbarButton {
                text: qsTr("Dismiss")
                onClicked: root.appModel.dismissCrashNotice()
            }
            ToolbarButton {
                text: qsTr("Report\u2026")
                onClicked: {
                    root.appModel.dismissCrashNotice()
                    root.reportRequested()
                }
            }
        }
    }
}
