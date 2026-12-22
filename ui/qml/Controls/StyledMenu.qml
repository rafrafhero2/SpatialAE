import QtQuick
import QtQuick.Controls

// As wide as its widest item, with all labels in one line when any item can
// be checked. Very long layer names are cut off.
Menu {
    id: root

    readonly property var entries: {
        const list = []
        for (let i = 0; i < root.count; ++i)
            list.push(root.itemAt(i))
        return list
    }
    readonly property bool hasChecks: root.entries.some(e => e?.checkable ?? false)

    implicitWidth: Math.min(480, root.entries.reduce((w, e) => Math.max(w, e?.implicitWidth ?? 0), 180)) + leftPadding + rightPadding
    padding: Theme.spacingXs
    overlap: 0
    margins: Theme.spacingXs
    // Actions and submenus; items written out are StyledMenuItems too.
    delegate: StyledMenuItem {}
    background: MenuBackground {}
}
