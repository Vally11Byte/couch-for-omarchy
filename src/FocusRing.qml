import QtQuick

// The one sign of where the controller is, seen from the sofa: a thin gap
// in the color behind, then a ring in the theme's accent, one and a half
// borders thick, following the target's corners. No shadows.
Item {
    id: root
    property Item target: parent
    property color gapColor: theme.background
    property bool shown: true
    // The target's corner radius; a pill passes half its height.
    property real radius: theme.radius
    // Thin enough to stay out of the way, thick enough to find from the sofa.
    readonly property real gap: Math.max(2, theme.borderWidth)
    readonly property real ring: Math.max(2, Math.round(theme.borderWidth * 1.5))
    anchors.fill: target
    anchors.margins: -(gap + ring)
    visible: shown
    z: -1

    Rectangle {
        anchors.fill: parent
        radius: root.radius > 0 ? root.radius + root.gap + root.ring : 0
        color: "transparent"
        border.color: theme.accent
        border.width: root.ring
    }
    Rectangle {
        anchors.fill: parent
        anchors.margins: root.ring
        radius: root.radius > 0 ? root.radius + root.gap : 0
        color: "transparent"
        border.color: root.gapColor
        border.width: root.gap
    }
}
