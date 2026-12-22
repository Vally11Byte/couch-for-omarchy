import QtQuick
import QtQuick.Controls
import Couch

// A question before something that cannot be undone: in the middle of the
// screen over a second veil, with Cancel picked, so a stray A never does it.
// Left and right pick, A chooses, B cancels.
Item {
    id: root
    anchors.fill: parent
    property real unit: 10
    property string title
    property string body
    property string okLabel: qsTr("OK")
    property bool danger: false
    property bool shown: false
    property bool okPicked: false
    signal accepted()
    signal canceled()
    visible: opacity > 0
    opacity: shown ? 1 : 0
    z: 50
    function ms(value) { return theme.motion ? value : 0 }
    Behavior on opacity { NumberAnimation { duration: root.ms(root.shown ? 140 : 80); easing.type: Easing.OutCubic } }

    function open(title, body, okLabel, danger) {
        root.title = title
        root.body = body || ""
        root.okLabel = okLabel || qsTr("OK")
        root.danger = !!danger
        okPicked = false
        shown = true
    }
    function choose(ok) {
        shown = false
        if (ok) accepted()
        else canceled()
    }
    function handle(button) {
        if (button === Gamepad.Left) okPicked = false
        else if (button === Gamepad.Right) okPicked = true
        else if (button === Gamepad.Accept) choose(okPicked)
        else if (button === Gamepad.Back || button === Gamepad.Home) choose(false)
    }

    Rectangle {
        anchors.fill: parent
        color: theme.scrim
        MouseArea { anchors.fill: parent; enabled: root.shown; onClicked: root.choose(false) }
    }

    Rectangle {
        id: card
        anchors.centerIn: parent
        width: root.unit * 70.4
        height: content.implicitHeight + root.unit * 6
        radius: theme.radius
        // It opens over other cards, whose words would show through in Glassy.
        color: Qt.rgba(theme.panel.r, theme.panel.g, theme.panel.b, Math.max(theme.panel.a, 0.98))
        border.color: root.danger ? theme.urgent : theme.panelBorder
        border.width: theme.borderWidth
        scale: root.shown ? 1 : 0.96
        Behavior on scale { NumberAnimation { duration: root.ms(140); easing.type: Easing.OutCubic } }
        MouseArea { anchors.fill: parent }

        Column {
            id: content
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: root.unit * 3 }
            spacing: root.unit * 2.4
            Label {
                width: parent.width
                text: root.title
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                color: theme.foreground
                font.pixelSize: Math.round(root.unit * 3.3)
                font.weight: Font.ExtraBold
            }
            Label {
                visible: text !== ""
                width: parent.width
                text: root.body
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                color: theme.textMuted
                font.pixelSize: Math.round(root.unit * 2.3)
                lineHeight: 1.2
            }
            Row {
                anchors.right: parent.right
                spacing: root.unit * 2
                Repeater {
                    model: [false, true]
                    delegate: Rectangle {
                        required property bool modelData
                        readonly property bool picked: root.okPicked === modelData
                        width: buttonLabel.implicitWidth + root.unit * 4
                        height: root.unit * 5.6
                        radius: theme.radius
                        color: modelData ? (root.danger ? theme.urgent : theme.accent) : theme.surface
                        FocusRing { shown: parent.picked; gapColor: theme.panel }
                        Label {
                            id: buttonLabel
                            anchors.centerIn: parent
                            text: modelData ? root.okLabel : qsTr("Cancel")
                            color: modelData ? (root.danger ? theme.background : theme.accentForeground) : theme.foreground
                            font.pixelSize: Math.round(root.unit * 2.3)
                            font.weight: Font.Bold
                        }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: root.choose(modelData) }
                    }
                }
            }
        }
    }
}
