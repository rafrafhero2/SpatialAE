pragma Singleton

import QtQuick

// Presentation settings shared by every object delegate (one value, not
// one binding source per object).
QtObject {
    property vector2d viewportSize: Qt.vector2d(1280, 720)
    property bool outlineEnabled: true
    property real outlineWidth: 2.0
}
