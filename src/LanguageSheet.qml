import QtQuick
import QtQuick.Controls
import Couch

// Every language at a glance, each by its own name, so that finding one takes
// a few presses and not fifty. The system's comes first.
Item {
    id: root
    anchors.fill: parent
    visible: shown
    property bool shown: false
    property real unit: 10
    property bool usingPad: false
    property var choices: [] // { code, name }
    property string chosen: ""
    property int current: 0
    signal picked(string code)

    readonly property int columns: 5
    readonly property int lines: Math.ceil(choices.length / columns)

    function open(code) {
        chosen = code
        current = Math.max(0, choices.findIndex((entry) => entry.code === code))
        shown = true
    }
    // Hidden once the press that closes it has been handled everywhere.
    function hide() { shown = false }
    function close() { Qt.callLater(hide) }
    function pick(index) {
        if (!choices[index]) return
        close()
        picked(choices[index].code)
    }

    function handle(button) {
        const last = choices.length - 1
        switch (button) {
        case Gamepad.Left: current = Math.max(0, current - 1); break
        case Gamepad.Right: current = Math.min(last, current + 1); break
        case Gamepad.Up: if (current >= columns) current -= columns; break
        case Gamepad.Down: if (Math.floor(current / columns) < lines - 1) current = Math.min(last, current + columns); break
        case Gamepad.Accept: pick(current); break
        case Gamepad.Back: case Gamepad.Home: close(); break
        }
    }

    Rectangle { anchors.fill: parent; color: theme.scrim }
    MouseArea { anchors.fill: parent; onClicked: root.close() }

    PanelSurface {
        id: panel
        anchors.centerIn: parent
        width: Math.min(parent.width - root.unit * 6, root.unit * 150)
        height: parent.height * 0.94
        MouseArea { anchors.fill: parent }

        Label {
            id: title
            anchors { top: parent.top; left: parent.left; margins: root.unit * 3 }
            text: qsTr("Your language")
            color: theme.foreground
            font.pixelSize: Math.round(root.unit * 3.4)
            font.weight: Font.ExtraBold
        }
        KeyHints {
            id: hints
            anchors { bottom: parent.bottom; left: parent.left; margins: root.unit * 3 }
            unit: root.unit
            hints: [{ key: root.usingPad ? "A" : "OK", label: qsTr("Choose"), action: () => root.pick(root.current) },
                    { key: root.usingPad ? "B" : theme.glyph("back"), label: qsTr("Back"), action: () => root.close() }]
        }
        // They all fit, whatever the interface's size: nothing to scroll.
        Grid {
            id: grid
            anchors { top: title.bottom; bottom: hints.top; left: parent.left; right: parent.right
                      margins: root.unit * 3; topMargin: root.unit * 2; bottomMargin: root.unit * 2 }
            columns: root.columns
            spacing: root.unit
            readonly property real cellWidth: (width - spacing * (columns - 1)) / columns
            readonly property real cellHeight: (height - spacing * (root.lines - 1)) / Math.max(1, root.lines)
            Repeater {
                model: root.shown ? root.choices : []
                delegate: Rectangle {
                    id: cell
                    required property var modelData
                    required property int index
                    readonly property bool selected: index === root.current
                    width: grid.cellWidth
                    height: grid.cellHeight
                    radius: theme.radius
                    color: selected ? theme.surfaceStrong : theme.surface
                    FocusRing { shown: cell.selected; gapColor: theme.panel }
                    Label {
                        anchors { fill: parent; leftMargin: root.unit; rightMargin: root.unit }
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        fontSizeMode: Text.HorizontalFit
                        minimumPixelSize: 8
                        text: cell.modelData.name
                        textFormat: Text.PlainText
                        color: cell.modelData.code === root.chosen ? theme.accent : theme.foreground
                        font.pixelSize: Math.round(Math.min(root.unit * 2.2, cell.height * 0.42))
                        font.weight: cell.selected || cell.modelData.code === root.chosen ? Font.Bold : Font.Medium
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.pick(cell.index)
                    }
                }
            }
        }
    }

    ModalShield {}
}
