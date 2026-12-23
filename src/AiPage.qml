import QtQuick
import QtQuick.Controls
import Couch

// A page the AI model made: Markdown, which Couch lays out for the TV
// (Assistant::pageBlocks). Text, pictures, drawings, and cards; the arrows
// go from card to card and link to link by where they are on the screen,
// OK follows one, and Back returns to the page before.
Rectangle {
    id: root
    property real unit: 10
    property var keyNames: ({ accept: "A", back: "B" })
    property bool usingPad: false
    readonly property var page: assistant.page
    readonly property bool shown: page.length > 0
    // Kept while it fades, so it does not empty first.
    property var blocks: []
    // What OK follows: the cards and links that are on the page now.
    property var targets: []
    property Item current: null

    anchors.fill: parent
    // As on the + screen: the home steps aside, and Glassy shows the desktop.
    color: theme.glassy ? Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.7) : theme.background
    opacity: shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: theme.motion ? 180 : 0; easing.type: Easing.OutCubic } }

    onPageChanged: {
        if (page.length === 0)
            return
        current = null
        blocks = page
        flick.contentY = 0
        Qt.callLater(selectFirst)
    }

    function register(item) { targets = targets.concat([item]) }
    function unregister(item) {
        targets = targets.filter(other => other !== item)
        if (current === item) current = null
    }
    function centerOf(item) { return item.mapToItem(column, item.width / 2, item.height / 2) }

    // The first card or link, if it shows without scrolling.
    function selectFirst() {
        let best = null, bestY = Infinity
        for (const item of targets) {
            const y = item.mapToItem(column, 0, 0).y
            if (y < bestY) { best = item; bestY = y }
        }
        if (best && bestY < flick.height) current = best
    }

    // The nearest card or link that way; with none, the page scrolls.
    function move(dx, dy) {
        if (!current) {
            selectFirst()
            if (current) return
        } else {
            const from = centerOf(current)
            let best = null, bestScore = Infinity
            for (const item of targets) {
                if (item === current) continue
                const to = centerOf(item)
                const along = dx ? (to.x - from.x) * dx : (to.y - from.y) * dy
                const across = dx ? Math.abs(to.y - from.y) : Math.abs(to.x - from.x)
                if (along <= 4 || (dx && across > current.height)) continue
                const score = along + across * 3
                if (score < bestScore) { best = item; bestScore = score }
            }
            // Up and down pick one only once it shows: one far below is
            // scrolled to a screen at a time, so nothing in between is
            // jumped over unread.
            if (best && dy) {
                const top = best.mapToItem(column, 0, 0).y
                if (dy > 0 ? top > flick.contentY + flick.height : top + best.height < flick.contentY)
                    best = null
            }
            if (best) {
                current = best
                reveal(best)
                return
            }
        }
        if (dy) {
            const step = flick.height * 0.6
            flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, flick.contentY + dy * step))
        }
    }
    function reveal(item) {
        const top = item.mapToItem(column, 0, 0).y, margin = unit * 4
        if (top - margin < flick.contentY)
            flick.contentY = Math.max(0, top - margin)
        else if (top + item.height + margin > flick.contentY + flick.height)
            flick.contentY = Math.min(flick.contentHeight - flick.height, top + item.height + margin - flick.height)
    }

    function handle(button) {
        if (button === Gamepad.Back) { assistant.pageBack(); return }
        if (button === Gamepad.Home) { assistant.closePage(); return }
        if (button === Gamepad.Accept) { if (current) assistant.follow(current.link); return }
        if (button === Gamepad.Left) move(-1, 0)
        else if (button === Gamepad.Right) move(1, 0)
        else if (button === Gamepad.Up) move(0, -1)
        else if (button === Gamepad.Down) move(0, 1)
    }

    MouseArea { anchors.fill: parent; hoverEnabled: true } // the home below keeps still

    Flickable {
        id: flick
        anchors { fill: parent; topMargin: root.unit * 5; bottomMargin: root.unit * 12 }
        contentWidth: width
        contentHeight: column.height + root.unit * 4
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        Behavior on contentY { NumberAnimation { duration: theme.motion ? 160 : 0; easing.type: Easing.OutCubic } }

        Column {
            id: column
            width: Math.min(flick.width - root.unit * 17.8, root.unit * 150)
            x: (flick.width - width) / 2
            spacing: root.unit * 3

            Repeater {
                model: root.blocks
                delegate: Loader {
                    width: column.width
                    readonly property var block: modelData
                    sourceComponent: block.type === "cards" ? cardsBlock
                                   : block.type === "image" ? imageBlock
                                   : block.type === "svg" ? drawingBlock : textBlock
                }
            }
        }
    }

    // Something OK can follow, with a ring when it is the one picked.
    component Target: Rectangle {
        property string link
        readonly property bool selected: root.current === this
        radius: theme.radius
        color: selected ? theme.surfaceStrong : theme.surface
        FocusRing { shown: parent.selected; gapColor: root.color }
        Component.onCompleted: if (link) root.register(this)
        Component.onDestruction: root.unregister(this)
        MouseArea {
            anchors.fill: parent
            enabled: !!parent.link
            cursorShape: Qt.PointingHandCursor
            onClicked: { root.current = parent; assistant.follow(parent.link) }
        }
    }

    Component {
        id: textBlock
        Column {
            spacing: root.unit * 1.6
            Label {
                width: parent.width
                text: block.markdown
                textFormat: Text.MarkdownText
                wrapMode: Text.Wrap
                color: theme.foreground
                font.pixelSize: Math.round(root.unit * 2.6)
                lineHeight: 1.15
            }
            Flow {
                width: parent.width
                spacing: root.unit * 1.2
                visible: block.links.length > 0
                Repeater {
                    model: block.links
                    delegate: Target {
                        link: modelData.link
                        width: Math.min(column.width, linkLabel.implicitWidth + root.unit * 4)
                        height: root.unit * 5.6
                        Label {
                            id: linkLabel
                            anchors { left: parent.left; right: parent.right; margins: root.unit * 2; verticalCenter: parent.verticalCenter }
                            text: (modelData.link.startsWith("ask:") ? "" : "↗ ") + modelData.label
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            color: theme.foreground
                            font.pixelSize: Math.round(root.unit * 2.3)
                            font.weight: Font.Medium
                        }
                    }
                }
            }
        }
    }

    Component {
        id: cardsBlock
        Flow {
            id: cards
            spacing: root.unit * 2
            readonly property int across: Math.max(2, Math.floor((width + spacing) / (root.unit * 27 + spacing)))
            readonly property real cardWidth: (width - spacing * (across - 1)) / across
            // The pictures' shape, from the first that arrives: posters stay
            // tall and photos wide.
            property real ratio: 1.4
            // Icons of apps among them: one shape for all, pictures whole.
            readonly property bool icons: block.cards.some(card => card.icon === true)
            Binding { target: cards; property: "ratio"; value: 0.75; when: cards.icons }
            Repeater {
                model: block.cards
                delegate: Target {
                    id: cardItem
                    link: modelData.link
                    width: cards.cardWidth
                    height: cardColumn.height + root.unit * 1.6
                    Column {
                        id: cardColumn
                        x: root.unit * 0.8
                        y: root.unit * 0.8
                        width: parent.width - root.unit * 1.6
                        spacing: root.unit * 1
                        Rectangle {
                            width: parent.width
                            height: width * cards.ratio
                            radius: Math.max(0, theme.radius - root.unit * 0.4)
                            color: modelData.color || theme.surface
                            clip: true
                            Label {
                                anchors.centerIn: parent
                                visible: picture.status !== Image.Ready
                                text: modelData.title.slice(0, 1)
                                color: theme.textMuted
                                font.pixelSize: Math.round(root.unit * 6)
                                font.weight: Font.Bold
                            }
                            Image {
                                id: picture
                                anchors.fill: parent
                                anchors.margins: modelData.icon ? parent.height * 0.2 : 0
                                source: modelData.image
                                asynchronous: true
                                fillMode: cards.icons ? Image.PreserveAspectFit : Image.PreserveAspectCrop
                                sourceSize.width: width * 2
                                sourceSize.height: modelData.icon ? height * 2 : 0
                                onStatusChanged: if (status === Image.Ready && index === 0 && implicitWidth > 0 && !cards.icons)
                                    cards.ratio = Math.max(0.56, Math.min(1.5, implicitHeight / implicitWidth))
                            }
                        }
                        Label {
                            width: parent.width
                            text: modelData.title
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                            color: theme.foreground
                            font.pixelSize: Math.round(root.unit * 2.4)
                            font.weight: Font.Bold
                        }
                        Label {
                            width: parent.width
                            visible: text.length > 0
                            text: modelData.text
                            textFormat: Text.MarkdownText
                            wrapMode: Text.Wrap
                            // The same picked or not: a card that grew would
                            // push the rows below it about.
                            maximumLineCount: 5
                            elide: Text.ElideRight
                            color: theme.textMuted
                            font.pixelSize: Math.round(root.unit * 2)
                        }
                    }
                }
            }
        }
    }

    Component {
        id: imageBlock
        Column {
            spacing: root.unit * 1
            Target {
                link: block.link
                anchors.horizontalCenter: parent.horizontalCenter
                color: link ? (selected ? theme.surfaceStrong : theme.surface) : "transparent"
                width: shownPicture.width + (link ? root.unit * 1.6 : 0)
                height: shownPicture.height + (link ? root.unit * 1.6 : 0)
                Image {
                    id: shownPicture
                    anchors.centerIn: parent
                    source: block.image
                    asynchronous: true
                    fillMode: Image.PreserveAspectFit
                    readonly property real most: Math.min(column.width, root.unit * 100)
                    width: status === Image.Ready ? Math.min(most, implicitWidth * 2, (root.height * 0.6) * implicitWidth / Math.max(1, implicitHeight)) : most
                    height: status === Image.Ready ? width * implicitHeight / Math.max(1, implicitWidth) : root.unit * 20
                    sourceSize.width: most * 2
                }
            }
            Label {
                width: parent.width
                visible: text.length > 0
                horizontalAlignment: Text.AlignHCenter
                text: block.text
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: theme.textMuted
                font.pixelSize: Math.round(root.unit * 2)
            }
        }
    }

    Component {
        id: drawingBlock
        Item {
            height: drawn.height
            Image {
                id: drawn
                anchors.horizontalCenter: parent.horizontalCenter
                source: block.source
                width: Math.min(parent.width, root.unit * 120, root.height * 0.65 * block.aspect)
                height: width / block.aspect
                sourceSize.width: width
                sourceSize.height: height
                fillMode: Image.PreserveAspectFit
            }
        }
    }

    HintBar {
        anchors { left: parent.left; bottom: parent.bottom; leftMargin: root.unit * 8.9; bottomMargin: root.unit * 4.1 }
        unit: root.unit
        hints: [
            ...(root.current ? [{ key: root.keyNames.accept, label: assistant.thinking ? qsTr("Thinking…") : qsTr("Open"), action: () => root.handle(Gamepad.Accept) }] : []),
            ...(voice.ready ? [{ key: root.usingPad ? "R3" : theme.glyph("mic"), label: qsTr("Speak") }] : []),
            { key: root.keyNames.back, label: qsTr("Back"), action: () => root.handle(Gamepad.Back) }
        ]
    }
}
