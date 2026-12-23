import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import Couch

// A list of choices in the side panel, the same one as the quick panel:
// on the right over a veil, the path and title on top, then the rows. Up
// and down pick, A chooses, B closes. Each entry is
// { id, label, icon?, hint?, checked?, enabled?, danger?, section? }.
Item {
    id: root
    property real unit: 10
    property string crumb
    property string title
    property string subtitle
    property var choices: []
    property int current: 0
    property bool shown: false
    // A menu opened from this one takes its place, like a page: this one's
    // card goes while `covered`, and that one, `nested`, comes at once and
    // without a veil of its own.
    property bool covered: false
    property bool nested: false
    signal picked(string id)
    signal closed()

    function ms(value) { return theme.motion ? value : 0 }

    anchors.fill: parent
    opacity: shown ? 1 : 0
    visible: opacity > 0
    z: 30
    Behavior on opacity { NumberAnimation { duration: root.nested ? 0 : root.ms(root.shown ? 180 : 120); easing.type: Easing.OutCubic } }

    function open(start) { current = start || 0; shown = true }
    function close() { shown = false; closed() }

    // Up from the first row goes to the last, and down from the last to
    // the first, on a single press. A held button (the controller repeats
    // every ~110 ms) stops at the end instead of looping round and round.
    property double lastStep: 0
    property int lastDirection: 0
    function wrapStep(index, count, direction) {
        const now = Date.now()
        const held = direction === lastDirection && now - lastStep < 250
        lastStep = now
        lastDirection = direction
        const next = index + direction
        if (next < 0) return held ? 0 : count - 1
        if (next >= count) return held ? count - 1 : 0
        return next
    }

    function step(direction) {
        if (!choices.length) return
        let next = Math.min(current, choices.length - 1)
        for (let i = 0; i < choices.length; ++i) {
            next = wrapStep(next, choices.length, direction)
            if (choices[next].enabled !== false)
                break
        }
        if (choices[next] && choices[next].enabled !== false)
            current = next
    }

    function handle(button) {
        if (button === Gamepad.Up) step(-1)
        else if (button === Gamepad.Down) step(1)
        else if (button === Gamepad.Back || button === Gamepad.Home) close()
        else if (button === Gamepad.Accept && choices[current] && choices[current].enabled !== false) picked(choices[current].id)
    }

    Rectangle {
        anchors.fill: parent
        color: root.nested ? "transparent" : theme.scrim
        MouseArea { anchors.fill: parent; enabled: root.shown; onClicked: root.close() }
    }

    PanelSurface {
        id: panel
        visible: !root.covered
        readonly property real gap: theme.gapsOut * root.unit / 2
        anchors { top: parent.top; bottom: parent.bottom; right: parent.right; margins: gap }
        width: Math.min(parent.width - 2 * gap, root.unit * 66.7)
        transform: Translate {
            x: root.shown || root.nested ? 0 : root.unit * 3.7
            Behavior on x { NumberAnimation { duration: root.ms(root.shown ? 180 : 120); easing.type: Easing.OutCubic } }
        }
        MouseArea { anchors.fill: parent } // clicks on the panel stay on it

        Column {
            id: header
            anchors { top: parent.top; left: parent.left; right: parent.right; margins: root.unit * 3.7 }
            spacing: root.unit * 0.4
            Label {
                visible: root.crumb !== ""
                width: parent.width
                elide: Text.ElideRight
                textFormat: Text.PlainText
                text: root.crumb
                color: theme.textFaint
                font.pixelSize: Math.round(root.unit * 2.05)
            }
            Label {
                width: parent.width
                elide: Text.ElideRight
                textFormat: Text.PlainText
                text: root.title
                color: theme.foreground
                font.pixelSize: Math.round(root.unit * 3.5)
                font.weight: Font.ExtraBold
            }
            Label {
                visible: root.subtitle !== ""
                width: parent.width
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
                textFormat: Text.PlainText
                text: root.subtitle
                color: theme.textMuted
                font.pixelSize: Math.round(root.unit * 2.05)
                topPadding: root.unit * 0.4
            }
        }

        KeyHints {
            id: hints
            anchors { bottom: parent.bottom; left: parent.left; right: parent.right; margins: root.unit * 3.7 }
            unit: root.unit
            hints: [{ key: "↑ ↓", label: qsTr("Move") },
                    { key: gamepad.inUse ? "A" : "OK", label: qsTr("Choose"), action: () => root.handle(Gamepad.Accept) },
                    { key: gamepad.inUse ? "B" : theme.glyph("back"), label: qsTr("Back"), action: () => root.close() }]
        }

        Flickable {
            id: viewport
            anchors { top: header.bottom; left: parent.left; right: parent.right; bottom: hints.top
                      topMargin: root.unit * 2.4; leftMargin: root.unit * 3.7; rightMargin: root.unit * 3.7; bottomMargin: root.unit * 3 }
            contentHeight: list.implicitHeight
            contentWidth: width
            clip: true

            function reveal() {
                const item = rows.itemAt(root.current)
                if (item && item.y < contentY)
                    contentY = item.y
                else if (item && item.y + item.height > contentY + height)
                    contentY = item.y + item.height - height + list.ringRoom
            }
            Connections {
                target: root
                function onCurrentChanged() { Qt.callLater(viewport.reveal) }
                function onShownChanged() { if (root.shown) Qt.callLater(viewport.reveal) }
            }

            Column {
                id: list
                // Room for the focus ring, which the scrolling clips.
                readonly property real ringRoom: Math.max(root.unit * 0.8, theme.borderWidth * 5 + 2)
                x: ringRoom
                width: parent.width - 2 * ringRoom
                topPadding: ringRoom
                spacing: root.unit * 0.6
                Repeater {
                    id: rows
                    // Built only while the menu shows (or fades out): there
                    // are many menus and most stay closed.
                    model: root.shown || root.visible ? root.choices : []
                    delegate: Column {
                        id: entry
                        readonly property bool selected: index === root.current
                        readonly property bool usable: modelData.enabled !== false
                        readonly property bool danger: !!modelData.danger
                        width: list.width
                        spacing: root.unit * 0.6

                        Label {
                            visible: !!modelData.section
                            text: modelData.section || ""
                            color: theme.textFaint
                            font.pixelSize: Math.round(root.unit * 1.9)
                            font.weight: Font.Bold
                            font.capitalization: Font.AllUppercase
                            font.letterSpacing: root.unit * 0.12
                            leftPadding: root.unit * 1.6
                            topPadding: index === 0 ? 0 : root.unit * 1.4
                        }

                        Rectangle {
                            width: parent.width
                            height: root.unit * 6.3
                            radius: theme.radius
                            color: entry.selected ? theme.surfaceStrong : "transparent"
                            opacity: entry.usable ? 1 : 0.45
                            FocusRing { shown: entry.selected; gapColor: theme.panel }

                            Glyph {
                                id: icon
                                visible: !!modelData.icon
                                anchors { left: parent.left; leftMargin: root.unit * 1.6; verticalCenter: parent.verticalCenter }
                                width: modelData.icon ? root.unit * 3 : 0
                                height: width
                                size: root.unit * 2.8
                                name: modelData.icon || ""
                                color: entry.danger ? theme.urgent : entry.selected ? theme.foreground : theme.textMuted
                            }
                            // The label gives way to the value on the right: it
                            // shortens with an ellipsis rather than running under it.
                            FitLabel {
                                anchors { left: icon.right; leftMargin: modelData.icon ? root.unit * 1.6 : root.unit * 0.2
                                          right: hintLabel.left; rightMargin: root.unit * 2; verticalCenter: parent.verticalCenter }
                                active: entry.selected && root.shown
                                textFormat: Text.PlainText
                                text: modelData.label
                                color: entry.danger ? theme.urgent : theme.foreground
                                font.pixelSize: Math.round(root.unit * 2.3)
                                font.weight: entry.selected ? Font.Bold : Font.Medium
                            }
                            Label {
                                id: hintLabel
                                anchors { right: parent.right; rightMargin: root.unit * 1.8; verticalCenter: parent.verticalCenter }
                                width: Math.min(implicitWidth, root.unit * 26)
                                elide: Text.ElideMiddle
                                horizontalAlignment: Text.AlignRight
                                textFormat: Text.PlainText
                                text: modelData.checked ? theme.glyph("check") : (modelData.hint || "")
                                font.family: theme.fontFamily
                                color: modelData.checked ? theme.accent : entry.selected ? theme.foreground : theme.textMuted
                                font.pixelSize: Math.round(root.unit * (modelData.checked ? 2.8 : 2.1))
                            }
                            MouseArea {
                                anchors.fill: parent
                                hoverEnabled: true
                                enabled: entry.usable && root.shown
                                onEntered: if (ApplicationWindow.window.pointerActive) root.current = index
                                onClicked: root.picked(modelData.id)
                            }
                        }
                    }
                }
            }
        }
    }
}
