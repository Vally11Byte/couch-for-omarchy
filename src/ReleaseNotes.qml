import QtQuick
import QtQuick.Controls
import Couch

// Couch's releases and their notes, as published on GitHub: every release,
// newest first, from About in Settings; or a single one, from the pill the
// home shows after an update. Nothing here is written in the app.
Rectangle {
    id: root
    property real unit: 10
    property var keyNames: ({ back: "B" })
    // One release ("0.2.0") or, empty, all of them.
    property string only: ""
    property bool shown: false
    signal closed(string only)
    readonly property string installed: updater.demoVersion || updater.version
    anchors.fill: parent
    color: theme.scrim

    readonly property var list: only === "" ? updater.releases
                                            : updater.releases.filter(release => release.version === only)

    function open(version) {
        only = version || ""
        flick.contentY = 0
        // The list is asked for when it is needed, or again after failing.
        if (updater.state !== "loading" && (updater.state !== "ready" || list.length === 0))
            updater.check()
        shown = true
    }
    function close() {
        if (!shown)
            return
        shown = false
        closed(only)
    }
    function scroll(direction) {
        const step = root.unit * 12
        flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, flick.contentY + direction * step))
    }
    // Up and down scroll; anything else closes.
    function handle(button) {
        if (button === Gamepad.Up) scroll(-1)
        else if (button === Gamepad.Down) scroll(1)
        else if (button === Gamepad.Left || button === Gamepad.Right) return
        else close()
    }

    function ms(value) { return theme.motion ? value : 0 }
    opacity: shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: root.ms(root.shown ? 180 : 120); easing.type: Easing.OutCubic } }

    MouseArea { anchors.fill: parent; enabled: root.shown; onClicked: root.close() }

    PanelSurface {
        id: card
        anchors.centerIn: parent
        anchors.verticalCenterOffset: -root.unit * 3
        width: Math.min(root.width * 0.8, root.unit * 120)
        height: Math.min(root.height * 0.72, header.implicitHeight + flick.contentHeight + root.unit * 10)
        scale: root.shown ? 1 : 0.97
        Behavior on scale { NumberAnimation { duration: root.ms(root.shown ? 180 : 120); easing.type: Easing.OutCubic } }
        MouseArea { anchors.fill: parent }

        Column {
            id: header
            anchors { top: parent.top; left: parent.left; right: parent.right; margins: root.unit * 3.7 }
            spacing: root.unit * 0.4
            Label {
                width: parent.width
                text: root.only !== "" ? qsTr("Couch %1").arg(root.only)
                      : root.installed !== "" ? qsTr("Couch %1 installed").arg(root.installed)
                      : qsTr("Development build")
                color: theme.textFaint
                font.pixelSize: Math.round(root.unit * 2.05)
            }
            Label {
                text: root.only !== "" ? qsTr("What's new") : qsTr("Release notes")
                color: theme.foreground
                font.pixelSize: Math.round(root.unit * 3.5)
                font.weight: Font.ExtraBold
            }
        }

        Flickable {
            id: flick
            anchors { top: header.bottom; topMargin: root.unit * 2.4; left: parent.left; right: parent.right
                      bottom: parent.bottom; leftMargin: root.unit * 3.7; rightMargin: root.unit * 3.7; bottomMargin: root.unit * 3.7 }
            clip: true
            contentWidth: width
            contentHeight: body.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            Behavior on contentY { NumberAnimation { duration: root.ms(160); easing.type: Easing.OutCubic } }

            Column {
                id: body
                width: flick.width
                spacing: root.unit * 4

                // Loading, offline, or nothing published yet.
                Label {
                    width: parent.width
                    visible: root.list.length === 0
                    text: updater.state === "loading" || updater.state === "" ? qsTr("Loading…")
                          : updater.state === "failed" ? qsTr("Could not reach GitHub. Try again when online.")
                          : qsTr("No release notes yet.")
                    color: theme.textMuted
                    font.pixelSize: Math.round(root.unit * 2.3)
                    wrapMode: Text.WordWrap
                }

                Repeater {
                    model: root.list
                    delegate: Column {
                        id: release
                        required property var modelData
                        width: body.width
                        spacing: root.unit * 1.2

                        Row {
                            spacing: root.unit * 1.4
                            Label {
                                anchors.verticalCenter: parent.verticalCenter
                                // The version always; the release's own name after it.
                                text: qsTr("Couch %1").arg(release.modelData.version)
                                      + (release.modelData.name === release.modelData.version ? "" : "  ·  " + release.modelData.name)
                                textFormat: Text.PlainText
                                color: theme.foreground
                                font.pixelSize: Math.round(root.unit * 3.4)
                                font.weight: Font.ExtraBold
                            }
                            Label {
                                anchors.verticalCenter: parent.verticalCenter
                                text: { translator.language; return release.modelData.date.toLocaleDateString(Qt.locale(), "d MMMM yyyy") }
                                color: theme.textMuted
                                font.pixelSize: Math.round(root.unit * 2.1)
                            }
                            // The release running now.
                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                visible: release.modelData.version === root.installed
                                width: installed.implicitWidth + root.unit * 2
                                height: installed.implicitHeight + root.unit * 0.8
                                radius: theme.radius > 0 ? height / 2 : 0
                                color: theme.accent
                                Label {
                                    id: installed
                                    anchors.centerIn: parent
                                    text: qsTr("Installed")
                                    color: theme.accentForeground
                                    font.pixelSize: Math.round(root.unit * 1.8)
                                    font.weight: Font.Bold
                                }
                            }
                        }
                        Label {
                            width: parent.width
                            visible: text !== ""
                            text: release.modelData.notes
                            textFormat: Text.MarkdownText
                            color: theme.foreground
                            linkColor: theme.accent
                            font.pixelSize: Math.round(root.unit * 2.1)
                            wrapMode: Text.WordWrap
                            lineHeight: 1.15
                        }
                    }
                }
            }
        }
    }

    HintBar {
        anchors { left: parent.left; bottom: parent.bottom; leftMargin: root.unit * 8.9; bottomMargin: root.unit * 4.1 }
        unit: root.unit
        hints: [{ key: "↑ ↓", label: qsTr("Scroll") },
                { key: root.keyNames.back, label: qsTr("Close"), action: () => root.close() }]
    }
}
