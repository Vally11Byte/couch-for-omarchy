import QtQuick
import QtQuick.Controls

Button {
    id: button
    palette.buttonText: theme.foreground
    palette.highlightedText: theme.foreground
    background: StateSurface {
        implicitHeight: button.font.pixelSize * 2
        opacity: button.enabled ? 1 : 0.45
        stateRole: button.down ? "pressed" : button.activeFocus ? "focus"
            : button.hovered ? "hover" : button.highlighted ? "selected" : "normal"
    }
}
