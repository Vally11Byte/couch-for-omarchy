import QtQuick
import QtQuick.Controls
import Couch

// An install or a download going on in the background: what it is, and how far
// when it says so. Small, at the top, out of the way of the home.
Rectangle {
    id: root
    property real unit: 10
    property bool allowed: true
    readonly property bool measured: jobs.percent >= 0
    visible: opacity > 0
    opacity: jobs.running && allowed ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: theme.motion ? 180 : 0 } }
    width: line.implicitWidth + unit * 4
    height: unit * 6
    radius: theme.radius
    color: theme.panel
    border.color: theme.panelBorder
    border.width: theme.borderWidth

    // The name stays while the card fades out.
    property string name: ""
    Connections { target: jobs; function onChanged() { if (jobs.name !== "") root.name = jobs.name } }
    Component.onCompleted: name = jobs.name

    Row {
        id: line
        anchors.centerIn: parent
        spacing: root.unit * 1.4
        Glyph {
            anchors.verticalCenter: parent.verticalCenter
            width: root.unit * 2.6; height: width
            size: root.unit * 2.4
            name: "download"
            color: theme.accent
        }
        Label {
            anchors.verticalCenter: parent.verticalCenter
            text: root.name + (root.measured ? "  ·  " + jobs.percent + "%" : "")
            textFormat: Text.PlainText
            color: theme.foreground
            font.pixelSize: Math.round(root.unit * 2.1)
            font.weight: Font.Bold
        }
    }
    // Along the bottom edge: how far, or something moving while it is unknown.
    Item {
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: root.unit * 0.8 }
        height: root.unit * 0.4
        clip: true
        Rectangle { anchors.fill: parent; radius: theme.radius > 0 ? height / 2 : 0; color: theme.surfaceStrong }
        Rectangle {
            id: bar
            height: parent.height
            radius: theme.radius > 0 ? height / 2 : 0
            color: theme.accent
            width: parent.width * (root.measured ? jobs.percent / 100 : 0.25)
            x: root.measured ? 0 : sweep.at * (parent.width - width)
            QtObject { id: sweep; property real at: 0 }
            SequentialAnimation {
                running: root.visible && !root.measured && theme.motion
                loops: Animation.Infinite
                NumberAnimation { target: sweep; property: "at"; from: 0; to: 1; duration: 1100; easing.type: Easing.InOutSine }
                NumberAnimation { target: sweep; property: "at"; from: 1; to: 0; duration: 1100; easing.type: Easing.InOutSine }
            }
        }
    }
}
