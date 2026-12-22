import QtQuick
import QtQuick.Controls

// The buttons at the bottom of a StyledDialog.
DialogButtonBox {
    padding: Theme.spacingLg
    topPadding: Theme.spacingSm
    spacing: Theme.spacingSm
    alignment: Qt.AlignRight
    background: null
    delegate: StyledButton {}
}
