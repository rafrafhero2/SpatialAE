import QtQuick
import QtQuick.Layouts

// Transient notification for reported problems. Call show() to display it.
Rectangle {
    id: root

    // Mirrors spatialae::diagnostics::Severity.
    readonly property int severityWarning: 1
    readonly property int severityError: 2
    readonly property int severityCritical: 3

    property int severity: severityError
    property string source
    property string message
    property int timeoutMs: 6000

    function show(severity, source, message) {
        root.severity = severity
        root.source = source
        root.message = message
        root.state = "shown"
        hideTimer.restart()
    }

    function hide() {
        root.state = ""
    }

    width: Math.min(420, parent ? parent.width - Theme.spacingXl * 2 : 420)
    implicitHeight: content.implicitHeight + Theme.spacingMd * 2
    radius: Theme.radiusMd
    color: Theme.surfaceRaised
    border.width: 1
    border.color: severity >= severityError ? Theme.error : Theme.warning
    opacity: 0
    visible: opacity > 0

    states: State {
        name: "shown"
        PropertyChanges { root.opacity: 1 }
    }
    transitions: Transition {
        NumberAnimation { property: "opacity"; duration: Theme.durationNormal; easing.type: Easing.OutCubic }
    }

    Timer {
        id: hideTimer
        interval: root.timeoutMs
        onTriggered: root.hide()
    }

    RowLayout {
        id: content
        anchors.fill: parent
        anchors.margins: Theme.spacingMd
        spacing: Theme.spacingMd

        Rectangle {
            Layout.alignment: Qt.AlignTop
            Layout.topMargin: 4
            Layout.preferredWidth: 8
            Layout.preferredHeight: 8
            radius: 4
            color: root.border.color
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2

            Text {
                Layout.fillWidth: true
                text: root.source
                color: Theme.textSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeSm
                font.weight: Font.DemiBold
            }
            Text {
                Layout.fillWidth: true
                text: root.message
                color: Theme.textPrimary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeMd
                wrapMode: Text.WordWrap
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        onClicked: root.hide()
    }
}
