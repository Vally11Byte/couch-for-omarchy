import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Couch

// The whole home screen and its sheets. Main.qml loads it in the
// background, behind the opening animation, so the window shows at once.
Item {
    id: win
    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent

    // Everything scales with the screen height, so a 4K TV and a 1080p one
    // look the same from the couch.
    // Everything is sized from this; Settings → Size and edges scales it.
    readonly property real unit: height / 100 * backend.uiScale / 100
    property bool moving: false
    property string toast: ""
    property bool confirmRemove: false

    // The quick panel (sound, Bluetooth, desktop, terminal, settings, power)
    // opens with the same held combo that brings the TV back, pressed on the
    // TV itself, or with Esc. The home screen stays clean, and the panel is
    // one gesture away however many apps the row holds.
    function escapePressed() {
        if (launchOverlay.visible)
            launchOverlay.cancel()
        else if (homeConfirm.shown || aiPage.shown || help.shown || releaseNotes.shown || quickPanel.shown || addSheet.shown || searchPage.shown || libraryPage.shown || detailPage.shown || colorSheet.shown || moving
                || tileMenu.shown || engineMenu.shown || quitSheet.shown || rowsSheet.shown || watchingSettings.shown || filesPage.shown)
            handle(Gamepad.Back)
        else if (tv.tvAppShown)
            tv.returnToPc() // the TV shows one of its own apps: back to the PC
        else
            quickPanel.open()
    }
    // The mouse's back button: back out of whatever is open; on the bare
    // home it does nothing, so it never opens the panel by surprise.
    function escapeBack() {
        usingPad = false
        // While typing, B on the on-screen keyboard deletes a letter; the
        // mouse's back button leaves the typing instead.
        if (launchOverlay.visible) launchOverlay.cancel()
        else if (quickPanel.typing) quickPanel.dismissTyping()
        else if (rowsSheet.typing) rowsSheet.dismissEditor()
        else if (watchingSettings.typing) watchingSettings.dismissEditor()
        else if (addSheet.keyboardShown) addSheet.dismissKeyboard()
        else if (searchPage.keyboardShown) searchPage.dismissKeyboard()
        else handle(Gamepad.Back)
    }
    // The home's sections, one above the other, numbered in the pill at
    // the top: Resume (apps in progress and what to keep watching), the
    // rows of tiles in the user's order, Drives while one is plugged in,
    // and Files. A section with nothing in it is left out and the numbers
    // close up.
    readonly property var runningItems: backend.running.map((app, i) =>
        Object.assign({ kind: "running", runningIndex: i, running: true }, app,
                      { color: app.color || theme.actionTile }))
    // USB sticks and drives, while one is plugged in.
    readonly property var driveItems: drives.list.map((drive) =>
        ({ kind: "drive", name: drive.name, path: drive.path, device: drive.device, mounted: drive.mounted, size: drive.size }))
    // Files opens on its places, one tile each.
    readonly property var placeItems: {
        translator.language
        return fileBrowser.places().map((place, i) => ({
            kind: "place", name: place.name, path: place.path,
            glyph: i === 0 ? "home" : place.path.endsWith("/Videos") ? "film" : place.path.endsWith("/Music") ? "music"
                 : place.path.endsWith("/Pictures") ? "photo" : "folder" }))
    }
    readonly property var homeRows: {
        const layout = rows.list
        const grouped = new Map(layout.map(row => [row.id, []]))
        grouped.get("games").push(...backend.games.map((game, i) =>
            ({ kind: "steam", key: "steam:" + game.id, gameIndex: i, name: game.name, art: game.art, color: theme.plainTile })))
        // Files has a section of its own now, so its old tile stays out.
        backend.tiles.forEach(tile => { if (tile.action !== "files") (grouped.get(tile.row) || grouped.get("apps")).push(tile) })
        const result = []
        let resumeAdded = false
        let placesAdded = false
        const addPlaces = () => {
            if (placesAdded) return
            placesAdded = true
            const drivesRow = layout.find(entry => entry.id === "drives")
            if (driveItems.length && !hidden.has("drives"))
                result.push({ key: "drives", title: drivesRow ? rowTitle(drivesRow) : qsTr("Drives"), glyph: "usb", items: driveItems, adds: false })
            result.push({ key: "files", title: qsTr("Files"), glyph: "folder", items: placeItems, adds: false })
        }
        const hidden = new Set(layout.filter(row => row.hidden).map(row => row.id))
        for (const row of layout) {
            if (row.hidden)
                continue
            if (row.id === "running" || row.id === "watching") {
                if (resumeAdded) continue
                resumeAdded = true
                const items = [...(hidden.has("running") ? [] : runningItems), ...(hidden.has("watching") ? [] : watching.items)]
                if (items.length)
                    result.push({ key: "resume", title: rowTitle({ id: "watching", title: qsTr("Resume") }), glyph: "resume", items: items, adds: false })
                continue
            }
            // The newest films and series of Jellyfin and Kodi.
            if (row.id === "library-films" || row.id === "library-series") {
                const items = row.id === "library-films" ? watching.films : watching.series
                if (items.length)
                    result.push({ key: row.id, title: rowTitle(row), glyph: rowsSheet.glyphFor(row), adds: false,
                                  items: items.concat([{ kind: "all", series: row.id === "library-series", name: qsTr("See all") }]) })
                continue
            }
            // Drives and Files come right after Games, before the user's
            // own rows.
            if (row.id === "drives")
                continue
            // The Browser closes the row until the user moves it; + Add always.
            const natural = grouped.get(row.id).filter(tile => tile.action !== "browser")
                .concat(grouped.get(row.id).filter(tile => tile.action === "browser"))
            const items = backend.arranged(natural.map(tile => tile.key))
                .reduce((all, key) => all.concat(natural.filter(tile => tile.key === key)), [])
            items.push({ kind: "add", row: row.id, name: qsTr("Add") })
            result.push({ key: row.id, title: rowTitle(row), items: items, adds: true,
                          glyph: row.id === "apps" ? "apps" : row.id === "games" ? "gamepad" : (row.icon || "row") })
            if (row.id === "games" || (row.id === "apps" && hidden.has("games")))
                addPlaces()
        }
        addPlaces()
        return result
    }
    // Continue watching says when a server does not answer: the row keeps
    // the last list it had rather than going blank.
    function rowTitle(row) {
        const title = rowsSheet.titleFor(row)
        if (row.id !== "watching" || !watching.offlineProviders.length) return title
        const names = watching.offlineProviders.map((id) => id === "kodi" ? "Kodi" : "Jellyfin").join(", ")
        return title + "  ·  " + qsTr("%1 not answering").arg(names)
    }
    property int rowIndex: 0
    // The row in use by name, so rows coming and going above it (a stick,
    // an app in progress) do not move the selection to another row. The
    // home starts on Resume when there is something to resume.
    property string rowKey: "resume"
    onRowIndexChanged: if (homeRows[rowIndex]) rowKey = homeRows[rowIndex].key
    onHomeRowsChanged: {
        const at = rowNumber(rowKey)
        if (at !== rowIndex)
            rowIndex = at
        rowKey = homeRows[at].key
        clampSelection()
    }
    property var picks: new Map()
    readonly property var currentRow: homeRows[Math.min(rowIndex, homeRows.length - 1)]
    readonly property int current: picks.get(currentRow.key) || 0
    readonly property var currentItem: currentRow.items[current] || ({})
    readonly property var currentTile: currentItem
    readonly property bool onAddTile: currentItem.kind === "add"
    readonly property bool onTile: currentItem.tileIndex !== undefined
    readonly property bool canMove: !!currentItem.key // tiles and Steam's games

    // Rows of covers, which stand upright.
    function portraitRow(key) { return key === "games" || key.startsWith("library-") }
    function rowNumber(key) {
        for (let i = 0; i < homeRows.length; ++i)
            if (homeRows[i].key === key)
                return i
        return 0
    }
    function pick(key, index) {
        const next = new Map(picks)
        next.set(key, index)
        picks = next
    }

    // After an update, a pill in the top bar offers the new release's notes
    // until they are read once; closing them puts the pill away.
    // The release whose notes the pill offers; Debug can play one.
    readonly property string notesVersion: updater.demoVersion || updater.version
    readonly property bool notesPill: updater.demoVersion !== ""
                                      || (updater.version !== "" && backend.notesSeen !== ""
                                          && backend.notesSeen !== updater.version)
    Component.onCompleted: {
        // The release first installed is not news.
        if (backend.notesSeen === "" && updater.version !== "")
            backend.notesSeen = updater.version
    }

    // A page opened from the quick panel goes back to it, on the same row,
    // when it closes: B steps back one level, never all the way home.
    property var panelReturn: null
    function returnToPanel() {
        // After the closing press has been handled everywhere, and only once
        // nothing is open any more: Continue watching closes one sheet just
        // before opening the next.
        Qt.callLater(() => {
            if (!panelReturn || watchingSettings.shown || releaseNotes.shown
                    || (Window.window && Window.window.overlayShown))
                return
            const back = panelReturn
            panelReturn = null
            quickPanel.openAt(back.page, back.row)
        })
    }

    function openUpdate() {
        if (!couchUpdate) { openSystem("update"); return }
        updater.update()
        showToast(qsTr("Updating Couch… it restarts on its own"))
    }
    function openSystem(id) {
        if (id === "watching") { quickPanel.close(); watchingSettings.open() }
        else if (id === "releases") releaseNotes.open("")
        else if (id === "couchUpdate") openUpdate()
        else if (id === "desktop") backend.showDesktop()
        else if (id === "voice") {
            voice.setUp()
            // The reading voice comes with it, unless it was turned off.
            if (backend.speakAnswers && !speaker.ready) speaker.setUp()
        }
        else if (id === "cec") {
            launchOverlay.prepare(Qt.rect(0, 0, 0, 0), { icon: "qrc:/icons/plug.svg", name: qsTr("HDMI-CEC adapter"), color: theme.actionTile })
            backend.openCecSetup()
        }
        else if (id === "update") {
            launchOverlay.prepare(Qt.rect(0, 0, 0, 0), { icon: "qrc:/icons/restart.svg", name: qsTr("Update system"), color: theme.actionTile })
            backend.openSystemUpdate()
        }
        else if (id === "terminal") { launchOverlay.prepare(Qt.rect(0, 0, 0, 0), { icon: "qrc:/icons/terminal.svg", name: qsTr("Terminal"), color: theme.actionTile }); backend.openTerminal() }
    }

    // Hover only picks things once the mouse really moves. Content that
    // slides under a resting pointer (a sheet opening, the row scrolling)
    // would otherwise steal the selection from the controller.
    property bool pointerActive: false
    property point lastPointer: Qt.point(-1, -1)

    readonly property var swatches: ["#8f0d14", "#b3261e", "#b35c00", "#8a7a00", "#4d7a00", "#167a3a",
                                    "#0f6e6e", "#16708f", "#0f5f99", "#3b4cc0", "#5b2fa8", "#8a2a7a", "#2a2a30"]

    // The hints show the keys of whatever was used last: a controller press
    // switches them to the controller, a key or the mouse to the rest. A
    // remote is a keyboard to the system, so they name only what both have;
    // the keyboard's shortcuts are in the help.
    // A controller that connects switches them too.
    property bool usingPad: gamepad.count > 0
    property int padCount: gamepad.count
    onPadCountChanged: if (padCount > 0) usingPad = true
    readonly property var keyNames: usingPad
        ? { accept: "A", back: "B", edit: "Y", help: "Start", panel: backend.returnCombo, mute: "A" }
        : { accept: "OK", back: theme.glyph("back"), edit: qsTr("Hold OK"), help: "?", panel: "Home", mute: "OK" }

    // Every duration goes through this, so Omarchy's "animations off"
    // turns them all off.
    function ms(value) { return theme.motion ? value : 0 }

    // Called from C++ right after the old colors were pictured.
    // The opening cascade: the light blooms, the header settles, the tiles
    // come in one after another, then the rest. `introduced` flips once;
    // anything made after that (a row scrolled to later) simply shows.
    property bool introduced: false
    property real introRest: 0 // peeking rows and hints, last
    function intro() {
        introduced = true
        restDelay.start()
    }
    NumberAnimation { id: restIn; target: win; property: "introRest"; from: 0; to: 1; duration: win.ms(380)
                      easing.type: Easing.OutCubic }
    Timer { id: restDelay; interval: win.ms(560); onTriggered: restIn.start() }

    function crossfade() {
        if (!theme.motion)
            return
        themeFade.shot += 1
        themeFade.source = "image://snapshot/" + themeFade.shot
        themeFade.opacity = 1
        themeFadeOut.restart()
    }

    function showToast(text) {
        toast = text
        toastTimer.restart()
    }

    // Something is open over the home, with keys and hints of its own.
    readonly property bool covered: aiPage.shown || help.shown || releaseNotes.shown || quickPanel.shown || addSheet.shown || searchPage.shown || libraryPage.shown || detailPage.shown || filesPage.shown || rowsSheet.shown
        || tileMenu.shown || engineMenu.shown || quitSheet.shown || colorSheet.shown || watchingSettings.shown || homeConfirm.shown

    // Accept on something with a menu acts when let go, so that holding it
    // can open the menu instead. Everywhere else it acts at once.
    readonly property bool hasMenu: canMove || currentItem.kind === "running" || currentItem.kind === "drive" || currentItem.kind === "watching"
    function acceptPressed() {
        const holds = covered ? detailPage.shown && detailPage.hasOptions || filesPage.shown && filesPage.hasOptions || quickPanel.shown && quickPanel.hasOptions
                              : hasMenu && !moving && topFocus === ""
        if (holds && !launchOverlay.visible
                && !(Window.window && Window.window.overlayShown))
            acceptHold.restart()
        else
            handle(Gamepad.Accept)
    }
    function acceptReleased() {
        if (acceptHold.running)
            handle(Gamepad.Accept)
    }
    Timer { id: acceptHold; interval: 500; onTriggered: if (win.Window.active) win.handle(Gamepad.Options) }

    // A held arrow key repeats at the desktop's rate, which can cross the
    // whole home in a blink: it steps at the controller's pace instead,
    // slower at first and then faster. Separate presses all count.
    property int arrowButton: -1
    property int arrowStep: 0
    property double arrowSeen: 0
    property double arrowMoved: 0
    function arrowPressed(button) {
        usingPad = false
        const now = Date.now()
        const held = button === arrowButton && now - arrowSeen < 200
        arrowButton = button
        arrowSeen = now
        if (!held)
            arrowStep = 0
        else if (now - arrowMoved < gamepad.repeatInterval(arrowStep + 1))
            return
        else
            arrowStep += 1
        arrowMoved = now
        handle(button)
    }

    function handle(button) {
        acceptHold.stop()
        if (Window.window && Window.window.overlayShown) return
        pointerActive = false
        backend.noteInput()
        // An app taking its time to open: B hides the opening card and
        // gives the home back; the app still comes up when it is ready.
        if (launchOverlay.visible) { if (button === Gamepad.Back || button === Gamepad.Home) launchOverlay.cancel(); return }
        if (homeConfirm.shown) { homeConfirm.handle(button); return }
        if (aiPage.shown) { aiPage.handle(button); return }
        if (help.shown) { help.handle(button); return }
        if (releaseNotes.shown) { releaseNotes.handle(button); return }
        if (quickPanel.shown) { quickPanel.handle(button); return }
        if (watchingSettings.shown) { watchingSettings.handle(button); return }
        if (filesPage.shown) { filesPage.handle(button); return }
        if (rowsSheet.shown) { rowsSheet.handle(button); return }
        if (detailPage.shown) { detailPage.handle(button); return }
        if (libraryPage.shown) { libraryPage.handle(button); return }
        if (searchPage.shown) { searchPage.handle(button); return }
        if (addSheet.shown) { addSheet.handle(button, usingPad); return }
        if (colorSheet.shown) { colorSheet.handle(button); return }
        for (const sheet of [tileMenu, engineMenu, quitSheet]) {
            if (sheet.shown) { sheet.handle(button); return }
        }
        if (moving) {
            if (button === Gamepad.Left || button === Gamepad.Right) {
                moveAlong(button === Gamepad.Left ? -1 : 1)
            } else if (button === Gamepad.Accept || button === Gamepad.Back || button === Gamepad.Options) {
                moving = false
            }
            return
        }
        navigated = true
        // Sections jump from anywhere.
        if (button === Gamepad.L1 || button === Gamepad.R1) {
            topFocus = ""
            jump(rowIndex + (button === Gamepad.L1 ? -1 : 1))
            return
        }
        if (button === Gamepad.Menu) { help.shown = true; return }
        if (topFocus !== "") { handleTop(button); return }
        switch (button) {
        case Gamepad.Up:
            // Up from the first row goes to the quick panel button.
            if (rowIndex === 0) topFocus = "panel"
            else rowIndex = rowIndex - 1
            break
        case Gamepad.Down: rowIndex = Math.min(homeRows.length - 1, rowIndex + 1); break
        case Gamepad.Left: move(-1); break
        case Gamepad.Right: move(1); break
        case Gamepad.Accept: open(); break
        case Gamepad.X: secondary(); break
        case Gamepad.Options: if (hasMenu) openTileMenu(); else rowsSheet.open(rowKey); break
        }
    }

    // The top bar takes the controller from up the first row: the quick
    // panel button, with the update glyph and the release notes to its
    // left. The section pill only shows where you are: stepping through it
    // on the way to the button would move every row.
    property string topFocus: ""   // "", "notes", "update", "panel"
    property bool navigated: false
    // Couch's own update goes first; Omarchy's stays in the quick panel.
    readonly property bool couchUpdate: updater.available && !updater.busy
    readonly property var topRight: (notesPill ? ["notes"] : []).concat(couchUpdate || system.updateAvailable ? ["update"] : []).concat(["search", "panel"])
    function handleTop(button) {
        const at = topRight.indexOf(topFocus)
        switch (button) {
        case Gamepad.Left: if (at > 0) topFocus = topRight[at - 1]; break
        case Gamepad.Right: if (at < topRight.length - 1) topFocus = topRight[at + 1]; break
        case Gamepad.Down: case Gamepad.Back: topFocus = ""; break
        case Gamepad.Accept:
            if (topFocus === "notes") { topFocus = ""; releaseNotes.open(notesVersion) }
            else if (topFocus === "update") { topFocus = ""; openUpdate() }
            else if (topFocus === "search") { topFocus = ""; searchPage.open(true) }
            else { topFocus = ""; quickPanel.open() }
            break
        }
    }
    function jump(index) {
        rowIndex = Math.max(0, Math.min(homeRows.length - 1, index))
    }
    // X: add to a row of tiles, close an app in progress, or drop something
    // from Continue watching.
    function secondary() {
        const item = currentItem
        if (item.kind === "running") backend.closeRunning(item.runningIndex)
        else if (item.kind === "watching") watching.dismiss(item.provider, item.id)
        else if (currentRow.adds) addSheet.open(currentRow.key)
    }

    // Puts the selection on the tile with this index, in whichever row it is.
    function select(tileIndex) {
        for (let r = 0; r < homeRows.length; ++r) {
            const items = homeRows[r].items
            for (let i = 0; i < items.length; ++i) {
                if (items[i].tileIndex === tileIndex) {
                    rowIndex = r
                    pick(homeRows[r].key, i)
                    return
                }
            }
        }
    }

    function open() {
        const strip = rowsRepeater.itemAt(rowIndex)
        const tile = strip ? strip.strip.itemAtIndex(current) : null
        openItem(currentItem, tile ? tile.card : null)
    }
    // Opens anything the home or the search shows, from its card.
    function openItem(item, card) {
        if (item.kind === "watching") { play(item, false); return }
        if (item.kind === "library") { detailPage.open(item); return }
        if (item.kind === "all") { libraryPage.open(item.series); return }
        if (item.kind === "manage") { rowsSheet.open(rowKey); return }
        if (item.kind === "add") {
            addSheet.open(item.row)
            return
        }
        if (item.kind === "running") {
            backend.resume(item.runningIndex)
            return
        }
        // A stick that is plugged in but not mounted is mounted first, then
        // opens (drives.onMounted below).
        if (item.kind === "drive" && !item.path && item.device) {
            pendingDrive = item.name
            drives.mount(item.device)
            return
        }
        if (item.kind === "place") { filesPage.open(item.path, item.name); return }
        if (item.kind === "drive" || item.action === "files") {
            filesPage.open(item.path || "", item.kind === "drive" ? item.name : "")
            return
        }
        if (card)
            launchOverlay.prepare(card.mapToItem(launchOverlay, 0, 0, card.width, card.height), item)
        if (item.kind === "steam")
            backend.playGame(backend.games[item.gameIndex].id)
        else
            backend.activate(item.tileIndex)
    }

    // Plays a film or an episode. One of Jellyfin's still open in its player
    // is gone back to, not opened twice; another episode takes its place. A
    // game may have the same name: only that player is ever closed.
    function play(item, fromStart) {
        const at = item.provider === "jellyfin" ? backend.running.findIndex(app => app.name === item.title && watching.playing(app.key) !== "") : -1
        if (at >= 0) {
            if (!fromStart && watching.playing(backend.running[at].key) === item.id) { backend.resume(at); return }
            backend.closeRunning(at)
        }
        if (fromStart) watching.playFromStart(item.provider, item.id)
        else watching.play(item.provider, item.id)
    }

    property string pendingDrive: ""

    function move(step) {
        pick(currentRow.key, Math.max(0, Math.min(currentRow.items.length - 1, current + step)))
    }

    // Swaps the picked tile with its neighbor; false at the ends of the row.
    function moveAlong(step) {
        const items = currentRow.items, target = current + step
        if (!canMove || !items[target] || !items[target].key) return false
        const keys = items.filter(item => item.key).map(item => item.key)
        keys.splice(target, 0, keys.splice(current, 1)[0])
        const row = currentRow.key
        if (!backend.arrange(keys)) return false
        pick(row, target)
        return true
    }

    // Dragging a held tile with the mouse: it steps along its row toward
    // the tile under the pointer, the same moves Left and Right make.
    function dragTo(strip, scenePosition) {
        if (!moving || !canMove) return
        const p = strip.mapFromItem(null, scenePosition.x, scenePosition.y)
        const at = strip.indexAt(p.x + strip.contentX, strip.height / 2 + strip.contentY)
        const target = currentRow.items[at]
        if (at < 0 || !target || !target.key) return
        while (current !== at && moveAlong(at < current ? -1 : 1)) {}
    }

    // The mouse wheel: up and down change row, sideways (or with Shift)
    // moves along it. A sheet in front gets the same presses, so the wheel
    // also walks its list; scrolling lists take the wheel themselves.
    property real wheelX: 0
    property real wheelY: 0
    function wheel(event) {
        const shift = event.modifiers & Qt.ShiftModifier
        wheelX += shift ? event.angleDelta.y : event.angleDelta.x
        wheelY += shift ? 0 : event.angleDelta.y
        while (Math.abs(wheelY) >= 120) { handle(wheelY > 0 ? Gamepad.Up : Gamepad.Down); wheelY -= Math.sign(wheelY) * 120 }
        while (Math.abs(wheelX) >= 120) { handle(wheelX > 0 ? Gamepad.Left : Gamepad.Right); wheelX -= Math.sign(wheelX) * 120 }
        usingPad = false
    }

    function openHelp() { help.shown = true }

    // The assistant opens a screen: whatever is open gives way to it.
    function closeSheets() {
        panelReturn = null
        if (quickPanel.typing) quickPanel.dismissTyping()
        for (const sheet of [quickPanel, addSheet, detailPage, libraryPage, searchPage, releaseNotes, tileMenu, engineMenu, quitSheet])
            if (sheet.shown) sheet.close()
        for (const sheet of [homeConfirm, help, colorSheet, filesPage]) sheet.shown = false
        rowsSheet.closeAll()
        watchingSettings.closeAll()
        assistant.closePage()
        moving = false
        topFocus = ""
    }
    function openScreen(name, row) {
        if (!app.closeOverlays()) return
        closeSheets()
        const pages = { "quick-panel": "", "settings": "settings", "voice-settings": "voice", "reading-voices": "speakLanguages",
                        "add-ai-model": "aiServices", "assistant-tools": "aiTools", "tv-settings": "tv", "power": "power", "bluetooth": "bluetooth", "wifi": "wifi" }
        if (name === "section") rowIndex = rowNumber(row)
        else if (name === "size-and-edges") app.openScreenFit()
        else if (name === "tv-setup") app.openTvSetup()
        else if (name === "tour") app.openTour()
        else if (name === "controls") openHelp()
        else if (name === "continue-watching") watchingSettings.open()
        else if (name === "release-notes") releaseNotes.open("")
        else if (name === "search") searchPage.open(!row, row)
        else if (name === "films" || name === "series") libraryPage.open(name === "series")
        else if (name === "add-app") addSheet.open("apps")
        else if (name === "manage-rows") rowsSheet.open(rowKey)
        else if (name === "files") filesPage.open("", "")
        // A setting asks for the panel's page by the page's own name.
        else quickPanel.openOn(pages[name] !== undefined ? pages[name] : name, row)
    }
    Connections { target: controls; function onScreenRequested(screen, row) { win.openScreen(screen, row) } }
    function openTileMenu() {
        confirmRemove = false
        tileMenu.open(0)
    }

    Connections {
        target: gamepad
        // The controller is read even when another app has focus; only act
        // on it while Couch is the window in front.
        // Held on the TV it toggles the quick panel; from inside an app it
        // brings the TV back.
        function onReturnRequested() {
            win.usingPad = gamepad.inUse // a remote's Home key asks too
            if (backend.wake())
                return
            // The tour, Size and edges, and TV setup take the combo
            // themselves, once Couch is in front: from the desktop or an app
            // it still has to bring them back.
            if (win.Window.active && win.Window.window && win.Window.window.overlayShown)
                return
            // The TV is showing one of its own apps: back to the PC's input.
            if (tv.tvAppShown) {
                tv.returnToPc()
                return
            }
            if (backend.keyboardShown)
                backend.hideKeyboard()
            else if (win.Window.active && addSheet.keyboardShown)
                addSheet.dismissKeyboard()
            else if (win.Window.active && searchPage.keyboardShown)
                searchPage.dismissKeyboard()
            else if (win.Window.active && watchingSettings.typing)
                watchingSettings.dismissEditor()
            else if (win.Window.active && rowsSheet.typing)
                rowsSheet.dismissEditor()
            else if (win.Window.active && quickPanel.typing)
                quickPanel.dismissTyping()
            else if (win.Window.active)
                quickPanel.toggle()
            else
                backend.returnFromApp()
        }
        function onPressed(button) {
            win.usingPad = true
            // A press that wakes the screen from the screensaver does
            // nothing else.
            if (backend.wake())
                return
            backend.noteInput()
            // The TV shows one of its own apps: the controller drives that.
            if (win.Window.active && tv.tvAppShown) {
                const names = { [Gamepad.Up]: "up", [Gamepad.Down]: "down", [Gamepad.Left]: "left", [Gamepad.Right]: "right",
                                [Gamepad.Accept]: "ok", [Gamepad.Back]: "back", [Gamepad.R1]: "channelup", [Gamepad.L1]: "channeldown" }
                if (names[button]) tv.sendKey(names[button])
                return
            }
            if (win.Window.active && !backend.keyboardShown && !backend.mouseMode) {
                if (button === Gamepad.Accept) win.acceptPressed()
                else win.handle(button)
            }
        }
        function onAcceptReleased() { win.acceptReleased() }
    }

    // The TV did not switch to its app, or back to the PC: say so; the
    // same action can simply be tried again.
    Connections {
        target: tv
        function onSourceFinished(pc, success, message) {
            if (!success) win.showToast(message || (pc ? qsTr("The TV did not switch back to the PC") : qsTr("The TV did not open the app")))
        }
    }

    // A stick going in or out is worth a word.
    Connections {
        target: drives
        function onAdded(name) {
            win.showToast(qsTr("%1 connected").arg(name))
            // Straight to the stick just plugged in, so A opens it.
            Qt.callLater(() => {
                const row = win.homeRows.findIndex(entry => entry.key === "drives")
                if (row < 0) return
                win.rowIndex = row
                const at = win.driveItems.findIndex((drive) => drive.name === name)
                win.pick("drives", Math.max(0, at))
            })
        }
        function onEjected(name) { win.showToast(qsTr("%1 can be removed").arg(name)) }
        function onEjectFailed(name) { win.showToast(qsTr("%1 is in use and could not be ejected").arg(name)) }
        // Unmounted, but the disk is still on (another part in use): not
        // yet safe to pull out.
        function onUnmounted(name) { win.showToast(qsTr("%1 is closed but still in use; wait before removing it").arg(name)) }
        function onMountFailed(name) { win.pendingDrive = ""; win.showToast(qsTr("Could not open %1").arg(name)) }
        function onMounted(name, path) {
            if (win.pendingDrive !== name) return
            win.pendingDrive = ""
            if (path) filesPage.open(path, name)
            else win.showToast(qsTr("Could not open %1").arg(name))
        }
    }
    Connections {
        target: drives
        function onChanged() { win.clampSelection() }
    }

    Connections {
        target: backend
        function onLaunchFailed(name) { win.showToast(qsTr("%1 is not installed").arg(name)) }
        function onLaunchTimedOut(name) { win.showToast(qsTr("%1 did not open").arg(name)) }
        function onLaunchError(name, reason) { win.showToast(qsTr("%1 could not start: %2").arg(name).arg(reason)) }
        function onOperationFailed(message) { win.showToast(message) }
        function onQuitRequested() { quitSheet.open(0) }
        function onHelpRequested(section) { help.show(section) }
        function onTileAdded(index) { win.select(index) }
        function onTilesChanged() { win.clampSelection() }
        function onRunningChanged() { win.clampSelection() }
        function onGamesChanged() { win.clampSelection() }
        // Back from an app: the card of the app just left is first and picked,
        // so A goes straight back in.
        function onTvShown(fromApp) {
            watching.refresh()
            detailPage.renew()
            const row = win.homeRows.findIndex(entry => entry.key === "resume" && entry.items[0].kind === "running")
            if (fromApp && row >= 0) {
                win.rowIndex = row
                win.pick("resume", 0)
            }
        }
    }

    function clampSelection() {
        if (rowIndex >= homeRows.length)
            rowIndex = homeRows.length - 1
        const next = new Map(picks)
        for (const row of homeRows)
            next.set(row.key, Math.min(next.get(row.key) || 0, row.items.length - 1))
        picks = next
    }

    Timer { id: toastTimer; interval: 3000; onTriggered: win.toast = "" }

    // Typing a custom address turns the single-key shortcuts off.
    // The panel over an app has the keyboard while it is up.
    readonly property bool keys: !(Window.window && Window.window.overlayShown) && !addSheet.typing && !searchPage.typing && !rowsSheet.typing && !watchingSettings.typing && !quickPanel.typing && !backend.panelShown && !backend.keyboardShown && !backend.mouseMode
    Shortcut { enabled: win.keys; sequence: "Left"; context: Qt.ApplicationShortcut; onActivated: win.arrowPressed(Gamepad.Left) }
    Shortcut { enabled: win.keys; sequence: "Right"; context: Qt.ApplicationShortcut; onActivated: win.arrowPressed(Gamepad.Right) }
    Shortcut { enabled: win.keys; sequence: "Up"; context: Qt.ApplicationShortcut; onActivated: win.arrowPressed(Gamepad.Up) }
    Shortcut { enabled: win.keys; sequence: "Down"; context: Qt.ApplicationShortcut; onActivated: win.arrowPressed(Gamepad.Down) }
    Shortcut { enabled: win.keys; sequences: ["Return", "Enter", "Select", "Space"]; autoRepeat: false; context: Qt.ApplicationShortcut; onActivated: { win.usingPad = false; if (!voice.accept()) win.acceptPressed() } }
    Shortcut { enabled: win.keys; sequence: "Escape"; context: Qt.ApplicationShortcut; onActivated: { win.usingPad = false; win.escapePressed() } }
    Shortcut { enabled: win.keys; sequence: "Backspace"; context: Qt.ApplicationShortcut; onActivated: { win.usingPad = false; win.handle(Gamepad.Back) } }
    // On the + screen letters start a search, so single-letter keys rest there.
    readonly property bool voiceKeyEnabled: letters && !quickPanel.shown && !help.shown && !releaseNotes.shown
        && !tileMenu.shown && !colorSheet.shown && !engineMenu.shown && !moving
        && !filesPage.shown && !watchingSettings.shown && !rowsSheet.shown
    Connections {
        target: voice
        function onSettingsRequested() { quickPanel.openVoice() }
        // An install or a download, in a terminal.
        function onSetupNeeded(task) {
            quickPanel.close()
            launchOverlay.prepare(Qt.rect(0, 0, 0, 0), { icon: "qrc:/icons/mic.svg", name: qsTr("Set up voice"), color: theme.actionTile })
            backend.openVoiceSetup(task)
        }
        // Omarchy's English-only model gives way to the multilingual one,
        // downloaded in a terminal.
        function onModelRequested(language) {
            quickPanel.close()
            launchOverlay.prepare(Qt.rect(0, 0, 0, 0), { icon: "qrc:/icons/mic.svg", name: qsTr("Voice language"), color: theme.actionTile })
            backend.openVoiceLanguage(language)
        }
        function onBecameReady() { win.showToast(gamepad.inUse ? qsTr("Voice is ready: hold R3 and speak")
                                                                     : qsTr("Voice is ready: press the microphone key, or hold V, and speak")) }
    }

    // Piper or a voice of its, to download in a terminal.
    Connections {
        target: speaker
        function onSetupNeeded(task) {
            quickPanel.close()
            launchOverlay.prepare(Qt.rect(0, 0, 0, 0), { icon: "qrc:/icons/volume.svg", name: qsTr("Reading voice"), color: theme.actionTile })
            backend.openVoiceSetup(task)
        }
    }
    Connections { target: assistant; function onPageOpened() { quickPanel.close() } }

    readonly property bool letters: win.keys && !addSheet.shown && !searchPage.shown && !libraryPage.shown && !detailPage.shown
    Shortcut { enabled: win.letters; sequences: ["E", "Menu"]; context: Qt.ApplicationShortcut; onActivated: { win.usingPad = false; win.handle(Gamepad.Options) } }
    Shortcut { enabled: win.letters; sequence: "?"; context: Qt.ApplicationShortcut; onActivated: { win.usingPad = false; help.shown = !help.shown } }
    // M mutes while the quick panel is open, wherever its selection is.
    Shortcut { enabled: win.keys && quickPanel.shown; sequence: "M"; context: Qt.ApplicationShortcut; onActivated: { win.usingPad = false; system.toggleMute() } }
    Shortcut { enabled: win.keys && addSheet.shown; sequence: "/"; context: Qt.ApplicationShortcut; onActivated: { win.usingPad = false; addSheet.focusSearch() } }
    Shortcut { enabled: win.letters && !win.covered && !win.moving; sequence: "/"; context: Qt.ApplicationShortcut; onActivated: { win.usingPad = false; win.topFocus = ""; searchPage.open(false) } }
    Shortcut { enabled: win.letters; sequence: "D"; context: Qt.ApplicationShortcut; onActivated: { win.usingPad = false; backend.showDesktop() } }
    Shortcut { enabled: win.letters; sequence: "X"; context: Qt.ApplicationShortcut; onActivated: { win.usingPad = false; win.handle(Gamepad.X) } }
    // 1 to 9 go straight to a section; Page Up and Down step through them.
    Repeater {
        model: 9
        Item {
            required property int index
            Shortcut { enabled: win.letters && !quickPanel.shown && !help.shown && !aiPage.shown; sequence: String(index + 1); context: Qt.ApplicationShortcut
                       onActivated: { win.usingPad = false; win.navigated = true; win.topFocus = ""; win.jump(index) } }
        }
    }
    Shortcut { enabled: win.keys; sequence: "PgUp"; context: Qt.ApplicationShortcut; onActivated: { win.usingPad = false; win.handle(Gamepad.L1) } }
    Shortcut { enabled: win.keys; sequence: "PgDown"; context: Qt.ApplicationShortcut; onActivated: { win.usingPad = false; win.handle(Gamepad.R1) } }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        // A screen over the home (the first-run questions, the tour…) has
        // the pointer to itself.
        WheelHandler {
            enabled: !(win.Window.window && win.Window.window.overlayShown)
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: (event) => win.wheel(event)
        }

        HoverHandler {
            enabled: !(win.Window.window && win.Window.window.overlayShown)
            onPointChanged: {
                const p = point.position
                if (p.x !== win.lastPointer.x || p.y !== win.lastPointer.y) {
                    if (win.lastPointer.x >= 0) {
                        win.pointerActive = true
                        win.usingPad = false
                        backend.noteInput()
                    }
                    win.lastPointer = p
                }
            }
        }

        // The theme's own background, under Omarchy's wallpaper when it
        // shows. In Glassy mode the blurred desktop shows through.
        Rectangle {
            anchors.fill: parent
            color: theme.glassy ? Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.55) : theme.background
        }

        Loader {
            anchors.fill: parent
            active: backend.showWallpaper && !theme.glassy
            sourceComponent: Wallpaper {
                source: theme.wallpaper
                blur: ({ none: 0, light: 0.35, medium: 0.65, strong: 1 })[backend.wallpaperBlur] ?? 0.65
            }
        }

        // The margins of a TV: nothing important within them.
        readonly property real side: win.unit * 8.9
        readonly property real topEdge: win.unit * 4.8

        // The top bar: the sections on the left; on the right the state of
        // the box, the quick panel button and the clock.
        Item {
            id: header
            anchors { left: parent.left; right: parent.right; top: parent.top
                      leftMargin: parent.side; rightMargin: parent.side; topMargin: parent.topEdge }
            height: win.unit * 6.3
            opacity: win.introRest * (1 - addSheet.opacity) * (1 - searchPage.opacity) * (1 - libraryPage.opacity) * (1 - detailPage.opacity) * (1 - aiPage.opacity)

            // Anchored rather than placed, so right to left puts it on the right.
            SectionPill {
                id: sectionPill
                anchors.left: parent.left
                unit: win.unit
                mode: "sections"
                interactive: false
                items: win.homeRows.map(row => ({ glyph: row.glyph, label: row.title }))
                current: win.rowIndex
            }

            Row {
                id: status
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                spacing: win.unit * 2.2

                // What's new in the release just installed.
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: win.notesPill
                    width: notesRow.implicitWidth + win.unit * 3
                    height: win.unit * 4.4
                    radius: theme.radius > 0 ? height / 2 : 0
                    color: win.topFocus === "notes" ? theme.accent : theme.surface
                    border.color: theme.panelBorder
                    border.width: win.topFocus === "notes" ? 0 : theme.borderWidth
                    FocusRing { shown: win.topFocus === "notes"; radius: parent.radius }
                    Row {
                        id: notesRow
                        anchors.centerIn: parent
                        spacing: win.unit * 1
                        Glyph { anchors.verticalCenter: parent.verticalCenter; name: "gift"; size: win.unit * 2.4
                                color: win.topFocus === "notes" ? theme.accentForeground : theme.accent }
                        Label {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("New in %1").arg(win.notesVersion)
                            color: win.topFocus === "notes" ? theme.accentForeground : theme.foreground
                            font.pixelSize: Math.round(win.unit * 2.1)
                            font.weight: Font.Bold
                        }
                    }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: releaseNotes.open(win.notesVersion) }
                }

                // The weather as Omarchy's bar gives it.
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: system.weather !== ""
                    textFormat: Text.PlainText
                    // Only the temperature: the rest of Omarchy's line is
                    // for its bar's tooltip.
                    text: {
                        const temperature = system.weather.match(/-?\d+(?:[.,]\d+)?\s*°/)
                        return (system.weatherIcon ? system.weatherIcon + " " : "") + (temperature ? temperature[0].replace(/\s+/g, "") : system.weather)
                    }
                    color: theme.textMuted
                    font.pixelSize: Math.round(win.unit * 2.2)
                }
                // Controllers: how many, and a warning only when one runs low.
                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: gamepad.count > 0 || gamepad.denied
                    spacing: win.unit * 0.6
                    // The lowest battery, shown only under 20%.
                    readonly property int low: {
                        let lowest = 101
                        for (const pad of gamepad.controllers)
                            if (pad.battery >= 0 && !pad.charging) lowest = Math.min(lowest, pad.battery)
                        return lowest < 20 ? lowest : -1
                    }
                    Glyph { name: "gamepad"; size: win.unit * 2.8; color: gamepad.denied ? theme.urgent : theme.textMuted }
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        text: gamepad.count > 0 ? String(gamepad.count) : qsTr("not readable")
                        color: gamepad.denied ? theme.urgent : theme.foreground
                        font.pixelSize: Math.round(win.unit * 2.2)
                        font.weight: Font.ExtraBold
                    }
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: parent.low >= 0
                        text: qsTr("%1%").arg(parent.low)
                        color: theme.urgent
                        font.pixelSize: Math.round(win.unit * 2.2)
                    }
                }
                // An update, which A opens from the top bar.
                Item {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: win.couchUpdate || system.updateAvailable
                    width: win.unit * 3.6; height: width
                    FocusRing { shown: win.topFocus === "update" }
                    Glyph { anchors.centerIn: parent; name: "update"; size: win.unit * 2.6; color: theme.accent }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: win.openUpdate() }
                }
                // The network and the sound, as Omarchy's bar draws them.
                Repeater {
                    model: [
                        { glyph: system.networkGlyph, alert: !system.online, shown: true },
                        { glyph: theme.glyph("mic-off"), alert: true, shown: system.micMuted },
                        { glyph: system.volumeGlyph, alert: system.muted, shown: true }
                    ]
                    delegate: Label {
                        required property var modelData
                        anchors.verticalCenter: parent.verticalCenter
                        visible: modelData.shown
                        text: modelData.glyph
                        textFormat: Text.PlainText
                        font.family: theme.fontFamily
                        font.pixelSize: Math.round(win.unit * 2.6)
                        color: modelData.alert ? theme.urgent : theme.textMuted
                    }
                }
                // The search and the quick panel.
                Repeater {
                    model: [{ id: "search", glyph: "search" }, { id: "panel", glyph: "tune" }]
                    delegate: Rectangle {
                        required property var modelData
                        readonly property bool picked: win.topFocus === modelData.id
                        anchors.verticalCenter: parent.verticalCenter
                        width: win.unit * 5.2; height: width
                        radius: theme.radius > 0 ? height / 2 : 0
                        border.color: theme.panelBorder
                        border.width: theme.borderWidth
                        color: picked ? theme.accent : theme.surface
                        FocusRing { shown: parent.picked; radius: parent.radius }
                        Glyph { anchors.centerIn: parent; name: modelData.glyph; size: win.unit * 2.8
                                color: parent.picked ? theme.accentForeground : theme.foreground }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                    onClicked: { win.topFocus = ""; if (modelData.id === "search") searchPage.open(true); else quickPanel.open() } }
                    }
                }
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.max(1, theme.borderWidth); height: win.unit * 4
                    color: theme.panelBorder
                }

                // The clock, after the divider, on the same line.
                Label {
                    id: clock
                    anchors.verticalCenter: parent.verticalCenter
                    property date now: new Date()
                    // Minutes are all it shows; a few seconds late is never seen.
                    Timer { interval: 5000; running: true; repeat: true; triggeredOnStart: true; onTriggered: clock.now = new Date() }
                    font.pixelSize: Math.round(win.unit * 4.1)
                    font.weight: Font.ExtraBold
                    color: theme.foreground
                    text: { translator.language; return clock.now.toLocaleTimeString(Qt.locale(), "HH:mm") }
                }
            }

            // The greeting and the date, on a line under the clock. After the
            // first move only the date stays.
            Row {
                anchors { right: parent.right; top: parent.bottom; topMargin: win.unit * 0.9 }
                spacing: win.unit * 1.3
                Label {
                    visible: !win.navigated
                    text: {
                        const hour = clock.now.getHours()
                        return hour < 5 ? qsTr("Good night") : hour < 13 ? qsTr("Good morning")
                             : hour < 18 ? qsTr("Good afternoon") : qsTr("Good evening")
                    }
                    color: theme.foreground
                    font.pixelSize: Math.round(win.unit * 2.4)
                    font.weight: Font.Bold
                }
                Label {
                    visible: !win.navigated
                    text: "·"
                    color: theme.textFaint
                    font.pixelSize: Math.round(win.unit * 2.4)
                }
                Label {
                    text: { translator.language; return clock.now.toLocaleDateString(Qt.locale(), "dddd d MMMM") }
                    color: theme.textMuted
                    font.pixelSize: Math.round(win.unit * 2.4)
                }
            }
        }

        // Says once when a controller runs low or lacks buttons Couch needs.
        ControllerBadges {
            visible: false
            unit: win.unit
            onLow: (player) => win.showToast(qsTr("Controller %1 is running low").arg(player))
            onLimited: (player, name) => win.showToast(qsTr("%1 is missing buttons Couch needs; use the keyboard or mouse too").arg(name || qsTr("Controller %1").arg(player)))
        }

        // The sections, one above the other. The one in use sits at the top
        // of the content; the next one shows below, dimmed. A plain column,
        // not a ListView: a ListView moves the rows above when one changes
        // height, and the scroll, worked out from the top, then drifted until
        // the row in use was off screen.
        Flickable {
            id: rowsView
            anchors { left: parent.left; right: parent.right; top: parent.top; topMargin: win.unit * 13.9
                      bottom: parent.bottom; bottomMargin: win.unit * 11.1 }
            clip: true
            interactive: false
            readonly property real spacing: win.unit * 2.2
            contentWidth: width
            contentHeight: rowsColumn.height
            // Every row is made, and there is room above the first row and
            // below the last, so the row in use can always sit in the middle.
            topMargin: height
            bottomMargin: height
            // The row in use is full size; the others shrink, so the one
            // that matters stands out and more of the rest fits around it.
            readonly property real smallRow: 0.68
            function rowUnit(index) { return index === win.rowIndex ? win.unit : win.unit * smallRow }
            // A row's height is its title, then its tiles and names with
            // room for the ring below. Worked out rather than measured, so
            // the scroll knows where a row will be once the sizes settle.
            function headerHeight(u) { return u * 6 }
            function stripHeight(key, u) {
                return key === "resume" || key === "drives" ? u * 28.5 : win.portraitRow(key) ? u * 33.5 : u * 25
            }
            function rowHeight(index, u) {
                const row = win.homeRows[index]
                return row ? headerHeight(u) + u * 0.6 + stripHeight(row.key, u) : 0
            }
            // The row in use sits a little below the middle of the space,
            // with the rows before it small above and the next ones below.
            function scrollTarget() {
                let top = 0
                for (let i = 0; i < win.rowIndex; ++i)
                    top += rowHeight(i, rowUnit(i)) + spacing
                return top + rowHeight(win.rowIndex, win.unit) / 2 - height * 0.56
            }
            function scrollToRow() {
                scroll.to = scrollTarget()
                scroll.restart()
            }
            NumberAnimation { id: scroll; target: rowsView; property: "contentY"; duration: win.ms(180); easing.type: Easing.OutCubic }
            Connections {
                target: win
                function onRowIndexChanged() { Qt.callLater(rowsView.scrollToRow) }
                function onHomeRowsChanged() { Qt.callLater(rowsView.scrollToRow) }
            }
            onHeightChanged: Qt.callLater(scrollToRow)
            Component.onCompleted: contentY = scrollTarget()
            // Gone under the + screen: in Glassy only the frosted desktop
            // shows through it, not the tiles.
            opacity: win.introRest * (1 - addSheet.opacity) * (1 - searchPage.opacity) * (1 - libraryPage.opacity) * (1 - detailPage.opacity) * (1 - aiPage.opacity)

            Column {
                id: rowsColumn
                width: rowsView.width
                spacing: rowsView.spacing
                Repeater {
                    id: rowsRepeater
                    // Their number, not the rows themselves: a new list would build
                    // every row again, and the whole home would jump.
                    model: win.homeRows.length
                    delegate: Column {
                        id: homeRow
                        readonly property bool open: index === win.rowIndex
                        readonly property var row: win.homeRows[index] || ({ key: "", title: "", items: [] })
                        readonly property string key: row.key
                        readonly property bool allSystem: key === "files"
                        property alias strip: strip
                        // This row's own unit: full size while in use, smaller
                        // otherwise, growing and shrinking with the scroll.
                        property real u: rowsView.rowUnit(index)
                        Behavior on u { NumberAnimation { duration: win.ms(180); easing.type: Easing.OutCubic } }
                        width: rowsView.width
                        height: rowsView.rowHeight(index, u)
                        spacing: u * 0.6
                        opacity: open ? 1 : 0.5
                        Behavior on opacity { NumberAnimation { duration: win.ms(160); easing.type: Easing.OutCubic } }

                        Row {
                            anchors { left: parent.left; leftMargin: rowsView.parent.side }
                            height: rowsView.headerHeight(homeRow.u)
                            topPadding: homeRow.u * 1.5
                            spacing: homeRow.u * 1.3
                            Label {
                                text: String(index + 1)
                                color: theme.textFaint
                                font.pixelSize: Math.round(homeRow.u * 3.4)
                                font.weight: Font.ExtraBold
                            }
                            Label {
                                text: homeRow.row.title
                                textFormat: Text.PlainText
                                color: homeRow.open ? theme.foreground : theme.textMuted
                                font.pixelSize: Math.round(homeRow.u * 3.4)
                                font.weight: Font.ExtraBold
                                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: rowsSheet.open(homeRow.key) }
                            }
                        }

                        ListView {
                            id: strip
                            width: parent.width
                            // Room for the picked one to grow and wear its ring.
                            height: rowsView.stripHeight(homeRow.key, homeRow.u)
                            orientation: ListView.Horizontal
                            spacing: homeRow.key === "resume" || homeRow.key === "drives" ? homeRow.u * 3.3 : homeRow.u * 2
                            leftMargin: rowsView.parent.side
                            rightMargin: rowsView.parent.side
                            interactive: false
                            // A small row shows more tiles than a full-size one: keep
                            // those made, or they would load again on the way back.
                            cacheBuffer: width
                            // The tiles by name, kept in step with the row: one that
                            // moves slides over, and the others stay as they are.
                            model: ListModel { id: names; dynamicRoles: false }
                            property var tiles: ({})
                            readonly property int picked: win.picks.get(homeRow.key) || 0
                            onPickedChanged: currentIndex = picked
                            function nameOf(item) {
                                return item.key || [item.kind, item.provider, item.id, item.device, item.path, item.address,
                                                    item.opened, item.name].filter(part => part !== undefined).join(":")
                            }
                            function sync() {
                                const next = {}, order = []
                                for (const item of homeRow.row.items) {
                                    let name = nameOf(item)
                                    while (next[name]) name += "+"
                                    next[name] = item
                                    order.push(name)
                                }
                                tiles = next
                                for (let i = names.count - 1; i >= 0; --i)
                                    if (!next[names.get(i).name]) names.remove(i)
                                order.forEach((name, i) => {
                                    let at = i
                                    while (at < names.count && names.get(at).name !== name) ++at
                                    if (at === names.count) names.insert(i, { name: name })
                                    else if (at !== i) names.move(at, i, 1)
                                })
                                currentIndex = picked
                            }
                            readonly property var items: homeRow.row.items
                            onItemsChanged: sync()
                            Component.onCompleted: sync()
                            move: Transition { NumberAnimation { properties: "x"; duration: win.ms(140); easing.type: Easing.OutCubic } }
                            moveDisplaced: Transition { NumberAnimation { properties: "x"; duration: win.ms(140); easing.type: Easing.OutCubic } }
                            highlightFollowsCurrentItem: true
                            highlightMoveDuration: win.ms(140)
                            // The row moves only once the selection passes the fourth
                            // tile, so it never reaches the edge.
                            highlightRangeMode: ListView.ApplyRange
                            preferredHighlightBegin: leftMargin
                            preferredHighlightEnd: width * 0.78

                            delegate: Item {
                                id: slot
                                property alias card: tileItem.card // where open() starts the launch animation
                                width: tileItem.width
                                height: strip.height
                                z: tileItem.lifted ? 1 : 0 // over those it passes
                                HomeTile {
                                    id: tileItem
                                    y: homeRow.u * 1.6
                                    unit: homeRow.u
                                    fullUnit: win.unit
                                    portrait: win.portraitRow(homeRow.key)
                                    tile: strip.tiles[model.name] || ({})
                                    selected: homeRow.open && index === strip.picked && win.topFocus === ""
                                    lifted: selected && win.moving
                                    function pickHere() { win.topFocus = ""; win.rowIndex = win.rowNumber(homeRow.key); win.pick(homeRow.key, index) }
                                    // While a tile is being moved, a click puts it down.
                                    onClicked: { win.usingPad = false; if (win.moving) { win.moving = false; return } pickHere(); win.open() }
                                    onRightClicked: { win.usingPad = false; if (win.moving) { win.moving = false; return } pickHere(); win.handle(Gamepad.Options) }
                                    onHeld: { win.usingPad = false; pickHere(); if (win.canMove) win.moving = true }
                                    onDragged: (position) => win.dragTo(strip, position)
                                    onDropped: win.moving = false
                                    onHovered: if (!win.moving && win.pointerActive) pickHere()
                                }
                            }
                        }
                    }
                }
            }
        }

        // What the buttons do right now, for the device used last.
        HintBar {
            anchors { left: parent.left; bottom: parent.bottom; leftMargin: parent.side; bottomMargin: win.unit * 4.1 }
            maxWidth: parent.width * 0.62
            opacity: win.covered ? 0 : win.introRest
            unit: win.unit
            hints: {
                const k = win.keyNames
                const item = win.currentItem
                const pad = win.usingPad
                // Each hint is also a button for the mouse.
                const accept = () => win.handle(Gamepad.Accept)
                const edit = () => win.handle(Gamepad.Options)
                if (win.moving)
                    return [{ key: "←", label: qsTr("Move left"), action: () => win.handle(Gamepad.Left) },
                            { key: "→", label: qsTr("Move right"), action: () => win.handle(Gamepad.Right) },
                            { key: k.accept, label: qsTr("Done"), action: () => { win.moving = false } }]
                if (win.topFocus !== "")
                    return [{ key: k.accept, label: win.topFocus === "notes" ? qsTr("What's new")
                                                  : win.topFocus === "update" ? (win.couchUpdate ? qsTr("Update Couch") : qsTr("Update system"))
                                                  : win.topFocus === "search" ? qsTr("Search") : qsTr("Quick panel") },
                            ...(win.topRight.length > 1 ? [{ key: "← →", label: qsTr("Move") }] : []),
                            { key: "↓", label: qsTr("Content") }]
                const hints = []
                const x = "X"
                // Without a controller, what X does is in the menu or on the
                // + tile, and the arrows reach every section.
                const more = pad ? [{ key: "LB RB", label: qsTr("Section") }] : []
                if (item.kind === "running")
                    return [{ key: k.accept, label: qsTr("Back to %1").arg(item.name), action: accept },
                            pad ? { key: x, label: qsTr("Close app"), action: () => win.secondary() }
                                : { key: k.edit, label: qsTr("Options"), action: edit }, ...more]
                if (item.kind === "watching")
                    return [{ key: k.accept, label: qsTr("Resume"), action: accept },
                            pad ? { key: x, label: qsTr("Remove from the list"), action: () => win.secondary() }
                                : { key: k.edit, label: qsTr("Options"), action: edit }, ...more]
                if (item.kind === "add") hints.push({ key: k.accept, label: qsTr("Add"), action: accept })
                else if (item.kind === "steam") hints.push({ key: k.accept, label: qsTr("Play"), action: accept })
                else hints.push({ key: k.accept, label: qsTr("Open"), action: accept })
                if (win.canMove || item.kind === "drive")
                    hints.push({ key: k.edit, label: win.onTile && item.action !== "browser" ? qsTr("Edit or remove")
                                                   : win.canMove ? qsTr("Move") : qsTr("Options"), action: edit })
                if (pad && win.currentRow.adds && item.kind !== "add") hints.push({ key: x, label: qsTr("Add"), action: () => win.secondary() })
                hints.push(...more)
                return hints
            }
        }

        // Couch is made for Omarchy; anywhere else, say so plainly.
        Rectangle {
            visible: !backend.onOmarchy
            z: 50
            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: win.unit * 18 }
            width: needsLabel.implicitWidth + win.unit * 4
            height: win.unit * 5
            radius: theme.radius
            color: theme.panel
            border.color: theme.urgent
            border.width: theme.borderWidth
            Label {
                id: needsLabel
                anchors.centerIn: parent
                text: qsTr("Couch needs Omarchy (on Hyprland): apps, sound, and power will not work here")
                color: theme.foreground
                font.pixelSize: Math.round(win.unit * 2)
            }
        }

        // A config file with a mistake keeps the last good tiles and says so.
        Label {
            anchors { right: parent.right; bottom: parent.bottom; rightMargin: parent.side; bottomMargin: win.unit * 5.4 }
            visible: backend.configError !== ""
            color: theme.urgent
            font.pixelSize: Math.round(win.unit * 2)
            text: qsTr("Could not read %1: %2").arg(backend.configPath).arg(backend.configError)
        }

        Rectangle {
            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: win.unit * 11.1 }
            // Rises a little and fades in; the text stays while it fades out.
            property string text: ""
            opacity: win.toast !== "" ? 1 : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: win.ms(win.toast !== "" ? 160 : 120); easing.type: Easing.OutCubic } }
            transform: Translate {
                y: win.toast !== "" ? 0 : win.unit * 1.1
                Behavior on y { NumberAnimation { duration: win.ms(160); easing.type: Easing.OutCubic } }
            }
            Connections { target: win; function onToastChanged() { if (win.toast !== "") toastBox.text = win.toast } }
            id: toastBox
            z: 10
            width: toastLabel.implicitWidth + win.unit * 5
            height: win.unit * 5.6
            radius: theme.radius > 0 ? height / 2 : 0
            color: theme.panel
            border.color: theme.panelBorder
            border.width: theme.borderWidth
            Label { id: toastLabel; anchors.centerIn: parent; text: toastBox.text; textFormat: Text.PlainText; color: theme.foreground; font.pixelSize: Math.round(win.unit * 2.4) }
        }

        // Y on a tile.
        MenuSheet {
            id: tileMenu
            unit: win.unit
            crumb: win.currentRow.title || ""
            title: win.currentTile.name || ""
            subtitle: win.currentTile.kind === "web" ? win.currentTile.url : ""
            choices: {
                const tile = win.currentItem
                if (tile.kind === "running")
                    return [{ id: "resume", label: qsTr("Resume"), icon: "play" }, { id: "closeRunning", label: qsTr("Close app"), icon: "close" },
                            { id: "forceRunning", label: qsTr("Force close"), icon: "force", danger: true },
                            { id: "manageRows", label: qsTr("Manage rows"), icon: "settings", section: " " }]
                if (tile.kind === "drive")
                    return [{ id: "openDrive", label: qsTr("Open"), icon: "folder" }, { id: "externalFiles", label: qsTr("Open in Files"), icon: "desktop" },
                            { id: "eject", label: qsTr("Eject"), icon: "usb" }, { id: "manageRows", label: qsTr("Manage rows"), icon: "settings", section: " " }]
                if (tile.kind === "watching")
                    return [{ id: "play", label: qsTr("Resume"), icon: "play" }, { id: "dismiss", label: qsTr("Remove from Continue watching"), icon: "close" },
                            { id: "manageRows", label: qsTr("Manage rows"), icon: "settings", section: " " }]
                if (tile.kind === "steam")
                    return [{ id: "play", label: qsTr("Play"), icon: "play" }, { id: "move", label: qsTr("Move tile"), icon: "switch" },
                            { id: "manageRows", label: qsTr("Manage rows"), icon: "settings", section: " " }]
                const list = [{ id: "move", label: qsTr("Move tile"), icon: "switch" }]
                list.push({ id: "row", label: qsTr("Move to row…"), icon: "row", hint: "›" },
                          { id: "color", label: qsTr("Color"), icon: "photo", hint: "›" })
                // YouTube's TV page opens only in Firefox.
                if (tile.kind === "web" && !tile.tvPage)
                    list.push({ id: "engine", label: qsTr("Browser"), icon: "globe",
                                hint: tile.engine === "firefox" ? "Firefox" : tile.engine === "chromium" ? "Chromium" : qsTr("Default") })
                if (tile.running)
                    list.push({ id: "close", label: qsTr("Close app"), icon: "close" })
                list.push({ id: "manageRows", label: qsTr("Manage rows"), icon: "settings", section: " " })
                // The Browser tile stays: it can move, not go.
                if (tile.action !== "browser")
                    list.push({ id: "remove", label: qsTr("Remove"), icon: "close", danger: true })
                // An app Couch can install it can uninstall too.
                if (tile.app && backend.couchPackage(tile.app))
                    list.push({ id: "uninstall", label: qsTr("Uninstall"), icon: "close", danger: true })
                return list
            }
            onPicked: (id) => {
                const item = win.currentItem
                if (id === "resume") { close(); backend.resume(item.runningIndex) }
                else if (id === "play") { close(); win.open() }
                else if (id === "dismiss") { close(); watching.dismiss(item.provider, item.id) }
                else if (id === "openDrive") { close(); win.open() }
                else if (id === "externalFiles") { close(); backend.openFolder(item.name, item.path) }
                else if (id === "eject") { close(); drives.eject(item.path || item.device) }
                else if (id === "closeRunning") { close(); backend.closeRunning(item.runningIndex) }
                else if (id === "forceRunning")
                    homeConfirm.ask("forceRunning", qsTr("Force close %1?").arg(item.name),
                                    qsTr("%1 stops at once. Anything not saved is lost.").arg(item.name), qsTr("Close now"))
                else if (id === "move") { close(); win.moving = true }
                else if (id === "row") {
                    close()
                    rowsSheet.moveTile(item.tileIndex, item.row)
                }
                else if (id === "manageRows") { close(); rowsSheet.open(win.rowKey) }
                else if (id === "color") { close(); colorSheet.open() }
                else if (id === "engine") { close(); engineMenu.open(0) }
                else if (id === "close") { close(); backend.closeApp(item.tileIndex) }
                else if (id === "remove")
                    homeConfirm.ask("remove", qsTr("Remove %1?").arg(item.name), qsTr("The tile goes; the app stays installed."), qsTr("Remove"))
                else if (id === "uninstall")
                    homeConfirm.ask("uninstall", qsTr("Uninstall %1?").arg(item.name),
                                    qsTr("The app is removed from this PC, in Omarchy's terminal, and its tile with it."), qsTr("Uninstall"))
            }
            onClosed: win.confirmRemove = false
        }

        ConfirmDialog {
            id: homeConfirm
            unit: win.unit
            property string action: ""
            property var item: ({})
            function ask(action, title, body, ok) {
                homeConfirm.action = action
                homeConfirm.item = win.currentItem
                open(title, body, ok, true)
            }
            onAccepted: {
                tileMenu.close()
                if (action === "forceRunning") backend.forceCloseRunning(item.runningIndex)
                else if (action === "remove") backend.removeTile(item.tileIndex)
                else if (action === "uninstall") backend.uninstallApp(item.app)
            }
        }

        // Quitting with apps open: they live on Couch's workspace, which
        // nobody sees once Couch is gone, so they close with it.
        MenuSheet {
            id: quitSheet
            unit: win.unit
            title: qsTr("Quit Couch?")
            subtitle: backend.running.length === 1
                ? qsTr("%1 is open and will close").arg(backend.running[0].name)
                : qsTr("%1 apps are open and will close: %2").arg(backend.running.length)
                      .arg(backend.running.map((app) => app.name).join(", "))
            choices: [{ id: "quit", label: qsTr("Quit and close apps") }, { id: "cancel", label: qsTr("Cancel") }]
            onPicked: (id) => { close(); if (id === "quit") backend.quit(true) }
        }

        MenuSheet {
            id: engineMenu
            unit: win.unit
            title: qsTr("Browser for %1").arg(win.currentTile.name || "")
            choices: [
                { id: "", label: qsTr("Default (%1)").arg(backend.webEngine === "firefox" ? "Firefox" : "Chromium"), checked: !win.currentTile.engine },
                { id: "firefox", label: "Firefox", checked: win.currentTile.engine === "firefox" },
                { id: "chromium", label: "Chromium", checked: win.currentTile.engine === "chromium" }
            ]
            onPicked: (id) => { backend.setTileEngine(win.currentItem.tileIndex, id); close() }
        }

        // A row of swatches for the tile's color.
        Rectangle {
            id: colorSheet
            anchors.fill: parent
            color: theme.scrim
            property bool shown: false
            opacity: shown ? 1 : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: win.ms(colorSheet.shown ? 180 : 120); easing.type: Easing.OutCubic } }
            property int pick: 0

            function open() {
                const at = win.swatches.indexOf(win.currentTile.color)
                pick = at >= 0 ? at : 0
                shown = true
            }
            function handle(button) {
                if (button === Gamepad.Left) pick = Math.max(0, pick - 1)
                else if (button === Gamepad.Right) pick = Math.min(win.swatches.length - 1, pick + 1)
                else if (button === Gamepad.Accept) { backend.setTileColor(win.currentItem.tileIndex, win.swatches[pick]); shown = false }
                else if (button === Gamepad.Back || button === Gamepad.Home) shown = false
            }

            MouseArea { anchors.fill: parent; enabled: colorSheet.shown; onClicked: colorSheet.shown = false }
            Column {
                anchors.centerIn: parent
                spacing: win.unit * 4
                Item {
                    // The card does not take up a row in the column.
                    width: 0
                    height: 0
                    z: -1
                    PanelSurface {
                        readonly property real padding: win.unit * 3
                        x: -padding
                        y: -padding
                        width: parent.parent.width + 2 * padding
                        height: parent.parent.height + 2 * padding
                    }
                }

                Label {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Color for %1").arg(win.currentTile.name || "")
                    color: theme.foreground
                    font.pixelSize: Math.round(win.unit * 4)
                    font.weight: Font.Bold
                }
                Row {
                    spacing: win.unit * 1.5
                    Repeater {
                        model: win.swatches
                        delegate: Rectangle {
                            width: win.unit * 8
                            height: width
                            radius: theme.radius
                            color: modelData
                            // The picked color wears the focus ring, as tiles do.
                            FocusRing { shown: index === colorSheet.pick; gapColor: theme.panel }
                            Glyph {
                                anchors.centerIn: parent
                                visible: modelData === win.currentTile.color
                                name: "check"
                                size: parent.width * 0.4
                                color: "white"
                            }
                            MouseArea {
                                anchors.fill: parent
                                hoverEnabled: true
                                onEntered: if (win.pointerActive) colorSheet.pick = index
                                onClicked: { backend.setTileColor(win.currentItem.tileIndex, modelData); colorSheet.shown = false }
                            }
                        }
                    }
                }
            }
        }

        AddSheet {
            id: addSheet
            unit: win.unit
            keyNames: win.keyNames
            onAdded: (name) => win.showToast(qsTr("%1 added").arg(name))
            onNotice: (message) => win.showToast(message)
        }

        SearchPage {
            id: searchPage
            unit: win.unit
            keyNames: win.keyNames
            onChosen: (item, card) => win.openItem(item, card)
        }

        LibraryPage {
            id: libraryPage
            unit: win.unit
            keyNames: win.keyNames
            onChosen: item => detailPage.open(item)
        }
        DetailPage {
            id: detailPage
            unit: win.unit
            keyNames: win.keyNames
            onPlay: (item, fromStart) => win.play(item, fromStart)
        }

        FileBrowserPage {
            id: filesPage
            unit: win.unit
            keyNames: win.keyNames
            onNotice: message => win.showToast(message)
        }

        WatchingSettings {
            id: watchingSettings
            unit: win.unit
            usingPad: win.usingPad
            onShownChanged: if (!shown) win.returnToPanel()
        }
        Connections {
            target: watching
            function onPlaybackFailed(message) { win.showToast(message) }
            function onLocalKodiReady() {
                if (typeof backend.focusApp === "function" && backend.focusApp("kodi"))
                    return
                const index = backend.running.findIndex(app => app.name.toLowerCase() === "kodi")
                if (index >= 0)
                    backend.resume(index)
            }
        }

        RowsSheet {
            id: rowsSheet
            unit: win.unit
            usingPad: win.usingPad
            onMoved: index => win.select(index)
            onFailed: win.showToast(qsTr("Could not save rows"))
            onConfigureWatching: watchingSettings.open()
        }

        LaunchOverlay { id: launchOverlay; unit: win.unit }

        // A spoken command waiting for a yes ("Shut down?"): the voice card
        // cannot be clicked, so a button for the mouse sits on the home.
        CouchButton {
            visible: voice.confirmationPending
            z: 20
            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: win.unit * 18 }
            text: qsTr("Confirm")
            highlighted: true
            focusPolicy: Qt.NoFocus
            font.pixelSize: Math.round(win.unit * 2.4)
            onClicked: voice.accept()
        }

        QuickPanel {
            id: quickPanel
            unit: win.unit
            keyNames: win.keyNames
            onAction: (id) => win.openSystem(id)
            onLeaving: (page, row) => { win.panelReturn = { page: page, row: row } }
        }

        // The old theme, pictured, fading away over the new one.
        Image {
            id: themeFade
            anchors.fill: parent
            z: 100
            visible: opacity > 0
            opacity: 0
            cache: false
            fillMode: Image.Stretch
            property int shot: 0
            NumberAnimation on opacity { id: themeFadeOut; running: false; from: 1; to: 0; duration: win.ms(550); easing.type: Easing.InOutQuad }
        }

        AiPage { id: aiPage; unit: win.unit; keyNames: win.keyNames; usingPad: win.usingPad }
        HelpSheet { id: help; unit: win.unit; configPath: backend.configPath; keyNames: win.keyNames }
        // Reading the new release's notes once puts its pill away.
        ReleaseNotes {
            id: releaseNotes
            unit: win.unit
            keyNames: win.keyNames
            onClosed: (only) => {
                // A played update is put away without saving anything.
                if (updater.demoVersion !== "") updater.endDemo()
                else if (only !== "" && only === updater.version) backend.notesSeen = only
                win.returnToPanel()
            }
        }
    }
}
