import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import Couch

// One search for everything the home can open: the films and series of
// Jellyfin and Kodi (their whole libraries, not only what the home shows),
// games, and apps. Results come while typing, above the on-screen keyboard;
// Done goes down to them, and up from the first row comes back to the field.
Rectangle {
    id: root
    property real unit: 10
    property bool shown: false
    property bool keysWanted: false
    property int current: 0
    property var keyNames: ({ accept: "A", back: "B" })
    readonly property bool typing: field.activeFocus
    // Genres to pick instead of typing: all of them at first, then those the
    // letters typed begin; with one picked, all again, to go from one to another.
    property bool pickingGenre: false
    property int genre: 0
    readonly property bool genreShown: watching.genres.some(name => plain(name) === query)
    readonly property var genres: !shown ? [] : watching.genres.filter(name => genreShown || plain(name).startsWith(query))
    onGenresChanged: {
        genre = Math.max(0, Math.min(genre, genres.length - 1))
        if (!genres.length) pickingGenre = false
    }
    readonly property bool keyboardShown: keyboard.visible
    signal chosen(var item, var card)

    // Accents and capitals do not count: "citta" finds "Città".
    function plain(text) { return String(text || "").normalize("NFD").replace(/[\u0300-\u036f]/g, "").toLowerCase() }
    readonly property string query: plain(field.text).trim()
    readonly property var items: {
        if (!shown)
            return []
        // Before a word is typed, the newest there is.
        if (query === "")
            return watching.films.concat(watching.series)
        const here = backend.tiles.filter(tile => tile.action !== "files")
            .concat(backend.games.map((game, i) => ({ kind: "steam", gameIndex: i, name: game.name, art: game.art, color: theme.plainTile })))
            .filter(item => plain(item.name).includes(query))
        // The servers did their own matching: a film's original title counts.
        const all = watching.found.concat(here)
        const starts = item => plain(item.name).startsWith(query)
        return all.filter(starts).concat(all.filter(item => !starts(item)))
    }
    onItemsChanged: current = Math.max(0, Math.min(current, items.length - 1))

    anchors.fill: parent
    color: theme.glassy ? Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.7) : theme.background
    function ms(value) { return theme.motion ? value : 0 }
    opacity: shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: root.ms(root.shown ? 180 : 120); easing.type: Easing.OutCubic } }

    // From a real keyboard the on-screen keys are not needed.
    function open(keys, words) {
        field.text = words || ""
        pickingGenre = false
        genre = 0
        current = 0
        shown = true
        if (words) { asking.restart(); leaveField() }
        else focusField(keys)
    }
    function close() {
        shown = false
        leaveField()
        asking.stop()
        watching.search("")
    }
    function dismissKeyboard() { keysWanted = false }
    function focusField(keys) {
        pickingGenre = false
        keysWanted = keys
        field.forceActiveFocus()
    }
    function leaveField() {
        keysWanted = false
        field.focus = false
        root.forceActiveFocus()
    }
    function toResults() { if (items.length) { leaveField(); pickingGenre = false } }
    function toGenres() { if (genres.length) { leaveField(); pickingGenre = true } else toResults() }
    function pickGenre(index) {
        const name = genres[index]
        field.text = name
        genre = Math.max(0, genres.indexOf(name))
        pickingGenre = false
        leaveField()
    }

    function choose(index) {
        const item = items[index]
        if (!item)
            return
        const slot = grid.itemAtIndex(index)
        chosen(item, slot ? slot.card : null)
        close()
    }

    function handle(button) {
        // Up from the first row of keys reaches the genres.
        if (keyboardShown && button === Gamepad.Up && keyboard.row === 0 && genres.length) { toGenres(); return }
        if (keyboardShown) { keyboard.handle(button); return }
        if (button === Gamepad.Back || button === Gamepad.Home) { close(); return }
        if (button === Gamepad.Options) { focusField(true); return }
        if (typing) {
            if (button === Gamepad.Down) toGenres()
            else if (button === Gamepad.Accept) keysWanted = true
            return
        }
        if (pickingGenre) {
            if (button === Gamepad.Left) genre = Math.max(0, genre - 1)
            else if (button === Gamepad.Right) genre = Math.min(genres.length - 1, genre + 1)
            else if (button === Gamepad.Up) focusField(true)
            else if (button === Gamepad.Down) toResults()
            else if (button === Gamepad.Accept) pickGenre(genre)
            return
        }
        switch (button) {
        case Gamepad.Left: current = Math.max(0, current - 1); break
        case Gamepad.Right: current = Math.min(items.length - 1, current + 1); break
        case Gamepad.Down: current = Math.min(items.length - 1, current + grid.columns); break
        case Gamepad.Up:
            if (current >= grid.columns) current -= grid.columns
            else if (genres.length) pickingGenre = true
            else focusField(false)
            break
        case Gamepad.Accept: choose(current); break
        }
    }

    // The servers are asked once the typing rests.
    Timer { id: asking; interval: 300; onTriggered: watching.search(field.text) }

    MouseArea { anchors.fill: parent }

    // Typing over the results goes on with the search.
    Keys.onPressed: (event) => {
        if (shown && !typing && event.text.length === 1 && event.text > " "
                && !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))) {
            focusField(false)
            field.insert(field.length, event.text)
            event.accepted = true
        }
    }

    Rectangle {
        id: bar
        anchors { top: parent.top; topMargin: root.unit * 4.8; horizontalCenter: parent.horizontalCenter }
        width: Math.min(root.unit * 90, parent.width - root.unit * 17.8)
        height: root.unit * 7
        radius: theme.radius > 0 ? height / 2 : 0
        color: theme.panel
        border.color: root.typing ? theme.accent : theme.panelBorder
        border.width: root.typing ? Math.max(2, Math.round(theme.borderWidth * 1.5)) : theme.borderWidth
        Glyph {
            id: glass
            anchors { left: parent.left; leftMargin: root.unit * 2.2; verticalCenter: parent.verticalCenter }
            name: "search"
            size: root.unit * 3
            color: root.typing ? theme.foreground : theme.textMuted
        }
        CouchTextField {
            id: field
            anchors { left: glass.right; leftMargin: root.unit; right: parent.right; rightMargin: root.unit * 2.4; verticalCenter: parent.verticalCenter }
            background: null
            font.pixelSize: Math.round(root.unit * 2.6)
            onKeyboardWanted: root.keysWanted = true
            onTextChanged: { root.current = 0; grid.positionViewAtBeginning(); if (root.shown) asking.restart() }
            Keys.onDownPressed: root.toGenres()
            Keys.onReturnPressed: root.toResults()
            Keys.onEnterPressed: root.toResults()
            Keys.onEscapePressed: { if (text !== "") text = ""; else root.close() }
            Label {
                anchors { left: parent.left; leftMargin: field.leftPadding; right: parent.right; verticalCenter: parent.verticalCenter }
                visible: field.text === ""
                text: qsTr("Search")
                color: theme.textFaint
                font.pixelSize: field.font.pixelSize
            }
        }
    }

    ListView {
        id: chips
        anchors { top: bar.bottom; topMargin: root.unit * 1.4; left: parent.left; right: parent.right }
        height: root.genres.length ? root.unit * 6.6 : 0
        visible: root.genres.length > 0
        orientation: ListView.Horizontal
        spacing: root.unit * 1.4
        leftMargin: root.unit * 8.9
        rightMargin: root.unit * 8.9
        interactive: false
        clip: true
        model: root.genres
        currentIndex: root.genre
        highlightMoveDuration: root.ms(140)
        highlightRangeMode: ListView.ApplyRange
        preferredHighlightBegin: leftMargin
        preferredHighlightEnd: width * 0.78
        delegate: Rectangle {
            required property int index
            required property string modelData
            readonly property bool selected: root.pickingGenre && index === root.genre
            y: root.unit * 0.9
            width: name.implicitWidth + root.unit * 4
            height: root.unit * 4.8
            radius: theme.radius > 0 ? height / 2 : 0
            color: selected ? theme.accent : theme.surface
            border.color: theme.accent
            border.width: !selected && root.plain(modelData) === root.query ? theme.borderWidth : 0
            FocusRing { shown: parent.selected; radius: parent.radius; gapColor: theme.background }
            Label {
                id: name
                anchors.centerIn: parent
                textFormat: Text.PlainText
                text: parent.modelData
                color: parent.selected ? theme.accentForeground : theme.foreground
                font.pixelSize: Math.round(root.unit * 2.2)
                font.weight: parent.selected ? Font.Bold : Font.Medium
            }
            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: root.pickGenre(parent.index) }
        }
    }

    Label {
        anchors { top: chips.bottom; topMargin: root.unit * 4; horizontalCenter: parent.horizontalCenter }
        visible: root.query !== "" && root.items.length === 0
        textFormat: Text.PlainText
        text: asking.running || watching.searching ? qsTr("Searching…") : qsTr("Nothing matches “%1”").arg(field.text)
        color: theme.textFaint
        font.pixelSize: Math.round(root.unit * 2.4)
    }

    // Everything stands upright here, like a cover, so films, games, and
    // apps line up in one grid.
    GridView {
        id: grid
        readonly property int columns: Math.max(1, Math.floor(width / cellWidth))
        anchors { top: chips.bottom; topMargin: root.unit * 1.2; bottom: keyboard.visible ? keyboard.top : hints.top; bottomMargin: root.unit
                  horizontalCenter: parent.horizontalCenter }
        width: Math.floor((parent.width - root.unit * 15) / cellWidth) * cellWidth
        cellWidth: root.unit * 20.5
        cellHeight: root.unit * 36.5
        topMargin: root.unit * 1.6
        clip: true
        interactive: false
        model: root.shown || root.visible ? root.items : []
        currentIndex: root.current
        highlightFollowsCurrentItem: false
        onCurrentIndexChanged: positionViewAtIndex(currentIndex, GridView.Contain)
        delegate: Item {
            required property int index
            required property var modelData
            property alias card: tile.card
            width: grid.cellWidth
            height: grid.cellHeight
            HomeTile {
                id: tile
                anchors.horizontalCenter: parent.horizontalCenter
                unit: root.unit
                portrait: true
                tile: parent.modelData
                selected: parent.index === root.current && !root.typing && !root.pickingGenre
                onClicked: root.choose(parent.index)
                onHovered: if (ApplicationWindow.window.pointerActive && !root.typing) { root.pickingGenre = false; root.current = parent.index }
            }
        }
    }

    HintBar {
        id: hints
        anchors { left: parent.left; bottom: parent.bottom; leftMargin: root.unit * 8.9; bottomMargin: root.unit * 4.1 }
        unit: root.unit
        visible: !root.keyboardShown
        hints: [
            ...(root.typing ? [{ key: "↓", label: qsTr("Content"), action: () => root.toResults() }]
                            : [{ key: root.keyNames.accept, label: qsTr("Open"), action: () => root.handle(Gamepad.Accept) },
                               { key: root.keyNames.accept === "A" ? "Y" : "↑", label: qsTr("Search"), action: () => root.focusField(true) }]),
            { key: root.keyNames.back, label: qsTr("Back"), action: () => root.close() }
        ]
    }

    OnScreenKeyboard {
        id: keyboard
        anchors { bottom: parent.bottom; left: parent.left; right: parent.right }
        height: implicitHeight
        unit: root.unit
        visible: root.shown && root.keysWanted
        field: field
        onDone: { root.keysWanted = false; root.toResults() }
        onDismissed: root.keysWanted = false
        onTypedByHand: root.keysWanted = false
    }
}
