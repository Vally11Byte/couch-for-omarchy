import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Couch

// Every control Couch has, in sections a user can page through with left
// and right: moving around, inside an app, mouse mode, and voice. Each row
// gives the controller button and the keyboard key; the keys that are the
// user's own (the return combo, the close-window shortcut) are read from
// their settings, so the help never names a key that does something else.
// Used by the home's help and by the panel over an app.
Item {
    id: root
    property real unit: 10
    property int section: 0
    // Start on the section that matters where the help was opened.
    property string startSection: ""

    function ms(value) { return theme.motion ? value : 0 }

    readonly property string combo: backend.returnCombo
    readonly property string closeKey: backend.closeShortcut || qsTr("Close-window shortcut")

    readonly property var sections: [
        { id: "move", title: qsTr("Moving around"), rows: [
            ["D-pad / stick", "← ↑ → ↓", qsTr("Move")],
            ["A", qsTr("OK, or Enter"), qsTr("Open")],
            ["B", qsTr("Back, or Backspace"), qsTr("Back")],
            ["X", "X", qsTr("Add to the row; close an app in progress; drop from Continue watching")],
            [qsTr("Y, or hold A"), qsTr("Hold OK, or E"), qsTr("Move, recolor, or remove a tile")],
            ["LB / RB", "1–9", qsTr("Jump between sections")],
            [qsTr("↑ from the first row"), "", qsTr("The quick panel button, at the top right")],
            [qsTr("↑ from the first row") + ", ←", "/", qsTr("Search")],
            ["Start", "?", qsTr("This help")],
            [qsTr("Hold %1").arg(combo), qsTr("Home, or Esc"), qsTr("Quick panel: sound, Wi-Fi, Bluetooth, settings, power")],
            ["", "D", qsTr("Go to the desktop")],
            ["", closeKey, qsTr("Quit Couch")]
        ] },
        { id: "app", title: qsTr("Inside an app"), rows: [
            [qsTr("Hold %1").arg(combo), backend.remoteKeyBound ? qsTr("Home key") : qsTr("See Settings"),
             qsTr("Panel over the app; again, back to the home")],
            ["L3", "", qsTr("On-screen keyboard")],
            [qsTr("Select (short press)"), "", qsTr("Mouse mode on or off")],
            ["B", "", qsTr("Hide the keyboard")],
            ["D-pad, A, B", qsTr("Arrows, OK, Back"), qsTr("In a TV app: control the TV. Home returns to the PC")],
            ["LB / RB", "", qsTr("In a TV app: change channel")],
            ["X / Y", "", qsTr("Space / delete, on the keyboard")],
            ["", closeKey, qsTr("Close the app and go back to the home")]
        ] },
        { id: "pointer", title: qsTr("With a mouse"), rows: [
            ["", "", qsTr("Click: open. Right click: the tile's options (move, color, remove)")],
            ["", "", qsTr("Wheel: change row. Shift + wheel: move along the row")],
            ["", "", qsTr("Press and hold a tile, then drag it along its row to move it")],
            ["", "", qsTr("The hints at the bottom are buttons: Quick panel, Help, Back…")],
            ["", "", qsTr("The mouse's back button goes back")]
        ] },
        { id: "mouse", title: qsTr("Mouse mode"), rows: [
            [qsTr("Left stick"), "", qsTr("Move the pointer")],
            [qsTr("Right stick"), "", qsTr("Scroll")],
            ["A", "", qsTr("Click (hold to drag)")],
            ["X", "", qsTr("Right click")],
            ["B", "", qsTr("Back in the browser")],
            ["D-pad", "", qsTr("Arrow keys")]
        ] },
        { id: "voice", title: qsTr("Voice"), rows: voice.ready ? [
            [qsTr("Hold R3"), qsTr("Hold V on the home"), qsTr("Speak, then let go")],
            ["", qsTr("Remote's microphone key"), qsTr("Press, speak, and pause: it stops by itself")],
            ["", "", qsTr("“Open Netflix”, “Play Cyberpunk”")],
            ["", "", qsTr("“Search cats on YouTube”")],
            ["", "", qsTr("“Volume 30”, “Louder”, “Mute”")],
            ["", "", qsTr("“Pause”, “Play”, “Close”")],
            ["", "", qsTr("“Home”, “Desktop”")],
            ["", "", qsTr("“Shut down”, “Restart”, “Sleep”: say “yes” or press A to confirm")],
            ["", "", qsTr("“Help”: this page")],
            ["", "", qsTr("Anything else you say goes to the AI model, if you added one: ask, chat, say “let's play a game”, or have it open a screen or change a setting")],
            [qsTr("Hold R3"), qsTr("Remote's microphone key"), qsTr("With the on-screen keyboard showing: dictate into the field")]
        ] : [
            ["", "", qsTr("Voice isn't set up: Quick panel > Settings > Voice")]
        ] }
    ]

    onStartSectionChanged: {
        const at = sections.findIndex((entry) => entry.id === startSection)
        if (at >= 0)
            section = at
    }

    // Left and right change section; up and down scroll a long one.
    function handle(button) {
        if (button === Gamepad.Left || button === Gamepad.L1) section = (section + sections.length - 1) % sections.length
        else if (button === Gamepad.Right || button === Gamepad.R1) section = (section + 1) % sections.length
        else if (button === Gamepad.Down) flick.contentY = Math.min(Math.max(0, flick.contentHeight - flick.height), flick.contentY + root.unit * 6)
        else if (button === Gamepad.Up) flick.contentY = Math.max(0, flick.contentY - root.unit * 6)
        else return false
        return true
    }
    onSectionChanged: flick.contentY = 0

    implicitWidth: root.unit * 110
    implicitHeight: tabs.height + root.unit * 2 + Math.min(grid.implicitHeight, root.unit * 52)

    // The sections, as tabs in the pill.
    SectionPill {
        id: tabs
        unit: root.unit
        mode: "tabs"
        compact: false
        items: root.visible ? root.sections.map(entry => ({ label: entry.title })) : []
        current: root.section
        onPicked: (index) => root.section = index
    }

    Flickable {
        id: flick
        anchors { top: tabs.bottom; topMargin: root.unit * 2; left: parent.left; right: parent.right; bottom: parent.bottom }
        contentHeight: grid.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        Behavior on contentY { NumberAnimation { duration: root.ms(160); easing.type: Easing.OutCubic } }

        GridLayout {
            id: grid
            width: flick.width
            columns: 3
            columnSpacing: root.unit * 4
            rowSpacing: root.unit * 1.4

            // One cell per label, row by row: controller, keyboard, what.
            Repeater {
                model: {
                    if (!root.visible)
                        return []
                    const cells = []
                    // A section with no buttons or keys (the mouse) has no
                    // column headings either.
                    const body = root.sections[root.section].rows
                    const keyed = body.some((row) => row[0] !== "" || row[1] !== "")
                    const rows = keyed ? [[qsTr("Controller"), qsTr("Remote or keyboard"), ""]].concat(body) : body
                    rows.forEach((row, r) => row.forEach((text, column) => cells.push({ text: text, column: column, heading: keyed && r === 0 })))
                    return cells
                }
                delegate: Label {
                    required property var modelData
                    Layout.fillWidth: modelData.column === 2
                    Layout.maximumWidth: modelData.column === 2 ? -1 : root.unit * 30
                    wrapMode: modelData.column === 2 ? Text.Wrap : Text.NoWrap
                    textFormat: Text.PlainText
                    text: modelData.text
                    color: modelData.heading ? theme.textFaint : modelData.column === 2 ? theme.textMuted : theme.foreground
                    font.pixelSize: Math.round(root.unit * (modelData.heading ? 1.9 : 2.3))
                    font.weight: modelData.column === 2 || modelData.heading ? Font.Normal : Font.DemiBold
                }
            }
        }
    }
}
