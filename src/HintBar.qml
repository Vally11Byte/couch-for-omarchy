import QtQuick

// The keys' hints in a pill of their own, always bottom left: what the
// buttons do right now, for the device used last.
Rectangle {
    id: root
    property real unit: 10
    property alias hints: line.hints
    property real maxWidth: 10000
    width: Math.min(maxWidth, line.implicitWidth + unit * 3)
    height: unit * 5.2
    radius: theme.radius > 0 ? height / 2 : 0
    color: theme.panel
    border.color: theme.panelBorder
    border.width: theme.borderWidth
    visible: line.hints.length > 0

    KeyHints {
        id: line
        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; leftMargin: root.unit * 1.5; rightMargin: root.unit * 1.5 }
        unit: root.unit
        spacing: root.unit * 2.6
    }
}
