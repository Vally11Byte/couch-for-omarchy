import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: root
    // Right-to-left languages mirror the whole window: the Translator
    // sets the application's direction from Omarchy's language registry.
    Binding { target: root.contentItem; property: "LayoutMirroring.enabled"; value: Qt.application.layoutDirection === Qt.RightToLeft }
    Binding { target: root.contentItem; property: "LayoutMirroring.childrenInherit"; value: true }
    visible: content.opacity > 0
    flags: Qt.FramelessWindowHint | Qt.WindowTransparentForInput | Qt.WindowDoesNotAcceptFocus
    color: "transparent"
    title: qsTr("Voice")
    readonly property real unit: screen ? screen.height / 100 : 7.2
    width: Math.min(screen ? screen.width * (content.answer ? 0.6 : 0.74) : 920, Math.max(18 * unit, labels.implicitWidth + 4 * unit))
    height: labels.implicitHeight + 2.4 * unit + theme.gapsOut * unit / 2
    font.family: theme.fontFamily

    PanelSurface {
        solid: false // a window of its own, blurred behind
        id: content
        anchors.fill: parent
        anchors.bottomMargin: theme.gapsOut * root.unit / 2
        opacity: voice.message.length ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: theme.motion ? 180 : 0 } }

        // Keep the last text while the pill fades.
        property string message: ""
        property string sentence: ""
        property bool answer: false
        property bool working: false
        Connections {
            target: voice
            function onFeedbackChanged() {
                if (voice.message.length) {
                    content.message = voice.message
                    content.sentence = voice.sentence
                    content.answer = voice.answering
                    content.working = voice.working
                }
            }
        }

        ColumnLayout {
            id: labels
            anchors.fill: parent
            anchors.margins: 1.2 * root.unit
            spacing: 0.5 * root.unit

            Label {
                Layout.fillWidth: true
                visible: text.length > 0
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                wrapMode: Text.Wrap
                maximumLineCount: 3
                textFormat: Text.PlainText
                // The words as they were understood, the first thing to read:
                // they tell a wrong word from a wrong command.
                text: content.sentence.length ? "“" + content.sentence + "”" : ""
                // Under an answer the question is only a reminder.
                color: content.answer ? theme.textMuted : theme.foreground
                font.pixelSize: (content.answer ? 2.1 : 3) * root.unit
                font.weight: content.answer ? Font.Medium : Font.Bold
            }
            Label {
                // While the assistant works the busy line below, shining,
                // takes this one's place: one line, never two.
                visible: !busy.active
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                wrapMode: content.answer ? Text.Wrap : Text.NoWrap
                maximumLineCount: content.answer ? 9 : 1
                textFormat: Text.PlainText
                text: content.message
                color: content.sentence.length && !content.answer ? theme.textMuted : theme.foreground
                font.pixelSize: (content.answer ? 2.8 : 2.1) * root.unit
            }
            // While the model works nothing else on screen moves: a light runs
            // across a line to show it has not stalled. Thinking, the line is a
            // word that changes; using a tool, it is what it does, as a search.
            Item {
                id: busy
                readonly property bool active: assistant.thinking && !content.answer && content.message.length > 0
                readonly property var words: [qsTr("Mulling it over…"), qsTr("Rummaging through memory…"),
                    qsTr("Lining up ideas…"), qsTr("Connecting the dots…"), qsTr("Weighing the words…"),
                    qsTr("Flipping through notes…"), qsTr("Piecing it together…"), qsTr("Polishing the answer…"),
                    qsTr("Letting it simmer…")]
                property int at: 0
                property real phase: 0
                visible: active
                Layout.fillWidth: true
                implicitWidth: word.implicitWidth
                Layout.preferredHeight: word.implicitHeight
                // It starts with what Couch said ("Thinking…"), then the words.
                onActiveChanged: if (active) at = -1
                Timer {
                    interval: 2200
                    repeat: true
                    running: busy.active && !content.working
                    // Any other word, never the same twice in a row.
                    onTriggered: busy.at = busy.at < 0 ? Math.floor(Math.random() * busy.words.length)
                                         : (busy.at + 1 + Math.floor(Math.random() * (busy.words.length - 1))) % busy.words.length
                }
                NumberAnimation on phase {
                    from: 0
                    to: 1
                    duration: 1600
                    loops: Animation.Infinite
                    running: busy.active && theme.motion
                }
                Label {
                    id: word
                    anchors.fill: parent
                    horizontalAlignment: Text.AlignHCenter
                    textFormat: Text.PlainText
                    text: content.working || busy.at < 0 ? content.message : busy.words[busy.at]
                    elide: Text.ElideRight
                    color: theme.textMuted
                    font.pixelSize: 2.1 * root.unit
                    onTextChanged: appear.restart()
                    NumberAnimation { id: appear; target: word; property: "opacity"; from: 0; to: 1; duration: theme.motion ? 250 : 0 }
                }
                // The light: the same word in the text colour, seen through
                // narrow windows that run across it, a wide faint one around a
                // bright one so the edges are soft. Clipping, not a shader, so
                // it shows on any graphics.
                Repeater {
                    model: [{ wide: 5, strength: 0.35 }, { wide: 2, strength: 0.9 }]
                    delegate: Item {
                        id: glint
                        required property var modelData
                        readonly property real start: (busy.width - word.contentWidth) / 2
                        visible: theme.motion
                        width: modelData.wide * root.unit
                        height: busy.height
                        clip: true
                        x: start - 3 * root.unit + (word.contentWidth + 6 * root.unit) * busy.phase - width / 2
                        Label {
                            x: -glint.x
                            width: word.width
                            height: word.height
                            horizontalAlignment: Text.AlignHCenter
                            textFormat: Text.PlainText
                            text: word.text
                            elide: word.elide
                            font: word.font
                            color: theme.foreground
                            opacity: word.opacity * glint.modelData.strength
                        }
                    }
                }
            }
            // Waves: the last second or so of the voice as bars mirrored
            // around a centre line, newest on the right, older ones fading.
            // They move only while listening, at the meter's pace.
            Item {
                id: waves
                visible: voice.listening
                Layout.fillWidth: true
                Layout.preferredHeight: 4.5 * root.unit
                readonly property int count: 32
                readonly property real gap: 0.35 * root.unit
                readonly property real barWidth: Math.max(2, (width - gap * (count - 1)) / count)
                Repeater {
                    model: waves.count
                    delegate: Rectangle {
                        required property int index
                        // Pad the history on the left until it fills the row.
                        readonly property var history: voice.levels
                        readonly property int at: index - (waves.count - history.length)
                        readonly property real value: at >= 0 ? Number(history[at]) : 0
                        x: index * (waves.barWidth + waves.gap)
                        width: waves.barWidth
                        height: Math.max(waves.barWidth, waves.height * value)
                        anchors.verticalCenter: parent.verticalCenter
                        radius: Math.min(theme.radius, width / 2)
                        color: theme.accent
                        opacity: 0.25 + 0.75 * (index + 1) / waves.count
                        Behavior on height { NumberAnimation { duration: 60; easing.type: Easing.OutQuad } }
                    }
                }
            }
        }
    }
}
