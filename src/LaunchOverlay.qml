import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// What the screen does while an app starts: the picked tile lifts out of the
// row and glides to the middle, the room fills with its color, the tile
// breathes and catches the light while the app loads, and once the app's
// window is up it grows into it and fades.
Item {
    id: root
    property real unit: 10
    anchors.fill: parent
    visible: false

    // Set by prepare() just before a launch.
    property rect origin: Qt.rect(0, 0, 0, 0)
    property string icon
    property string art
    property color tint: theme.plainTile
    property string name

    readonly property bool portrait: art !== ""
    function ms(value) { return theme.motion ? value : 0 }
    readonly property real targetHeight: unit * (portrait ? 42 : 30)
    readonly property real targetWidth: portrait ? targetHeight * 2 / 3 : targetHeight

    // Remembers where the launch starts; the animation runs when Couch
    // actually starts something (an app already open just comes forward).
    function prepare(rect, tile) {
        origin = rect
        icon = tile.icon || ""
        art = tile.art || ""
        tint = tile.color || theme.plainTile
        name = tile.name || ""
    }

    function play() {
        finish.stop()
        const hasOrigin = origin.width > 0
        card.x = hasOrigin ? origin.x : (width - targetWidth) / 2
        card.y = hasOrigin ? origin.y : (height - targetHeight) / 2 - unit * 4
        card.width = hasOrigin ? origin.width : targetWidth
        card.height = hasOrigin ? origin.height : targetHeight
        card.opacity = hasOrigin ? 1 : 0
        card.scale = hasOrigin ? 1 : 0.95
        root.opacity = 1
        visible = true
        enter.restart()
        origin = Qt.rect(0, 0, 0, 0)
    }

    // B, Esc or a click while waiting: the card goes and the home is back.
    // The app still opens when it is ready; only the waiting is skipped.
    function cancel() {
        enter.stop()
        finish.stop()
        visible = false
    }
    // An app that takes a while says how to stop waiting.
    property bool slow: false
    onVisibleChanged: slow = false
    Timer { interval: 6000; running: root.visible && !root.finishRunning; onTriggered: root.slow = true }
    readonly property bool finishRunning: finish.running

    function done() {
        if (!visible || finish.running)
            return
        enter.stop()
        finish.restart()
    }

    Connections {
        target: backend
        function onLaunchingChanged() {
            if (backend.launching !== "") {
                // Voice can launch directly without selecting a tile in Home:
                // the tile of that name still lends its icon and color.
                if (root.name !== backend.launching) {
                    const tile = backend.tiles.find(entry => entry.name === backend.launching)
                    root.prepare(Qt.rect(0, 0, 0, 0), tile || { name: backend.launching, icon: "qrc:/icons/play.svg" })
                }
                root.play()
            } else {
                root.done()
            }
        }
        function onLaunchFailed() { root.visible = false }
    }

    ParallelAnimation {
        id: enter
        NumberAnimation { target: backdrop; property: "opacity"; from: 0; to: 1; duration: root.ms(320); easing.type: Easing.OutCubic }
        NumberAnimation { target: card; property: "x"; to: (root.width - root.targetWidth) / 2; duration: root.ms(460); easing.type: Easing.OutQuint }
        NumberAnimation { target: card; property: "y"; to: (root.height - root.targetHeight) / 2 - root.unit * 4; duration: root.ms(460); easing.type: Easing.OutQuint }
        NumberAnimation { target: card; property: "width"; to: root.targetWidth; duration: root.ms(460); easing.type: Easing.OutQuint }
        NumberAnimation { target: card; property: "height"; to: root.targetHeight; duration: root.ms(460); easing.type: Easing.OutQuint }
        NumberAnimation { target: card; property: "opacity"; to: 1; duration: root.ms(260) }
        NumberAnimation { target: card; property: "scale"; to: 1; duration: root.ms(460); easing.type: Easing.OutQuint }
        SequentialAnimation {
            PauseAnimation { duration: root.ms(260) }
            NumberAnimation { target: caption; property: "opacity"; from: 0; to: 1; duration: root.ms(260); easing.type: Easing.OutCubic }
        }
    }

    // Into the app: the tile grows past the screen's middle and everything
    // fades, so the app seems to come out of it.
    ParallelAnimation {
        id: finish
        NumberAnimation { target: card; property: "scale"; to: 1.6; duration: root.ms(280); easing.type: Easing.OutCubic }
        NumberAnimation { target: root; property: "opacity"; to: 0; duration: root.ms(260); easing.type: Easing.OutCubic }
        onFinished: root.visible = false
    }

    // The room takes the app's color, darkest at the bottom.
    Rectangle {
        id: backdrop
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: Qt.lighter(root.tint, 1.25) }
            GradientStop { position: 0.6; color: Qt.darker(root.tint, 2.2) }
            GradientStop { position: 1.0; color: "#060608" }
        }
        // Nothing underneath while it runs; a click stops the waiting.
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onClicked: root.cancel() }
    }

    // The tile itself, with its icon or the game's cover.
    Rectangle {
        id: card
        radius: theme.radius
        clip: true
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.lighter(root.tint, 1.35) }
            GradientStop { position: 1; color: root.tint }
        }
        // A slow breath while waiting, so the screen never looks frozen.
        SequentialAnimation on scale {
            running: theme.motion && root.visible && !enter.running && !finish.running
            loops: Animation.Infinite
            NumberAnimation { to: 1.035; duration: root.ms(1100); easing.type: Easing.InOutSine }
            NumberAnimation { to: 1.0; duration: root.ms(1100); easing.type: Easing.InOutSine }
        }
        RoundedArtwork {
            anchors.fill: parent
            visible: root.portrait
            source: root.art
            fillMode: Image.PreserveAspectCrop
            sourceSize: Qt.size(width * 2, height * 2)
        }
        Image {
            visible: !root.portrait
            anchors.centerIn: parent
            width: parent.width * 0.42
            height: width
            source: root.icon
            sourceSize: Qt.size(root.unit * 30, root.unit * 30)
            fillMode: Image.PreserveAspectFit
            smooth: true
        }
        // A band of light that sweeps across the tile now and then.
        Rectangle {
            id: sheen
            width: card.width * 0.45
            height: card.height * 2
            y: -card.height / 2
            rotation: 20
            visible: root.visible && !enter.running && !finish.running
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: "transparent" }
                GradientStop { position: 0.5; color: Qt.rgba(1, 1, 1, 0.22) }
                GradientStop { position: 1; color: "transparent" }
            }
            SequentialAnimation on x {
                running: theme.motion && sheen.visible
                loops: Animation.Infinite
                NumberAnimation { from: -card.width; to: card.width * 1.4; duration: root.ms(900); easing.type: Easing.InOutSine }
                PauseAnimation { duration: root.ms(1300) }
            }
        }
    }

    // Name and a loading bar whose light runs along it.
    Column {
        id: caption
        opacity: 0
        anchors { horizontalCenter: parent.horizontalCenter; top: card.bottom; topMargin: root.unit * 6 }
        spacing: root.unit * 2.2
        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            text: root.name
            textFormat: Text.PlainText
            color: "white"
            font.pixelSize: Math.round(root.unit * 4.2)
            font.weight: Font.DemiBold
        }
        Rectangle {
            id: track
            anchors.horizontalCenter: parent.horizontalCenter
            width: root.unit * 26
            height: root.unit * 0.6
            radius: theme.radius
            color: "#33ffffff"
            clip: true
            Rectangle {
                id: shine
                width: track.width * 0.35
                height: track.height
                radius: track.radius
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: "transparent" }
                    GradientStop { position: 0.5; color: "white" }
                    GradientStop { position: 1; color: "transparent" }
                }
                NumberAnimation on x {
                    running: theme.motion && root.visible
                    loops: Animation.Infinite
                    from: -shine.width
                    to: track.width
                    duration: root.ms(1300)
                    easing.type: Easing.InOutSine
                }
            }
        }
        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            text: root.slow ? qsTr("Still starting…  B, Esc or a click goes back to the home") : qsTr("Starting…")
            color: "#aaffffff"
            font.pixelSize: Math.round(root.unit * 2)
        }
    }
}
