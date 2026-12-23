import QtQuick
import QtQuick.Controls

// Choices on one line, side by side, that scrolls with the selection:
// genres, seasons, the order of a library. Each is { label, marked }; the
// marked ones are in use, and wear a border when the selection is elsewhere.
ListView {
    id: root
    property real unit: 10
    property var items: []
    property int current: 0
    property bool active: false // the controller is on this line
    signal picked(int index)

    height: items.length ? unit * 7.2 : 0
    visible: items.length > 0
    orientation: ListView.Horizontal
    spacing: unit * 1.4
    interactive: false
    clip: true
    model: items
    currentIndex: current
    highlightMoveDuration: theme.motion ? 140 : 0
    highlightRangeMode: ListView.ApplyRange
    preferredHighlightBegin: leftMargin
    preferredHighlightEnd: width * 0.78
    // The view places its items itself, at its top: the chip sits inside one,
    // with room around it for the ring.
    delegate: Item {
        id: slot
        required property int index
        required property var modelData
        readonly property bool selected: root.active && index === root.current
        width: chip.width
        height: root.height
        Rectangle {
            id: chip
            anchors.verticalCenter: parent.verticalCenter
            width: name.implicitWidth + root.unit * 4
            height: root.unit * 4.8
            radius: theme.radius > 0 ? height / 2 : 0
            color: slot.selected ? theme.accent : theme.surface
            border.color: theme.accent
            border.width: !slot.selected && slot.modelData.marked ? Math.max(1, theme.borderWidth) : 0
            FocusRing { shown: slot.selected; radius: parent.radius; gapColor: theme.background }
            Label {
                id: name
                anchors.centerIn: parent
                textFormat: Text.PlainText
                text: slot.modelData.label
                color: slot.selected ? theme.accentForeground : theme.foreground
                font.pixelSize: Math.round(root.unit * 2.2)
                font.weight: slot.selected || slot.modelData.marked ? Font.Bold : Font.Medium
            }
            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: root.picked(slot.index) }
        }
    }
}
