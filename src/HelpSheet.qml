import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Couch

// Every control in one place, for the controller and for the keyboard.
Rectangle {
    id: root
    property real unit: 10
    property string configPath
    // Key names for the device used last; Home fills it.
    property var keyNames: ({ back: "B" })
    anchors.fill: parent
    color: theme.scrim
    property bool shown: false
    // Arrows page and scroll the help; anything else closes it.
    function handle(button) {
        if (!content.handle(button))
            shown = false
    }
    function show(section) {
        content.startSection = ""
        content.startSection = section || ""
        shown = true
    }
    function ms(value) { return theme.motion ? value : 0 }
    opacity: shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: root.ms(root.shown ? 180 : 120); easing.type: Easing.OutCubic } }

    MouseArea { anchors.fill: parent; enabled: root.shown; onClicked: root.shown = false }

    PanelSurface {
        id: card
        anchors.centerIn: parent
        anchors.verticalCenterOffset: -root.unit * 3
        width: content.width + root.unit * 7.4
        height: header.implicitHeight + content.height + root.unit * 10
        scale: root.shown ? 1 : 0.97
        Behavior on scale { NumberAnimation { duration: root.ms(root.shown ? 180 : 120); easing.type: Easing.OutCubic } }
        MouseArea { anchors.fill: parent }

        Column {
            id: header
            anchors { top: parent.top; left: parent.left; right: parent.right; margins: root.unit * 3.7 }
            spacing: root.unit * 0.4
            Label {
                width: parent.width
                elide: Text.ElideMiddle
                text: qsTr("Tiles live in %1").arg(root.configPath)
                textFormat: Text.PlainText
                color: theme.textFaint
                font.pixelSize: Math.round(root.unit * 2.05)
            }
            Label {
                text: qsTr("Controls")
                color: theme.foreground
                font.pixelSize: Math.round(root.unit * 3.5)
                font.weight: Font.ExtraBold
            }
        }

        HelpContent {
            id: content
            anchors { top: header.bottom; topMargin: root.unit * 2.4; horizontalCenter: parent.horizontalCenter }
            unit: root.unit
            width: Math.min(root.width * 0.8, implicitWidth)
            height: implicitHeight
        }
    }

    HintBar {
        anchors { left: parent.left; bottom: parent.bottom; leftMargin: root.unit * 8.9; bottomMargin: root.unit * 4.1 }
        unit: root.unit
        hints: [{ key: root.keyNames.back === "B" ? "LB RB" : "← →", label: qsTr("Section"), action: () => content.handle(Gamepad.Right) },
                { key: "↑ ↓", label: qsTr("Scroll") },
                { key: root.keyNames.back, label: qsTr("Close"), action: () => { root.shown = false } }]
    }
}
