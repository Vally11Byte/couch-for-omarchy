import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import Couch

// The first-run tour: one card per control, each waiting for the user to
// try it (a direction, B, the held return combo, L3, R3) before going on.
// A, or a remote's OK, goes on from any of them, so nobody is stuck on a
// button they do not have. The first card has Skip beside Start, and X skips
// from any card; it can be watched again from Settings.
Item {
    id: root
    anchors.fill: parent
    visible: shown
    property bool shown: false
    property int step: 0
    property bool done: false // the current step was just tried
    readonly property bool pad: gamepad.inUse
    readonly property real unit: height / 100 * backend.uiScale / 100

    // `wait` is what finishes a step: "accept", "move", "back", "combo",
    // "l3", "r3".
    readonly property var steps: [
        { wait: "accept", title: qsTr("Welcome to Couch"),
          text: pad ? qsTr("A short tour of the controls. Press A to go on.")
                    : qsTr("A short tour of the controls. Press OK on the remote, or Enter, to go on.") },
        { wait: "move", title: qsTr("Move around"),
          text: pad ? qsTr("The D-pad or the left stick moves between tiles and rows. Try it.")
                    : qsTr("The arrow keys move between tiles and rows. Try them.") },
        { wait: "back", title: qsTr("Open and go back"),
          text: pad ? qsTr("A opens the selected tile or menu item. B goes back. Press B.")
                    : qsTr("OK, or Enter, opens the selected tile or menu item. Back, or Backspace, goes back. Try it.") },
        { wait: "combo", title: qsTr("The panel"),
          text: pad ? qsTr("Hold %1 for a second. On Home it opens the quick panel. Inside an app it opens the panel over the app, and held again it brings you Home. Try it now.").arg(backend.returnCombo)
                    : qsTr("The remote's Home key, or Esc, opens the quick panel. Inside an app, Home opens the panel over the app. Try it.") },
        { wait: "l3", title: qsTr("Type from the sofa"),
          text: pad ? qsTr("Inside an app, press L3 (push the left stick in) for the on-screen keyboard. Press L3.")
                    : qsTr("Inside an app, the panel's Keyboard row opens the on-screen keyboard. In Couch it opens by itself where you type.") },
        { wait: "r3", title: qsTr("Speak a command"),
          text: (pad ? qsTr("Hold R3 (push the right stick in), say a command such as “open YouTube”, then let go. Try it.")
                     : qsTr("Press the remote's microphone key, or hold V on Home, and say a command such as “open YouTube”."))
                + (voice.ready ? "" : " " + qsTr("Voice needs setting up first, under Settings → Voice."))
 },
        { wait: "accept", title: qsTr("Help any time"),
          text: pad ? qsTr("Start shows every control. You can see this tour again from Settings. Press A to start.")
                    : qsTr("The quick panel lists all the controls under Settings, and has this tour again. Press OK to start.") }
    ]

    // The first card's two buttons, picked with left and right: a remote has
    // no key to spare for skipping.
    property bool skipping: false
    readonly property bool first: step === 0
    function open() { step = 0; done = false; skipping = false; shown = true }
    function accept() { if (first && skipping && !done) finish(); else tried("accept") }
    function arrow(button) {
        if (first && (button === Gamepad.Left || button === Gamepad.Right)) skipping = button === Gamepad.Right
        else tried("move")
    }
    function handle(button) {
        sounds.pressed(button)
        if (button === Gamepad.X) finish()
        else if (button === Gamepad.Accept) accept()
        else if (button === Gamepad.Back) tried("back")
        else if (button === Gamepad.L3) tried("l3")
        else if (button >= Gamepad.Up && button <= Gamepad.Right) arrow(button)
    }
    // The mouse has none of the buttons the steps wait for: Next counts
    // as trying the step.
    function next() {
        if (!shown || done) return
        tried("accept")
    }
    // Hidden once the press that closes it has been handled everywhere:
    // the home reads the same controller press after this screen, and
    // would otherwise open the tile under it.
    function hide() { shown = false }
    function finish() { Qt.callLater(hide); backend.tourDone = true }

    // The step is done: a moment of praise, then the next card.
    function tried(what) {
        if (!shown || done)
            return
        const wait = steps[step].wait
        if (what !== wait && what !== "accept")
            return
        if (step === steps.length - 1) { finish(); return }
        done = true
        advance.restart()
    }
    Timer { id: advance; interval: theme.motion ? 650 : 350; onTriggered: { root.done = false; root.step++ } }

    Connections {
        target: gamepad
        enabled: root.shown
        function onPressed(button) {
            if (root.Window.active) root.handle(button)
        }
        // Home only does what its own card asks: pressed twice by someone
        // trying it, it must not throw the rest away.
        function onReturnRequested() { if (root.Window.active) root.tried("combo") }
        function onButtonChanged(button, down) { if (button === Gamepad.R3 && !down) root.tried("r3") }
    }
    Shortcut { enabled: root.shown; sequence: "Left"; onActivated: root.arrow(Gamepad.Left) }
    Shortcut { enabled: root.shown; sequence: "Right"; onActivated: root.arrow(Gamepad.Right) }
    Shortcut { enabled: root.shown; sequences: ["Up", "Down"]; onActivated: root.tried("move") }
    Shortcut { enabled: root.shown; sequences: ["Backspace", "Back"]; onActivated: root.tried("back") }
    Shortcut { enabled: root.shown; sequence: "Escape"; onActivated: root.tried("combo") }
    Shortcut { enabled: root.shown; sequence: "Tab"; onActivated: root.finish() }
    Shortcut {
        enabled: root.shown
        sequences: ["Return", "Enter", "Select"]
        autoRepeat: false
        onActivated: root.accept()
    }

    Rectangle { anchors.fill: parent; color: theme.scrim }

    PanelSurface {
        id: card
        anchors.centerIn: parent
        width: Math.min(parent.width - root.unit * 8, root.unit * 110)
        height: body.implicitHeight + root.unit * 10

        Column {
            id: body
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: root.unit * 5 }
            spacing: root.unit * 3

            // Where the tour is: one segment per step, then "N of M".
            Row {
                width: parent.width
                spacing: root.unit
                Repeater {
                    model: root.steps.length
                    delegate: Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: (parent.width - stepCount.width - root.unit * (root.steps.length + 1)) / root.steps.length
                        height: root.unit * 0.8
                        radius: theme.radius > 0 ? height / 2 : 0
                        color: index < root.step || (index === root.step && root.done) ? theme.accent
                             : index === root.step ? theme.textMuted : theme.surfaceStrong
                    }
                }
                Label {
                    id: stepCount
                    leftPadding: root.unit
                    text: qsTr("%1 of %2").arg(root.step + 1).arg(root.steps.length)
                    color: theme.textFaint
                    font.pixelSize: Math.round(root.unit * 2.05)
                }
            }

            // The control to try, in a big circle: an outline until it is
            // tried, then filled in the accent.
            Row {
                spacing: root.unit * 2
                Rectangle {
                    width: root.unit * 9; height: width
                    radius: theme.radius > 0 ? width / 2 : 0
                    color: root.done ? theme.accent : "transparent"
                    border.color: root.done ? theme.accent : theme.foreground
                    border.width: Math.max(2, theme.borderWidth * 2)
                    Label {
                        anchors.centerIn: parent
                        text: {
                            const wait = root.steps[root.step].wait
                            if (!root.pad) return wait === "move" ? "✛" : wait === "back" ? "←" : wait === "combo" ? theme.glyph("home")
                                                : wait === "l3" ? theme.glyph("keyboard") : wait === "r3" ? theme.glyph("mic") : "OK"
                            return wait === "move" ? "✛" : wait === "back" ? "B" : wait === "combo" ? "⇄"
                                 : wait === "l3" ? "L3" : wait === "r3" ? "R3" : "A"
                        }
                        color: root.done ? theme.accentForeground : theme.foreground
                        font.pixelSize: Math.round(root.unit * 3.4)
                        font.weight: Font.ExtraBold
                    }
                }
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.done
                    text: theme.glyph("check") + " " + qsTr("done")
                    font.family: theme.fontFamily
                    color: theme.accent
                    font.pixelSize: Math.round(root.unit * 2.6)
                    font.weight: Font.Bold
                }
            }
            Label {
                width: parent.width
                text: root.done ? qsTr("Well done") : root.steps[root.step].title
                color: root.done ? theme.accent : theme.foreground
                font.pixelSize: Math.round(root.unit * 3.8)
                font.weight: Font.ExtraBold
                wrapMode: Text.WordWrap
            }
            Label {
                width: parent.width
                text: root.steps[root.step].text
                color: theme.textMuted
                font.pixelSize: Math.round(root.unit * 2.6)
                wrapMode: Text.WordWrap
                lineHeight: 1.15
                opacity: root.done ? 0.4 : 1
            }
            KeyHints {
                unit: root.unit
                hints: {
                    const list = [{ key: root.pad ? "A" : "OK", label: root.step === root.steps.length - 1 ? qsTr("Start") : qsTr("Next"), action: () => root.next() }]
                    if (root.first) list.unshift({ key: "← →", label: qsTr("Choose") })
                    if (root.pad) list.push({ key: "X", label: qsTr("Skip the tour"), action: () => root.finish() })
                    return list
                }
            }
            Row {
                spacing: root.unit * 2
                Repeater {
                    model: root.first ? [qsTr("Start"), qsTr("Skip the tour")] : [root.step === root.steps.length - 1 ? qsTr("Start") : qsTr("Next")]
                    delegate: Rectangle {
                        id: choice
                        required property string modelData
                        required property int index
                        width: choiceText.implicitWidth + root.unit * 4
                        height: root.unit * 5.6
                        radius: theme.radius
                        color: index === 0 ? theme.accent : theme.surface
                        FocusRing { shown: root.first && root.skipping === (choice.index === 1); gapColor: theme.panel }
                        Label {
                            id: choiceText
                            anchors.centerIn: parent
                            text: choice.modelData
                            color: choice.index === 0 ? theme.accentForeground : theme.foreground
                            font.pixelSize: Math.round(root.unit * 2.3)
                            font.weight: Font.Bold
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: { if (choice.index === 1) root.finish(); else root.next() }
                        }
                    }
                }
            }
        }
    }

    ModalShield {}
}
