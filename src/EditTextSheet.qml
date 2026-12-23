import QtQuick
import QtQuick.Controls
import Couch

Rectangle {
    id: root
    anchors.fill: parent
    color: theme.scrim
    visible: shown
    property bool shown: false
    property real unit: 10
    property string title
    // What it is for, under the title.
    property string note: ""
    property bool secret: false
    // A password typed key by key can be looked at.
    property bool revealed: false
    // A new row needs a name; Done on an empty field says so and stays.
    property bool allowEmpty: true
    property bool missing: false
    // What the keyboard offers to type in one press, see OnScreenKeyboard.
    property string suggest: ""
    property string missingText: qsTr("Type a name first")
    signal submitted(string value)

    function open(value) {
        missing = false
        revealed = false
        field.text = value
        shown = true
        keyboard.visible = true
        field.forceActiveFocus()
    }

    function close() {
        shown = false
        field.text = ""
    }

    function submit() {
        const value = field.text
        if (!allowEmpty && value.trim() === "") { missing = true; field.forceActiveFocus(); return }
        close()
        submitted(value)
    }

    // The held return combo or the mouse's back button: the keyboard goes
    // first, then the sheet, as on the + screen. Nothing typed is lost to
    // a single press.
    function dismiss() {
        if (keyboard.visible) keyboard.visible = false
        else close()
    }

    function handle(button) {
        if (keyboard.visible)
            keyboard.handle(button)
        else if (button === Gamepad.Back)
            close()
        else if (button === Gamepad.Accept)
            keyboard.visible = true
    }

    MouseArea { anchors.fill: parent; onClicked: root.close() }

    PanelSurface {
        anchors.centerIn: parent
        anchors.verticalCenterOffset: keyboard.visible ? -keyboard.height / 2 : 0
        width: root.unit * 60
        height: root.unit * (22 + (root.missing ? 4 : 0) + (root.note !== "" ? 4.6 : 0))
        Column {
            anchors.centerIn: parent
            spacing: root.unit * 2
            Label {
                text: root.title
                textFormat: Text.PlainText
                color: theme.foreground
                font.pixelSize: root.unit * 3
            }
            Label {
                visible: root.note !== ""
                width: root.unit * 52
                elide: Text.ElideRight
                text: root.note
                textFormat: Text.PlainText
                color: theme.textMuted
                font.pixelSize: root.unit * 2.2
            }
            CouchTextField {
                id: field
                width: root.unit * 52
                height: root.unit * 6
                font.pixelSize: root.unit * 2.6
                echoMode: root.secret && !root.revealed ? TextInput.Password : TextInput.Normal
                onAccepted: root.submit()
                onKeyboardWanted: keyboard.visible = true
                onTextChanged: root.missing = false
                Keys.onEscapePressed: root.close()
                Keys.onBackPressed: root.dismiss()
            }
            Label {
                visible: root.missing
                text: root.missingText
                color: theme.urgent
                font.pixelSize: root.unit * 2
            }
            Row {
                spacing: root.unit * 2
                CouchButton { text: qsTr("Done"); highlighted: true; onClicked: root.submit() }
                CouchButton { text: qsTr("Cancel"); flat: true; onClicked: root.close() }
            }
        }
    }

    OnScreenKeyboard {
        id: keyboard
        anchors { bottom: parent.bottom; left: parent.left; right: parent.right }
        height: implicitHeight
        unit: root.unit
        field: field
        suggest: root.suggest
        password: root.secret
        passwordVisible: root.revealed
        onTogglePassword: root.revealed = !root.revealed
        onDone: root.submit()
        // Hide only hides the keys; B with them hidden closes the sheet.
        onDismissed: keyboard.visible = false
        onTypedByHand: keyboard.visible = false
    }
}
