import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

StyledDialog {
    id: root

    required property AppViewModel appModel

    title: qsTr("About %1").arg(appModel.applicationName)
    standardButtons: Dialog.Close
    width: 420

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
        Label { text: qsTr("License") }
        Value { text: qsTr("GNU GPL version 3; the source is at github.com/rafrafhero2/SpatialAE") }
        Label { text: qsTr("Log file") }
        Value { text: root.appModel.logFilePath.length > 0 ? root.appModel.logFilePath : qsTr("(none)") }

        StyledButton {
            Layout.columnSpan: 2
            Layout.topMargin: Theme.spacingMd
            text: qsTr("Third-party licenses…")
            onClicked: {
                noticesText.text = root.appModel.thirdPartyNotices()
                noticesDialog.open()
            }
        }
    }

    StyledDialog {
        id: noticesDialog
        parent: Overlay.overlay
        width: Math.min(parent ? parent.width - 80 : 760, 760)
        height: parent ? parent.height - 80 : 600
        title: qsTr("Third-party licenses")
        standardButtons: Dialog.Close

        StyledScrollView {
            anchors.fill: parent
            StyledTextArea {
                id: noticesText
                readOnly: true
                font.family: Theme.monoFamily
                font.pixelSize: Theme.fontSizeSm
            }
        }
    }
}
