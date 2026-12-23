import QtQuick
import QtQuick.Controls
import Couch

ApplicationWindow {
    id: root
    visible: backend.keyboardShown
    color: "transparent"
    title: qsTr("Keyboard")
    font.family: theme.fontFamily
    width: screen ? screen.width : 1280
    height: keyboard.implicitHeight
    readonly property real unit: (screen ? screen.height / 100 : 7.2) * backend.uiScale / 100

    // Not mirrored in right-to-left languages: its keys are Latin letters
    // in QWERTY order, the same on every keyboard.
    OnScreenKeyboard {
        id: keyboard
        anchors.fill: parent
        unit: root.unit
        forApp: true
        suggest: backend.passwordAsked ? "" : "app"
        live: root.visible
        onDismissed: backend.hideKeyboard()
    }

    Connections {
        target: gamepad
        enabled: root.visible
        function onPressed(button) { keyboard.handle(button) }
    }
    // A keyboard, or a remote that acts as one: the app keeps the focus to
    // be typed into, so Couch gets these keys through Hyprland.
    Connections {
        target: backend
        enabled: root.visible
        function onKeyboardKey(key) {
            const buttons = { Up: Gamepad.Up, Down: Gamepad.Down, Left: Gamepad.Left, Right: Gamepad.Right,
                              Return: Gamepad.Accept, KP_Enter: Gamepad.Accept }
            if (key === "Escape") backend.hideKeyboard()
            else if (buttons[key] !== undefined) keyboard.handle(buttons[key])
        }
    }
}
