import QtQuick
import Couch

Item {
    id: root
    anchors.fill: parent
    property real unit: 10
    property bool usingPad: false
    readonly property bool shown: providers.shown || settings.shown || editor.shown
    readonly property bool typing: editor.shown
    property string provider
    property string editing
    property string address
    property string username
    property string password
    property bool enabledForKodi
    property string fieldTitle

    function open() { providers.open(0) }

    function dismissEditor() { editor.dismiss() }
    function closeAll() {
        if (editor.shown) editor.dismiss()
        settings.shown = false
        providers.shown = false
    }

    function handle(button) {
        if (editor.shown) editor.handle(button)
        else if (settings.shown) settings.handle(button)
        else if (providers.shown) providers.handle(button)
    }

    MenuSheet {
        id: providers
        unit: root.unit
        covered: settings.shown
        title: qsTr("Continue watching")
        choices: [
            {id: "jellyfin", label: qsTr("Jellyfin"), checked: watching.jellyfinEnabled, enabled: !watching.busy},
            {id: "kodi", label: qsTr("Kodi"), checked: watching.kodiEnabled, enabled: !watching.busy}
        ]
        onPicked: id => {
            root.provider = id
            root.address = id === "kodi" ? watching.kodiUrl : watching.jellyfinUrl
            root.username = id === "kodi" ? watching.kodiUser : ""
            root.password = ""
            root.enabledForKodi = watching.kodiEnabled
            settings.open(0)
        }
    }

    MenuSheet {
        id: settings
        unit: root.unit
        nested: true
        covered: editor.shown
        crumb: qsTr("Continue watching")
        title: root.provider === "kodi" ? qsTr("Kodi") : qsTr("Jellyfin")
        subtitle: watching.status
        choices: {
            const entries = [
                {id: "address", label: qsTr("Server address"), hint: root.address},
                {id: "username", label: qsTr("Username"), hint: root.username},
                {id: "password", label: qsTr("Password"), hint: root.password ? "••••••" : ""}
            ]
            if (root.provider === "kodi") {
                entries.push({id: "toggle", label: qsTr("Enable Kodi"), checked: root.enabledForKodi})
                entries.push({id: "save", label: qsTr("Save"), enabled: !watching.busy})
            } else {
                entries.push({id: "save", label: qsTr("Sign in"), enabled: !watching.busy})
                if (watching.jellyfinEnabled)
                    entries.push({id: "signout", label: qsTr("Sign out"), enabled: !watching.busy})
            }
            return entries
        }
        onClosed: root.password = ""
        onPicked: id => {
            if (id === "toggle") root.enabledForKodi = !root.enabledForKodi
            else if (id === "signout") watching.signOut()
            else if (id === "save") {
                if (root.provider === "kodi")
                    watching.saveKodi(root.address, root.username, root.password, root.enabledForKodi)
                else
                    watching.signIn(root.address, root.username, root.password)
                root.password = ""
            } else {
                root.editing = id
                root.fieldTitle = choices.find(choice => choice.id === id).label
                editor.open(root[id])
            }
        }
    }

    EditTextSheet {
        id: editor
        z: 40 // over the menus, whose veil would cover it
        unit: root.unit
        title: root.fieldTitle
        secret: root.editing === "password"
        onSubmitted: value => { root[root.editing] = value }
    }
}
