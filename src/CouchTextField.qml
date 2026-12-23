import QtQuick
import QtQuick.Controls

TextField {
    id: field
    // The on-screen keyboard showing for this field, which takes its keys
    // first: a remote's arrows and OK arrive as a keyboard's.
    property Item screenKeyboard: null
    Keys.forwardTo: screenKeyboard ? [screenKeyboard] : []
    // OK or a click on the field with that keyboard put away.
    signal keyboardWanted()
    Keys.onSelectPressed: keyboardWanted()
    onPressed: keyboardWanted()
    // Hidden, it lets go of the keyboard: Qt would leave it the left and
    // right arrows, and the home would only hear up and down.
    onVisibleChanged: if (!visible) focus = false
    color: theme.foreground
    placeholderTextColor: theme.textMuted
    selectionColor: theme.states.selection.fill
    selectedTextColor: theme.foreground
    background: StateSurface {
        stateRole: field.activeFocus ? "focus" : field.hovered ? "hover" : "normal"
    }
}
