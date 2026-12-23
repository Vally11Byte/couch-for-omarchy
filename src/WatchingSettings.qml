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
    // The first run opens this too, to connect a server for the first time.
    property string heading: qsTr("Continue watching")
    property bool connecting: false
    // A Kodi on this PC has to be there: Couch offers to install it.
    property bool kodiHere: true
    readonly property bool kodiMissing: provider === "kodi" && !kodiHere && /^https?:\/\/(localhost|127\.0\.0\.1|\[::1\])([:/]|$)/.test(address)
    Connections { target: backend; function onTerminalTaskClosed() { root.kodiHere = watching.kodiInstalled() } }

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
        title: root.heading
        choices: [
            {id: "jellyfin", label: qsTr("Jellyfin"), checked: watching.jellyfinEnabled, enabled: !watching.busy},
            {id: "kodi", label: qsTr("Kodi"), checked: watching.kodiEnabled, enabled: !watching.busy}
        ]
        onPicked: id => {
            root.provider = id
            root.address = id === "kodi" ? watching.kodiUrl : watching.jellyfinUrl
            root.username = id === "kodi" ? watching.kodiUser : ""
            root.password = ""
            root.enabledForKodi = watching.kodiEnabled || root.connecting
            root.kodiHere = watching.kodiInstalled()
            settings.open(0)
        }
    }

    MenuSheet {
        id: settings
        unit: root.unit
        nested: true
        covered: editor.shown
        crumb: root.heading
        title: root.provider === "kodi" ? qsTr("Kodi") : qsTr("Jellyfin")
        subtitle: root.kodiMissing ? qsTr("Kodi is not installed on this PC")
                : watching.status !== "" || root.provider !== "kodi" || watching.kodiEnabled ? watching.status
                : qsTr("In Kodi, turn on Settings › Services › Control › Allow remote control via HTTP")
        choices: {
            const entries = [
                {id: "address", label: qsTr("Server address"), hint: root.address},
                {id: "username", label: qsTr("Username"), hint: root.username},
                {id: "password", label: qsTr("Password"), hint: root.password ? "••••••" : ""}
            ]
            if (root.kodiMissing)
                entries.unshift({id: "install", label: qsTr("Install Kodi"), icon: "download"})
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
            // In Omarchy's terminal, which asks before it installs.
            else if (id === "install") backend.installPackage("kodi")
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
        suggest: root.editing === "address" ? "address" : ""
        onSubmitted: value => { root[root.editing] = value }
    }
}
