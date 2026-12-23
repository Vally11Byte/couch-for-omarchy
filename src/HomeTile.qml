import QtQuick
import QtQuick.Controls

// One thing to open on the home, in one of three shapes:
// - a resume card (an app in progress, something to keep watching, a
//   drive): wide, with its picture, title and a line about it;
// - a tile (an app, a web service, a game): the tile's color with its logo
//   or the game's art, the name below;
// - a system tile (+ Add, the Browser, Manage rows, a place in Files):
//   small, a glyph on the theme's surface.
// The picked one wears the focus ring and grows a little.
Item {
    id: root
    property var tile
    property bool selected: false
    property bool lifted: false // being moved
    property alias card: card    // where a launch animation starts
    property real unit: 10
    // The unit at full size. The tile grows and shrinks with its row, but
    // its pictures are decoded once for the full size: a decode size that
    // followed the animation would reload every picture on every frame,
    // and they would blink out while loading. So nothing here may read a
    // width or height, which change with the row.
    property real fullUnit: unit
    function decodeSize(unitsWide, unitsHigh) {
        return Qt.size(Math.round(unitsWide * fullUnit * 2), Math.round(unitsHigh * fullUnit * 2))
    }
    signal clicked()
    signal hovered()
    // The mouse's way to the Y menu, and to moving a tile: a right click
    // opens the menu; pressing and holding picks the tile up, dragging
    // along the row moves it, and letting go puts it down.
    signal rightClicked()
    signal held()
    signal dragged(point scenePosition)
    signal dropped()

    readonly property string kind: tile.kind || ""
    readonly property bool resume: kind === "running" || kind === "watching" || kind === "drive"
    readonly property bool system: kind === "add" || kind === "manage" || kind === "place" || kind === "all" || tile.action === "browser"
    readonly property string picture: kind === "watching" || kind === "library" || kind === "steam" ? (tile.art || "")
                                    : kind === "running" ? (tile.thumb || "") : ""
    readonly property bool available: tile.available !== false
    function ms(value) { return theme.motion ? value : 0 }

    // Minutes as a person says them: "40 min", "1 h 20 min".
    function minutes(total) {
        const m = Math.max(0, Math.round(total))
        return m < 60 ? qsTr("%1 min").arg(m)
             : m % 60 === 0 ? qsTr("%1 h").arg(Math.floor(m / 60))
             : qsTr("%1 h %2 min").arg(Math.floor(m / 60)).arg(m % 60)
    }
    // An app in progress: how long it has been open.
    property double now: Date.now()
    Timer { running: root.kind === "running"; interval: 60000; repeat: true; onTriggered: root.now = Date.now() }
    function openFor() {
        if (!(tile.opened > 0)) return ""
        const elapsed = (root.now - tile.opened) / 60000
        return elapsed < 1 ? qsTr("Just opened") : qsTr("Open for %1").arg(minutes(elapsed))
    }
    // Something to keep watching: where, and how much is left.
    function watchingLine() {
        const source = tile.provider === "kodi" ? "Kodi" : tile.provider === "jellyfin" ? "Jellyfin" : ""
        // The next episode of a series has all of its time ahead.
        const left = !(tile.duration > 0) ? "" : tile.position > 0 ? qsTr("%1 left").arg(minutes((tile.duration - tile.position) / 60))
                                                                   : minutes(tile.duration / 60)
        return [source, left].filter(part => part !== "").join(" · ")
    }
    // A film or series of the library, in the little room under a cover:
    // a mark once seen, then its server when there are two, or how long it is.
    function libraryLine() {
        const both = watching.jellyfinEnabled && watching.kodiEnabled
        const about = both ? (tile.provider === "kodi" ? "Kodi" : "Jellyfin")
                           : !tile.watched && tile.duration > 0 ? minutes(tile.duration / 60) : ""
        return [tile.watched ? theme.glyph("check") : "", about].filter(part => part !== "").join(" ")
    }

    // Every tile has the same size, whatever it holds, and so has every
    // resume card: a row reads as one even line.
    // Games stand upright, like the covers in Steam's own library.
    property bool portrait: false
    readonly property real unitsWide: resume ? 55.6 : portrait ? 17 : 29
    readonly property real unitsHigh: resume ? 25.9 : portrait ? 25.5 : 17
    readonly property real pictureUnitsHigh: resume ? 16.3 : unitsHigh
    readonly property real cardWidth: unit * unitsWide
    readonly property real cardHeight: unit * unitsHigh
    width: cardWidth
    // A resume card holds its words; a tile has its name below.
    height: resume ? cardHeight : cardHeight + labels.implicitHeight + unit * 1.3
    // The whole tile grows from its top when picked, name and all.
    scale: lifted ? 1.12 : selected ? (resume ? 1.03 : 1.08) : 1
    transformOrigin: resume ? Item.Center : Item.Top
    Behavior on scale { NumberAnimation { duration: root.ms(120); easing.type: Easing.OutCubic } }

    Rectangle {
        id: card
        width: root.cardWidth
        height: root.cardHeight
        radius: theme.radius
        color: root.system || root.resume ? theme.surface : (tile.color || theme.surface)
        opacity: root.available ? 1 : 0.45
        // No clipping: the artwork rounds its own corners, and the focus
        // ring sits outside the card.

        FocusRing { shown: root.selected; gapColor: theme.background }

        // The picture: where an app was left, what is being watched, or a
        // game's art.
        // A resume card's picture fills its top; its words sit below.
        Rectangle {
            id: pictureArea
            visible: root.resume
            anchors { left: parent.left; right: parent.right; top: parent.top }
            height: root.unit * root.pictureUnitsHigh
            radius: theme.radius
            color: theme.surfaceStrong
            // Square off the bottom corners, where the words begin.
            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: parent.radius; color: parent.color }
        }
        RoundedArtwork {
            id: picture
            anchors.fill: root.resume ? pictureArea : parent
            visible: root.picture !== "" && status === Image.Ready
            source: root.picture
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            cache: false
            sourceSize: root.decodeSize(root.unitsWide, root.pictureUnitsHigh)
        }

        // The logo, alone on the tile's color, or small in a corner of a
        // picture.
        Image {
            readonly property bool corner: root.kind === "running" && picture.visible
            visible: !root.system && root.kind !== "drive"
                     && !((root.kind === "watching" || root.kind === "library" || root.kind === "steam") && picture.visible)
            anchors.centerIn: corner ? undefined : root.resume ? pictureArea : parent
            x: root.unit * 1.2
            y: pictureArea.height - height - root.unit * 1.2
            readonly property real units: corner ? 4.4 : root.resume ? root.pictureUnitsHigh * 0.5
                                                 : Math.min(root.unitsHigh * 0.52, root.unitsWide * 0.55)
            height: root.unit * units
            width: height
            sourceSize: root.decodeSize(units, units)
            source: root.system || root.kind === "drive" ? "" : (tile.icon || "")
            fillMode: Image.PreserveAspectFit
            smooth: true
        }

        // System tiles and drives: a glyph of the theme's font.
        Glyph {
            anchors.centerIn: root.resume ? pictureArea : parent
            visible: root.system || root.kind === "drive" || ((root.kind === "watching" || root.kind === "library") && !picture.visible)
            size: root.system ? root.unit * 4 : root.unit * 7
            color: root.selected ? theme.foreground : theme.textMuted
            name: root.kind === "add" ? "plus" : root.kind === "all" ? "apps" : root.kind === "manage" ? "settings"
                : root.kind === "drive" ? "usb" : root.kind === "watching" ? "play"
                : root.kind === "library" ? (tile.series ? "tv" : "film")
                : root.kind === "place" ? (tile.glyph || "folder") : tile.action === "browser" ? "globe" : ""
        }

        // "In progress", on an app's picture.
        Rectangle {
            visible: root.kind === "running"
            anchors { top: parent.top; left: parent.left; margins: root.unit * 1.2 }
            height: root.unit * 3.1
            width: progressRow.implicitWidth + root.unit * 2.6
            radius: theme.radius > 0 ? height / 2 : 0
            color: theme.accent
            Row {
                id: progressRow
                anchors.centerIn: parent
                spacing: root.unit * 0.75
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: root.unit * 0.9; height: width
                    radius: theme.radius > 0 ? width / 2 : 0
                    color: theme.accentForeground
                }
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("In progress")
                    color: theme.accentForeground
                    font.pixelSize: Math.round(root.unit * 1.85)
                    font.weight: Font.ExtraBold
                }
            }
        }

        // How far along: a thin bar along the foot of the picture.
        Rectangle {
            // On a cover it sits inside, clear of the round corners.
            readonly property bool cover: root.kind === "library"
            visible: (root.kind === "watching" || cover) && tile.duration > 0 && tile.position > 0
            anchors { left: pictureArea.left; right: pictureArea.right; bottom: pictureArea.bottom; margins: cover ? root.unit * 1.2 : 0 }
            height: root.unit * 0.75
            color: theme.surfaceStrong
            Rectangle {
                width: parent.width * Math.min(1, Math.max(0, tile.position / tile.duration)) || 0
                height: parent.height
                color: theme.accent
            }
        }
    }

    Column {
        id: labels
        anchors { left: card.left; top: root.resume ? undefined : card.bottom; topMargin: root.unit * 1.3
                  leftMargin: root.resume ? root.unit * 2.2 : 0 }
        y: root.resume ? root.unit * 16.3 + root.unit * 1.5 : 0
        width: root.resume ? root.cardWidth - root.unit * 4.4 : root.cardWidth
        spacing: root.unit * 0.3
        FitLabel {
            active: root.selected
            width: parent.width
            horizontalAlignment: Text.AlignLeft
            textFormat: Text.PlainText
            text: tile.action === "browser" ? qsTr("Browser") : tile.action === "files" ? qsTr("Files")
                : root.kind === "watching" && tile.episode ? tile.name + " · " + tile.episode : (tile.name || "")
            color: root.selected || root.resume ? theme.foreground : theme.textMuted
            font.pixelSize: Math.round(root.unit * (root.resume ? 3 : root.portrait ? 2.2 : 2.6))
            font.weight: root.selected || root.resume ? Font.ExtraBold : Font.Medium
        }
        // A line about it: the episode, the drive's state, where it runs.
        FitLabel {
            visible: text !== ""
            width: parent.width
            horizontalAlignment: Text.AlignLeft
            textFormat: Text.PlainText
            active: root.selected
            text: root.kind === "watching" ? root.watchingLine()
                : root.kind === "library" ? root.libraryLine()
                : root.kind === "drive" ? [qsTr("USB drive"), tile.size || ""].filter(part => part !== "").join(" · ")
                : root.kind === "running" ? root.openFor()
                : !root.available ? qsTr("Not installed")
                : tile.running === true ? qsTr("Open") : ""
            color: root.resume ? theme.textMuted : !root.available ? theme.textFaint : tile.running === true ? theme.accent : theme.textFaint
            font.pixelSize: Math.round(root.unit * (root.resume ? 2.4 : 2.2))
        }
    }

    MouseArea {
        anchors.fill: card
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: holding ? Qt.ClosedHandCursor : Qt.PointingHandCursor
        property bool holding: false
        onEntered: root.hovered()
        onClicked: (mouse) => {
            if (mouse.button === Qt.RightButton) root.rightClicked()
            else root.clicked()
        }
        onPressAndHold: (mouse) => {
            if (mouse.button !== Qt.LeftButton) return
            holding = true
            root.held()
        }
        onPositionChanged: (mouse) => { if (holding) root.dragged(mapToItem(null, mouse.x, mouse.y)) }
        onReleased: {
            if (!holding) return
            holding = false
            root.dropped()
        }
        onCanceled: if (holding) { holding = false; root.dropped() }
    }
}
