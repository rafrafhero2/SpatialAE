import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Dialog {
    id: root

    required property AppViewModel appModel

    title: qsTr("About %1").arg(appModel.applicationName)
    modal: true
    standardButtons: Dialog.Close
    anchors.centerIn: Overlay.overlay
    width: 420

    background: Rectangle {
        color: Theme.surfaceRaised
        radius: Theme.radiusMd
        border.width: 1
        border.color: Theme.divider
    }

    header: Text {
        text: root.title
        padding: Theme.spacingLg
        color: Theme.textPrimary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeXl
        font.weight: Font.DemiBold
    }

    GridLayout {
        anchors.fill: parent
        columns: 2
        columnSpacing: Theme.spacingLg
        rowSpacing: Theme.spacingSm

        component Label: Text {
            color: Theme.textSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeMd
        }
        component Value: Text {
            Layout.fillWidth: true
            color: Theme.textPrimary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeMd
            wrapMode: Text.WrapAnywhere
        }

        Label { text: qsTr("Version") }
        Value { text: root.appModel.version }
        Label { text: qsTr("Build") }
        Value { text: root.appModel.buildConfiguration }
        Label { text: qsTr("Qt") }
        Value { text: root.appModel.qtVersion }
        Label { text: qsTr("Log file") }
        Value { text: root.appModel.logFilePath.length > 0 ? root.appModel.logFilePath : qsTr("(none)") }
    }
}
