import QtQuick
import QtQuick.Layouts

// A titled editor panel. Children placed inside become the panel body.
// `headerTools` sit on the right of the header; `count` shows next to the
// title when >= 0.
Rectangle {
    id: root

    property string title
    property int count: -1
    property string iconName
    property alias headerTools: headerToolsRow.data
    property alias headerHeight: header.height
    default property alias content: body.data
    // The panel clicked last has the keyboard: its own shortcuts work, and
    // win over the application's (Keymap). A thin line shows which it is.
    readonly property bool active: Keymap.activePanel === root

    color: Theme.panelBackground
    clip: true

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            id: header
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.panelHeaderHeight
            color: Theme.panelHeader

            Row {
                anchors.left: parent.left
                anchors.leftMargin: Theme.spacingMd
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingSm

                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.iconName.length > 0
                    name: root.iconName
                    size: 14
                    color: Theme.textSecondary
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.title
                    color: Theme.textPrimary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.3
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.count >= 0
                    text: root.count
                    color: Theme.textDisabled
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                }
            }

            Row {
                id: headerToolsRow
                anchors.right: parent.right
                anchors.rightMargin: Theme.spacingXs + 2
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.spacingXxs
            }

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: Theme.divider
            }
        }

        Item {
            id: body
            Layout.fillWidth: true
            Layout.fillHeight: true
        }
    }

    // Above everything, taking nothing: only notes the press.
    Item {
        anchors.fill: parent
        z: 1000
        PointHandler {
            acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
            onActiveChanged: if (active) Keymap.activePanel = root
        }
        Rectangle {
            anchors.fill: parent
            visible: root.active
            color: "transparent"
            border.width: 1
            border.color: Theme.accentMuted
        }
    }
}
