import QtQuick
import QtQuick.Controls

// Inspector: properties of the selection, or of the comp when nothing is
// selected. Content (sections of rows) is built in C++ (SceneViewModel).
PanelFrame {
    id: root

    required property SceneViewModel sceneModel

    title: qsTr("Inspector")

    Flickable {
        id: flick
        anchors.fill: parent
        visible: root.sceneModel.hasScene
        clip: true
        contentWidth: width
        contentHeight: content.implicitHeight + Theme.spacingLg
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        Column {
            id: content
            x: Theme.spacingMd
            y: Theme.spacingSm
            width: flick.width - Theme.spacingMd * 2
            spacing: Theme.spacingMd

            Column {
                width: parent.width
                spacing: 2
                Text {
                    width: parent.width
                    text: root.sceneModel.inspectorTitle
                    color: Theme.textPrimary
                    elide: Text.ElideRight
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeLg
                    font.weight: Font.DemiBold
                }
                Text {
                    width: parent.width
                    text: root.sceneModel.inspectorSubtitle
                    color: Theme.textSecondary
                    elide: Text.ElideRight
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeSm
                }
            }

            Repeater {
                model: root.sceneModel.inspectorSections

                delegate: Column {
                    id: sectionItem
                    required property var modelData
                    width: content.width
                    spacing: 3

                    Text {
                        text: sectionItem.modelData.title
                        color: Theme.textSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeSm
                        font.weight: Font.DemiBold
                        font.capitalization: Font.AllUppercase
                        font.letterSpacing: 0.5
                        bottomPadding: 2
                    }

                    Repeater {
                        model: sectionItem.modelData.rows

                        delegate: Item {
                            id: rowItem
                            required property var modelData
                            readonly property bool fullWidth: modelData.label.length === 0
                            readonly property color toneColor: modelData.tone === "warning" ? Theme.warning
                                                             : modelData.tone === "good" ? Theme.success
                                                             : modelData.tone === "muted" ? Theme.textSecondary
                                                             : Theme.textPrimary
                            width: content.width
                            implicitHeight: Math.max(labelText.implicitHeight, valueColumn.implicitHeight) + 2

                            Text {
                                id: labelText
                                visible: !rowItem.fullWidth
                                width: Math.min(110, rowItem.width * 0.42)
                                text: rowItem.modelData.label
                                color: Theme.textSecondary
                                elide: Text.ElideRight
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSizeSm
                            }

                            Column {
                                id: valueColumn
                                x: rowItem.fullWidth ? 0 : labelText.width + Theme.spacingSm
                                width: rowItem.width - x
                                spacing: 2

                                Text {
                                    width: parent.width
                                    visible: text.length > 0
                                    text: rowItem.modelData.value
                                    color: rowItem.toneColor
                                    wrapMode: Text.Wrap
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontSizeSm
                                }
                                Flow {
                                    width: parent.width
                                    spacing: 3
                                    visible: rowItem.modelData.badges.length > 0
                                    Repeater {
                                        model: rowItem.modelData.badges
                                        delegate: Rectangle {
                                            required property string modelData
                                            implicitWidth: badgeText.implicitWidth + 8
                                            implicitHeight: badgeText.implicitHeight + 2
                                            radius: Theme.radiusSm
                                            color: Theme.surfaceRaised
                                            Text {
                                                id: badgeText
                                                anchors.centerIn: parent
                                                text: parent.modelData
                                                color: parent.modelData.indexOf("expression") === 0 || parent.modelData.indexOf("key") > 0
                                                       ? Theme.warning : Theme.textSecondary
                                                font.family: Theme.fontFamily
                                                font.pixelSize: Theme.fontSizeSm - 1
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    EmptyState {
        anchors.fill: parent
        visible: !root.sceneModel.hasScene
        title: qsTr("Nothing to inspect")
        message: qsTr("Read a composition from After Effects to see its layers' properties.")
    }
}
