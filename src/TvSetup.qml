import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import Couch

// Setting up a smart TV over the home network, from the sofa: the TVs found
// on the network (or an address typed in, after picking the brand), then
// the pairing, accepted on the TV or with the code it shows.
Item {
    id: root
    anchors.fill: parent
    visible: shown
    property bool shown: false
    property bool usingPad: true
    property string view: "list" // list, brand, address, pairing
    property string brand: ""
    property int current: 0
    readonly property real unit: height / 100 * backend.uiScale / 100
    readonly property bool typing: view === "address" || (view === "pairing" && tv.needsCode)
    onTypingChanged: keyboard.byHand = false

    readonly property var brandNames: ({ samsung: "Samsung (Tizen)", lg: "LG (webOS)", androidtv: "Google TV / Android TV", roku: "Roku TV" })

    readonly property var listRows: {
        const rows = tv.discovered.map((found) => ({ kind: "found", label: found.name, brand: found.brand, host: found.host }))
        rows.push({ kind: "search", label: tv.discovering ? qsTr("Searching…") : qsTr("Search again") })
        rows.push({ kind: "manual", label: qsTr("Type the TV's address") })
        return rows
    }
    readonly property var brandRows: tvBrands.map((id) => ({ kind: "brand", label: brandNames[id], brand: id }))
    readonly property var tvBrands: ["samsung", "lg", "androidtv", "roku"]
    readonly property var rows: view === "list" ? listRows : view === "brand" ? brandRows : []
    onRowsChanged: current = Math.max(0, Math.min(current, rows.length - 1))

    function open() {
        view = "list"
        current = 0
        shown = true
        tv.discover()
    }
    function close() {
        if (tv.pairing)
            tv.cancelPairing()
        field.focus = false
        Qt.callLater(hide)
    }
    // Hidden once the press that closes it has been handled everywhere:
    // the home reads the same controller press after this screen, and
    // would otherwise open the tile under it.
    function hide() { shown = false }

    function activate() {
        const row = rows[current]
        if (!row) return
        if (row.kind === "found") pair(row.brand, row.host)
        else if (row.kind === "search") tv.discover()
        else if (row.kind === "manual") { view = "brand"; current = 0 }
        else if (row.kind === "brand") {
            brand = row.brand
            view = "address"
            field.text = ""
            field.forceActiveFocus()
        }
    }
    // The TV being paired, so Try again pairs the same one instead of
    // starting over from the search.
    property string host: ""
    function pair(brandId, host) {
        brand = brandId
        root.host = host
        view = "pairing"
        field.text = ""
        tv.choose(brandId, host)
    }
    function submitText() {
        const text = field.text.trim()
        if (text === "") return
        if (view === "address") pair(brand, text)
        else tv.submitCode(text)
        field.text = ""
    }
    function back() {
        if (view === "brand") { view = "list"; current = 0 }
        else if (view === "address") { view = "brand"; current = 0 }
        else close()
    }

    // Paired: a moment to read it, then back to Settings.
    Connections {
        target: tv
        function onPairingChanged() {
            if (root.shown && root.view === "pairing" && !tv.pairing && tv.pairingError === "")
                pairedClose.restart()
            if (root.typing)
                field.forceActiveFocus()
        }
    }
    Timer { id: pairedClose; interval: 1800; onTriggered: root.close() }

    function handle(button) {
        if (typing) {
            if (keyboard.byHand) keyboard.byHand = false
            else keyboard.handle(button)
            return
        }
        switch (button) {
        case Gamepad.Up: current = (current + rows.length - 1) % Math.max(1, rows.length); break
        case Gamepad.Down: current = (current + 1) % Math.max(1, rows.length); break
        case Gamepad.Accept:
            if (view === "pairing" && !tv.pairing) { tv.pairingError === "" ? close() : pair(brand, host) }
            else activate()
            break
        case Gamepad.Back: case Gamepad.Home: back(); break
        }
    }

    Connections {
        target: gamepad
        enabled: root.shown
        function onPressed(button) { root.usingPad = true; if (root.Window.active) root.handle(button) }
        function onReturnRequested() { if (root.Window.active) root.close() }
    }
    Shortcut { enabled: root.shown && !root.typing; sequence: "Up"; onActivated: { root.usingPad = false; root.handle(Gamepad.Up) } }
    Shortcut { enabled: root.shown && !root.typing; sequence: "Down"; onActivated: { root.usingPad = false; root.handle(Gamepad.Down) } }
    Shortcut { enabled: root.shown && !root.typing; sequences: ["Return", "Enter", "Select"]; onActivated: { root.usingPad = false; root.handle(Gamepad.Accept) } }
    Shortcut { enabled: root.shown; sequences: ["Escape"]; onActivated: { root.usingPad = false; root.back() } }
    Shortcut { enabled: root.shown && !root.typing; sequences: ["Backspace", "Back"]; onActivated: { root.usingPad = false; root.back() } }

    Rectangle { anchors.fill: parent; color: theme.scrim }

    PanelSurface {
        id: card
        anchors.horizontalCenter: parent.horizontalCenter
        y: root.typing ? root.unit * 6 : (parent.height - height) / 2
        width: Math.min(parent.width - root.unit * 8, root.unit * 100)
        height: body.implicitHeight + root.unit * 10

        Column {
            id: body
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: root.unit * 5 }
            spacing: root.unit * 2

            // The steps, in the pill: search, pair, done.
            SectionPill {
                unit: root.unit
                mode: "steps"
                compact: false
                items: [{ label: qsTr("Search") }, { label: qsTr("Pair") }, { label: qsTr("Done") }]
                current: root.view !== "pairing" ? 0 : tv.pairing || tv.pairingError !== "" ? 1 : 2
            }
            Label {
                width: parent.width
                text: root.view === "pairing" ? (root.brandNames[root.brand] || qsTr("TV"))
                    : qsTr("Set up the TV")
                color: theme.foreground
                font.pixelSize: Math.round(root.unit * 4.2)
                font.weight: Font.Bold
            }
            Label {
                width: parent.width
                wrapMode: Text.WordWrap
                color: tv.pairingError !== "" && root.view === "pairing" ? theme.urgent : theme.textMuted
                font.pixelSize: Math.round(root.unit * 2.3)
                text: {
                    if (root.view === "list")
                        return qsTr("Turn the TV on and connect it to the same network as this computer. Couch looks for Samsung, LG, Google TV and Roku TVs.")
                    if (root.view === "brand")
                        return qsTr("What kind of TV is it?")
                    if (root.view === "address")
                        return qsTr("The TV's IP address, shown in its network settings (for example 192.168.1.20).")
                    if (tv.pairingError !== "")
                        return tv.pairingError
                    if (!tv.pairing)
                        return qsTr("Paired. Couch can now control this TV.")
                    return tv.pairingMessage
                }
            }

            // Built only while the setup shows.
            Repeater {
                model: root.shown ? root.rows : []
                delegate: Rectangle {
                    width: body.width
                    height: root.unit * 6.3
                    radius: theme.radius
                    readonly property bool picked: index === root.current
                    color: picked ? theme.surfaceStrong : "transparent"
                    FocusRing { shown: parent.picked; gapColor: theme.panel }
                    Glyph {
                        id: rowGlyph
                        anchors { left: parent.left; leftMargin: root.unit * 1.6; verticalCenter: parent.verticalCenter }
                        size: root.unit * 2.8
                        name: modelData.kind === "found" ? "tv" : modelData.kind === "search" ? "search"
                            : modelData.kind === "manual" ? "keyboard" : "tv"
                        color: parent.picked ? theme.foreground : theme.textMuted
                    }
                    Label {
                        anchors { left: rowGlyph.right; right: parent.right; leftMargin: root.unit * 1.6; rightMargin: root.unit * 2; verticalCenter: parent.verticalCenter }
                        text: modelData.label + (modelData.kind === "found" ? "  ·  " + modelData.host : "")
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: theme.foreground
                        font.pixelSize: Math.round(root.unit * 2.3)
                        font.weight: parent.picked ? Font.Bold : Font.Medium
                    }
                    MouseArea { anchors.fill: parent; onClicked: { root.current = index; root.activate() } }
                }
            }

            CouchTextField {
                id: field
                visible: root.typing
                width: parent.width
                font.pixelSize: Math.round(root.unit * 2.8)
                placeholderText: root.view === "address" ? "192.168.1.20" : qsTr("Code shown on the TV")
                inputMethodHints: Qt.ImhNoPredictiveText
                onAccepted: root.submitText()
                onKeyboardWanted: keyboard.byHand = false
            }

            BusyIndicator {
                visible: root.view === "pairing" && tv.pairing && !tv.needsCode
                running: visible
                width: root.unit * 6; height: width
                Material.accent: theme.accent
            }

            KeyHints {
                visible: !root.typing
                unit: root.unit
                // On the pairing screen the hints are its buttons, for the mouse too.
                hints: {
                    const result = root.view === "pairing" && !tv.pairing
                    const accept = { key: root.usingPad ? "A" : "OK",
                                     label: result ? (tv.pairingError ? qsTr("Try again") : qsTr("Done")) : qsTr("Choose") }
                    if (result) accept.action = () => root.handle(Gamepad.Accept)
                    return [accept, { key: root.usingPad ? "B" : theme.glyph("back"), label: tv.pairing ? qsTr("Cancel") : qsTr("Back"), action: () => root.back() }]
                }
            }
        }
    }

    OnScreenKeyboard {
        id: keyboard
        property bool byHand: false
        visible: root.typing && !byHand
        onTypedByHand: byHand = true
        anchors { bottom: parent.bottom; left: parent.left; right: parent.right; margins: root.unit * 2 }
        height: implicitHeight
        unit: root.unit
        field: field
        symbols: root.view === "address"
        suggest: root.view === "address" ? "local" : ""
        onDone: root.submitText()
        onDismissed: root.back()
    }

    ModalShield {}
}
