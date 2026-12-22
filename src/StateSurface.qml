import QtQuick
import QtQuick.Window

Rectangle {
    id: root
    property string stateRole: "normal"
    property bool danger: false
    readonly property var chrome: theme.states[stateRole]
    radius: theme.radius
    color: danger ? Qt.rgba(theme.urgent.r, theme.urgent.g, theme.urgent.b, theme.states.selected.fillAlpha)
                  : chrome.fill
    border.color: danger ? theme.urgent : chrome.border
    // A wider cursor outline survives TV viewing distance while keeping
    // the theme's color and opacity, including explicitly hidden borders.
    readonly property real cursorScale: Math.max(2, (Window.window ? Window.window.height : 1080) / 360)
    border.width: Math.round(chrome.width * (stateRole === "hover" || stateRole === "focus" ? cursorScale : 1))
}
