import QtQuick
import QtQuick.Controls

// A line of menu text that never hides what it says. At rest a text too
// long for its room ends in "…", which keeps a menu tidy; on the selected
// row it scrolls slowly to its end, rests, and comes back, the way TV and
// console menus do, so it can be read from the couch. With Omarchy's
// animations off it wraps onto a second line instead. Nothing runs unless
// the row is selected and the text really is too long.
Item {
    id: root
    property alias text: label.text
    property alias color: label.color
    property alias font: label.font
    property alias horizontalAlignment: label.horizontalAlignment
    property alias textFormat: label.textFormat
    // The selected row: the only one allowed to move.
    property bool active: false

    readonly property bool overflows: whole.implicitWidth > width + 0.5
    readonly property bool scrolling: active && overflows && theme.motion
    readonly property bool wrapping: active && overflows && !theme.motion

    implicitWidth: whole.implicitWidth
    implicitHeight: wrapping ? label.contentHeight : single.height
    clip: scrolling

    // The height of one line, so a row keeps its size while text scrolls.
    TextMetrics { id: single; font: label.font; text: "Ag" }
    // The text in full, measured apart: the one on screen is cut to a width
    // that comes from this, and measuring that one could leave it cut when
    // its text changed.
    Label { id: whole; visible: false; font: label.font; text: label.text; textFormat: label.textFormat }

    Label {
        id: label
        width: root.scrolling ? whole.implicitWidth : root.width
        anchors.verticalCenter: root.wrapping ? undefined : parent.verticalCenter
        elide: root.scrolling || root.wrapping ? Text.ElideNone : Text.ElideRight
        wrapMode: root.wrapping ? Text.Wrap : Text.NoWrap
        maximumLineCount: root.wrapping ? 2 : 1
    }

    // Read at about six characters a second at TV size, whatever the length.
    readonly property real distance: Math.max(0, whole.implicitWidth - width)
    SequentialAnimation {
        running: root.scrolling
        loops: Animation.Infinite
        onRunningChanged: if (!running) label.x = 0
        PauseAnimation { duration: 700 }
        NumberAnimation {
            target: label; property: "x"; from: 0; to: -root.distance
            duration: Math.max(600, root.distance / Math.max(1, label.font.pixelSize * 4) * 1000)
            easing.type: Easing.InOutSine
        }
        PauseAnimation { duration: 1400 }
        NumberAnimation { target: label; property: "x"; to: 0; duration: 350; easing.type: Easing.OutCubic }
    }
}
