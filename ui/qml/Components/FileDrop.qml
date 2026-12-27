import QtQuick

// Accepts files dragged from Explorer onto a panel: camera rig presets
// (.spae) and images. Others are refused while they are still over it.
DropArea {
    id: root

    // What the panel takes: file name endings, lower case.
    property var suffixes: [".spae", ".png", ".jpg", ".jpeg"]
    property string label: qsTr("Drop to add to the comp")
    signal filesDropped(var files)

    function wanted(urls) {
        return Array.from(urls).filter(u => {
            const name = decodeURIComponent(u.toString()).toLowerCase()
            return name.startsWith("file:") && root.suffixes.some(s => name.endsWith(s))
        })
    }

    keys: ["text/uri-list"]
    onEntered: drag => drag.accepted = drag.hasUrls && root.wanted(drag.urls).length > 0
    onDropped: drop => {
        const files = root.wanted(drop.urls)
        if (files.length === 0)
            return
        drop.accept(Qt.CopyAction)
        root.filesDropped(files)
    }

    Rectangle {
        anchors.fill: parent
        visible: root.containsDrag
        color: "transparent"
        border.width: 2
        border.color: Theme.accent
        radius: Theme.radiusSm
        Rectangle {
            anchors.centerIn: parent
            width: dropText.implicitWidth + Theme.spacingLg * 2
            height: dropText.implicitHeight + Theme.spacingSm * 2
            radius: Theme.radiusMd
            color: Theme.panelBackground
            border.width: 1
            border.color: Theme.accent
            Text {
                id: dropText
                anchors.centerIn: parent
                text: root.label
                color: Theme.textPrimary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeMd
            }
        }
    }
}
