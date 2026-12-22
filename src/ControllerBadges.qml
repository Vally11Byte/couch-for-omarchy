import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A pill per controller: the player number, a little battery that drains
// green to amber to red (with a bolt while charging), and the percentage.
// A wired controller with no battery shows a plug instead.
Row {
    id: root
    property real unit: 10
    signal low(int player)
    // A controller that lacks a D-pad or stick, A, or B cannot get round
    // Couch on its own; said once when it connects.
    signal limited(int player, string name)
    spacing: unit * 1.2
    function ms(value) { return theme.motion ? value : 0 }

    // Warn once per controller when it drops under 15%, again only after it
    // has charged back above 25%.
    property var warned: ({})
    property var toldLimited: ({})
    Connections {
        target: gamepad
        function onDevicesChanged() {
            const warned = root.warned
            const told = {}
            for (const pad of gamepad.controllers) {
                if (pad.navigationLimited) {
                    if (!root.toldLimited[pad.player])
                        root.limited(pad.player, pad.name)
                    told[pad.player] = true
                }
                if (pad.battery >= 0 && pad.battery < 15 && !pad.charging && !warned[pad.player]) {
                    warned[pad.player] = true
                    root.low(pad.player)
                } else if (pad.battery > 25 || pad.charging) {
                    warned[pad.player] = false
                }
            }
            root.warned = warned
            root.toldLimited = told
        }
    }

    function levelColor(pad) {
        if (pad.charging) return theme.accent
        if (pad.battery < 20) return theme.urgent
        if (pad.battery < 50) return theme.warning
        return theme.positive
    }

    Repeater {
        model: gamepad.controllers
        delegate: Rectangle {
            id: pill
            readonly property var pad: modelData
            readonly property bool critical: pad.battery >= 0 && pad.battery < 15 && !pad.charging
            height: root.unit * 3.6
            width: content.implicitWidth + root.unit * 1.6
            radius: theme.radius
            color: theme.surface
            border.color: critical ? theme.urgent : "transparent"
            border.width: root.unit * 0.2

            // A low controller breathes, so it is noticed from the couch.
            SequentialAnimation on opacity {
                running: pill.critical && theme.motion
                loops: Animation.Infinite
                NumberAnimation { to: 0.45; duration: 900; easing.type: Easing.InOutSine }
                NumberAnimation { to: 1; duration: 900; easing.type: Easing.InOutSine }
                onRunningChanged: if (!running) pill.opacity = 1
            }

            Row {
                id: content
                anchors.centerIn: parent
                spacing: root.unit * 0.9

                // Player number.
                Rectangle {
                    width: root.unit * 2.6
                    height: width
                    radius: Math.max(0, theme.radius - root.unit)
                    anchors.verticalCenter: parent.verticalCenter
                    color: theme.accent
                    Label {
                        anchors.centerIn: parent
                        text: pad.player
                        color: theme.accentForeground
                        font.pixelSize: Math.round(root.unit * 1.6)
                        font.weight: Font.Bold
                    }
                }

                // Battery body, fill, and the nub on its end.
                Item {
                    visible: pad.battery >= 0
                    width: root.unit * 3.8
                    height: root.unit * 1.8
                    anchors.verticalCenter: parent.verticalCenter
                    Rectangle {
                        id: body
                        width: parent.width - root.unit * 0.35
                        height: parent.height
                        radius: Math.max(0, theme.radius - root.unit)
                        color: "transparent"
                        border.color: theme.textMuted
                        border.width: Math.max(1, root.unit * 0.15)
                        Rectangle {
                            x: root.unit * 0.3
                            y: root.unit * 0.3
                            height: parent.height - root.unit * 0.6
                            width: Math.max(root.unit * 0.3, (parent.width - root.unit * 0.6) * pad.battery / 100)
                            radius: Math.max(0, parent.radius - root.unit * 0.3)
                            color: root.levelColor(pad)
                            Behavior on width { NumberAnimation { duration: root.ms(400); easing.type: Easing.OutCubic } }
                        }
                        Glyph {
                            visible: pad.charging
                            anchors.centerIn: parent
                            height: parent.height * 0.9
                            width: height
                            size: height
                            name: "bolt"
                        }
                    }
                    Rectangle {
                        anchors { left: body.right; verticalCenter: body.verticalCenter }
                        width: root.unit * 0.3
                        height: body.height * 0.45
                        radius: Math.max(0, theme.radius - root.unit)
                        color: theme.textMuted
                    }
                }
                Label {
                    visible: pad.battery >= 0
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("%1%").arg(pad.battery)
                    color: theme.foreground
                    font.pixelSize: Math.round(root.unit * 1.8)
                    font.features: { "tnum": 1 }
                }

                // Wired, no battery to show.
                Glyph {
                    visible: pad.battery < 0
                    anchors.verticalCenter: parent.verticalCenter
                    width: root.unit * 2.2
                    height: width
                    size: width
                    name: "plug"
                    opacity: 0.8
                }
            }
        }
    }
}
