import QtQuick
import QtQuick.Controls
import Couch

Rectangle {
    id: root
    anchors.fill: parent
    color: theme.background
    visible: shown
    property real unit: 10
    property var keyNames
    property bool shown: false
    property string path
    property string folderName
    property var history: []
    property var contents: []
    property int selected: 0
    property bool loading: false
    property bool readable: true
    property var photos: []
    property int photo: -1
    signal notice(string message)
    property string pendingMount: ""
    Connections {
        target: drives
        function onMounted(name, path) {
            if (!root.shown || root.pendingMount !== name || !path) return
            root.pendingMount = ""
            root.history = [...root.history, {path: root.path, name: root.folderName, index: root.selected}]
            root.navigate(path, name, 0)
        }
        function onMountFailed(name) { if (root.pendingMount === name) root.pendingMount = "" }
    }

    readonly property var places: fileBrowser.places().concat(drives.list.map(drive =>
        ({name: drive.name, path: drive.path, device: drive.device, kind: "drive"})))
    readonly property var entries: path ? contents : places
    // The places column on the left: where the controller is, and which
    // place it rests on.
    property bool inPlaces: false
    property int placeIndex: 0
    readonly property int columns: 5
    readonly property var selectedEntry: entries[selected] || ({})

    function iconFor(kind) {
        return ({drive: "usb", folder: "folder", image: "photo", video: "film", audio: "music"})[kind] || "file"
    }

    function open(start, name) {
        shown = true
        inPlaces = !start
        placeIndex = Math.max(0, places.findIndex(place => place.path === start))
        photo = -1
        photos = []
        history = []
        navigate(start || "", name || "", 0)
    }

    function navigate(folder, name, index) {
        loading = !!folder
        path = folder
        folderName = name
        selected = index
        readable = true
        contents = []
        if (folder)
            fileBrowser.list(folder)
        else
            shift(0)
    }

    function reveal() {
        if (entries.length)
            list.positionViewAtIndex(selected, GridView.Contain)
    }

    function shift(step) {
        selected = Math.max(0, Math.min(entries.length - 1, selected + step))
        reveal()
    }

    function openEntry() {
        const entry = selectedEntry
        switch (entry.kind) {
        case "drive":
            // Plugged in but not mounted: mount it, then go in.
            if (!entry.path && entry.device) {
                pendingMount = entry.name
                drives.mount(entry.device)
                break
            }
        case "folder":
            history = [...history, {path: path, name: folderName, index: selected}]
            navigate(entry.path, entry.name, 0)
            break
        case "image":
            photos = entries.filter(item => item.kind === "image")
            photo = photos.findIndex(item => item.path === entry.path)
            photoChrome.restart()
            break
        case "video":
        case "audio":
            backend.openCommand(entry.name, entry.kind === "audio" ? "music" : "film",
                                fileBrowser.playCommand(entry.path, entry.kind === "audio"))
            break
        case "other":
            notice(qsTr("Choose Open in Files to use another app"))
            break
        }
    }

    function back() {
        if (history.length) {
            const previous = history[history.length - 1]
            history = history.slice(0, -1)
            navigate(previous.path, previous.name, previous.index)
        } else {
            shown = false
        }
    }

    readonly property bool hasOptions: !inPlaces && photo < 0 && !menu.shown
        && (!!path || selectedEntry.kind === "drive" || selectedEntry.kind === "folder")
    function options() {
        if (path || selectedEntry.kind === "drive" || selectedEntry.kind === "folder")
            menu.open(0)
    }

    function handle(button) {
        if (menu.shown) { menu.handle(button); return }
        if (photo >= 0) {
            photoChrome.restart()
            if (button === Gamepad.Back) {
                // Back in the folder on the photo last seen, not the first.
                const seen = entries.findIndex(item => item.path === photos[photo].path)
                if (seen >= 0) selected = seen
                photo = -1
                Qt.callLater(reveal)
            }
            else if (button === Gamepad.Left) photo = (photo + photos.length - 1) % photos.length
            else if (button === Gamepad.Right) photo = (photo + 1) % photos.length
            return
        }
        if (inPlaces) {
            if (button === Gamepad.Up) placeIndex = Math.max(0, placeIndex - 1)
            else if (button === Gamepad.Down) placeIndex = Math.min(places.length - 1, placeIndex + 1)
            else if (button === Gamepad.Back) shown = false
            else if ((button === Gamepad.Accept || button === Gamepad.Right) && places[placeIndex]) {
                const place = places[placeIndex]
                history = []
                if (place.kind === "drive" && !place.path && place.device) {
                    pendingMount = place.name
                    drives.mount(place.device)
                } else {
                    navigate(place.path, place.name, 0)
                }
                inPlaces = false
            }
            return
        }
        if (button === Gamepad.Back) back()
        else if (button === Gamepad.Options) options()
        else if (button === Gamepad.Accept && !loading) openEntry()
        else if (button === Gamepad.Up) { if (selected >= columns) shift(-columns) }
        else if (button === Gamepad.Down) { if (selected + columns < entries.length) shift(columns); else if (Math.floor(selected / columns) < Math.floor((entries.length - 1) / columns)) shift(entries.length - 1 - selected) }
        else if (button === Gamepad.Left) { if (selected % columns === 0) inPlaces = true; else shift(-1) }
        else if (button === Gamepad.Right) shift(1)
    }

    onEntriesChanged: if (shown && !loading) Qt.callLater(() => shift(0))

    Connections {
        target: fileBrowser
        function onListed(folder, items, canRead) {
            if (!root.shown || folder !== root.path) return
            root.loading = false
            root.readable = canRead
            root.contents = items
            root.shift(0)
        }
    }

    // Where you are, as a path in the pill.
    SectionPill {
        id: heading
        anchors { top: parent.top; left: parent.left; topMargin: root.unit * 4.8; leftMargin: root.unit * 8.9 }
        unit: root.unit
        mode: "path"
        compact: false
        items: {
            const list = [{ label: qsTr("Files") }]
            for (const step of root.history)
                if (step.path) list.push({ label: step.name })
            if (root.path) list.push({ label: root.folderName })
            return list
        }
        current: items.length - 1
        onPicked: (index) => { if (index < items.length - 1) root.back() }
    }

    // The places, in a column on the left.
    Column {
        id: placesColumn
        anchors { top: heading.bottom; left: heading.left; topMargin: root.unit * 3.2 }
        width: root.unit * 33.3
        spacing: root.unit * 0.6
        Label {
            text: qsTr("Places")
            color: theme.textFaint
            font.pixelSize: Math.round(root.unit * 1.9)
            font.weight: Font.Bold
            font.capitalization: Font.AllUppercase
            font.letterSpacing: root.unit * 0.12
            leftPadding: root.unit * 1.6
            bottomPadding: root.unit * 0.6
        }
        Repeater {
            model: root.shown ? root.places : []
            delegate: Rectangle {
                required property var modelData
                required property int index
                readonly property bool here: root.path !== "" && modelData.path !== "" && root.path.startsWith(modelData.path)
                    && root.places.findIndex(place => place.path && root.path.startsWith(place.path) && place.path.length > modelData.path.length) < 0
                readonly property bool picked: root.inPlaces && index === root.placeIndex
                width: placesColumn.width
                height: root.unit * 5.6
                radius: theme.radius
                color: picked ? theme.surfaceStrong : here ? theme.surface : "transparent"
                FocusRing { shown: parent.picked; gapColor: theme.background }
                Glyph {
                    id: placeGlyph
                    anchors { left: parent.left; leftMargin: root.unit * 1.6; verticalCenter: parent.verticalCenter }
                    size: root.unit * 2.6
                    name: modelData.kind === "drive" ? "usb" : index === 0 ? "home"
                        : modelData.path.endsWith("/Videos") ? "film" : modelData.path.endsWith("/Music") ? "music"
                        : modelData.path.endsWith("/Pictures") ? "photo" : "folder"
                    color: parent.here || parent.picked ? theme.foreground : theme.textMuted
                }
                FitLabel {
                    anchors { left: placeGlyph.right; leftMargin: root.unit * 1.4; right: parent.right; rightMargin: root.unit; verticalCenter: parent.verticalCenter }
                    active: parent.picked
                    text: modelData.name
                    textFormat: Text.PlainText
                    color: parent.here || parent.picked ? theme.foreground : theme.textMuted
                    font.pixelSize: Math.round(root.unit * 2.2)
                    font.weight: parent.picked ? Font.Bold : Font.Medium
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: { root.inPlaces = true; root.placeIndex = index; root.handle(Gamepad.Accept) }
                }
            }
        }
    }

    // The folder, as a grid of previews.
    GridView {
        id: list
        anchors { top: placesColumn.top; bottom: parent.bottom; left: placesColumn.right; right: parent.right
                  leftMargin: root.unit * 3.7; rightMargin: root.unit * 8.9; bottomMargin: root.unit * 11 }
        clip: true
        cellWidth: Math.floor(width / root.columns)
        cellHeight: root.unit * 21
        topMargin: root.unit * 1.2
        model: root.shown && root.photo < 0 && root.path ? root.entries : []
        currentIndex: root.selected
        delegate: Item {
            id: entry
            required property var modelData
            required property int index
            readonly property bool selected: index === root.selected && !root.inPlaces
            width: list.cellWidth
            height: list.cellHeight
            property url thumbnail: modelData.kind === "image" ? modelData.url : ""

            Component.onCompleted: if (modelData.kind === "video") fileBrowser.thumbnail(modelData.path)
            Connections {
                target: fileBrowser
                enabled: entry.modelData.kind === "video"
                function onThumbnailReady(path, source) {
                    if (path === entry.modelData.path) entry.thumbnail = source
                }
            }

            Rectangle {
                id: preview
                anchors.horizontalCenter: parent.horizontalCenter
                y: root.unit * 1.2
                width: parent.width - root.unit * 3
                height: root.unit * 13.9
                radius: theme.radius
                color: theme.surface
                scale: entry.selected ? 1.05 : 1
                Behavior on scale { NumberAnimation { duration: root.ms(120); easing.type: Easing.OutCubic } }
                FocusRing { shown: entry.selected; gapColor: theme.background }
                RoundedArtwork {
                    id: artwork
                    anchors.fill: parent
                    asynchronous: true
                    source: entry.thumbnail
                    sourceSize: Qt.size(width * 2, height * 2)
                    visible: status === Image.Ready
                }
                Glyph {
                    anchors.centerIn: parent
                    size: root.unit * 5
                    name: root.iconFor(entry.modelData.kind)
                    color: entry.selected ? theme.foreground : theme.textMuted
                    visible: !artwork.visible
                }
            }
            FitLabel {
                anchors { top: preview.bottom; topMargin: root.unit * 1.2; left: preview.left; right: preview.right }
                horizontalAlignment: Text.AlignHCenter
                active: entry.selected
                text: entry.modelData.name
                textFormat: Text.PlainText
                color: entry.selected ? theme.foreground : theme.textMuted
                font.pixelSize: Math.round(root.unit * 2.05)
                font.weight: entry.selected ? Font.Bold : Font.Medium
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: mouse => {
                    root.inPlaces = false
                    root.selected = entry.index
                    if (mouse.button === Qt.RightButton) root.options()
                    else root.openEntry()
                }
            }
        }
    }

    Label {
        anchors.centerIn: list
        visible: root.path !== "" && (root.loading || !root.entries.length)
        text: root.loading ? qsTr("Loading folder…")
              : root.readable ? qsTr("This folder is empty") : qsTr("Could not read this folder")
        color: theme.textMuted
        font.pixelSize: Math.round(root.unit * 2.5)
    }
    Label {
        anchors.centerIn: list
        visible: root.path === ""
        text: qsTr("Pick a place on the left")
        color: theme.textMuted
        font.pixelSize: Math.round(root.unit * 2.5)
    }

    HintBar {
        id: hints
        anchors { left: parent.left; bottom: parent.bottom; leftMargin: root.unit * 8.9; bottomMargin: root.unit * 4.1 }
        unit: root.unit
        visible: root.photo < 0
        hints: root.inPlaces
            ? [{key: root.keyNames.accept, label: qsTr("Open"), action: () => root.handle(Gamepad.Accept)},
               {key: root.keyNames.back, label: qsTr("Back"), action: () => root.handle(Gamepad.Back)}]
            : [{key: root.keyNames.accept, label: qsTr("Open"), action: () => root.handle(Gamepad.Accept)},
               {key: "←", label: qsTr("Places")},
               {key: root.keyNames.edit, label: qsTr("Options"), action: () => root.options()},
               {key: root.keyNames.back, label: qsTr("Up a level"), action: () => root.back()}]
    }

    MenuSheet {
        id: menu
        unit: root.unit
        title: qsTr("Options")
        choices: [{id: "files", label: qsTr("Open in Files")}]
        onPicked: () => {
            const entry = root.selectedEntry
            const folder = entry.kind === "folder" || entry.kind === "drive"
            close()
            backend.openFolder(folder ? entry.name : root.folderName, folder ? entry.path : root.path)
        }
    }

    Rectangle {
        anchors.fill: parent
        visible: root.photo >= 0
        color: theme.background

        Image {
            anchors.fill: parent
            source: root.photo >= 0 ? root.photos[root.photo].url : ""
            asynchronous: true
            sourceSize: Qt.size(width, height)
            fillMode: Image.PreserveAspectFit
        }
        // For the mouse: a click on the left half goes to the previous
        // photo, on the right half to the next; the wheel pages too, and a
        // right click goes back to the folder.
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            cursorShape: Qt.PointingHandCursor
            onClicked: (mouse) => root.handle(mouse.button === Qt.RightButton ? Gamepad.Back
                                              : mouse.x < width / 2 ? Gamepad.Left : Gamepad.Right)
            onWheel: (wheel) => { if (wheel.angleDelta.y !== 0) root.handle(wheel.angleDelta.y > 0 ? Gamepad.Left : Gamepad.Right) }
        }
        // The photo fills the screen; a press brings its name and the hints
        // back for three seconds.
        Timer { id: photoChrome; interval: 3000 }
        Rectangle {
            anchors { top: parent.top; horizontalCenter: parent.horizontalCenter; topMargin: root.unit * 4.8 }
            visible: photoChrome.running && root.photo >= 0
            width: photoInfo.implicitWidth + root.unit * 4
            height: root.unit * 5.4
            radius: theme.radius
            color: theme.panel
            border.color: theme.panelBorder
            border.width: theme.borderWidth
            Label {
                id: photoInfo
                anchors.centerIn: parent
                textFormat: Text.PlainText
                text: root.photo >= 0 ? root.photos[root.photo].name + "  ·  " + (root.photo + 1) + " / " + root.photos.length : ""
                color: theme.foreground
                font.pixelSize: Math.round(root.unit * 2.2)
            }
        }
        HintBar {
            anchors { left: parent.left; bottom: parent.bottom; leftMargin: root.unit * 8.9; bottomMargin: root.unit * 4.1 }
            visible: photoChrome.running
            unit: root.unit
            hints: [{key: "← →", label: qsTr("Previous / next photo")},
                    {key: root.keyNames.back, label: qsTr("Back"), action: () => root.handle(Gamepad.Back)}]
        }
    }
}
