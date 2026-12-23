import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Couch

// The + screen: installed apps, web services, and, with a TV paired that can
// open its own apps, the TV's apps, in a grid, plus any address typed by
// hand. The tabs sit above the grid, with the search as an icon at their
// right: up from the first row reaches the tabs, and right from the last one
// the icon, which opens into a field. Typing opens it too.
Rectangle {
    id: root
    property real unit: 10
    property int tab: 0            // 0 apps, 1 apps to install, 2 web, 3 the TV's apps
    // Install is never the last tab: with a remote the way to the search
    // goes through the last one, and that search is for what is already here.
    readonly property int storeTab: 1
    readonly property int webTab: 2
    readonly property int tvTab: tv.canApps ? 3 : -1
    readonly property var tabNames: tv.canApps ? [qsTr("Apps"), qsTr("Install"), qsTr("Web"), qsTr("TV")]
                                               : [qsTr("Apps"), qsTr("Install"), qsTr("Web")]
    readonly property int lastTab: tabNames.length - 1
    property bool onTabs: false
    property bool onSearch: false
    property int current: 0
    property var allItems: []
    // A search looks in every tab: with a remote the way to it goes through
    // the last one. Filled when a search starts. An item's `from` is its tab.
    property var everything: []
    onQueryChanged: {
        if (tab === storeTab) packageSearch.restart()
        else if (query !== "" && !everything.length)
            everything = tabNames.reduce((all, name, i) => all.concat(itemsFor(i)), [])
    }
    // Couch's own apps (Browser, Files) get a row of their own above the
    // grid, so they are found first; a search mixes them back in.
    readonly property string query: search.text.trim().toLowerCase()
    readonly property var specials: []
    property bool onSpecial: false
    property int specialCurrent: 0
    // What the search leaves; the custom address stays at the end of Web.
    // Browser and Files are not offered: the Browser tile is always in
    // Apps, and Files is a section of the home. What is already on the home
    // goes last, dimmed. In Web, an address typed in the search comes first,
    // to open as a web app.
    readonly property bool queryIsAddress: /^[^\s]+\.[^\s]{2,}$/.test(root.query)
    // In Install, a search asks pacman, as Omarchy does, and finds nothing
    // of the other tabs; what is installed goes last, dimmed.
    Timer {
        id: packageSearch
        interval: 350
        onTriggered: backend.searchPackages(root.query)
    }
    readonly property var items: {
        const query = root.query
        if (tab === storeTab) {
            if (query === "")
                return [{ name: qsTr("Search for an app…"), searchCard: true, from: storeTab }]
            const found = backend.packages.map((item) => Object.assign({ from: storeTab }, item))
            return found.filter((item) => !item.installed).concat(found.filter((item) => item.installed))
        }
        let list = (query === "" ? allItems : everything).filter((item) => !item.builtin && !item.custom)
        if (query !== "") {
            list = list.filter((item) => item.name.toLowerCase().includes(query) || (item.url || "").toLowerCase().includes(query))
            const starts = (item) => item.name.toLowerCase().startsWith(query)
            list = list.filter(starts).concat(list.filter((item) => !starts(item)))
        }
        list = list.filter(item => !item.added).concat(list.filter(item => item.added))
        if (query === "" ? tab === webTab : queryIsAddress) {
            const custom = { name: queryIsAddress ? qsTr("Open %1 as a web app").arg(search.text.trim()) : qsTr("Custom address…"),
                             custom: true, url: "", slug: "", color: "", engine: "" }
            if (queryIsAddress) list.unshift(custom)
            else list.push(custom)
        }
        return list
    }
    // The row the new tile goes to: the row whose + was used (Games, or one
    // of the user's own rows); from the Apps + Couch decides, so a game
    // still lands in Games.
    property string targetRow: ""
    property string targetTitle: qsTr("Apps")
    property bool keysWanted: false
    readonly property bool keyboardShown: keyboard.visible
    function dismissKeyboard() { keyboard.dismissed() }
    readonly property bool typing: form.shown || search.activeFocus
    // The field shows while it has focus or text; otherwise just its icon.
    readonly property bool searchOpen: search.activeFocus || search.text !== ""
    // Key names for the device used last; Main.qml fills it.
    property var keyNames: ({ accept: "A", back: "B" })
    signal added(string name)
    signal notice(string message)

    anchors.fill: parent
    // A page of its own, not a sheet over the home, which steps aside: in
    // Glassy the frosted desktop shows through, darker than on the home.
    color: theme.glassy ? Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.7) : theme.background
    property bool shown: false
    function ms(value) { return theme.motion ? value : 0 }
    opacity: shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: root.ms(root.shown ? 180 : 120); easing.type: Easing.OutCubic } }

    readonly property int columns: Math.max(1, Math.floor(grid.width / grid.cellWidth))

    function open(row) {
        targetRow = row && row !== "apps" ? row : ""
        const entry = rows.list.find(r => r.id === row) || {}
        targetTitle = entry.title || (row === "games" ? qsTr("Games") : qsTr("Apps"))
        tab = 0
        search.text = ""
        everything = []
        reload()
        shown = true
        root.forceActiveFocus() // so typing reaches the search
    }
    function close() { keysWanted = false; form.shown = false; leaveSearch(); shown = false }

    function focusSearch() {
        onTabs = false
        onSearch = false
        search.forceActiveFocus()
    }
    function leaveSearch() {
        keysWanted = false
        search.focus = false
        root.forceActiveFocus()
    }

    // The TV's apps, with the logo of the same service from the web list
    // when there is one (Netflix, Prime Video…).
    function tvItems() {
        const services = backend.webServices()
        return tv.apps.map((app) => {
            const service = services.find((entry) => entry.name.toLowerCase() === app.name.toLowerCase())
            return { name: app.name, tvApp: app.id, slug: service ? service.slug : "", color: service ? service.color : "",
                     added: backend.tiles.some((tile) => tile.tvApp === app.id) }
        })
    }
    Connections {
        target: tv
        // The list arrives in a moment, and grows as the TV answers.
        function onAppsChanged() {
            if (!root.shown) return
            if (root.tab === root.tvTab) root.allItems = root.itemsFor(root.tvTab)
            if (root.everything.length) root.everything = root.everything.filter((item) => item.from !== root.tvTab).concat(root.itemsFor(root.tvTab))
        }
    }


    function itemsFor(tab) {
        if (tab === storeTab)
            return [] // found by pacman, in items
        return (tab === 0 ? backend.installedApps() : tab === tvTab ? tvItems() : backend.webServices())
            .map((item) => Object.assign({ from: tab }, item))
    }

    function reload() {
        if (tab > lastTab)
            tab = 0
        search.text = "" // a tab is chosen to look through it
        allItems = itemsFor(tab)
        if (tab === tvTab)
            tv.refreshApps()
        if (tab === storeTab)
            backend.searchPackages("")
        current = 0
        onTabs = false
        onSearch = false
        onSpecial = false
        specialCurrent = 0
        grid.positionViewAtBeginning()
        gridFade.restart()
    }

    function choose(index, list) {
        const item = (list || items)[index]
        if (!item)
            return
        if (item.custom) {
            keysWanted = true
            form.open()
            if (queryIsAddress)
                urlField.text = search.text.trim()
            return
        }
        if (item.added) {
            notice(qsTr("%1 is already on the home").arg(item.name))
            return
        }
        if (item.searchCard) {
            keysWanted = true
            focusSearch()
            return
        }
        // Omarchy installs it in its terminal, and the tile arrives once it
        // is done; one already installed comes at once.
        if (item.package) {
            if (!item.installing) backend.installPackage(item.package, targetRow)
            close()
            return
        }
        if (item.builtin)
            backend.addBuiltin(item.builtin, targetRow)
        else if (item.tvApp)
            backend.addTvApp(item.tvApp, item.name, targetRow, item.slug)
        else if (item.from === 0)
            backend.addApp(item.id, targetRow)
        else
            backend.addWeb(item.name, item.url, item.slug, item.color, item.engine, targetRow)
        added(item.name)
        close()
    }

    function handle(button, controller) {
        if (keyboardShown) { keyboard.handle(button); return }
        // From the search, up goes to the tabs and down to the grid.
        if (search.activeFocus && !form.shown) {
            if (button === Gamepad.Up) { leaveSearch(); onTabs = true; return }
            if (button === Gamepad.Down) { leaveSearch(); return }
            if (button === Gamepad.Back) { leaveSearch(); return }
        }
        if (controller && (form.shown || search.activeFocus) && button === Gamepad.Accept) {
            keysWanted = true
            return
        }
        if (form.shown) {
            if (button === Gamepad.Back) form.shown = false
            // Up and down move between the two fields; A types (above).
            else if (button === Gamepad.Down && urlField.activeFocus) nameField.forceActiveFocus()
            else if (button === Gamepad.Up && nameField.activeFocus) urlField.forceActiveFocus()
            else if (button === Gamepad.Menu) form.submit()
            return
        }
        if (button === Gamepad.Back || button === Gamepad.Home) { close(); return }
        if (button === Gamepad.L1 && tab > 0) { tab -= 1; reload(); return }
        if (button === Gamepad.R1 && tab < lastTab) { tab += 1; reload(); return }
        if (button === Gamepad.Options) { keysWanted = true; focusSearch(); return }
        if (onSpecial) {
            if (button === Gamepad.Left) specialCurrent = Math.max(0, specialCurrent - 1)
            else if (button === Gamepad.Right) specialCurrent = Math.min(specials.length - 1, specialCurrent + 1)
            else if (button === Gamepad.Up) { onSpecial = false; onTabs = true }
            else if (button === Gamepad.Down) onSpecial = false
            else if (button === Gamepad.Accept) choose(specialCurrent, specials)
            return
        }
        if (onTabs) {
            if (button === Gamepad.Left && tab > 0) { tab -= 1; reload(); onTabs = true }
            else if (button === Gamepad.Right && tab < lastTab) { tab += 1; reload(); onTabs = true }
            else if (button === Gamepad.Right) { onTabs = false; onSearch = true }
            else if (button === Gamepad.Down || button === Gamepad.Accept) onTabs = false
            return
        }
        if (onSearch) {
            if (button === Gamepad.Left) { onSearch = false; onTabs = true }
            else if (button === Gamepad.Down) onSearch = false
            else if (button === Gamepad.Accept) { keysWanted = true; focusSearch() }
            return
        }
        switch (button) {
        case Gamepad.Left: current = Math.max(0, current - 1); break
        case Gamepad.Right: current = Math.min(items.length - 1, current + 1); break
        case Gamepad.Down: current = Math.min(items.length - 1, current + columns); break
        case Gamepad.Up:
            if (current < columns) onTabs = true
            else current -= columns
            break
        case Gamepad.Accept: choose(current, null); break
        }
    }

    MouseArea { anchors.fill: parent }

    // Typing anywhere starts a search with what was typed, as in Files or
    // Software.
    focus: true
    Keys.onPressed: (event) => {
        if (!shown || form.shown || search.activeFocus)
            return
        const text = event.text
        if (text.length === 1 && text > " " && !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))) {
            search.text += text
            focusSearch()
            event.accepted = true
        }
    }

    ColumnLayout {
        anchors { fill: parent; leftMargin: root.unit * 8.9; rightMargin: root.unit * 8.9; topMargin: root.unit * 4.8; bottomMargin: root.unit * 11 }
        spacing: root.unit * 2.6

        // Where the new tile goes, and the tabs.
        RowLayout {
            spacing: root.unit * 2
            Label {
                text: "‹  " + qsTr("Add to %1").arg(root.targetTitle)
                textFormat: Text.PlainText
                color: theme.textFaint
                font.pixelSize: Math.round(root.unit * 2.4)
                font.weight: Font.Bold
                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: root.close() }
            }
            SectionPill {
                unit: root.unit
                mode: "tabs"
                compact: false
                focused: root.onTabs
                items: root.tabNames.map((name, i) => ({ label: name, glyph: ["apps", "download", "globe", "tv"][i] }))
                // A search is in none of them.
                current: root.query !== "" && !root.onTabs ? -1 : root.tab
                onPicked: (index) => { root.tab = index; root.reload() }
            }
            Item { Layout.fillWidth: true }
            Label {
                text: root.tab === root.tvTab ? qsTr("They open on the TV itself, in 4K and HDR where it can")
                    : root.tab === root.storeTab ? qsTr("Installed with Omarchy, from Arch's and Omarchy's own packages")
                    : root.tab === root.webTab
                    ? qsTr("Web apps open in %1").arg(backend.webEngine === "firefox" ? "Firefox" : "Chromium")
                    : qsTr("%n apps", "", root.items.length)
                visible: !root.searchOpen
                color: theme.textFaint
                font.pixelSize: Math.round(root.unit * 2.05)
            }
            // The search, which also takes an address.
            Rectangle {
                Layout.preferredWidth: root.searchOpen ? root.unit * 52 : root.unit * 6.3
                // Narrower where there is no room for all of it.
                Layout.fillWidth: true
                Layout.minimumWidth: root.unit * 6.3
                Layout.maximumWidth: Layout.preferredWidth
                Layout.preferredHeight: root.unit * 6.3
                Behavior on Layout.preferredWidth { NumberAnimation { duration: root.ms(160); easing.type: Easing.OutCubic } }
                radius: theme.radius > 0 ? height / 2 : 0
                color: theme.panel
                clip: true
                border.color: search.activeFocus || root.onSearch ? theme.accent : theme.panelBorder
                border.width: search.activeFocus || root.onSearch ? Math.max(2, Math.round(theme.borderWidth * 1.5)) : theme.borderWidth
                Glyph {
                    id: searchGlyph
                    anchors { left: parent.left; leftMargin: (parent.height - width) / 2; verticalCenter: parent.verticalCenter }
                    name: "search"
                    size: root.unit * 2.8
                    color: search.activeFocus || root.onSearch ? theme.foreground : theme.textMuted
                }
                CouchTextField {
                    id: search
                    onKeyboardWanted: root.keysWanted = true
                    anchors { left: searchGlyph.right; leftMargin: root.unit * 0.8; right: parent.right; rightMargin: root.unit * 2; verticalCenter: parent.verticalCenter }
                    opacity: root.searchOpen ? 1 : 0
                    background: null
                    color: theme.foreground
                    selectionColor: theme.states.selection.fill
                    font.pixelSize: Math.round(root.unit * 2.3)
                    // Material's own placeholder moves up over the border
                    // while the field has focus.
                    Label {
                        anchors { left: parent.left; leftMargin: search.leftPadding; right: parent.right; verticalCenter: parent.verticalCenter }
                        visible: search.text === ""
                        text: qsTr("Search, or type an address")
                        color: theme.textFaint
                        elide: Text.ElideRight
                        font.pixelSize: search.font.pixelSize
                    }
                    onTextChanged: { root.current = 0; grid.positionViewAtBeginning() }
                    Keys.onUpPressed: { root.leaveSearch(); root.onTabs = true }
                    Keys.onDownPressed: root.leaveSearch()
                    Keys.onReturnPressed: root.leaveSearch()
                    Keys.onEnterPressed: root.leaveSearch()
                    Keys.onEscapePressed: { if (text !== "") text = ""; else root.leaveSearch() }
                }
                MouseArea { anchors.fill: parent; enabled: !search.activeFocus; cursorShape: root.searchOpen ? Qt.IBeamCursor : Qt.PointingHandCursor
                            onClicked: { root.keysWanted = true; root.focusSearch() } }
            }
        }

        Label {
            visible: root.items.length === 0 || (root.items.length === 1 && root.items[0].custom === true)
            text: root.tab === root.tvTab && root.query === "" ? qsTr("Asking the TV for its apps…")
                : qsTr("Nothing matches “%1”").arg(search.text)
            color: theme.textFaint
            font.pixelSize: Math.round(root.unit * 2.2)
        }

        GridView {
            id: grid
            opacity: 0
            NumberAnimation on opacity { id: gridFade; running: false; from: 0; to: 1; duration: root.ms(160); easing.type: Easing.OutCubic }
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            // Six to a row, with room for the focus ring.
            cellWidth: Math.floor(width / 6)
            cellHeight: root.unit * 20
            topMargin: root.unit * 1.6
            // Built only while the sheet shows, so the list of apps is not
            // kept in memory after it closes.
            model: root.shown || root.visible ? root.items : []
            currentIndex: root.current
            highlightFollowsCurrentItem: false
            onCurrentIndexChanged: positionViewAtIndex(currentIndex, GridView.Contain)

            delegate: Item {
                readonly property bool selected: index === root.current && !root.onTabs && !root.onSearch && !search.activeFocus
                width: grid.cellWidth
                height: grid.cellHeight

                Rectangle {
                    id: box
                    width: root.unit * 20.7
                    height: root.unit * 12.2
                    anchors.horizontalCenter: parent.horizontalCenter
                    radius: theme.radius
                    color: modelData.color || theme.surface
                    scale: selected ? 1.08 : 1
                    Behavior on scale { NumberAnimation { duration: root.ms(120); easing.type: Easing.OutCubic } }
                    opacity: modelData.added || (modelData.package && modelData.installed) ? 0.5 : 1
                    FocusRing { shown: selected; gapColor: theme.background }

                    // Apps show their own icon; web services the same logo the
                    // tile will get, with the initial while it loads or if
                    // there is none.
                    Image {
                        id: logo
                        anchors.centerIn: parent
                        width: parent.height * 0.52
                        height: width
                        sourceSize: Qt.size(width * 2, height * 2)
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                        source: (modelData.from === 0 || modelData.builtin || modelData.icon) ? (modelData.icon || "")
                              : modelData.slug ? "https://cdn.jsdelivr.net/gh/homarr-labs/dashboard-icons/png/" + modelData.slug + ".png" : ""
                    }
                    Glyph {
                        anchors.centerIn: parent
                        visible: !!modelData.custom || !!modelData.searchCard
                        name: modelData.searchCard ? "search" : "plus"
                        size: parent.height * 0.4
                    }
                    Label {
                        anchors.centerIn: parent
                        visible: modelData.from !== 0 && !modelData.custom && !modelData.searchCard && logo.status !== Image.Ready
                        text: modelData.name.charAt(0)
                        color: theme.foreground
                        font.pixelSize: Math.round(parent.height * 0.42)
                        font.weight: Font.Bold
                    }
                }
                Column {
                    anchors { top: box.bottom; topMargin: root.unit * (selected ? 1.6 : 1.1); horizontalCenter: parent.horizontalCenter }
                    width: parent.width - root.unit * 2
                    FitLabel {
                        active: selected
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        textFormat: Text.PlainText
                        text: modelData.name
                        color: selected ? theme.foreground : theme.textMuted
                        font.pixelSize: Math.round(root.unit * 2.2)
                        font.weight: selected ? Font.ExtraBold : Font.Medium
                    }
                    Label {
                        // In a search, also where it comes from: an app and a
                        // web service can share a name.
                        readonly property string origin: root.query !== "" && modelData.from !== undefined ? root.tabNames[modelData.from] || "" : ""
                        visible: text !== ""
                        width: parent.width
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                        // An app to install says what it is, then how it stands.
                        readonly property string state: !modelData.package ? ""
                            : modelData.installing ? qsTr("Installing…")
                            : modelData.installed ? theme.glyph("check") + " " + qsTr("installed") : modelData.text
                        text: [origin, state, modelData.added ? theme.glyph("check") + " " + qsTr("already on the home") : ""].filter(part => part !== "").join("  ·  ")
                        font.family: theme.fontFamily
                        color: theme.textFaint
                        font.pixelSize: Math.round(root.unit * 1.9)
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    onEntered: if (ApplicationWindow.window.pointerActive) { root.current = index; root.onTabs = false }
                    onClicked: root.choose(index)
                }
            }
        }
    }

    HintBar {
        anchors { left: parent.left; bottom: parent.bottom; leftMargin: root.unit * 8.9; bottomMargin: root.unit * 4.1 }
        unit: root.unit
        visible: !form.shown && !root.keyboardShown
        hints: {
            const pad = root.keyNames.accept === "A"
            return [
                { key: root.keyNames.accept, label: (root.items[root.current] || {}).searchCard ? qsTr("Search")
                                                    : (root.items[root.current] || {}).package && !(root.items[root.current] || {}).installed
                                                    ? qsTr("Install") : qsTr("Add"), action: () => root.handle(Gamepad.Accept, false) },
                { key: pad ? "LB RB" : "↑", label: pad ? qsTr("Tab") : qsTr("Tabs and search") },
                ...(pad ? [{ key: "Y", label: qsTr("Search"), action: () => root.focusSearch() }] : []),
                { key: root.keyNames.back, label: qsTr("Back"), action: () => root.close() }
            ]
        }
    }

    // Keep the fields above the keys while retaining hardware keyboard focus.
    Rectangle {
        id: form
        anchors.fill: parent
        color: theme.scrim
        property bool shown: false
        onShownChanged: {
            if (!shown) {
                root.keysWanted = false
                root.forceActiveFocus()
            }
        }
        opacity: shown ? 1 : 0
        visible: shown || opacity > 0
        Behavior on opacity { NumberAnimation { duration: root.ms(form.shown ? 180 : 120); easing.type: Easing.OutCubic } }

        // Done with an address that is not one says so, instead of nothing.
        property bool invalid: false
        function open() {
            nameField.text = ""
            urlField.text = ""
            invalid = false
            shown = true
            urlField.forceActiveFocus()
        }
        function submit() {
            if (!backend.validUrl(urlField.text)) {
                invalid = true
                urlField.forceActiveFocus()
                return
            }
            backend.addWeb(nameField.text, urlField.text, "", "", "", root.targetRow)
            root.added(nameField.text || urlField.text)
            root.close()
        }

        MouseArea { anchors.fill: parent }

        Column {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.verticalCenter: parent.verticalCenter
            anchors.verticalCenterOffset: root.keyboardShown ? -keyboard.height / 2 : 0
            width: root.unit * 70
            spacing: root.unit * 2

            Item {
                // The card does not take up a row in the column.
                width: 0
                height: 0
                z: -1
                PanelSurface {
                    readonly property real padding: root.unit * 3
                    x: -padding
                    y: -padding
                    width: parent.parent.width + 2 * padding
                    height: parent.parent.height + 2 * padding
                }
            }

            Label {
                text: qsTr("Custom address")
                color: theme.foreground
                font.pixelSize: Math.round(root.unit * 4)
                font.weight: Font.Bold
            }
            CouchTextField {
                id: urlField
                onKeyboardWanted: root.keysWanted = true
                width: parent.width
                placeholderText: qsTr("Address, like raiplay.it")
                font.pixelSize: Math.round(root.unit * 2.6)
                inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase
                onTextChanged: form.invalid = false
                Keys.onReturnPressed: nameField.forceActiveFocus()
                Keys.onEnterPressed: nameField.forceActiveFocus()
                Keys.onEscapePressed: form.shown = false
            }
            Label {
                visible: form.invalid
                text: urlField.text.trim() === "" ? qsTr("Type an address first") : qsTr("That does not look like a web address")
                color: theme.urgent
                font.pixelSize: Math.round(root.unit * 2)
            }
            CouchTextField {
                id: nameField
                onKeyboardWanted: root.keysWanted = true
                width: parent.width
                placeholderText: qsTr("Name (optional)")
                font.pixelSize: Math.round(root.unit * 2.6)
                Keys.onReturnPressed: form.submit()
                Keys.onEnterPressed: form.submit()
                Keys.onEscapePressed: form.shown = false
            }
            Row {
                spacing: root.unit * 2
                CouchButton {
                    text: qsTr("Add")
                    highlighted: true
                    // Always pressable: a wrong address gets a word under the field.
                    font.pixelSize: Math.round(root.unit * 2.2)
                    onClicked: form.submit()
                }
                CouchButton {
                    text: qsTr("Cancel")
                    flat: true
                    font.pixelSize: Math.round(root.unit * 2.2)
                    onClicked: form.shown = false
                }
            }
        }
    }

    OnScreenKeyboard {
        id: keyboard
        anchors { bottom: parent.bottom; left: parent.left; right: parent.right }
        height: implicitHeight
        unit: root.unit
        visible: root.shown && root.keysWanted && field !== null
        field: form.shown ? (nameField.activeFocus ? nameField : urlField)
                          : search.activeFocus ? search : null
        suggest: form.shown && field === urlField ? "web" : ""
        onDone: {
            if (!form.shown) root.leaveSearch()
            else if (field === urlField) nameField.forceActiveFocus()
            else form.submit()
        }
        onDismissed: root.keysWanted = false
        onTypedByHand: root.keysWanted = false
    }

}
