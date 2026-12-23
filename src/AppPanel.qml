import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Window
import Couch

// The panel over an app: the return combo held inside one of Couch's apps
// opens it on the right, and the app stays on screen behind it, a little
// dimmed. Back to the app, the home, another open app, sound, close or
// force close it, and power, without leaving what is playing. Held again,
// the combo goes on to the home.
//
// It is a layer-shell surface on the overlay layer (main.cpp sets that up),
// so it shows over full screen apps and takes the keyboard while it is up.
ApplicationWindow {
    id: root
    // Right-to-left languages mirror the whole window: the Translator
    // sets the application's direction from Omarchy's language registry.
    Binding { target: root.contentItem; property: "LayoutMirroring.enabled"; value: Qt.application.layoutDirection === Qt.RightToLeft }
    Binding { target: root.contentItem; property: "LayoutMirroring.childrenInherit"; value: true }
    visible: backend.panelShown
    color: "transparent"
    title: qsTr("Couch panel")
    font.family: theme.fontFamily

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent

    readonly property real unit: height / 100 * backend.uiScale / 100
    function ms(value) { return theme.motion ? value : 0 }
    // Up from the first row goes to the last, and down from the last to
    // the first, on a single press. A held button (the controller repeats
    // every ~110 ms) stops at the end instead of looping round and round.
    property double lastStep: 0
    property int lastDirection: 0
    function wrapStep(index, count, direction) {
        const now = Date.now()
        const held = direction === lastDirection && now - lastStep < 250
        lastStep = now
        lastDirection = direction
        const next = index + direction
        if (next < 0) return held ? 0 : count - 1
        if (next >= count) return held ? count - 1 : 0
        return next
    }

    readonly property var app: backend.panelIndex >= 0 ? backend.running[backend.panelIndex] : null
    property string page: ""          // "", "switch", or "power"
    property int current: 0

    // The keys of whatever was used last, like on the home screen.
    property bool usingPad: gamepad.inUse

    readonly property var mainRows: {
        const rows = [{ id: "resume", icon: "back", label: root.app ? qsTr("Back to %1").arg(root.app.name) : qsTr("Resume") },
                      { id: "home", icon: "home", label: qsTr("Home") }]
        if (backend.running.length > 1)
            rows.push({ id: "switch", icon: "switch", label: qsTr("Switch to"), hint: "›" })
        rows.push({ id: "close", icon: "close", label: qsTr("Close app") },
                  { id: "forceClose", icon: "force", label: qsTr("Force close"), confirm: true, danger: true })
        rows.push({ id: "volume", icon: "volume", label: qsTr("Volume"), section: qsTr("Controls") })
        if (system.outputCount > 1)
            rows.push({ id: "output", icon: "output", label: qsTr("Audio output") })
        rows.push({ id: "keyboard", icon: "keyboard", label: qsTr("Keyboard") },
                  { id: "mouse", icon: "mouse", label: qsTr("Mouse mode") },
                  { id: "help", icon: "help", label: qsTr("Help"), hint: "›", section: " " },
                  { id: "power", icon: "power", label: qsTr("Power"), hint: "›" })
        return rows
    }
    readonly property var switchRows: backend.running
        .map((app, i) => ({ id: "app", icon: "apps", runningIndex: i, label: app.name }))
        .filter((row) => row.runningIndex !== backend.panelIndex)
    readonly property var powerRows: [
        { id: "suspend", icon: "sleep", label: qsTr("Sleep") },
        { id: "reboot", icon: "restart", label: qsTr("Restart"), confirm: true },
        { id: "poweroff", icon: "power", label: qsTr("Shut down"), confirm: true }
    ]
    readonly property var rows: page === "switch" ? switchRows : page === "power" ? powerRows : mainRows
    readonly property string pageTitle: page === "switch" ? qsTr("Switch to") : page === "power" ? qsTr("Power") : page === "help" ? qsTr("Controls") : ""

    onVisibleChanged: {
        if (visible) {
            page = backend.panelStartPage
            current = 0
            system.refreshAudio()
            now = new Date()
            enter.restart()
        }
    }
    property date now: new Date()
    Timer { interval: 5000; running: root.visible; repeat: true; onTriggered: root.now = new Date() }
    onRowsChanged: current = Math.max(0, Math.min(current, rows.length - 1))

    function openPage(name) {
        page = name
        current = 0
    }

    function hint(row, selected) {
        if (row.id === "volume")
            return system.muted ? qsTr("Muted") : system.volume + "%"
        if (row.id === "output")
            return selected ? "‹  " + system.output + "  ›" : system.output
        return row.hint || ""
    }

    // What cannot be undone asks first, with Cancel picked.
    function choose(row) {
        if (row.confirm && !confirm.shown) {
            confirm.row = row
            if (row.id === "forceClose")
                confirm.open(qsTr("Force close %1?").arg(app ? app.name : ""),
                             qsTr("%1 stops at once. Anything not saved is lost.").arg(app ? app.name : ""), qsTr("Close now"), true)
            else if (row.id === "reboot")
                confirm.open(qsTr("Restart?"), qsTr("Open apps close and the box starts again."), qsTr("Restart"), false)
            else
                confirm.open(qsTr("Shut down?"), qsTr("Open apps close and the box turns off."), qsTr("Shut down"), false)
            return
        }
        switch (row.id) {
        case "resume": backend.hidePanel(); break
        case "home": backend.panelHome(); break
        case "switch": openPage("switch"); break
        case "power": openPage("power"); break
        case "help": openPage("help"); break
        case "volume": system.toggleMute(); break
        case "output": system.nextOutput(); break
        case "keyboard": backend.showKeyboard(); break
        case "mouse": backend.toggleMouseMode(); break
        case "close": { const at = backend.panelIndex; backend.hidePanel(); backend.closeRunning(at); break }
        case "forceClose": { const at = backend.panelIndex; backend.hidePanel(); backend.forceCloseRunning(at); break }
        case "app": { const at = row.runningIndex; backend.hidePanel(); backend.resume(at); break }
        case "suspend": case "reboot": case "poweroff": backend.hidePanel(); backend.power(row.id); break
        }
    }

    function handle(button) {
        sounds.pressed(button)
        if (confirm.shown) { confirm.handle(button); return }
        // The help pages with left and right; back leaves it.
        if (page === "help") {
            if (button === Gamepad.Back) openPage("")
            else if (button === Gamepad.Home) backend.panelHome()
            else helpContent.handle(button)
            return
        }
        const row = rows[current]
        switch (button) {
        case Gamepad.Up: current = wrapStep(current, rows.length, -1); break
        case Gamepad.Down: current = wrapStep(current, rows.length, 1); break
        case Gamepad.Left:
        case Gamepad.Right:
            if (row && row.id === "mouse")
                backend.toggleMouseMode()
            else if (row && row.id === "volume")
                system.changeVolume(button === Gamepad.Right ? 5 : -5)
            else if (row && row.id === "output")
                system.nextOutput(button === Gamepad.Right ? 1 : -1)
            else if (button === Gamepad.Left && page !== "")
                openPage("")
            break
        case Gamepad.Accept: if (row) choose(row); break
        case Gamepad.Back:
            if (page !== "") openPage("")
            else backend.hidePanel()
            break
        case Gamepad.Home: backend.panelHome(); break
        }
    }

    Connections {
        target: gamepad
        enabled: root.visible
        function onPressed(button) { root.usingPad = true; root.handle(button) }
    }

    Shortcut { sequence: "Up"; onActivated: { root.usingPad = false; root.handle(Gamepad.Up) } }
    Shortcut { sequence: "Down"; onActivated: { root.usingPad = false; root.handle(Gamepad.Down) } }
    Shortcut { sequence: "Left"; onActivated: { root.usingPad = false; root.handle(Gamepad.Left) } }
    Shortcut { sequence: "Right"; onActivated: { root.usingPad = false; root.handle(Gamepad.Right) } }
    Shortcut { sequences: ["Return", "Enter", "Select", "Space"]; onActivated: { root.usingPad = false; if (!voice.accept()) root.handle(Gamepad.Accept) } }
    Shortcut { sequences: ["Escape", "Backspace", "Back"]; onActivated: { root.usingPad = false; root.handle(Gamepad.Back) } }
    Shortcut { sequence: "H"; onActivated: { root.usingPad = false; root.handle(Gamepad.Home) } }
    // The mouse's back button, like B. On top of everything, taking only
    // that button, so clicks still reach the rows.
    MouseArea {
        anchors.fill: parent
        z: 1000
        acceptedButtons: Qt.BackButton
        onPressed: { root.usingPad = false; root.handle(Gamepad.Back) }
    }

    // The app behind, lightly veiled, stays in view on the left; a click on
    // it goes back to the app.
    Rectangle {
        id: shade
        anchors.fill: parent
        opacity: 0
        color: theme.scrim
        MouseArea { anchors.fill: parent; onClicked: backend.hidePanel() }
    }

    PanelSurface {
        id: card
        // Fuller than Omarchy's in Glassy: behind it is an app, perhaps a
        // bright one.
        color: theme.glassy ? Qt.rgba(theme.panel.r, theme.panel.g, theme.panel.b, Math.max(theme.panel.a, 0.9)) : theme.panel
        readonly property real gap: theme.gapsOut * root.unit / 2
        anchors { top: parent.top; bottom: parent.bottom; right: parent.right; margins: gap }
        // Wider for the help, whose table needs the room.
        width: root.page === "help" ? Math.min(root.width * 0.72, root.unit * 112) : Math.min(root.width - 2 * gap, root.unit * 66.7)
        Behavior on width { NumberAnimation { duration: root.ms(160); easing.type: Easing.OutCubic } }
        opacity: 0
        transform: Translate { id: slide; x: root.unit * 3.7 }
        MouseArea { anchors.fill: parent } // clicks on the card stay on it

        // Where the panel is, then the app's name or the page.
        Column {
            id: header
            anchors { top: parent.top; left: parent.left; right: parent.right; margins: root.unit * 3.7 }
            spacing: root.unit * 0.4
            Label {
                width: parent.width
                text: root.page === "" ? qsTr("Over an app")
                                       : (root.app ? root.app.name : "") + "  ›  " + root.pageTitle
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: theme.textFaint
                font.pixelSize: Math.round(root.unit * 2.05)
                MouseArea { anchors.fill: parent; enabled: root.page !== ""; cursorShape: Qt.PointingHandCursor; onClicked: root.openPage("") }
            }
            FitLabel {
                width: parent.width
                text: root.page === "" ? (root.app ? root.app.name : "") : root.pageTitle
                textFormat: Text.PlainText
                active: root.visible
                color: theme.foreground
                font.pixelSize: Math.round(root.unit * 3.5)
                font.weight: Font.ExtraBold
            }
        }

        HelpContent {
            id: helpContent
            visible: root.page === "help"
            startSection: root.page === "help" ? "app" : ""
            unit: root.unit * 0.85
            anchors { top: list.top; left: list.left; right: list.right; bottom: list.bottom }
        }

        Flickable {
            id: list
            visible: root.page !== "help"
            contentWidth: width
            contentHeight: column.implicitHeight

            function follow() {
                const item = rowRepeater.itemAt(root.current)
                if (!item) return
                if (item.y < contentY) contentY = item.y
                else if (item.y + item.height > contentY + height)
                    contentY = item.y + item.height - height + column.ringRoom
            }

            Connections {
                target: root
                function onCurrentChanged() { Qt.callLater(list.follow) }
                function onRowsChanged() { Qt.callLater(list.follow) }
            }
            anchors { top: header.bottom; left: parent.left; right: parent.right; bottom: parent.bottom
                      topMargin: root.unit * 2.4; leftMargin: root.unit * 3.7; rightMargin: root.unit * 3.7; bottomMargin: root.unit * 3 }
            clip: true

            Column {
                id: column
                // Room for the focus ring, which the scrolling clips.
                readonly property real ringRoom: Math.max(root.unit * 0.8, theme.borderWidth * 5 + 2)
                x: ringRoom
                width: parent.width - 2 * ringRoom
                topPadding: ringRoom
                spacing: root.unit * 0.6
                Repeater {
                    id: rowRepeater
                    // Built only while the panel shows: it is a window of its
                    // own that stays hidden most of the time.
                    model: root.visible ? root.rows : []
                    delegate: Column {
                        id: rowItem
                        readonly property bool selected: index === root.current
                        readonly property bool danger: !!modelData.danger
                        width: column.width
                        spacing: root.unit * 0.6

                        Label {
                            visible: !!modelData.section
                            text: (modelData.section || "").trim()
                            color: theme.textFaint
                            font.pixelSize: Math.round(root.unit * 1.9)
                            font.weight: Font.Bold
                            font.capitalization: Font.AllUppercase
                            font.letterSpacing: root.unit * 0.12
                            leftPadding: root.unit * 1.6
                            topPadding: root.unit * 1.4
                        }

                        Rectangle {
                            width: parent.width
                            height: root.unit * 6.3
                            radius: theme.radius
                            // Nothing grows in a panel: the picked row
                            // changes its fill and wears the ring.
                            color: rowItem.selected ? theme.surfaceStrong : "transparent"
                            FocusRing { shown: rowItem.selected; gapColor: theme.panel }

                            Glyph {
                                id: rowIcon
                                anchors { left: parent.left; leftMargin: root.unit * 1.6; verticalCenter: parent.verticalCenter }
                                width: root.unit * 3; height: width
                                size: root.unit * 2.8
                                name: modelData.icon || ""
                                text: modelData.id === "volume" ? system.volumeGlyph : name ? theme.glyph(name) : ""
                                color: rowItem.danger || (modelData.id === "volume" && system.muted) ? theme.urgent
                                     : rowItem.selected ? theme.foreground : theme.textMuted
                            }
                            FitLabel {
                                anchors { left: rowIcon.right; leftMargin: root.unit * 1.6; right: trailing.left; rightMargin: root.unit * 2
                                          verticalCenter: parent.verticalCenter }
                                active: rowItem.selected
                                text: modelData.label
                                textFormat: Text.PlainText
                                color: rowItem.danger ? theme.urgent : theme.foreground
                                font.pixelSize: Math.round(root.unit * 2.3)
                                font.weight: rowItem.selected ? Font.Bold : Font.Medium
                            }
                            Row {
                                id: trailing
                                anchors { right: parent.right; rightMargin: root.unit * 1.8; verticalCenter: parent.verticalCenter }
                                spacing: root.unit * 1.4
                                // The volume bar.
                                Rectangle {
                                    visible: modelData.id === "volume"
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: root.unit * 16.7
                                    height: root.unit * 0.8
                                    radius: theme.radius > 0 ? height / 2 : 0
                                    color: theme.surface
                                    Rectangle {
                                        width: parent.width * Math.min(1, system.volume / 100)
                                        height: parent.height
                                        radius: parent.radius
                                        color: system.muted ? theme.textFaint : theme.accent
                                        Behavior on width { NumberAnimation { duration: root.ms(120) } }
                                    }
                                }
                                FitLabel {
                                    visible: text !== "" && modelData.id !== "mouse"
                                    anchors.verticalCenter: parent.verticalCenter
                                    // The row's name comes first: the value gives way.
                                    width: Math.min(implicitWidth, column.width * 0.4)
                                    active: rowItem.selected
                                    text: root.hint(modelData, rowItem.selected)
                                    textFormat: Text.PlainText
                                    color: rowItem.selected ? theme.foreground : theme.textMuted
                                    font.pixelSize: Math.round(root.unit * 2.1)
                                }
                                // Mouse mode is a switch.
                                Rectangle {
                                    visible: modelData.id === "mouse"
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: root.unit * 5.6
                                    height: root.unit * 3.2
                                    radius: theme.radius > 0 ? height / 2 : 0
                                    color: backend.mouseMode ? theme.accent : theme.surface
                                    border.color: theme.panelBorder
                                    border.width: backend.mouseMode ? 0 : theme.borderWidth
                                    Rectangle {
                                        width: parent.height - root.unit * 0.8
                                        height: width
                                        radius: theme.radius > 0 ? height / 2 : 0
                                        anchors.verticalCenter: parent.verticalCenter
                                        x: backend.mouseMode ? parent.width - width - root.unit * 0.4 : root.unit * 0.4
                                        color: backend.mouseMode ? theme.accentForeground : theme.textMuted
                                    }
                                }
                            }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: (mouse) => {
                                    root.usingPad = false
                                    root.current = index
                                    const v = trailing.mapToItem(this, 0, 0)
                                    // On the volume row a click on the bar sets the level,
                                    // as in the quick panel; the wheel over the bar steps it,
                                    // and anywhere else scrolls, so passing by changes nothing.
                                    if (modelData.id === "volume" && mouse.x >= v.x)
                                        system.changeVolume(Math.round(((mouse.x - v.x) / (root.unit * 16.7) * 100 - system.volume) / 5) * 5)
                                    else
                                        root.choose(modelData)
                                }
                                onWheel: (wheel) => {
                                    const v = trailing.mapToItem(this, 0, 0)
                                    if (modelData.id !== "volume" || wheel.x < v.x || wheel.angleDelta.y === 0) { wheel.accepted = false; return }
                                    system.changeVolume(wheel.angleDelta.y > 0 ? 5 : -5)
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // The keys' hints, bottom left as everywhere.
    HintBar {
        id: hints
        anchors { left: parent.left; bottom: parent.bottom; leftMargin: root.unit * 8.9; bottomMargin: root.unit * 4.1 }
        maxWidth: card.x - root.unit * 11
        opacity: card.opacity
        visible: !confirm.shown
        unit: root.unit
        hints: {
            const pad = root.usingPad
            const row = root.rows[root.current]
            // Each hint is also a button for the mouse.
            const list = [{ key: pad ? "B" : theme.glyph("back"), label: root.page === "" ? qsTr("Back to the app") : qsTr("Back"),
                            action: () => root.handle(Gamepad.Back) }]
            if (root.page === "help")
                list.unshift({ key: "← →", label: qsTr("Section"), action: () => root.handle(Gamepad.Right) })
            if (row && row.id === "volume" && root.page !== "help")
                list.unshift({ key: "← →", label: qsTr("Volume") }, { key: pad ? "A" : "OK", label: qsTr("Mute"), action: () => system.toggleMute() })
            list.push({ key: pad ? backend.returnCombo : "Home", label: qsTr("Home"), action: () => backend.panelHome() })
            return list
        }
    }

    ConfirmDialog {
        id: confirm
        unit: root.unit
        property var row: ({})
        onAccepted: root.choose(row)
    }

    // In: the veil fades up and the card comes in a short way from the right.
    ParallelAnimation {
        id: enter
        NumberAnimation { target: shade; property: "opacity"; from: 0; to: 0.45; duration: root.ms(180); easing.type: Easing.OutCubic }
        NumberAnimation { target: card; property: "opacity"; from: 0; to: 1; duration: root.ms(180); easing.type: Easing.OutCubic }
        NumberAnimation { target: slide; property: "x"; from: root.unit * 3.7; to: 0; duration: root.ms(180); easing.type: Easing.OutCubic }
    }
}
