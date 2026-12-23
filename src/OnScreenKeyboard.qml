import QtQuick
import QtQuick.Controls
import Couch

Rectangle {
    id: root
    required property real unit
    property TextField field: null
    property bool forApp: false
    // Whether the keys are built. An item inside a hidden window still
    // counts as visible, so the keyboard over apps sets this from its window.
    property bool live: visible
    property bool password: false
    property bool passwordVisible: false
    signal togglePassword()
    property bool symbols: false
    property bool capitals: false
    // A row of things typed often, over the keys, for what the field wants:
    // "address" (a server's), "web" (a site's), "local" (a device at home), or
    // "app" (another app's field, which Couch cannot see). They follow what is
    // there already: after http:// comes this network's address, then a port.
    property string suggest: ""
    property string lan: ""
    readonly property var suggestions: live && suggest !== ""
        ? typer.suggestions(suggest, field ? field.text : "", lan, Qt.locale().name.split("_")[1] || "") : []
    onSuggestionsChanged: if (row < 0) { if (suggestions.length) column = Math.min(column, suggestions.length - 1); else row = 0 }
    // The row picked; the suggestions are -1, over the first row of keys.
    property int row: 0
    function keysOf(index) { return index < 0 ? suggestions : rows[index] }
    property int column: 0
    signal done()
    signal dismissed()
    // A letter came from a real keyboard: these keys are not needed.
    signal typedByHand()
    Binding { target: root.field; property: "screenKeyboard"; value: root; when: root.visible && root.field !== null }
    readonly property var navigation: ({
        [Qt.Key_Up]: Gamepad.Up, [Qt.Key_Down]: Gamepad.Down, [Qt.Key_Left]: Gamepad.Left, [Qt.Key_Right]: Gamepad.Right,
        [Qt.Key_Return]: Gamepad.Accept, [Qt.Key_Enter]: Gamepad.Accept, [Qt.Key_Select]: Gamepad.Accept,
        [Qt.Key_Back]: Gamepad.Back
    })
    Keys.onPressed: (event) => {
        const button = navigation[event.key]
        if (button !== undefined && !(event.modifiers & ~Qt.KeypadModifier)) {
            event.accepted = true
            // A held OK repeats only where that is what holding means.
            if (button !== Gamepad.Accept || !event.isAutoRepeat || onDelete)
                handle(button)
        } else if (event.key === Qt.Key_Backspace || (event.text.length && event.text >= " ")) {
            typedByHand() // and the field takes the letter as usual
        }
    }
    // Frosted more than the panels: it sits over moving pictures, and a
    // film showing through makes the letters hard to read. Hyprland's blur
    // is the same for every surface, so the glass is thickened instead.
    color: Qt.rgba(theme.panel.r, theme.panel.g, theme.panel.b, Math.max(theme.panel.a, 0.94))
    radius: theme.radius
    border.width: theme.borderWidth
    border.color: theme.panelBorder
    // Worked out from the rows rather than read from the keys, so the
    // height is right even while the keys are not built (see below).
    implicitHeight: rows.length * unit * 5.8 + (rows.length - 1) * keys.spacing + unit * 4
                    + (suggest !== "" ? unit * 4.8 + keys.spacing : 0)
                    + unit * 5

    readonly property var rows: {
        const letters = ["qwertyuiop", "asdfghjkl", "zxcvbnm"].map(
            (line) => (capitals ? line.toUpperCase() : line).split(""))
        const lines = symbols ? [
            "1234567890".split(""),
            "@./:-_?!&=".split(""),
            "+#%*()'\",;".split(""),
            [...(capitals ? "ÀÈÉÌÒÙ" : "àèéìòù"), ".com"]
        ] : ["1234567890".split(""), ...letters]
        const actions = [
            { label: symbols ? "ABC" : "123", action: "page" },
            { label: "⇧", action: "shift" },
            { label: qsTr("Space"), action: "space" },
            { label: "⌫", action: "back" }
        ]
        if (forApp)
            actions.push({ label: qsTr("Tab"), action: "tab" },
                         { label: "Esc", action: "escape" })
        if (password)
            actions.push({ label: passwordVisible ? qsTr("Hide password") : qsTr("Show password"), action: "password" })
        actions.push({ label: forApp ? qsTr("Enter") : qsTr("Done"), action: "done" },
                     { label: qsTr("Hide"), action: "hide" })
        return [...lines, actions]
    }

    // While the keys show, holding to speak types into this keyboard's
    // field. Claimed and given back with the keys, never left behind. A
    // keyboard inside Couch counts only while Couch is in front: its window
    // stays "visible" behind an app, where R3 must give commands again.
    readonly property bool dictationTarget: live && (forApp || Window.active)
    property bool claimed: false
    function claim(on) {
        if (on === claimed)
            return
        claimed = on
        voice.claimDictation(on)
    }
    onDictationTargetChanged: claim(dictationTarget)
    Component.onCompleted: claim(dictationTarget)
    Component.onDestruction: claim(false)

    Connections {
        target: voice
        enabled: root.dictationTarget
        function onDictated(text) { root.dictate(text) }
    }

    // Spoken words join what is already there with a space, the way they
    // would if typed.
    function dictate(text) {
        if (!text.length)
            return
        if (forApp) {
            typer.text(text)
            return
        }
        if (!field)
            return
        const start = field.selectionStart !== field.selectionEnd ? field.selectionStart : field.cursorPosition
        const before = start > 0 ? field.text.charAt(start - 1) : ""
        type((before.length && !/\s/.test(before) ? " " : "") + text)
    }

    onVisibleChanged: {
        deleting.stop()
        if (visible) {
            lan = backend.lanPrefix()
            symbols = false
            capitals = false
            row = 0
            column = 0
        }
    }

    function type(text) {
        if (forApp) {
            typer.text(text)
        } else if (field) {
            if (field.selectionStart !== field.selectionEnd)
                field.remove(field.selectionStart, field.selectionEnd)
            field.insert(field.cursorPosition, text)
        }
    }

    function backspace() {
        if (forApp) {
            typer.key("BackSpace")
        } else if (field) {
            if (field.selectionStart !== field.selectionEnd) {
                field.remove(field.selectionStart, field.selectionEnd)
            } else if (field.cursorPosition > 0) {
                const end = field.cursorPosition
                field.remove(adjacentPosition(end, -1), end)
            }
        }
    }

    // Held on a controller, or with the mouse, deleting goes on; a keyboard's
    // and a remote's keys repeat by themselves.
    readonly property bool onDelete: !!rows[row] && !!rows[row][column] && rows[row][column].action === "back"
    function keepDeleting() { deleting.interval = 450; deleting.restart() }
    Timer {
        id: deleting
        repeat: true
        onTriggered: { interval = 70; root.backspace() }
    }
    Connections {
        target: gamepad
        function onDeleteReleased() { deleting.stop() }
    }

    function cursor(step) {
        if (forApp) {
            typer.key(step < 0 ? "Left" : "Right")
        } else if (field) {
            const selected = field.selectionStart !== field.selectionEnd
            const position = selected ? (step < 0 ? field.selectionStart : field.selectionEnd)
                                      : adjacentPosition(field.cursorPosition, step)
            field.deselect()
            field.cursorPosition = position
        }
    }

    function adjacentPosition(position, step) {
        let next = Math.max(0, Math.min(field.length, position + step))
        // TextInput offsets are UTF-16, so skip the middle of a surrogate pair.
        const before = field.text.charCodeAt(next - 1)
        const after = field.text.charCodeAt(next)
        if (before >= 0xd800 && before <= 0xdbff && after >= 0xdc00 && after <= 0xdfff)
            next += step
        return next
    }

    function changePage() {
        symbols = !symbols
        column = Math.min(column, keysOf(row).length - 1)
    }

    function activate(key) {
        if (typeof key === "string") {
            type(key)
            return
        }
        switch (key.action) {
        case "page": changePage(); break
        case "shift": capitals = !capitals; break
        case "space": type(" "); break
        case "back": backspace(); break
        case "tab": typer.key("Tab"); break
        case "escape": typer.key("Escape"); break
        case "done": if (forApp) typer.key("Return"); else done(); break
        case "hide": dismissed(); break
        case "password": togglePassword(); break
        }
    }

    function handle(button) {
        deleting.stop()
        if (gamepad.inUse && (button === Gamepad.Y || (button === Gamepad.Accept && onDelete)))
            keepDeleting()
        switch (button) {
        case Gamepad.Up: row = Math.max(suggestions.length ? -1 : 0, row - 1); break
        case Gamepad.Down: row = Math.min(rows.length - 1, row + 1); break
        case Gamepad.Left: column = Math.max(0, column - 1); break
        case Gamepad.Right: column = Math.min(keysOf(row).length - 1, column + 1); break
        case Gamepad.Accept: activate(keysOf(row)[column]); break
        // X types a space, Y deletes, B hides the keys.
        case Gamepad.Back: dismissed(); break
        case Gamepad.X: type(" "); break
        case Gamepad.Y: backspace(); break
        case Gamepad.Menu: if (forApp) typer.key("Return"); else done(); break
        case Gamepad.L1: cursor(-1); break
        case Gamepad.R1: cursor(1); break
        case Gamepad.Home: dismissed(); break
        }
        column = Math.max(0, Math.min(column, keysOf(row).length - 1))
    }

    Column {
        id: keys
        anchors { top: parent.top; topMargin: root.unit * 2; horizontalCenter: parent.horizontalCenter }
        width: Math.min(parent.width - root.unit * 4, root.unit * 111)
        spacing: root.unit * 0.65

        Item {
            visible: root.suggest !== ""
            width: parent.width
            height: root.unit * 4.8
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                height: parent.height
                spacing: keys.spacing
                Repeater {
                    model: root.suggestions
                    delegate: Rectangle {
                        id: chip
                        required property int index
                        required property string modelData
                        readonly property bool selected: root.row < 0 && index === root.column
                        width: chipText.implicitWidth + root.unit * 3
                        height: root.unit * 4.8
                        radius: theme.radius
                        color: selected ? theme.surfaceStrong : "transparent"
                        border.width: theme.borderWidth
                        border.color: theme.panelBorder
                        FocusRing { shown: chip.selected; gapColor: theme.panel }
                        Label {
                            id: chipText
                            anchors.centerIn: parent
                            text: chip.modelData
                            textFormat: Text.PlainText
                            color: theme.accent
                            font.weight: chip.selected ? Font.Bold : Font.Normal
                            font.pixelSize: root.unit * 2
                        }
                        TapHandler { onTapped: { root.row = -1; root.column = chip.index; root.activate(chip.modelData) } }
                    }
                }
            }
        }

        // The keys exist only while the keyboard shows: Couch has several
        // keyboards (one per text sheet), and keeping all of their keys
        // built while hidden costs memory for nothing.
        Repeater {
            model: root.live ? root.rows : []
            delegate: Row {
                id: keyRow
                required property int index
                required property var modelData
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: keys.spacing

                Repeater {
                    model: keyRow.modelData
                    delegate: Rectangle {
                        required property int index
                        required property var modelData
                        readonly property bool selected: keyRow.index === root.row && index === root.column
                        readonly property bool wide: typeof modelData !== "string" && modelData.action === "password"
                        // Done (or Enter) is the key that finishes: in the accent.
                        readonly property bool primary: typeof modelData !== "string" && modelData.action === "done"
                        width: (keys.width - keys.spacing * 9) / 10 * (wide ? 2.5 : keyRow.index === 4 ? 1.2 : 1)
                        height: root.unit * 5.8
                        radius: theme.radius
                        color: primary ? theme.accent : selected ? theme.surfaceStrong : theme.surface
                        FocusRing { shown: parent.selected; gapColor: theme.panel }

                        Label {
                            anchors.centerIn: parent
                            text: typeof parent.modelData === "string" ? parent.modelData : parent.modelData.label
                            color: parent.primary ? theme.accentForeground : theme.foreground
                            font.weight: parent.selected ? Font.Bold : Font.Normal
                            font.pixelSize: root.unit * 2.2
                        }

                        TapHandler {
                            onTapped: {
                                root.row = keyRow.index
                                root.column = index
                                root.activate(modelData)
                            }
                            onLongPressed: if (modelData.action === "back") root.keepDeleting()
                            onPressedChanged: if (!pressed) deleting.stop()
                        }
                    }
                }
            }
        }
    }

    // What the buttons do on the keys, for the device in hand.
    KeyHints {
        id: legend
        anchors { top: keys.bottom; topMargin: root.unit * 1.4; horizontalCenter: parent.horizontalCenter }
        width: Math.min(implicitWidth, root.width - root.unit * 4)
        unit: root.unit
        hints: {
            const list = []
            if (gamepad.inUse)
                list.push({ key: "X", label: qsTr("Space") }, { key: "Y", label: qsTr("Delete") },
                          { key: "L1 R1", label: qsTr("Move the cursor") },
                          { key: "Start", label: root.forApp ? qsTr("Enter") : qsTr("Done") },
                          { key: "B", label: qsTr("Hide") })
            else
                list.push({ key: "OK", label: qsTr("Press") }, { key: theme.glyph("back"), label: qsTr("Hide") })
            if (voice.ready)
                list.push(gamepad.inUse ? { key: "R3", label: qsTr("Hold to dictate") }
                                        : { key: theme.glyph("mic"), label: qsTr("Press to dictate") })
            return list
        }
    }
}
