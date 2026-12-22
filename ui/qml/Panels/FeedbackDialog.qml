import QtQuick
import QtQuick.Controls

// Help > Send Feedback: a bug report, an idea or a question, sent by
// Feedback (C++) in the background. What was typed stays until it is sent.
Dialog {
    id: root

    required property Feedback feedback
    readonly property bool sending: root.feedback.status === "sending"
    readonly property bool sent: root.feedback.status === "sent"
    readonly property string category: categoryBox.currentValue || "bug"
    // Shown after a first try: what is missing is not an error before that.
    property bool tried: false
    property bool previewShown: false
    // Small windows: shorter text boxes, so that the buttons stay visible.
    readonly property bool compact: !!parent && parent.height < 720
    readonly property string problem: root.tried ? root.feedback.check(emailField.text, messageArea.text) : ""

    function send() {
        root.tried = true
        if (root.sending || root.feedback.check(emailField.text, messageArea.text).length > 0)
            return
        root.feedback.send(root.category, nameField.text, emailField.text, messageArea.text, includeBox.checked)
    }

    title: qsTr("Send Feedback")
    modal: true
    anchors.centerIn: Overlay.overlay
    width: 520
    padding: Theme.spacingLg
    topPadding: 0
    // Clicking beside the dialog must not throw a message away.
    closePolicy: Popup.CloseOnEscape

    onOpened: {
        root.tried = false
        root.feedback.refreshDiagnostics(root.category)
        messageArea.forceActiveFocus()
    }
    onClosed: {
        if (root.sent)
            messageArea.clear()
        root.feedback.reset() // also stops a send in progress
    }

    background: Rectangle {
        color: Theme.panelBackground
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

    component Label: Text {
        color: Theme.textSecondary
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSizeSm
    }
    component FieldBackground: Rectangle {
        property bool active
        color: Theme.surfaceSunken
        radius: Theme.radiusSm
        border.width: 1
        border.color: active ? Theme.accent : Theme.border
    }
    component Field: Column {
        id: field
        property string label
        property alias text: input.text
        property alias placeholder: input.placeholderText
        property alias maximumLength: input.maximumLength
        spacing: Theme.spacingXs
        Label { text: field.label }
        TextField {
            id: input
            width: field.width
            selectByMouse: true
            color: Theme.textPrimary
            placeholderTextColor: Theme.textDisabled
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeMd
            Accessible.name: field.label
            background: FieldBackground { active: input.activeFocus }
        }
    }

    contentItem: Column {
        spacing: Theme.spacingMd

        // --- Sent ---
        Column {
            visible: root.sent
            width: parent.width
            spacing: Theme.spacingSm
            topPadding: Theme.spacingLg
            bottomPadding: Theme.spacingLg
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Thank you. Your feedback was sent.")
                color: Theme.success
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSizeLg
                font.weight: Font.DemiBold
            }
            Label {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: emailField.text.trim().length > 0 ? qsTr("Replies go to %1.").arg(emailField.text.trim())
                                                        : qsTr("No email address was given, so there will be no reply.")
            }
        }

        // --- The form ---
        Column {
            visible: !root.sent
            enabled: !root.sending
            opacity: root.sending ? 0.6 : 1
            width: parent.width
            spacing: Theme.spacingMd

            Column {
                width: parent.width
                spacing: Theme.spacingXs
                Label { text: qsTr("Category") }
                ComboBox {
                    id: categoryBox
                    width: parent.width
                    textRole: "name"
                    valueRole: "key"
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMd
                    Accessible.name: qsTr("Category")
                    model: [{ name: qsTr("Bug Report"), key: "bug" }, { name: qsTr("Feature Idea"), key: "idea" },
                            { name: qsTr("Question"), key: "question" }]
                    onActivated: root.feedback.refreshDiagnostics(currentValue)
                }
            }
            Row {
                width: parent.width
                spacing: Theme.spacingMd
                Field {
                    id: nameField
                    width: (parent.width - parent.spacing) / 2
                    label: qsTr("Name (optional)")
                    maximumLength: 100
                }
                Field {
                    id: emailField
                    width: (parent.width - parent.spacing) / 2
                    label: qsTr("Email (optional, for a reply)")
                    placeholder: qsTr("you@example.com")
                    maximumLength: 254
                }
            }
            Column {
                width: parent.width
                spacing: Theme.spacingXs
                Item {
                    width: parent.width
                    height: messageLabel.height
                    Label { id: messageLabel; text: qsTr("Message (required)") }
                    Label {
                        readonly property int count: messageArea.text.trim().length
                        anchors.right: parent.right
                        visible: count > root.feedback.maxMessageLength * 0.8
                        text: "%1 / %2".arg(count).arg(root.feedback.maxMessageLength)
                        color: count > root.feedback.maxMessageLength ? Theme.warning : Theme.textSecondary
                    }
                }
                ScrollView {
                    width: parent.width
                    height: root.compact ? 84 : 130
                    background: FieldBackground { active: messageArea.activeFocus }
                    TextArea {
                        id: messageArea
                        wrapMode: TextArea.Wrap
                        selectByMouse: true
                        textFormat: TextEdit.PlainText
                        color: Theme.textPrimary
                        placeholderTextColor: Theme.textDisabled
                        placeholderText: root.category === "bug" ? qsTr("What happened, and what were you doing just before?")
                                       : root.category === "idea" ? qsTr("What would you like RAF 3D to do?")
                                       : qsTr("What would you like to know?")
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSizeMd
                        background: null
                        Accessible.name: qsTr("Message")
                        KeyNavigation.priority: KeyNavigation.BeforeItem
                        KeyNavigation.tab: includeBox
                        KeyNavigation.backtab: emailField
                    }
                }
            }
            Column {
                width: parent.width
                spacing: Theme.spacingXs
                CheckBox {
                    id: includeBox
                    padding: 0
                    checked: true
                    text: qsTr("Include diagnostic info (RAF 3D version, AE version, OS, GPU)")
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSizeMd
                }
                ToolbarButton {
                    enabled: includeBox.checked
                    text: root.previewShown ? qsTr("Hide what is sent") : qsTr("Show what is sent")
                    onClicked: root.previewShown = !root.previewShown
                }
                ScrollView {
                    visible: root.previewShown && includeBox.checked
                    width: parent.width
                    height: root.compact ? 84 : 130
                    background: FieldBackground {}
                    TextArea {
                        readOnly: true
                        selectByMouse: true
                        textFormat: TextEdit.PlainText
                        wrapMode: TextArea.Wrap
                        text: root.feedback.diagnostics
                        color: Theme.textSecondary
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.fontSizeXs
                        background: null
                        Accessible.name: qsTr("Diagnostic info")
                    }
                }
                Label {
                    visible: includeBox.checked && root.category === "bug"
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: qsTr("Bug reports also include the last lines of the log, which can name files and layers.")
                }
            }
        }

        // --- Why not ---
        Text {
            readonly property string why: root.problem.length > 0 ? root.problem
                                        : root.feedback.status === "failed" ? root.feedback.error : ""
            visible: why.length > 0 && !root.sent
            width: parent.width
            wrapMode: Text.Wrap
            text: why
            color: Theme.warning
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSizeSm
        }
    }

    footer: Item {
        implicitHeight: buttons.implicitHeight + Theme.spacingLg * 2
        Row {
            id: buttons
            anchors.right: parent.right
            anchors.rightMargin: Theme.spacingLg
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.spacingSm
            BusyIndicator {
                visible: root.sending
                running: root.sending
                width: 24
                height: 24
                anchors.verticalCenter: parent.verticalCenter
            }
            Button {
                text: root.sent ? qsTr("Close") : qsTr("Cancel")
                onClicked: root.close()
            }
            Button {
                visible: !root.sent
                enabled: !root.sending
                highlighted: true
                text: root.sending ? qsTr("Sending\u2026") : qsTr("Send Feedback")
                onClicked: root.send()
            }
        }
    }
}
