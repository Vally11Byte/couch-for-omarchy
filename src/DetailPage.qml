import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import Couch

// The page of a film or a series: what it is about, and what to do with it.
// A film is played, gone on with, started over, or marked as seen; a series
// goes on with its next episode, or with any other from the seasons below.
Rectangle {
    id: root
    property real unit: 10
    property bool shown: false
    property var keyNames: ({ accept: "A", back: "B", edit: "Y" })
    signal play(var item, bool fromStart)

    readonly property var film: watching.detail
    readonly property bool isSeries: film.series === true
    readonly property var episodes: film.episodes || []
    readonly property var next: episodes.find(one => one.id === film.next) || null
    // Specials, which servers number 0, go last.
    readonly property var seasons: Array.from(new Set(episodes.map(one => one.season))).sort((a, b) => (a < 1) - (b < 1) || a - b)
    readonly property var here: episodes.filter(one => one.season === season)
    property int season: 1
    property bool placed: false
    // The selection starts on the episode to watch next. A moment later: what
    // is worked out from the episodes has not caught up yet when they change.
    onEpisodesChanged: if (!placed) Qt.callLater(place)
    function place() {
        if (placed || !next) return
        placed = true
        season = next.season
        chip = Math.max(0, seasons.indexOf(season))
        episode = Math.max(0, here.findIndex(one => one.id === next.id))
    }

    // Where the selection is: "buttons", "seasons", or "episodes".
    property string zone: "buttons"
    property int button: 0
    property int chip: 0
    property int episode: 0
    readonly property var buttons: {
        const list = []
        if (isSeries) {
            if (next) list.push({ id: "play", glyph: "play", label: (next.position > 0 ? qsTr("Resume") : qsTr("Watch")) + (next.episode ? "  ·  " + next.episode : "") })
            return list
        }
        list.push({ id: "play", glyph: "play", label: film.position > 0 ? qsTr("Resume") : qsTr("Watch") })
        if (film.position > 0) list.push({ id: "over", glyph: "restart", label: qsTr("Start over") })
        list.push({ id: "seen", glyph: film.watched ? "eye-off" : "check", label: film.watched ? qsTr("Mark as not watched") : qsTr("Mark as watched") })
        return list
    }
    onButtonsChanged: button = Math.max(0, Math.min(button, buttons.length - 1))
    // Y, or OK held, on an episode marks it.
    readonly property bool hasOptions: zone === "episodes"

    anchors.fill: parent
    color: theme.background
    function ms(value) { return theme.motion ? value : 0 }
    opacity: shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: root.ms(root.shown ? 180 : 120); easing.type: Easing.OutCubic } }

    function open(item) {
        placed = false
        zone = "buttons"
        button = chip = episode = 0
        watching.describe(item.provider, item.id)
        if (film.id !== item.id) return
        shown = true
        root.forceActiveFocus()
    }
    function close() { shown = false }
    // Back from the film, or once it is closed: how far it is may have changed.
    function renew() { if (shown) watching.describe(film.provider, film.id) }
    Connections { target: watching; function onItemsChanged() { root.renew() } }

    function press(id) {
        if (id === "seen") watching.setWatched(film.provider, film.id, !film.watched)
        else play(isSeries ? next : film, id === "over")
    }
    function pickSeason(index) {
        chip = index
        season = seasons[index]
        episode = 0
    }
    function mark(index) {
        const one = here[index]
        if (one) watching.setWatched(one.provider, one.id, !one.watched)
    }

    function handle(pressed) {
        if (pressed === Gamepad.Back || pressed === Gamepad.Home) { close(); return }
        const zones = ["buttons"].concat(seasons.length > 1 ? ["seasons"] : [], episodes.length ? ["episodes"] : [])
        const at = zones.indexOf(zone)
        if (pressed === Gamepad.Up) { zone = zones[Math.max(0, at - 1)]; return }
        if (pressed === Gamepad.Down) { zone = zones[Math.min(zones.length - 1, at + 1)]; return }
        const step = pressed === Gamepad.Left ? -1 : pressed === Gamepad.Right ? 1 : 0
        if (zone === "buttons") {
            if (step) button = Math.max(0, Math.min(buttons.length - 1, button + step))
            else if (pressed === Gamepad.Accept && buttons[button]) press(buttons[button].id)
        } else if (zone === "seasons") {
            // The episodes follow the season the selection is on.
            if (step) pickSeason(Math.max(0, Math.min(seasons.length - 1, chip + step)))
            else if (pressed === Gamepad.Accept) zone = "episodes"
        } else {
            if (step) episode = Math.max(0, Math.min(here.length - 1, episode + step))
            else if (pressed === Gamepad.Accept && here[episode]) play(here[episode], false)
            else if (pressed === Gamepad.Options) mark(episode)
        }
    }

    function minutes(seconds) {
        const m = Math.round(seconds / 60)
        return !(m > 0) ? "" : m < 60 ? qsTr("%1 min").arg(m) : m % 60 === 0 ? qsTr("%1 h").arg(Math.floor(m / 60))
             : qsTr("%1 h %2 min").arg(Math.floor(m / 60)).arg(m % 60)
    }
    readonly property string facts: [
        film.year > 0 ? String(film.year) : "",
        isSeries ? "" : film.position > 0 && film.duration > film.position ? qsTr("%1 left").arg(minutes(film.duration - film.position)) : minutes(film.duration),
        (film.genres || []).slice(0, 3).join(", "),
        film.rating > 0 ? theme.glyph("star") + " " + film.rating.toFixed(1) : "",
        film.watched ? theme.glyph("check") : "",
        film.provider === "kodi" ? "Kodi" : "Jellyfin"
    ].filter(part => part !== "").join("  ·  ")

    MouseArea { anchors.fill: parent }

    Image {
        id: backdrop
        anchors { top: parent.top; right: parent.right }
        width: parent.width * 0.72
        height: parent.height * 0.72
        source: root.film.backdrop || ""
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        cache: false
        sourceSize: Qt.size(1920, 1080)
        opacity: status === Image.Ready ? 0.55 : 0
        Behavior on opacity { NumberAnimation { duration: root.ms(300) } }
    }
    // It fades into the page, so the words stay readable over it.
    Rectangle {
        anchors.fill: backdrop
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: theme.background }
            GradientStop { position: 0.6; color: Qt.alpha(theme.background, 0) }
        }
    }
    Rectangle {
        anchors.fill: backdrop
        gradient: Gradient {
            GradientStop { position: 0.35; color: Qt.alpha(theme.background, 0) }
            GradientStop { position: 1; color: theme.background }
        }
    }

    Row {
        id: about
        anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: root.unit * 8.9; rightMargin: root.unit * 8.9
                  topMargin: root.unit * (root.isSeries ? 6 : 14) }
        spacing: root.unit * 5
        RoundedArtwork {
            id: poster
            width: root.unit * (root.isSeries ? 24 : 36)
            height: width * 1.5
            source: root.film.art || ""
            visible: (root.film.art || "") !== ""
            asynchronous: true
            cache: false
            sourceSize: Qt.size(root.unit * 72, root.unit * 108)
        }
        Column {
            width: Math.min(root.unit * 90, about.width - (poster.visible ? poster.width + about.spacing : 0))
            spacing: root.unit * 1.8
            Label {
                width: parent.width
                textFormat: Text.PlainText
                text: root.film.name || ""
                color: theme.foreground
                font.pixelSize: Math.round(root.unit * 5)
                font.weight: Font.ExtraBold
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }
            Label {
                width: parent.width
                textFormat: Text.PlainText
                text: root.facts
                color: theme.textMuted
                font.pixelSize: Math.round(root.unit * 2.2)
                elide: Text.ElideRight
            }
            Label {
                width: parent.width
                visible: text !== ""
                textFormat: Text.PlainText
                text: root.film.plot || ""
                color: theme.foreground
                font.pixelSize: Math.round(root.unit * 2.3)
                lineHeight: 1.2
                wrapMode: Text.Wrap
                maximumLineCount: root.isSeries ? 4 : 8
                elide: Text.ElideRight
            }
            Label {
                visible: root.isSeries && !root.next
                text: root.film.loading ? qsTr("Loading…") : qsTr("Could not find an episode to play")
                color: theme.textFaint
                font.pixelSize: Math.round(root.unit * 2.3)
            }
            Flow {
                width: parent.width
                spacing: root.unit * 2
                Repeater {
                    model: root.buttons
                    delegate: Rectangle {
                        id: action
                        required property int index
                        required property var modelData
                        readonly property bool selected: root.zone === "buttons" && index === root.button
                        width: line.implicitWidth + root.unit * 4.4
                        height: root.unit * 6
                        radius: theme.radius
                        color: selected ? theme.accent : theme.surfaceStrong
                        FocusRing { shown: action.selected; gapColor: theme.background }
                        Row {
                            id: line
                            anchors.centerIn: parent
                            spacing: root.unit * 1.2
                            Glyph {
                                anchors.verticalCenter: parent.verticalCenter
                                name: action.modelData.glyph
                                size: root.unit * 2.8
                                color: action.selected ? theme.accentForeground : theme.foreground
                            }
                            Label {
                                anchors.verticalCenter: parent.verticalCenter
                                textFormat: Text.PlainText
                                text: action.modelData.label
                                color: action.selected ? theme.accentForeground : theme.foreground
                                font.pixelSize: Math.round(root.unit * 2.4)
                                font.weight: Font.Bold
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: { root.zone = "buttons"; root.button = action.index; root.press(action.modelData.id) }
                        }
                    }
                }
            }
        }
    }

    ChipRow {
        id: seasonRow
        anchors { bottom: strip.top; bottomMargin: root.unit * 0.6; left: parent.left; right: parent.right }
        leftMargin: root.unit * 8.9
        rightMargin: root.unit * 8.9
        unit: root.unit
        items: root.seasons.length > 1 ? root.seasons.map(number => ({ label: number < 1 ? qsTr("Specials") : qsTr("Season %1").arg(number),
                                                                       marked: number === root.season })) : []
        current: root.chip
        active: root.zone === "seasons"
        onPicked: index => { root.zone = "seasons"; root.pickSeason(index) }
    }
    ListView {
        id: strip
        anchors { left: parent.left; right: parent.right; bottom: hints.top; bottomMargin: root.unit * 1.5 }
        height: root.unit * 29
        visible: root.episodes.length > 0
        orientation: ListView.Horizontal
        leftMargin: root.unit * 8.9
        rightMargin: root.unit * 8.9
        topMargin: root.unit
        spacing: root.unit * 2.6
        interactive: false
        clip: true
        model: root.here
        currentIndex: root.episode
        highlightMoveDuration: root.ms(140)
        highlightRangeMode: ListView.ApplyRange
        preferredHighlightBegin: leftMargin
        preferredHighlightEnd: width - rightMargin
        delegate: Item {
            id: one
            required property int index
            required property var modelData
            readonly property bool selected: root.zone === "episodes" && index === root.episode
            width: root.unit * 32
            height: root.unit * 27
            Rectangle {
                id: still
                y: root.unit
                width: parent.width
                height: root.unit * 18
                radius: theme.radius
                color: theme.surface
                FocusRing { shown: one.selected; gapColor: theme.background }
                Glyph { anchors.centerIn: parent; visible: !art.visible; name: "tv"; size: root.unit * 6; color: theme.textMuted }
                RoundedArtwork {
                    id: art
                    anchors.fill: parent
                    visible: status === Image.Ready
                    source: one.modelData.art || ""
                    asynchronous: true
                    cache: false
                    sourceSize: Qt.size(root.unit * 64, root.unit * 36)
                }
                Rectangle {
                    visible: one.modelData.position > 0 && one.modelData.duration > 0
                    anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: root.unit * 1.2 }
                    height: root.unit * 0.75
                    color: theme.surfaceStrong
                    Rectangle {
                        width: parent.width * Math.min(1, one.modelData.position / one.modelData.duration) || 0
                        height: parent.height
                        color: theme.accent
                    }
                }
            }
            FitLabel {
                id: title
                anchors { top: still.bottom; topMargin: root.unit * 1.2; left: parent.left; right: parent.right }
                horizontalAlignment: Text.AlignLeft
                textFormat: Text.PlainText
                active: one.selected
                text: (one.modelData.number >= 0 ? one.modelData.number + "  ·  " : "") + (one.modelData.label || "")
                color: one.selected ? theme.foreground : theme.textMuted
                font.pixelSize: Math.round(root.unit * 2.2)
                font.weight: one.selected ? Font.ExtraBold : Font.Medium
            }
            Label {
                anchors { top: title.bottom; topMargin: root.unit * 0.3; left: parent.left }
                textFormat: Text.PlainText
                text: [one.modelData.watched ? theme.glyph("check") : "", root.minutes(one.modelData.duration)].filter(part => part !== "").join(" ")
                color: theme.textFaint
                font.pixelSize: Math.round(root.unit * 2)
            }
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                cursorShape: Qt.PointingHandCursor
                onClicked: mouse => {
                    root.zone = "episodes"
                    root.episode = one.index
                    if (mouse.button === Qt.RightButton) root.mark(one.index)
                    else root.play(one.modelData, false)
                }
            }
        }
    }

    HintBar {
        id: hints
        anchors { left: parent.left; bottom: parent.bottom; leftMargin: root.unit * 8.9; bottomMargin: root.unit * 4.1 }
        unit: root.unit
        hints: {
            const list = [{ key: root.keyNames.accept, label: root.zone === "episodes" ? qsTr("Watch") : qsTr("Choose"), action: () => root.handle(Gamepad.Accept) }]
            const one = root.zone === "episodes" ? root.here[root.episode] : null
            if (one) list.push({ key: root.keyNames.edit, label: one.watched ? qsTr("Mark as not watched") : qsTr("Mark as watched"), action: () => root.mark(root.episode) })
            list.push({ key: root.keyNames.back, label: qsTr("Back"), action: () => root.close() })
            return list
        }
    }
}
