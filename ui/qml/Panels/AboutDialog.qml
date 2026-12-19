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

        Button {
            Layout.columnSpan: 2
            Layout.topMargin: Theme.spacingMd
            text: qsTr("Third-party licenses…")
            onClicked: {
                noticesText.text = root.appModel.thirdPartyNotices()
                noticesDialog.open()
            }
        }
    }

    Dialog {
        id: noticesDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent ? parent.width - 80 : 760, 760)
        height: parent ? parent.height - 80 : 600
        modal: true
        title: qsTr("Third-party licenses")
        standardButtons: Dialog.Close

        background: Rectangle {
            color: Theme.surfaceRaised
            radius: Theme.radiusMd
            border.width: 1
            border.color: Theme.divider
        }
        header: Text {
            text: noticesDialog.title
            padding: Theme.spacingLg
            color: Theme.textPrimary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeXl
            font.weight: Font.DemiBold
        }

        ScrollView {
            anchors.fill: parent
            clip: true
            TextArea {
                id: noticesText
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.Wrap
                textFormat: TextEdit.PlainText
                color: Theme.textPrimary
                font.family: "Consolas"
                font.pixelSize: Theme.fontSizeSm
                background: null
            }
        }
    }
}
