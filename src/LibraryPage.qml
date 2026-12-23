import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import Couch

// Every film, or every series, of Jellyfin and Kodi together: the newest
// first or by name, all of them or one genre. L1 and R1 go from films to
// series and back.
Rectangle {
    id: root
    property real unit: 10
    property bool shown: false
    property bool covered: false // a film's page is over it
    property bool series: false
    property var keyNames: ({ accept: "A", back: "B" })
    property int current: 0
    property bool choosing: false
    property int chip: 0
    property string genre: ""
    property bool byName: false
    signal chosen(var item)

    readonly property var items: watching.library
    readonly property var chips: [{ label: byName ? qsTr("By name") : qsTr("Newest first") }]
        .concat(watching.libraryGenres.length ? [{ label: qsTr("All"), marked: genre === "" }] : [])
        .concat(watching.libraryGenres.map(name => ({ label: name, marked: name === genre })))
    // Covers already there stay as more come: only the new ones are added.
    onItemsChanged: {
        if (cells.count > items.length)
            cells.remove(items.length, cells.count - items.length)
        while (cells.count < items.length)
            cells.append({ at: cells.count })
        current = Math.max(0, Math.min(current, items.length - 1))
    }
    ListModel { id: cells }

    anchors.fill: parent
    color: theme.glassy ? Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.7) : theme.background
    function ms(value) { return theme.motion ? value : 0 }
    opacity: shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: root.ms(root.shown ? 180 : 120); easing.type: Easing.OutCubic } }

    function open(ofSeries) {
        series = ofSeries
        genre = ""
        byName = false
        chip = 0
        current = 0
        choosing = false
        watching.browse(series)
        grid.positionViewAtBeginning()
        shown = true
        root.forceActiveFocus()
    }
    function close() { shown = false }
    function pickChip(index) {
        chip = index
        if (index === 0) byName = !byName
        else {
            // The first is "All". A genre picked again is let go too.
            const name = index === 1 ? "" : watching.libraryGenres[index - 2]
            genre = genre === name ? "" : name
        }
        current = 0
        watching.arrange(genre, byName)
        grid.positionViewAtBeginning()
    }
    function choose(index) { if (items[index]) chosen(items[index]) }

    function handle(button) {
        if (button === Gamepad.Back || button === Gamepad.Home) { close(); return }
        if (button === Gamepad.L1 || button === Gamepad.R1) { open(button === Gamepad.R1); return }
        if (choosing) {
            if (button === Gamepad.Left) chip = Math.max(0, chip - 1)
            else if (button === Gamepad.Right) chip = Math.min(chips.length - 1, chip + 1)
            else if (button === Gamepad.Down && items.length) choosing = false
            else if (button === Gamepad.Accept) pickChip(chip)
            return
        }
        switch (button) {
        case Gamepad.Left: current = Math.max(0, current - 1); break
        case Gamepad.Right: current = Math.max(0, Math.min(items.length - 1, current + 1)); break
        case Gamepad.Down: current = Math.max(0, Math.min(items.length - 1, current + grid.columns)); break
        case Gamepad.Up:
            if (current >= grid.columns) current -= grid.columns
            else choosing = true
            break
        case Gamepad.Accept: choose(current); break
        }
    }

    MouseArea { anchors.fill: parent }

    SectionPill {
        id: tabs
        anchors { top: parent.top; topMargin: root.unit * 4.8; left: parent.left; leftMargin: root.unit * 8.9 }
        unit: root.unit
        mode: "tabs"
        items: [{ glyph: "film", label: qsTr("Films") }, { glyph: "tv", label: qsTr("TV series") }]
        current: root.series ? 1 : 0
        onPicked: index => root.open(index === 1)
    }
    Label {
        anchors { right: parent.right; rightMargin: root.unit * 8.9; verticalCenter: tabs.verticalCenter }
        visible: watching.libraryCount > 0
        text: watching.libraryCount
        color: theme.textFaint
        font.pixelSize: Math.round(root.unit * 2.6)
    }
    ChipRow {
        id: chipRow
        anchors { top: tabs.bottom; topMargin: root.unit * 1.4; left: parent.left; right: parent.right }
        leftMargin: root.unit * 8.9
        rightMargin: root.unit * 8.9
        unit: root.unit
        items: root.chips
        current: root.chip
        active: root.choosing
        onPicked: index => root.pickChip(index)
    }

    Label {
        anchors { top: chipRow.bottom; topMargin: root.unit * 4; horizontalCenter: parent.horizontalCenter }
        visible: root.items.length === 0
        text: watching.browsing || watching.libraryCount > 0 ? qsTr("Loading…") : qsTr("Nothing here yet")
        color: theme.textFaint
        font.pixelSize: Math.round(root.unit * 2.4)
    }

    GridView {
        id: grid
        readonly property int columns: Math.max(1, Math.floor(width / cellWidth))
        anchors { top: chipRow.bottom; topMargin: root.unit * 1.2; bottom: hints.top; bottomMargin: root.unit
                  left: parent.left; leftMargin: root.unit * 7.15 } // its covers line up with the chips
        width: Math.floor((parent.width - root.unit * 14) / cellWidth) * cellWidth
        cellWidth: root.unit * 20.5
        cellHeight: root.unit * 36.5
        topMargin: root.unit * 1.6
        clip: true
        interactive: false
        model: cells
        currentIndex: root.current
        highlightFollowsCurrentItem: false
        onCurrentIndexChanged: {
            positionViewAtIndex(currentIndex, GridView.Contain)
            if (currentIndex >= count - columns * 4) watching.browseMore()
        }
        WheelHandler { onWheel: event => root.handle(event.angleDelta.y > 0 ? Gamepad.Up : Gamepad.Down) }
        delegate: Item {
            required property int at
            width: grid.cellWidth
            height: grid.cellHeight
            HomeTile {
                anchors.horizontalCenter: parent.horizontalCenter
                unit: root.unit
                portrait: true
                tile: root.items[parent.at] || ({})
                selected: parent.at === root.current && !root.choosing
                onClicked: { root.choosing = false; root.current = parent.at; root.choose(parent.at) }
                onHovered: if (ApplicationWindow.window.pointerActive) { root.choosing = false; root.current = parent.at }
            }
        }
    }

    HintBar {
        id: hints
        anchors { left: parent.left; bottom: parent.bottom; leftMargin: root.unit * 8.9; bottomMargin: root.unit * 4.1 }
        unit: root.unit
        hints: [{ key: root.keyNames.accept, label: root.choosing ? qsTr("Choose") : qsTr("Open"), action: () => root.handle(Gamepad.Accept) },
                { key: root.keyNames.back, label: qsTr("Back"), action: () => root.close() }]
    }
}
