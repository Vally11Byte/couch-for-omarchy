import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import Couch

// Size and edges, set while looking at them. The whole screen becomes the
// preview: a frame in the accent marks where the edge margin puts Couch's
// edges, with brackets in its corners that must all be visible on the TV,
// and sample tiles and text inside are drawn at the chosen size. Both
// values apply live, so the home behind follows too.
Item {
    id: root
    anchors.fill: parent
    visible: shown
    property bool shown: false
    property bool usingPad: false
    property int current: 0 // 0 size, 1 edges
    // The size this very screen is drawn at: the preview is the real thing.
    readonly property real unit: height / 100 * backend.uiScale / 100
    readonly property real insetX: width * backend.overscan / 100
    readonly property real insetY: height * backend.overscan / 100

    function open() { current = 0; usingPad = gamepad.inUse; shown = true }
    // Hidden once the press that closes it has been handled everywhere:
    // the home reads the same controller press after this screen, and
    // would otherwise open the tile under it.
    function hide() { shown = false }
    function close() { Qt.callLater(hide) }

    function change(direction) {
        if (current === 0)
            backend.uiScale = Math.max(80, Math.min(130, backend.uiScale + 5 * direction))
        else
            backend.overscan = Math.max(0, Math.min(5, backend.overscan + 0.5 * direction))
    }

    function handle(button) {
        switch (button) {
        case Gamepad.Up: case Gamepad.Down: current = 1 - current; break
        case Gamepad.Left: change(-1); break
        case Gamepad.Right: change(1); break
        case Gamepad.X: backend.uiScale = 100; backend.overscan = 0; break
        case Gamepad.Accept: case Gamepad.Back: case Gamepad.Home: case Gamepad.Menu: close(); break
        }
    }

    Connections {
        target: gamepad
        enabled: root.shown
        function onPressed(button) { root.usingPad = true; if (root.Window.active) root.handle(button) }
        function onReturnRequested() { if (root.Window.active) root.close() }
    }
    Shortcut { enabled: root.shown; sequence: "Up"; onActivated: { root.usingPad = false; root.handle(Gamepad.Up) } }
    Shortcut { enabled: root.shown; sequence: "Down"; onActivated: { root.usingPad = false; root.handle(Gamepad.Down) } }
    Shortcut { enabled: root.shown; sequence: "Left"; onActivated: { root.usingPad = false; root.handle(Gamepad.Left) } }
    Shortcut { enabled: root.shown; sequence: "Right"; onActivated: { root.usingPad = false; root.handle(Gamepad.Right) } }
    Shortcut { enabled: root.shown; sequence: "R"; onActivated: { root.usingPad = false; root.handle(Gamepad.X) } }
    Shortcut { enabled: root.shown; sequences: ["Return", "Enter", "Select", "Escape", "Backspace", "Back"]; onActivated: { root.usingPad = false; root.close() } }

    // What the TV may cut off: everything outside the frame, shaded.
    Rectangle { anchors.fill: parent; color: theme.darkBackground }
    Rectangle {
        id: frame
        x: root.insetX; y: root.insetY
        width: parent.width - 2 * root.insetX
        height: parent.height - 2 * root.insetY
        color: theme.background
        radius: theme.radius
        border.width: Math.max(2, Math.round(root.height / 300))
        border.color: theme.accent
        Behavior on x { NumberAnimation { duration: theme.motion ? 120 : 0 } }
        Behavior on y { NumberAnimation { duration: theme.motion ? 120 : 0 } }
        Behavior on width { NumberAnimation { duration: theme.motion ? 120 : 0 } }
        Behavior on height { NumberAnimation { duration: theme.motion ? 120 : 0 } }

        // A bracket in each corner of the frame: if one is cut off, the TV
        // crops the picture there and the margin should grow.
        // Like the rest of this screen, built only while it shows.
        Repeater {
            model: root.shown ? 4 : 0
            delegate: Item {
                readonly property bool atRight: index % 2 === 1
                readonly property bool atBottom: index >= 2
                readonly property real arm: root.height * 0.06
                readonly property real thick: Math.max(4, root.height / 120)
                width: arm; height: arm
                x: atRight ? frame.width - width : 0
                y: atBottom ? frame.height - height : 0
                Rectangle { width: parent.arm; height: parent.thick; radius: theme.radius; color: theme.accent
                            y: parent.atBottom ? parent.height - height : 0 }
                Rectangle { width: parent.thick; height: parent.arm; radius: theme.radius; color: theme.accent
                            x: parent.atRight ? parent.width - width : 0 }
            }
        }
    }

    Column {
        anchors.centerIn: frame
        width: Math.min(frame.width - root.unit * 8, root.unit * 150)
        spacing: root.unit * 3

        Label {
            width: parent.width
            text: qsTr("Size and edges")
            color: theme.foreground
            font.pixelSize: Math.round(root.unit * 5)
            font.weight: Font.Bold
            horizontalAlignment: Text.AlignHCenter
        }
        Label {
            width: parent.width
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
            color: theme.textMuted
            font.pixelSize: Math.round(root.unit * 2.2)
            text: root.current === 0
                ? qsTr("Interface size makes tiles and text bigger or smaller. At 100% the home fills the screen as designed; above it, fewer tiles fit across. The tiles below show the size as you change it.")
                : qsTr("Some TVs cut off the edges of the picture. Raise the edge margin until you can see all four corner brackets of the frame; at 0% Couch uses the whole screen.")
        }

        // The two values, picked with up and down.
        Repeater {
            model: !root.shown ? [] : [
                { label: qsTr("Interface size"), value: qsTr("%1%").arg(backend.uiScale), fill: (backend.uiScale - 80) / 50 },
                { label: qsTr("Edge margin"), value: qsTr("%1%").arg(backend.overscan), fill: backend.overscan / 5 }
            ]
            // Rows like the panel's: a level bar and the value, the picked
            // one filled and ringed.
            delegate: Rectangle {
                width: parent.width
                height: root.unit * 6.3
                radius: theme.radius
                readonly property bool picked: index === root.current
                color: picked ? theme.surfaceStrong : "transparent"
                FocusRing { shown: parent.picked; gapColor: theme.panel }
                Label {
                    anchors { left: parent.left; leftMargin: root.unit * 1.8; verticalCenter: parent.verticalCenter }
                    text: modelData.label
                    color: theme.foreground
                    font.pixelSize: Math.round(root.unit * 2.3)
                    font.weight: parent.picked ? Font.Bold : Font.Medium
                }
                Rectangle {
                    anchors { right: valueLabel.left; rightMargin: root.unit * 1.6; verticalCenter: parent.verticalCenter }
                    width: root.unit * 16.7
                    height: root.unit * 0.8
                    radius: theme.radius > 0 ? height / 2 : 0
                    color: theme.surface
                    Rectangle {
                        width: parent.width * Math.max(0, Math.min(1, modelData.fill))
                        height: parent.height
                        radius: parent.radius
                        color: theme.accent
                    }
                }
                Label {
                    id: valueLabel
                    anchors { right: parent.right; rightMargin: root.unit * 1.8; verticalCenter: parent.verticalCenter }
                    text: parent.picked ? "‹  " + modelData.value + "  ›" : modelData.value
                    color: parent.picked ? theme.foreground : theme.textMuted
                    font.pixelSize: Math.round(root.unit * 2.1)
                    font.weight: Font.Bold
                }
                // For the mouse: a click on ‹ or › (the left or right half of
                // the value) changes it; the wheel over a row does too.
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: (mouse) => {
                        root.usingPad = false
                        root.current = index
                        const middle = valueLabel.x + valueLabel.width / 2
                        if (mouse.x >= valueLabel.x - root.unit * 2)
                            root.change(mouse.x < middle ? -1 : 1)
                    }
                    onWheel: (wheel) => {
                        root.current = index
                        if (wheel.angleDelta.y !== 0) root.change(wheel.angleDelta.y > 0 ? 1 : -1)
                    }
                }
            }
        }

        // A sample of the home at the chosen size: tiles as big as the row
        // in use, with their names under them.
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: root.unit * 2.5
            Repeater {
                model: !root.shown ? [] : [
                    { name: qsTr("Films"), icon: "film", color: "#7a1f2b" },
                    { name: qsTr("Music"), icon: "music", color: "#1f5a7a" },
                    { name: qsTr("Games"), icon: "gamepad", color: "#3b4cc0" },
                    { name: qsTr("Files"), icon: "folder", color: "#5a6b2a" }
                ]
                delegate: Column {
                    spacing: root.unit
                    Rectangle {
                        width: root.unit * 20.7; height: root.unit * 12.2
                        radius: theme.radius
                        color: theme.surface
                        FocusRing { shown: index === 0; gapColor: theme.panel }
                        Glyph {
                            anchors.centerIn: parent
                            name: modelData.icon
                            size: root.unit * 5
                            color: index === 0 ? theme.foreground : theme.textMuted
                        }
                    }
                    Label {
                        width: root.unit * 20.7
                        horizontalAlignment: Text.AlignHCenter
                        text: modelData.name
                        color: theme.foreground
                        font.pixelSize: Math.round(root.unit * 2.4)
                    }
                }
            }
        }

        KeyHints {
            anchors.horizontalCenter: parent.horizontalCenter
            unit: root.unit
            hints: [{ key: "↕", label: qsTr("Choose") }, { key: "↔", label: qsTr("Change") },
                    ...(root.usingPad ? [{ key: "X", label: qsTr("Reset"), action: () => root.handle(Gamepad.X) }] : []),
                    { key: root.usingPad ? "A" : "OK", label: qsTr("Done"), action: () => root.close() }]
        }
    }

    ModalShield {}
}
