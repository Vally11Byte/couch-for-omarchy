import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// What the buttons do right now, as pills: each hint is { key, label,
// action? }. The caller picks the keys for the device used last, controller
// or keyboard. A hint with an action is also a button for the mouse, so
// every screen can be used and left without a controller or keyboard.
// Always one line: when the hints are wider than the room they have, the
// whole line scales down to fit rather than wrapping onto a second one.
Item {
    id: root
    property real unit: 10
    property var hints: []
    property alias spacing: line.spacing

    readonly property real fit: width > 0 && line.implicitWidth > width ? width / line.implicitWidth : 1
    implicitWidth: line.implicitWidth
    implicitHeight: line.implicitHeight * fit

    Row {
        id: line
        spacing: root.unit * 3
        scale: root.fit
        transformOrigin: Item.TopLeft

        Repeater {
            model: root.hints
            delegate: Item {
                id: hint
                readonly property bool clickable: typeof modelData.action === "function"
                readonly property bool hot: clickable && hintMouse.containsMouse
                width: pill.implicitWidth
                height: pill.implicitHeight

                Row {
                    id: pill
                    spacing: root.unit
                    Rectangle {
                        width: Math.max(height, keyText.implicitWidth + root.unit * 1.6)
                        height: root.unit * 3.1
                        radius: theme.radius > 0 ? height / 2 : 0
                        color: hint.hot ? theme.accent : theme.surfaceStrong
                        anchors.verticalCenter: parent.verticalCenter
                        Label {
                            id: keyText
                            anchors.centerIn: parent
                            text: modelData.key
                            color: theme.foreground
                            font.pixelSize: Math.round(root.unit * 1.85)
                            font.weight: Font.ExtraBold
                        }
                    }
                    Label {
                        text: modelData.label
                        color: hint.hot ? theme.foreground : theme.textMuted
                        font.pixelSize: Math.round(root.unit * 2.2)
                        font.underline: hint.hot
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }
                MouseArea {
                    id: hintMouse
                    anchors.fill: parent
                    enabled: hint.clickable
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: modelData.action()
                }
            }
        }
    }
}
