import QtQuick

// Under a screen that covers the home (the first-run questions, the tour,
// Size and edges, the TV's pairing): takes every hover, click, and wheel
// turn that its own controls do not, so none reaches the home beneath,
// which would pick tiles and scroll rows behind it. The mouse's back
// button is left to the window's own handler.
MouseArea {
    anchors.fill: parent
    z: -1
    hoverEnabled: true
    acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
    onWheel: (wheel) => { wheel.accepted = true }
}
