import QtQuick
import QtQuick.Controls

// A drop-down list: a chevron, and a dark list with the choice checked.
ComboBox {
    id: root

    implicitWidth: 140
    implicitHeight: Theme.controlHeight
    padding: 0
    leftPadding: Theme.spacingSm
    rightPadding: Theme.spacingXl
    hoverEnabled: true
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontSizeMd

    contentItem: Text {
        text: root.displayText
        color: root.enabled ? Theme.textPrimary : Theme.textDisabled
        font: root.font
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    indicator: Icon {
        x: root.width - width - Theme.spacingXs - 1
        y: (root.height - height) / 2
        size: 14
        name: "chevronDown"
        color: !root.enabled ? Theme.textDisabled : root.hovered || root.popup.visible ? Theme.textPrimary : Theme.textSecondary
    }

    background: FieldBackground {
        active: root.visualFocus || root.popup.visible
        hovered: root.hovered
    }

    delegate: ItemDelegate {
        id: choice

        required property int index
        readonly property bool current: root.currentIndex === index

        width: ListView.view ? ListView.view.width : 0
        height: Theme.rowHeight
        padding: 0
        leftPadding: Theme.spacingSm
        rightPadding: Theme.spacingXl
        text: root.textAt(index)
        font: root.font
        highlighted: root.highlightedIndex === index

        contentItem: Text {
            text: choice.text
            color: choice.highlighted ? Theme.textOnAccent : Theme.textPrimary
            font: choice.font
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        background: Rectangle {
            radius: Theme.radiusSm - 1
            color: choice.highlighted ? Theme.accentPressed : "transparent"
        }
        Icon {
            visible: choice.current
            anchors.right: parent.right
            anchors.rightMargin: Theme.spacingXs + 2
            anchors.verticalCenter: parent.verticalCenter
            size: 12
            name: "check"
            color: choice.highlighted ? Theme.textOnAccent : Theme.accentHover
        }
    }

    popup: Popup {
        y: root.height + 2
        width: root.width
        height: Math.min(contentItem.implicitHeight + topPadding + bottomPadding, 320)
        margins: Theme.spacingSm
        padding: Theme.spacingXs

        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: root.delegateModel
            currentIndex: root.highlightedIndex
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: StyledScrollBar {}
        }
        background: MenuBackground {}
    }
}
