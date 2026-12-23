import QtQuick
import QtQuick.Controls
import Couch

// The first run, before the tour: a few questions, one page each, with the
// answer most people want already picked. Left and right change it, A goes
// on, B goes back. Down reaches the buttons under it (Back, Skip, Next, Skip
// all), so a keyboard or a remote can do all a mouse can; the held combo, or
// a remote's Home key, leaves them all.
// Pages for what already works (the voice, a reading voice, an AI model,
// Jellyfin or Kodi) are left out. Hyprland's part (Couch's workspace and Super + Alt + T)
// needs no question: Couch does it either way.
Item {
    id: root
    anchors.fill: parent
    // Size and edges is its own screen; this waits under it meanwhile.
    property Item screenFit
    readonly property bool fitting: !!screenFit && screenFit.shown
    visible: shown && !fitting
    property bool shown: false
    signal finished()
    readonly property real unit: height / 100 * backend.uiScale / 100
    readonly property bool pad: gamepad.inUse

    readonly property var screensaverSteps: [0, 2, 5, 10, 20, 30]
    readonly property var sleepSteps: [0, 15, 30, 60, 120]
    property int screensaver: 5
    property int sleep: 15
    property bool autostart: true
    // On this PC first: nothing said leaves the box.
    readonly property var voiceSteps: ["superwhisper", "superwhisper-cloud", "voxtype", "later"]
    property string voiceChoice: "superwhisper"
    // Couch's language: "" is the system's (Omarchy's). It applies at once,
    // so the rest of the questions are in it; skipping all puts back the one
    // there was.
    readonly property var languageChoices: [{ code: "", name: systemName() }].concat(
        translator.languages.filter((code) => code !== translator.systemLanguage)
            .map((code) => ({ code: code, name: languageName(code) }))
            .sort((a, b) => a.name.localeCompare(b.name)))
    property string languageChoice: ""
    property string languageBefore: ""
    // The voice that reads the answers: those of Couch's language, or none.
    readonly property var readingVoices: {
        const list = [].concat(...speaker.languages.filter((entry) => entry.family === spoken).map((entry) => entry.voices))
        const usual = speaker.voiceFor(spoken)
        // Its own first, and alone when the list could not be loaded.
        if (usual !== "" && !list.some((entry) => entry.id === usual))
            list.unshift({ id: usual, name: usual.split("-")[1].replace(/_/g, " ") })
        return list
    }
    readonly property var readingSteps: readingVoices.map((entry) => entry.id).concat(["off"])
    property string readingPick: "" // "" until another is picked
    readonly property string readingVoice: {
        if (readingSteps.indexOf(readingPick) >= 0) return readingPick
        if (backend.speakVoice !== "" && readingSteps.indexOf(backend.speakVoice) >= 0) return backend.speakVoice
        const usual = speaker.voiceFor(spoken)
        return usual !== "" ? usual : readingSteps[0]
    }
    readonly property var speedSteps: [60, 70, 80, 90, 100, 110, 120, 130, 140, 150, 160]
    property int speedPick: 0 // 0 until one is picked: the voice's own
    readonly property int readingSpeed: speedPick > 0 ? speedPick : speaker.naturalSpeed(readingVoice)
    // Heard by itself once another speed is settled on, and with Listen at any time.
    function listen() { previewTimer.stop(); if (readingVoice !== "off") speaker.preview(readingVoice, readingSpeed) }
    Timer { id: previewTimer; interval: 700; onTriggered: if (root.shown) root.listen() }
    property bool aiNow: true
    // Asked to add a model: Main opens that page once the tour is over.
    property bool wantsAi: false

    // What speech recognition and the reading voice are first set to.
    readonly property string spoken: translator.language.split("-")[0]

    readonly property var allPages: [
        { id: "language", icon: "globe", title: qsTr("Your language"),
          text: qsTr("The language Couch shows, hears, and speaks.") },
        { id: "screen", icon: "desktop", title: qsTr("Fit the picture to the TV"),
          text: qsTr("Look at the corners of the TV: you should see four colored brackets. If one is cut off or missing, choose Adjust.") },
        { id: "screensaver", icon: "moon", title: qsTr("Screensaver"),
          text: qsTr("Starts after this long without a press on the home.") },
        { id: "sleep", icon: "sleep", title: qsTr("Auto sleep"),
          text: qsTr("The PC goes to sleep this long after the screensaver. Any button on the remote, the controller, or the keyboard wakes it.") },
        { id: "autostart", icon: "power", title: qsTr("Start at login"),
          text: qsTr("Couch opens by itself when the box starts, like a TV box does.") },
        { id: "films", icon: "film", title: qsTr("Films and series"),
          text: qsTr("Connect Jellyfin or Kodi to have your films and series on the home, and go on with what you left halfway. You can do it later under Settings.") },
        { id: "voice", icon: "mic", title: qsTr("Voice"),
          text: (gamepad.inUse ? qsTr("Hold R3, speak, and let go.") : qsTr("Press the remote's microphone key, or hold V, and speak."))
                + " " + qsTr("Opens apps, finds films, and types for you.") },
        { id: "reading", icon: "volume", title: qsTr("Reading voice"),
          text: qsTr("Couch reads its answers aloud. You can change the voice and its speed later under Settings.") },
        { id: "readingSpeed", icon: "bolt", title: qsTr("Reading speed"),
          text: qsTr("Couch reads its answers aloud. You can change the voice and its speed later under Settings.") },
        { id: "ai", icon: "cloud", title: qsTr("AI assistant"),
          text: qsTr("Ask it anything, or have it open screens and change settings, with an AI model of yours: a server at home or an online service. You can add one later under Settings.") }
    ]
    property var pages: allPages
    property int page: 0
    // Looked up in allPages, whose words follow a language picked on the way.
    readonly property var current: {
        const id = pages[Math.min(page, pages.length - 1)].id
        return allPages.find((entry) => entry.id === id)
    }
    // Without a voice there is nothing to read with, or no speed to give it.
    function leftOut(id) {
        return ((id === "reading" || id === "readingSpeed") && asked("voice") && voiceChoice === "later")
            || (id === "readingSpeed" && readingVoice === "off")
    }
    function beside(direction) {
        let to = page + direction
        while (to >= 0 && to < pages.length && leftOut(pages[to].id)) to += direction
        return to
    }
    readonly property bool last: beside(1) >= pages.length

    // Where the selection is: the answer, or one of the buttons under it.
    // Nothing skips the questions: each already holds the usual answer, so
    // going on with Next is as quick, and leaves Couch set up.
    property bool atButtons: true
    property int button: 0
    // A page about the reading voice, with one to hear.
    readonly property bool hears: (current.id === "reading" || current.id === "readingSpeed") && readingVoice !== "off"
    onHearsChanged: if (atButtons) rest() // Next moves over by one
    readonly property var buttons: {
        const list = []
        if (page > 0) list.push({ id: "back", label: qsTr("Back") })
        if (hears) list.push({ id: "listen", label: qsTr("Listen") })
        list.push({ id: "next", label: last ? qsTr("Done") : qsTr("Next"), primary: true })
        return list
    }
    // The language, the picture's size and edges, and the servers are not
    // stepped here: OK on them opens the screen that sets them.
    readonly property bool adjusts: ["language", "screen", "films"].indexOf(current.id) >= 0
    readonly property string adjustLabel: current.id === "films" ? qsTr("Connect") : current.id === "language" ? qsTr("Choose") : qsTr("Adjust")
    function adjust() {
        if (current.id === "films") connect.open()
        else if (current.id === "language") languageSheet.open(languageChoice)
        else screenFit.open(true)
    }
    readonly property bool keys: shown && !fitting && !connect.typing
    // On a new page the selection rests on Next, the usual answer being
    // there already. Worked out from the page itself: the bindings above may
    // not have caught up yet when the page changes.
    function rest() {
        atButtons = true
        const id = pages[Math.min(page, pages.length - 1)].id
        button = (page > 0 ? 1 : 0) + ((id === "reading" || id === "readingSpeed") && readingVoice !== "off" ? 1 : 0)
    }
    onPageChanged: { rest(); previewTimer.stop() }

    function minutes(value) { return value === 0 ? qsTr("Never") : qsTr("%n min", "", value) }
    function stepped(steps, value, direction) {
        const at = Math.max(0, steps.indexOf(value))
        return steps[Math.max(0, Math.min(steps.length - 1, at + direction))]
    }
    function languageName(code) {
        if (code === "en") return "English" // Qt names it after the United States
        const locale = Qt.locale(code)
        // Two of them are Portuguese: the one of a country says which.
        if (code === "pt-BR") return "Português (Brasil)"
        const name = locale.nativeLanguageName
        return name && locale.name !== "C" ? name.charAt(0).toUpperCase() + name.slice(1) : code
    }
    function systemName() { return qsTr("The system's: %1").arg(languageName(translator.systemLanguage.split("-")[0])) }
    function valueText(id) {
        if (id === "language") return languageChoice === "" ? systemName() : languageName(languageChoice)
        if (id === "screen") return qsTr("Size %1%").arg(backend.uiScale) + "  ·  " + qsTr("Edges %1%").arg(backend.overscan)
        if (id === "films") return [watching.jellyfinEnabled ? "Jellyfin" : "", watching.kodiEnabled ? "Kodi" : ""].filter(name => name !== "").join("  ·  ") || qsTr("Not connected")
        if (id === "screensaver") return minutes(screensaver)
        if (id === "sleep") return minutes(sleep)
        if (id === "autostart") return autostart ? qsTr("On") : qsTr("Off")
        if (id === "reading") {
            const entry = readingVoices.find((one) => one.id === readingVoice)
            if (!entry) return qsTr("Off")
            const name = entry.name.charAt(0).toUpperCase() + entry.name.slice(1)
            const quality = ({ x_low: qsTr("very light"), low: qsTr("light"), medium: qsTr("medium"), high: qsTr("best") })[entry.quality]
            return [name, quality, entry.installed ? qsTr("Downloaded") : entry.megabytes ? qsTr("%1 MB").arg(entry.megabytes) : ""]
                .filter((part) => !!part).join("  ·  ")
        }
        if (id === "readingSpeed") return qsTr("%1%").arg(readingSpeed)
        if (id === "ai") return aiNow ? qsTr("Set up now") : qsTr("Later")
        return voiceChoice === "later" ? qsTr("Later")
             : (voiceChoice === "voxtype" ? "Voxtype" : "Superwhisper") + "  ·  "
               + (voiceChoice === "superwhisper-cloud" ? qsTr("Cloud") : qsTr("On this PC"))
    }

    // everything: asked again on purpose, every question shows, as a new
    // user sees them.
    function open(everything) {
        // What already works needs no question.
        const skip = []
        if ((watching.jellyfinEnabled || watching.kodiEnabled) && !everything) skip.push("films")
        if (voice.ready && !everything) skip.push("voice")
        if (speaker.ready && !everything) skip.push("reading", "readingSpeed")
        if (backend.aiModels.length > 0 && !everything) skip.push("ai")
        pages = allPages.filter((entry) => skip.indexOf(entry.id) < 0)
        languageBefore = backend.appLanguage
        languageChoice = backend.appLanguage
        speaker.loadLanguages() // to pick a reading voice for any language
        page = 0
        screensaver = backend.screensaverMinutes
        sleep = 15
        autostart = true
        voiceChoice = voice.engine === "voxtype" ? "voxtype" : backend.voiceCloud ? "superwhisper-cloud" : "superwhisper"
        readingPick = everything && !backend.speakAnswers ? "off" : ""
        speedPick = backend.speakSpeed !== 100 ? backend.speakSpeed : 0
        aiNow = true
        wantsAi = false
        rest()
        shown = true
    }
    function change(direction) {
        const id = current.id
        if (id === "screensaver") screensaver = stepped(screensaverSteps, screensaver, direction)
        else if (id === "sleep") sleep = stepped(sleepSteps, sleep, direction)
        else if (id === "autostart") autostart = !autostart
        else if (id === "voice") voiceChoice = stepped(voiceSteps, voiceChoice, direction)
        else if (id === "reading") { readingPick = stepped(readingSteps, readingVoice, direction); speedPick = 0 }
        else if (id === "readingSpeed") { speedPick = stepped(speedSteps, readingSpeed, direction); previewTimer.restart() }
        else if (id === "ai") aiNow = !aiNow
    }
    function next() {
        if (last) finish(true)
        else page = beside(1)
    }
    // Back again stays on Back, to go back several pages in a row.
    function back() {
        if (connect.shown) { connect.handle(Gamepad.Back); return }
        if (languageSheet.shown) { languageSheet.close(); return }
        if (page === 0) return
        page = beside(-1)
        if (page > 0) { atButtons = true; button = 0 }
    }
    function press(id) {
        if (id === "back") back()
        else if (id === "listen") listen()
        else if (id === "next") next()
    }
    // Size and edges done: back here, on Next.
    onFittingChanged: if (shown && !fitting) rest()

    function asked(id) { return pages.some((entry) => entry.id === id) }
    function finish(apply) {
        if (!shown)
            return
        if (apply) {
            backend.screensaverMinutes = screensaver
            backend.sleepMinutes = sleep
            if (autostart !== session.autostart)
                session.setAutostart(autostart)
        }
        backend.finishSetup(true)
        if (!apply)
            backend.appLanguage = languageBefore
        // Speech recognition still to set up starts in Couch's language.
        if (apply && asked("voice") && voiceChoice !== "later")
            backend.setSpeechLanguage(spoken)
        if (apply && asked("voice") && voiceChoice !== "later") {
            const engine = voiceChoice === "voxtype" ? "voxtype" : "superwhisper"
            const cloud = voiceChoice === "superwhisper-cloud"
            const same = voice.ready && engine === voice.engine && cloud === backend.voiceCloud
            backend.voiceEngine = engine
            backend.voiceCloud = cloud
            if (!same)
                voice.setUp()
        }
        if (apply && asked("reading") && !leftOut("reading")) {
            backend.speakAnswers = readingVoice !== "off"
            if (readingVoice !== "off") {
                backend.speakVoice = readingVoice
                backend.speakSpeed = readingSpeed
                // Once the voice is in place.
                Qt.callLater(() => { if (!speaker.ready) speaker.setUp() })
            }
        } else if (apply && voiceChoice !== "later" && backend.speakAnswers) {
            const chosen = speaker.voiceFor(spoken)
            // One of this language already there: no terminal for it.
            const already = speaker.ready && (chosen === "" || speaker.voice.split("_")[0] === spoken)
            if (chosen !== "" && !already) backend.speakVoice = chosen
            // Once the new voice is in place; with the voice's download, in
            // the same terminal.
            if (!already) Qt.callLater(() => speaker.setUp())
        }
        wantsAi = apply && asked("ai") && aiNow
        // Hidden once the press has been handled everywhere, like the tour.
        Qt.callLater(() => { shown = false; finished() })
    }

    function handle(button) {
        if (fitting) return
        sounds.pressed(button)
        if (connect.shown) { connect.handle(button); return }
        if (languageSheet.shown) { languageSheet.handle(button); return }
        if (button === Gamepad.Down) { atButtons = true; return }
        if (button === Gamepad.Up) { atButtons = false; return }
        if (button === Gamepad.Back) { back(); return }
        if (atButtons) {
            if (button === Gamepad.Left) root.button = Math.max(0, root.button - 1)
            else if (button === Gamepad.Right) root.button = Math.min(buttons.length - 1, root.button + 1)
            else if (button === Gamepad.Accept) press(buttons[root.button].id)
            return
        }
        if (adjusts) { if (button === Gamepad.Accept) adjust(); return }
        if (button === Gamepad.Left) change(-1)
        else if (button === Gamepad.Right) change(1)
        else if (button === Gamepad.Accept) next()
    }
    Connections {
        target: gamepad
        enabled: root.shown && !root.fitting
        function onPressed(button) { if (root.Window.active) root.handle(button) }
    }
    // A keyboard, or a remote that acts as one.
    Shortcut { enabled: root.keys; sequence: "Left"; onActivated: root.handle(Gamepad.Left) }
    Shortcut { enabled: root.keys; sequence: "Right"; onActivated: root.handle(Gamepad.Right) }
    Shortcut { enabled: root.keys; sequence: "Up"; onActivated: root.handle(Gamepad.Up) }
    Shortcut { enabled: root.keys; sequence: "Down"; onActivated: root.handle(Gamepad.Down) }
    Shortcut { enabled: root.keys; sequences: ["Return", "Enter", "Select", "Space"]; autoRepeat: false; onActivated: root.handle(Gamepad.Accept) }
    Shortcut { enabled: root.keys; sequences: ["Escape", "Backspace", "Back"]; onActivated: root.handle(Gamepad.Back) }

    Rectangle { anchors.fill: parent; color: theme.scrim }

    // Where the picture ends, to see at a glance whether the TV shows it all.
    Item {
        anchors { fill: parent; leftMargin: parent.width * backend.overscan / 100; rightMargin: anchors.leftMargin
                  topMargin: parent.height * backend.overscan / 100; bottomMargin: anchors.topMargin }
        CornerBrackets { visible: root.visible && root.current.id === "screen" }
    }

    // Every page's words measured alike, so the card keeps one size from
    // page to page instead of growing and shrinking.
    Repeater {
        id: measures
        model: root.shown ? root.pages : []
        delegate: Label {
            required property var modelData
            visible: false
            width: body.width
            text: root.allPages.find((entry) => entry.id === modelData.id).text
            font.pixelSize: Math.round(root.unit * 2.4)
            wrapMode: Text.WordWrap
            lineHeight: 1.15
        }
    }
    readonly property real textHeight: {
        let tallest = 0
        for (let i = 0; i < measures.count; i++)
            if (measures.itemAt(i)) tallest = Math.max(tallest, measures.itemAt(i).implicitHeight)
        return tallest
    }

    PanelSurface {
        anchors.centerIn: parent
        width: Math.min(parent.width - root.unit * 8, root.unit * 110)
        height: body.implicitHeight + root.unit * 10

        Column {
            id: body
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: root.unit * 5 }
            spacing: root.unit * 3

            // Where in the questions this is.
            Row {
                spacing: root.unit * 0.8
                Repeater {
                    model: root.pages.length
                    delegate: Rectangle {
                        required property int index
                        width: index === root.page ? root.unit * 4 : root.unit * 1.2
                        height: root.unit * 1.2
                        radius: theme.radius > 0 ? height / 2 : 0
                        color: index <= root.page ? theme.accent : theme.surfaceStrong
                        Behavior on width { NumberAnimation { duration: theme.motion ? 160 : 0; easing.type: Easing.OutCubic } }
                    }
                }
            }

            Row {
                spacing: root.unit * 1.6
                Glyph {
                    anchors.verticalCenter: parent.verticalCenter
                    width: root.unit * 4; height: width
                    size: root.unit * 3.6
                    name: root.current.icon
                    color: theme.accent
                }
                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.current.title
                    color: theme.foreground
                    font.pixelSize: Math.round(root.unit * 3.8)
                    font.weight: Font.ExtraBold
                }
            }
            Label {
                width: parent.width
                height: root.textHeight
                verticalAlignment: Text.AlignTop
                text: root.current.text
                color: theme.textMuted
                font.pixelSize: Math.round(root.unit * 2.4)
                wrapMode: Text.WordWrap
                lineHeight: 1.15
            }

            // The answer: ‹ value ›, changed with left and right or a click.
            Rectangle {
                width: parent.width
                height: root.unit * 7
                radius: theme.radius
                color: theme.surfaceStrong
                FocusRing { shown: !root.atButtons; gapColor: theme.panel }
                Label {
                    anchors.centerIn: parent
                    text: root.valueText(root.current.id)
                    color: theme.foreground
                    font.pixelSize: Math.round(root.unit * 2.8)
                    font.weight: Font.Bold
                }
                MouseArea {
                    anchors.fill: parent; z: -1
                    cursorShape: root.adjusts ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: { root.atButtons = false; if (root.adjusts) root.adjust() }
                }
                // What OK on it does, where it opens a screen, at the end.
                Label {
                    visible: root.adjusts
                    anchors { verticalCenter: parent.verticalCenter; right: parent.right; rightMargin: root.unit * 2.4 }
                    text: root.adjustLabel + "  ›"
                    color: theme.accent
                    font.pixelSize: Math.round(root.unit * 2.3)
                    font.weight: Font.Bold
                }
                Repeater {
                    model: root.adjusts ? [] : [-1, 1]
                    delegate: Label {
                        required property int modelData
                        anchors { verticalCenter: parent.verticalCenter
                                  left: modelData < 0 ? parent.left : undefined; right: modelData > 0 ? parent.right : undefined
                                  margins: root.unit * 2.4 }
                        text: modelData < 0 ? "‹" : "›"
                        color: theme.foreground
                        font.pixelSize: Math.round(root.unit * 4)
                        font.weight: Font.Bold
                        MouseArea { anchors.fill: parent; anchors.margins: -root.unit; cursorShape: Qt.PointingHandCursor
                                    onClicked: { root.atButtons = false; root.change(parent.modelData) } }
                    }
                }
            }

            Row {
                anchors.right: parent.right
                spacing: root.unit * 2
                Repeater {
                    model: root.buttons
                    delegate: Rectangle {
                        id: buttonItem
                        required property var modelData
                        required property int index
                        readonly property bool selected: root.atButtons && root.button === index
                        width: buttonLabel.implicitWidth + root.unit * 4
                        height: root.unit * 5.6
                        radius: theme.radius
                        color: modelData.primary ? theme.accent : theme.surface
                        FocusRing { shown: buttonItem.selected; gapColor: theme.panel }
                        Label {
                            id: buttonLabel
                            anchors.centerIn: parent
                            text: buttonItem.modelData.label
                            color: buttonItem.modelData.primary ? theme.accentForeground : theme.foreground
                            font.pixelSize: Math.round(root.unit * 2.3)
                            font.weight: Font.Bold
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.press(buttonItem.modelData.id)
                        }
                    }
                }
            }

            KeyHints {
                unit: root.unit
                hints: {
                    const accept = root.pad ? "A" : "OK", back = root.pad ? "B" : theme.glyph("back")
                    const list = []
                    if (root.atButtons) {
                        if (root.buttons.length > 1) list.push({ key: "← →", label: qsTr("Choose") })
                        list.push({ key: accept, label: qsTr("Press") })
                        list.push({ key: "↑", label: root.adjusts ? root.adjustLabel : qsTr("Change") })
                    } else if (root.adjusts) {
                        list.push({ key: accept, label: root.adjustLabel })
                        list.push({ key: "↓", label: root.last ? qsTr("Done") : qsTr("Next") })
                    } else {
                        list.push({ key: "← →", label: qsTr("Change") })
                        list.push({ key: accept, label: root.last ? qsTr("Done") : qsTr("Next") })
                    }
                    if (root.page > 0) list.push({ key: back, label: qsTr("Back"), action: () => root.back() })
                    return list
                }
            }
        }
    }

    ModalShield {}

    LanguageSheet {
        id: languageSheet
        unit: root.unit
        usingPad: root.pad
        choices: root.languageChoices
        onPicked: (code) => { root.languageChoice = code; backend.appLanguage = code; root.rest() }
    }

    WatchingSettings {
        id: connect
        unit: root.unit
        usingPad: root.pad
        heading: qsTr("Films and series")
        connecting: true
        onShownChanged: if (!shown) root.rest()
    }
}
