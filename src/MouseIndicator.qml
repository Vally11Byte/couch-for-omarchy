import QtQuick
import QtQuick.Controls

ApplicationWindow {
    id: root
    // Right-to-left languages mirror the whole window: the Translator
    // sets the application's direction from Omarchy's language registry.
    Binding { target: root.contentItem; property: "LayoutMirroring.enabled"; value: Qt.application.layoutDirection === Qt.RightToLeft }
    Binding { target: root.contentItem; property: "LayoutMirroring.childrenInherit"; value: true }
    visible: backend.mouseMode || notice.running
    flags: Qt.FramelessWindowHint | Qt.WindowTransparentForInput | Qt.WindowDoesNotAcceptFocus
    color: "transparent"
    title: qsTr("Mouse mode")
    readonly property real unit: screen ? screen.height / 100 : 7.2
    width: pill.implicitWidth + unit * 4
    height: pill.implicitHeight + unit * 2 + theme.gapsOut * unit / 2

    font.family: theme.fontFamily

    PanelSurface {
        solid: false // a window of its own, blurred behind
        anchors.fill: parent
        anchors.topMargin: theme.gapsOut * root.unit / 2

        // Says how to click and how to get out, since nothing else on
        // screen does while the controller is a mouse.
        Row {
            id: pill
            anchors.centerIn: parent
            spacing: root.unit * 1.2
            Glyph {
                anchors.verticalCenter: parent.verticalCenter
                name: "mouse"
                size: root.unit * 2.6
                color: notice.running ? theme.urgent : theme.accent
            }
            Label {
                anchors.verticalCenter: parent.verticalCenter
                color: theme.foreground
                font.pixelSize: Math.round(root.unit * 2.1)
                text: notice.running ? qsTr("Mouse mode needs access to /dev/uinput")
                                     : qsTr("Mouse mode  ·  A click  ·  X right click  ·  Select to leave")
            }
        }
    }

    Timer { id: notice; interval: 3500 }
    Connections {
        target: backend
        function onPointerUnavailable() { notice.restart() }
    }
}
