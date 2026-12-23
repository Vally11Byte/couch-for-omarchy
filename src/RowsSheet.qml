import QtQuick
import Couch

Item {
    id: root
    anchors.fill: parent
    property real unit: 10
    property bool usingPad: false
    property bool shown: list.shown || actions.shown || editor.shown || icons.shown || confirm.shown
    readonly property bool typing: editor.shown
    property string rowId
    property string editing
    property int tileIndex: -1
    property string tileRow
    signal moved(int index)
    signal failed()
    signal configureWatching()

    function titleFor(row) {
        return row.title || ({
            running: qsTr("In progress"), watching: qsTr("Continue watching"),
            "library-films": qsTr("Films"), "library-series": qsTr("TV series"),
            drives: qsTr("Drives"), apps: qsTr("Apps"), games: qsTr("Games")
        })[row.id] || row.id
    }

    function open(id) {
        tileIndex = -1
        rowId = id
        const at = rows.list.findIndex(row => row.id === id)
        list.open(Math.max(0, at))
    }

    function moveTile(index, row) {
        tileIndex = index
        tileRow = row
        list.open(Math.max(0, list.choices.findIndex(entry => entry.id === row)))
    }

    function dismissEditor() { editor.dismiss() }
    function closeAll() {
        confirm.shown = false
        if (editor.shown) editor.dismiss()
        for (const sheet of [icons, actions, list]) sheet.shown = false
    }

    // The glyph a row wears, as the home's section pill shows it.
    function glyphFor(row) {
        return row.id === "running" ? "play" : row.id === "watching" || row.id === "library-films" ? "film"
             : row.id === "library-series" ? "tv" : row.id === "drives" ? "usb"
             : row.id === "apps" ? "apps" : row.id === "games" ? "gamepad" : (row.icon || "row")
    }
    // The names of the glyphs a row of the user's own can wear.
    function iconName(name) {
        return ({ row: qsTr("Bookmark"), star: qsTr("Star"), heart: qsTr("Heart"), kids: qsTr("Kids"), film: qsTr("Films"),
                  tv: qsTr("TV"), music: qsTr("Music"), podcast: qsTr("Podcasts"), gamepad: qsTr("Games"),
                  trophy: qsTr("Trophy"), sport: qsTr("Sport"), book: qsTr("Books"), school: qsTr("School"),
                  news: qsTr("News"), globe: qsTr("Web"), compass: qsTr("Explore"), food: qsTr("Food"),
                  home: qsTr("Home"), work: qsTr("Work"), photo: qsTr("Photos") })[name] || name
    }

    function handle(button) {
        if (confirm.shown) confirm.handle(button)
        else if (icons.shown) icons.handle(button)
        else if (editor.shown) editor.handle(button)
        else if (actions.shown) actions.handle(button)
        else if (list.shown) list.handle(button)
    }

    MenuSheet {
        id: list
        unit: root.unit
        covered: actions.shown || editor.shown
        crumb: qsTr("Home")
        title: root.tileIndex >= 0 ? qsTr("Move to row…") : qsTr("Manage rows")
        choices: {
            // A tile moves only to rows that hold tiles, not to the ones
            // Couch fills by itself.
            const entries = rows.list.filter(row => root.tileIndex < 0 || !row.automatic).map(row => ({
                id: row.id, label: root.titleFor(row),
                icon: row.hidden ? "eye-off" : root.glyphFor(row),
                hint: row.hidden ? qsTr("Hidden") : "",
                checked: root.tileIndex >= 0 && root.tileRow === row.id
            }))
            if (root.tileIndex < 0)
                entries.push({id: "", label: qsTr("New row"), icon: "plus", section: " "})
            return entries
        }
        onPicked: id => {
            if (root.tileIndex >= 0) {
                list.close()
                backend.setTileRow(root.tileIndex, id)
                root.moved(root.tileIndex)
            } else if (id === "") {
                root.editing = "new"
                editor.open("")
            } else {
                root.rowId = id
                actions.open(0)
            }
        }
    }

    MenuSheet {
        id: actions
        unit: root.unit
        nested: true
        covered: icons.shown || editor.shown
        readonly property int at: rows.list.findIndex(row => row.id === root.rowId)
        readonly property var entry: rows.list[at] || ({})
        crumb: qsTr("Manage rows")
        title: root.titleFor(entry) || ""
        choices: {
            const entries = [
                {id: "rename", label: qsTr("Rename"), icon: "keyboard"},
                {id: "up", label: qsTr("Move up"), enabled: at > 0},
                {id: "down", label: qsTr("Move down"), enabled: at >= 0 && at < rows.list.length - 1},
                {id: "visibility", label: entry.hidden ? qsTr("Show") : qsTr("Hide"), icon: "eye-off"}
            ]
            if (at >= 0 && !entry.builtIn)
                entries.splice(1, 0, {id: "icon", label: qsTr("Icon"), icon: root.glyphFor(entry), hint: root.iconName(entry.icon || "row")})
            if (entry.id === "watching" || String(entry.id).startsWith("library-"))
                entries.push({id: "watchingSettings", label: qsTr("Settings")})
            if (at >= 0 && !entry.builtIn)
                entries.push({id: "delete", label: qsTr("Delete row"), icon: "close", danger: true})
            return entries
        }
        onPicked: id => {
            if (id === "watchingSettings") {
                actions.close()
                list.close()
                root.configureWatching()
            } else if (id === "rename") {
                root.editing = id
                editor.open(entry.title || root.titleFor(entry))
            } else if (id === "icon") {
                icons.open(Math.max(0, rows.icons.indexOf(entry.icon || "row")))
            } else if (id === "delete") {
                confirm.open(qsTr("Delete %1?").arg(root.titleFor(entry)), qsTr("Its tiles go to Apps."), qsTr("Delete row"), true)
            } else {
                if (!rows.edit(id, root.rowId, ""))
                    root.failed()
                actions.close()
                list.current = Math.max(0, Math.min(list.choices.length - 1,
                    rows.list.findIndex(row => row.id === root.rowId)))
            }
        }
    }

    MenuSheet {
        id: icons
        unit: root.unit
        nested: true
        crumb: qsTr("Manage rows") + "  ›  " + (root.titleFor(actions.entry) || "")
        title: qsTr("Icon")
        choices: rows.icons.map(name => ({ id: name, icon: name, label: root.iconName(name),
                                           checked: (actions.entry.icon || "row") === name }))
        onPicked: id => {
            if (!rows.edit("icon", root.rowId, id))
                root.failed()
            icons.close()
        }
    }

    ConfirmDialog {
        id: confirm
        unit: root.unit
        onAccepted: {
            if (!rows.edit("delete", root.rowId, ""))
                root.failed()
            actions.close()
            list.current = 0
        }
    }

    EditTextSheet {
        id: editor
        z: 40 // over the menus, whose veil would cover it
        unit: root.unit
        title: root.editing === "new" ? qsTr("New row") : qsTr("Rename")
        allowEmpty: root.editing !== "new"
        onSubmitted: value => {
            if (root.editing === "new" && !value.trim())
                return
            if (!rows.edit(root.editing, root.rowId, value))
                root.failed()
            else if (root.editing === "new")
                list.current = Math.max(0, list.choices.length - 2)
            actions.close()
        }
    }
}
