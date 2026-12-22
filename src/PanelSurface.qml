import QtQuick

Rectangle {
    // Over Couch's own screens: only what is behind the window is blurred in
    // Glassy, so the words of the home would show through a see-through card.
    property bool solid: true
    radius: theme.radius
    color: solid ? Qt.rgba(theme.panel.r, theme.panel.g, theme.panel.b, Math.max(theme.panel.a, 0.98)) : theme.panel
    border.width: theme.borderWidth
    border.color: theme.panelBorder

    // A click on the card itself stays on it: the dimmed screen around a
    // card closes it, and a click that misses a row inside should not.
    // Only the left and right buttons, so the mouse's back button still
    // reaches the window's own handler.
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.LeftButton | Qt.RightButton }
}
