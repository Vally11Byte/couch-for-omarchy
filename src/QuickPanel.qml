import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import Couch

// The panel that slides in from the right, in sections: sound,
// connections, settings, the desktop, and power. Up and down pick a row
// (the list scrolls to follow), left and right change a value, A acts, B
// closes.
Item {
    id: root
    property real unit: 10
    property int current: 0
    property string passwordNetwork: ""
    property bool passwordVisible: false
    readonly property bool askingPassword: shown && passwordNetwork !== ""
    readonly property bool typing: askingPassword || shown && editor.shown
    onTypingChanged: passwordKeyboard.byHand = false

    function dismissPassword() {
        passwordNetwork = ""
        passwordVisible = false
        wifiPassword.clear()
    }

    function dismissTyping() {
        if (editor.shown) editor.dismiss()
        else dismissPassword()
    }

    function submitPassword() {
        if (wifiPassword.text === "")
            return
        system.connectWithPassword(passwordNetwork, wifiPassword.text)
        dismissPassword()
    }
    property string devicesView: ""
    readonly property bool wifiView: devicesView === "wifi"
    readonly property var deviceRows: wifiView ? wifiRows : bluetoothRows
    onDeviceRowsChanged: {
        if (wifiView) {
            const at = deviceRows.findIndex((row) => row.kind === "network" && row.name === selectedNetwork)
            pickDevice(Math.max(0, at))
        } else {
            pickDevice(Math.min(deviceIndex, deviceRows.length - 1))
        }
    }
    property int deviceIndex: 0
    property string selectedNetwork: ""
    // A saved network or paired device waiting for the second press that
    // forgets it (Y, E, or a right click), like the power rows.
    property string forgetting: ""
    onDeviceIndexChanged: forgetting = ""
    function canForget(row) {
        return !!row && (row.kind === "paired" || (row.kind === "network" && (row.saved || row.connected)))
    }
    // What holding OK, or Y, does here: forgets a device, mutes the microphone.
    readonly property bool hasOptions: !confirm.shown
        && (devicesView !== "" ? canForget(deviceRows[deviceIndex]) : !!rows[current] && (rows[current].id === "mic" || rows[current].id.startsWith("ai:")
                                                                       || rows[current].id === "webSearch" && backend.searchUrl !== ""))
    function forgetDevice(index) {
        const row = deviceRows[index]
        if (!canForget(row)) return
        const key = wifiView ? row.name : row.address
        if (forgetting !== key) { forgetting = key; return }
        forgetting = ""
        if (wifiView) system.forgetWifi(row.name)
        else system.forgetDevice(row.address)
    }

    function pickDevice(index) {
        deviceIndex = index
        const row = deviceRows[index]
        selectedNetwork = row && row.kind === "network" ? row.name : ""
    }
    property bool shown: false
    // Key names for the device used last; Main.qml fills it.
    property var keyNames: ({ accept: "A", back: "B", mute: "A" })
    signal action(string id)
    // Leaving for a page of its own (Continue watching, Size and edges…):
    // where to come back to when that page closes.
    signal leaving(string page, int row)

    anchors.fill: parent
    // Shown while open and while sliding out after closing; not while the
    // window merely changes size (an app closing makes Couch full screen
    // again, and the hidden panel would otherwise glide into view).
    property bool closing: false
    onShownChanged: closing = !shown
    visible: shown || closing

    // The panel has pages: the main one, and Settings and Power under it.
    // A row with `section` starts a new section under that title; a row
    // with `page` opens that page.
    property string page: ""
    // About says whether a newer release is out; it asks GitHub when shown.
    onPageChanged: if (page === "settings" && updater.state !== "loading") updater.check()
    readonly property var pages: ({
        "": [
            { id: "volume", label: qsTr("Volume"), icon: "volume", section: qsTr("Audio") },
            { id: "output", label: qsTr("Audio output"), icon: "output" },
            { id: "mic", label: qsTr("Microphone"), icon: "mic" },
            { id: "tvVolume", label: qsTr("TV volume"), icon: "tv" },
            { id: "bluetooth", label: qsTr("Bluetooth devices"), icon: "bluetooth", section: qsTr("Connections") },
            { id: "wifi", label: qsTr("Wi-Fi"), icon: "wifi" },
            { id: "tv", label: qsTr("TV"), icon: "tv", page: "tv" },
            { id: "awake", label: qsTr("Keep the screen on"), icon: "coffee", section: qsTr("System") },
            { id: "update", label: qsTr("Update system"), icon: "restart" },
            { id: "desktop", label: qsTr("Desktop"), icon: "desktop" },
            { id: "terminal", label: qsTr("Terminal"), icon: "terminal" },
            { id: "settings", label: qsTr("Settings"), icon: "settings", page: "settings" },
            { id: "power", label: qsTr("Power"), icon: "power", page: "power" },
            // Only in a build of no release: tools for trying Couch out.
            { id: "demoNotes", label: qsTr("Fake release notes"), icon: "gift", section: qsTr("Debug") },
            { id: "redoSetup", label: qsTr("Redo the first run"), icon: "restart" }
        ],
        "settings": [
            { id: "voice", label: qsTr("Voice and assistant"), icon: "mic", section: qsTr("General"), page: "voice" },
            { id: "browser", label: qsTr("Web apps"), icon: "globe" },
            { id: "pause", label: qsTr("Pause when leaving an app"), icon: "pause" },
            { id: "sounds", label: qsTr("Sounds"), icon: "volume" },
            { id: "watching", label: qsTr("Continue watching"), icon: "film" },
            { id: "help", label: qsTr("All the controls"), icon: "help" },
            { id: "tour", label: qsTr("Tour of the controls"), icon: "play" },
            { id: "screenfit", label: qsTr("Size and edges"), icon: "desktop", section: qsTr("Screen") },
            { id: "wallpaper", label: qsTr("Show system wallpaper"), icon: "desktop" },
            { id: "blur", label: qsTr("Wallpaper blur"), icon: "desktop" },
            { id: "screensaver", label: qsTr("Screensaver"), icon: "moon" },
            { id: "sleep", label: qsTr("Auto sleep"), icon: "sleep" },
            { id: "autostart", label: qsTr("Start at login"), icon: "power", section: qsTr("Start and sleep") },
            { id: "wake", label: qsTr("Back to the TV after sleep"), icon: "sleep" },
            { id: "guide", label: qsTr("Guide button opens Couch"), icon: "gamepad", section: qsTr("Controller and remote") },
            { id: "remote", label: qsTr("Remote's keys work in apps"), icon: "tv" },
            { id: "version", label: qsTr("Couch"), icon: "info", section: qsTr("About") },
            { id: "releases", label: qsTr("Release notes"), icon: "gift" },
            { id: "source", label: qsTr("Source code"), icon: "globe" },
            { id: "license", label: qsTr("License"), icon: "book" },
            { id: "uninstall", label: qsTr("Uninstall"), icon: "close", page: "uninstall" }
        ],
        "uninstall": [
            { id: "uninstallKeep", label: qsTr("Keep my settings"), icon: "settings", confirm: true },
            { id: "uninstallAll", label: qsTr("Delete everything"), icon: "close", confirm: true }
        ],
        "tv": [
            { id: "tvNetwork", label: qsTr("Smart TV on the network"), icon: "wifi" },
            { id: "tvCec", label: qsTr("HDMI-CEC adapter"), icon: "plug",
              note: qsTr("For a USB adapter between the PC and the TV, if you have one") },
            { id: "tvPowerOn", label: qsTr("Turn the TV on with the PC"), icon: "power", section: qsTr("Automatic") },
            { id: "tvPowerOff", label: qsTr("Turn the TV off when the PC sleeps"), icon: "sleep" },
            { id: "tvRemote", label: qsTr("TV remote controls Couch"), icon: "gamepad" },
            { id: "tvInput", label: qsTr("The PC's HDMI input"), icon: "tv" },
            { id: "tvForget", label: qsTr("Forget this TV"), icon: "quit", confirm: true }
        ],
        "voice": [
            { id: "voiceState", label: qsTr("Voice commands"), icon: "mic", section: qsTr("Speech to text") },
            { id: "voiceEngine", label: qsTr("Speech recognition"), icon: "settings" },
            { id: "voicePlace", label: qsTr("Where it works"), icon: "cloud" },
            { id: "voiceLanguage", label: qsTr("Voice language"), icon: "globe", page: "voiceLanguage" },
            { id: "speak", label: qsTr("Read answers aloud"), icon: "volume", section: qsTr("Text to speech") },
            { id: "speakVoice", label: qsTr("Reading voice"), icon: "globe", page: "speakLanguages" },
            { id: "speakSpeed", label: qsTr("Reading speed"), icon: "bolt" },
            { id: "concise", label: qsTr("Concise answers"), icon: "row" },
            ...backend.aiModels.map((model, i) => ({ id: "ai:" + i, label: model.name, icon: "cloud", section: i === 0 ? qsTr("AI model") : "" })),
            { id: "aiAdd", label: qsTr("Add an AI model"), icon: "plus", section: backend.aiModels.length ? "" : qsTr("AI model"), page: "aiServices" },
            ...(backend.aiModels.length ? [{ id: "aiTools", label: qsTr("Assistant's tools"), icon: "tune", page: "aiTools" }] : []),
            { id: "aiInstructions", label: qsTr("Instructions for the assistant"), icon: "file" }
        ],
        // What the assistant can do: some always, some only if the user says.
        "aiTools": [
            { id: "toolControls", label: qsTr("Couch's controls"), icon: "settings", section: qsTr("Always on"),
              note: qsTr("Opens screens, changes settings, and does things on the home; it asks you first for what lasts") },
            { id: "toolGuide", label: qsTr("Couch's guide"), icon: "help", note: qsTr("Reads how Couch works, to answer questions about it") },
            { id: "toolWeather", label: qsTr("Weather"), icon: "cloud", note: qsTr("Asks wttr.in, with the city") },
            { id: "toolPages", label: qsTr("Pages"), icon: "row",
              note: qsTr("Shows cards, drawings, and links on the screen, to move through with the arrows") },
            { id: "webSearch", label: qsTr("Web search"), icon: "search", section: qsTr("Yours to turn on"),
              note: qsTr("Searches the web through your SearXNG, for news, people, and prices") },
            { id: "aiScene", label: qsTr("Let it know what you are using"), icon: "tv",
              note: qsTr("It is told the app in front and its window title, what is playing, and your apps and games, so you can ask about them") },
            { id: "aiScreen", label: qsTr("See the screen"), icon: "photo",
              note: qsTr("When you ask about what is on it, it gets a picture of the window in front. Only for models that see pictures") }
        ],
        // The languages Piper speaks, and one language's voices.
        "speakLanguages": speaker.languages.length
            ? speakFirst.concat(speaker.languages.filter((entry) => speakFirst.indexOf(entry) < 0))
                .map((entry) => ({ id: "speaks:" + entry.code, label: entry.name, page: "speakVoices" }))
            : [{ id: "speakRetry", label: speaker.failed ? qsTr("Could not load the voices") : qsTr("Loading…"), icon: "globe" }],
        "speakVoices": speakChoices.map((entry) => ({ id: "voice:" + entry.id, label: entry.name + " · " + qualityName(entry.quality) })),
        // Adding a model: whose it is, the token, and which one.
        "aiServices": aiServices.map((service, i) => ({ id: "service:" + i, label: service.name, icon: service.url ? "cloud" : "globe" })),
        "aiToken": [
            { id: "tokenPaste", label: qsTr("Paste it from the clipboard"), icon: "file" },
            { id: "tokenType", label: qsTr("Type it"), icon: "terminal" },
            { id: "tokenNone", label: qsTr("It needs none"), icon: "bolt" }
        ],
        "aiPick": (assistant.loading ? [{ id: "aiWait", label: qsTr("Asking for its models…"), icon: "cloud" }]
            : assistant.error !== "" ? [{ id: "aiRetry", label: assistant.error, icon: "restart" }]
            : assistant.models.map((name) => ({ id: "model:" + name, label: name })))
            .concat([{ id: "aiType", label: qsTr("Type the model's name"), icon: "terminal" }]),
        "voiceLanguage": voiceLanguages.map((code) => ({ id: "language:" + code, label: languageName(code) })),
        "power": [
            { id: "suspend", label: qsTr("Sleep"), icon: "sleep" },
            { id: "reboot", label: qsTr("Restart"), icon: "restart", confirm: true },
            { id: "poweroff", label: qsTr("Shut down"), icon: "power", confirm: true },
            { id: "quit", label: qsTr("Quit Couch"), icon: "quit", confirm: true }
        ]
    })
    // The likely languages first: the voice in use, and the interface's.
    readonly property var speakFirst: speaker.languages.filter((entry) => speaker.voice.startsWith(entry.code + "-"))
        .concat(speaker.languages.filter((entry) => !speaker.voice.startsWith(entry.code + "-") && entry.family === interfaceLanguage))
    property string speakCode: ""
    readonly property var speakChoices: {
        const entry = speaker.languages.find((entry) => entry.code === speakCode)
        return entry ? entry.voices : []
    }
    function qualityName(quality) {
        return ({ x_low: qsTr("very light"), low: qsTr("light"), medium: qsTr("medium"), high: qsTr("best") })[quality]
    }
    // "Italiano · Paola", from the voice's own name when the list is not loaded.
    readonly property string speakName: {
        const parts = speaker.voice.split("-")
        const name = parts[1].replace(/_/g, " ")
        return languageName(parts[0].split("_")[0]) + " · " + name.charAt(0).toUpperCase() + name.slice(1)
    }
    readonly property var speedSteps: [60, 70, 80, 90, 100, 110, 120, 130, 140, 150, 160]
    // Heard once the speed has been settled on, not at every step.
    Timer { id: sampleTimer; interval: 700; onTriggered: speaker.sample() }

    Connections {
        target: lookup
        function onSearchStateChanged() {
            if (["", "trying", "works"].indexOf(lookup.searchState) < 0) backend.operationFailed(lookup.searchState)
        }
    }

    readonly property var aiServices: [
        { name: "Anthropic (Claude)", url: "https://api.anthropic.com/v1" },
        { name: "OpenAI (ChatGPT)", url: "https://api.openai.com/v1" },
        { name: "Google Gemini", url: "https://generativelanguage.googleapis.com/v1beta/openai" },
        { name: "OpenRouter", url: "https://openrouter.ai/api/v1" },
        { name: qsTr("Ollama on this PC"), url: "http://localhost:11434/v1", free: true },
        { name: qsTr("Another address"), url: "" }
    ]
    // What is being added; the token goes no further than here and the config.
    property string aiUrl: ""
    property string aiToken: ""
    function pickModels() {
        assistant.loadModels(aiUrl, aiToken)
        goTo("aiPick", 0)
    }
    function addModel(name) {
        backend.addAiModel(aiUrl, aiToken, name.trim())
        aiToken = ""
        goTo("voice", Math.max(0, shownRows("voice").findIndex((row) => row.id === "ai:" + backend.aiModel)))
    }
    function typed(what, value) {
        if (what === "address") {
            const url = assistant.address(value)
            if (url === "") { backend.operationFailed(qsTr("That is not an address")); return }
            aiUrl = url
            goTo("aiToken", 0)
        } else if (what === "token") {
            aiToken = value.trim()
            pickModels()
        } else if (what === "search") {
            const url = lookup.searchAddress(value)
            if (url === "") { backend.operationFailed(qsTr("That is not an address")); return }
            backend.searchUrl = url
            lookup.trySearch(url)
        } else {
            addModel(value)
        }
    }

    // Glassy already shows the compositor's background through the window.
    readonly property var rows: shownRows(page)
    function shownRows(name) { return pages[name].filter((row) =>
        (row.id !== "wifi" || system.wifiPresent) && (row.id !== "wallpaper" || !theme.glassy)
        && (row.id !== "blur" || (backend.showWallpaper && !theme.glassy))
        && (row.id !== "voicePlace" || voice.canCloud)
        && (row.id !== "uninstall" || updater.removable)
        && (row.id !== "voiceLanguage" || (voice.ready && voice.language !== ""))
        && tvRowShown(row.id) && ((row.id !== "demoNotes" && row.id !== "redoSetup") || updater.dev)) }
    // TV rows show only for what the TV control in use can do.
    function tvRowShown(id) {
        switch (id) {
        case "tvVolume": return tv.canVolume
        case "tvPowerOn": return tv.canPowerOn
        case "tvPowerOff": return tv.canPowerOff
        case "tvRemote": return tv.canRemote
        case "tvInput": return tv.configured && tv.canInput && !tv.cecReady
        case "tvForget": return tv.configured
        }
        return true
    }
    onRowsChanged: current = Math.max(0, Math.min(current, rows.length - 1))
    readonly property string pageTitle: titleOf(page)
    function titleOf(page) { return page === "settings" ? qsTr("Settings") : page === "power" ? qsTr("Power")
                                      : page === "tv" ? qsTr("TV") : page === "voice" ? qsTr("Voice and assistant")
                                      : page === "speakLanguages" ? qsTr("Reading voice")
                                      : page === "speakVoices" ? (speaker.languages.find((entry) => entry.code === speakCode) || {}).name || ""
                                      : page === "aiServices" ? qsTr("Add an AI model") : page === "aiToken" ? qsTr("Token (API key)")
                                      : page === "aiPick" ? qsTr("Model") : page === "aiTools" ? qsTr("Assistant's tools")
                                      : page === "voiceLanguage" ? qsTr("Voice language")
                                      : page === "uninstall" ? qsTr("Uninstall %1?").arg("Couch") : "" }
    // The page Back goes to.
    readonly property string pageAbove: ({ voice: "settings", uninstall: "settings", voiceLanguage: "voice", speakLanguages: "voice", speakVoices: "speakLanguages",
                                           aiServices: "voice", aiToken: "aiServices", aiPick: "aiServices", aiTools: "voice" })[page] || ""
    function goBack() {
        if (pageAbove === "") goTo("")
        else goTo(pageAbove, Math.max(0, shownRows(pageAbove).findIndex((row) => row.page === page
                                                              && (page !== "speakVoices" || row.id === "speaks:" + speakCode))))
    }

    // Pages slide: out one way, in from the other. Back returns to the row
    // the page was opened from.
    property int pageDirection: 1
    property int returnRow: 0
    function goTo(target, row) {
        if (target === page)
            return
        pageDirection = target === pageAbove || target === "voice" && page !== "settings" ? -1 : 1
        if (page === "")
            returnRow = current
        pageSwitch.target = target
        pageSwitch.row = target === "" ? returnRow : (row || 0)
        pageSwitch.restart()
    }

    // A power row asks for a second press; this is the one waiting for it.
    property string confirming: ""
    onCurrentChanged: { confirming = ""; placeChoice = "" }

    // Where Superwhisper works, "local" or "cloud". Left and right pick one,
    // A applies it: it changes for the whole desktop, and local may download
    // a model, so it never happens just by passing over the row.
    property string placeChoice: ""
    readonly property string place: backend.voiceCloud ? "cloud" : "local"
    readonly property string interfaceLanguage: translator.language.split(/[-_]/)[0].toLowerCase()
    // Every language the program knows, by name, after the likely ones: the
    // one in use, the interface's, and the two Couch takes commands in
    // (others are for dictating). Voxtype can also listen for two at once.
    readonly property var voiceLanguages: {
        const own = interfaceLanguage
        const pairs = voice.engine === "voxtype" ? [own === "en" ? "it,en" : own + ",en"] : []
        const first = [voice.language, own, "it", "en"].concat(pairs, ["auto"])
            .filter((code, at, all) => code && all.indexOf(code) === at
                    && (code.indexOf(",") > 0 || code === voice.language || voice.languages.indexOf(code) >= 0))
        const rest = voice.languages.filter((code) => first.indexOf(code) < 0)
        rest.sort((a, b) => languageName(a).localeCompare(languageName(b)))
        return first.concat(rest)
    }
    function languageName(code) {
        if (code === "auto") return voice.engine === "superwhisper" ? qsTr("System language") : qsTr("Any language")
        return code.split(",").map((part) => {
            // Qt names "en" after the United States; Whisper's is any English.
            if (part === "en") return "English"
            if (part === "es") return "Español" // Qt adds the country
            const name = Qt.locale(part).nativeLanguageName
            if (part === "en-GB") return "English (UK)"
            return name && Qt.locale(part).name !== "C" ? name.charAt(0).toUpperCase() + name.slice(1) : part
        }).join(" + ")
    }

    readonly property var screensaverSteps: [0, 2, 5, 10, 20, 30]
    readonly property var sleepSteps: [0, 15, 30, 60, 120]
    readonly property var blurSteps: ["none", "light", "medium", "strong"]
    function blurName(value) {
        return value === "none" ? qsTr("None") : value === "light" ? qsTr("Light")
             : value === "strong" ? qsTr("Strong") : qsTr("Medium")
    }
    function soundName(value) {
        return value === "off" ? qsTr("Off") : value === "wood" ? qsTr("Wood") : value === "neon" ? "Neon" : "Kalimba"
    }
    function stepped(steps, value, direction) {
        const at = Math.max(0, steps.indexOf(value))
        return steps[(at + direction + steps.length) % steps.length]
    }
    function minutes(value) { return value === 0 ? qsTr("Never") : qsTr("%n min", "", value) }

    // Left and right on a row that has a value.
    function change(id, direction) {
        if (id === "volume") system.changeVolume(5 * direction)
        else if (id === "output") system.nextOutput(direction)
        else if (id === "mic") system.nextInput(direction)
        else if (id === "voiceEngine") backend.voiceEngine = voice.engine === "voxtype" ? "superwhisper" : "voxtype"
        else if (id === "voicePlace") placeChoice = (placeChoice || place) === "local" ? "cloud" : "local"
        else if (id === "speak") backend.speakAnswers = !backend.speakAnswers
        else if (id === "aiScene") backend.aiScene = !backend.aiScene
        else if (id === "aiScreen") backend.aiScreen = !backend.aiScreen
        else if (id === "concise") backend.conciseAnswers = !backend.conciseAnswers
        else if (id === "speakSpeed") {
            const at = Math.max(0, speedSteps.indexOf(backend.speakSpeed)) + direction
            if (at < 0 || at >= speedSteps.length) return
            backend.speakSpeed = speedSteps[at]
            sampleTimer.restart()
        }
        else if (id === "remote") backend.remoteKeys = !backend.remoteKeys
        else if (id === "browser") backend.webEngine = backend.webEngine === "firefox" ? "chromium" : "firefox"
        else if (id === "screensaver") backend.screensaverMinutes = stepped(screensaverSteps, backend.screensaverMinutes, direction)
        else if (id === "sleep") backend.sleepMinutes = stepped(sleepSteps, backend.sleepMinutes, direction)
        else if (id === "pause") backend.pauseOnLeave = !backend.pauseOnLeave
        else if (id === "wallpaper") backend.showWallpaper = !backend.showWallpaper
        else if (id === "sounds") backend.sounds = stepped(sounds.styles, backend.sounds, direction)
        else if (id === "blur") backend.wallpaperBlur = stepped(blurSteps, backend.wallpaperBlur, direction)
        else if (id === "autostart") session.setAutostart(!session.autostart)
        else if (id === "wake") backend.wakeToTv = !backend.wakeToTv
        else if (id === "guide") backend.guideButton = !backend.guideButton
        else if (id === "tvVolume") direction > 0 ? tv.volumeUp() : tv.volumeDown()
        else if (id === "tvPowerOn") tv.powerWithPc = !tv.powerWithPc
        else if (id === "tvPowerOff") tv.offOnSleep = !tv.offOnSleep
        else if (id === "tvRemote") tv.remoteControlsCouch = !tv.remoteControlsCouch
        else if (id === "tvInput") tv.hdmiInput = (tv.hdmiInput + direction + 3) % 4 + 1
    }

    readonly property string micText: system.micMuted ? qsTr("Muted") + "  ·  " + system.input : system.input
    function valueText(id, selected) {
        if (id === "volume") return system.muted ? qsTr("Muted") : selected ? "‹  " + system.volume + "%  ›" : system.volume + "%"
        if (id === "mic") return system.micMuted ? qsTr("Muted") : system.inputCount > 1 ? "›" : ""
        if (id === "output") return system.outputCount > 1 ? "›" : ""
        if (id === "bluetooth" || id === "settings" || id === "power") return "›"
        if (id === "tv") return (tv.configured ? tv.tvName : tv.cecReady ? qsTr("HDMI-CEC") : qsTr("Set up")) + "  ›"
        if (id === "tvVolume") return selected ? "‹  −   +  ›" : "" // the TV does not say its level
        if (id === "tvNetwork") return tv.configured ? tv.tvName + (tv.networkConnected ? "" : "  ·  " + qsTr("not answering")) + "  ›" : qsTr("Set up") + "  ›"
        if (id === "tvCec") return tv.cecReady ? qsTr("Connected") : tv.cecInstalled ? qsTr("Not found") : qsTr("Set up") + "  ›"
        if (id === "update") return system.checkingUpdates ? qsTr("Checking…")
            : system.updateSummary || (system.updateCheckFailed ? qsTr("Could not check")
              : system.updateChecked ? qsTr("Up to date") : qsTr("Check for updates"))
        if (id === "wifi") return (!system.wifiOn ? qsTr("Off")
            : system.wifiConnected || qsTr("Not connected")) + "  ›"
        if (id === "voiceState") return !voice.ready ? qsTr("Set up") : qsTr("Ready")
        if (id === "voice") return (!voice.ready ? qsTr("Set up") : voice.engine === "superwhisper" ? "Superwhisper" : "Voxtype") + "  ›"
        if (id === "speak") return qsTr("Set up")
        if (id === "speakVoice") return speakName + "  ›"
        if (id.startsWith("speaks:")) return speaker.voice.startsWith(id.slice(7) + "-") ? "✓  ›" : "›"
        if (id.startsWith("voice:")) {
            const entry = speakChoices.find((entry) => entry.id === id.slice(6))
            if (!entry) return ""
            return entry.id === speaker.voice && entry.installed ? "✓" : entry.installed ? qsTr("Downloaded") : qsTr("%1 MB").arg(entry.megabytes)
        }
        if (id.startsWith("ai:")) {
            const entry = backend.aiModels[Number(id.slice(3))]
            return !entry ? "" : entry.host + (Number(id.slice(3)) === backend.aiModel ? "  ✓" : "")
        }
        if (id === "aiAdd" || id === "aiTools" || id.startsWith("service:")) return "›"
        if (id === "webSearch") return backend.searchUrl === "" ? qsTr("Set up")
            : lookup.searchState === "trying" ? qsTr("Trying…") : lookup.searchState === "" || lookup.searchState === "works"
              ? backend.searchUrl.replace(/^https?:\/\/(?:[^@\/]*@)?/, "") + (lookup.searchState === "works" ? "  ✓" : "") : qsTr("Not working")
        if (id === "aiInstructions") return qsTr("Edit")
        if (id === "voicePlace") {
            const name = (placeChoice || place) === "cloud" ? qsTr("Cloud") : qsTr("On this PC")
            return selected ? "‹  " + name + "  ›" : name
        }
        if (id === "voiceLanguage") {
            return (voice.changingLanguage ? qsTr("Changing…") : languageName(voice.language)) + "  ›"
        }
        if (id.startsWith("language:")) return id.slice(9) === voice.language ? "✓" : ""
        if (id === "awake") return system.stayAwake ? qsTr("On") : qsTr("Off")
        if (id === "screenfit") return qsTr("%1%").arg(backend.uiScale) + "  ·  " + qsTr("%1%").arg(backend.overscan) + "  ›"
        if (id === "tour" || id === "help") return qsTr("Show")
        if (id === "watching") return "›"
        if (id === "version") {
            const installed = updater.version !== "" ? updater.version
                : qsTr("Development build") + (updater.commit ? " " + updater.commit.slice(0, 7) : "")
            if (updater.busy) return installed + "  ·  " + qsTr("Updating…")
            if (updater.available) return installed + "  ·  " + qsTr("%1 available").arg(updater.latest) + "  ›"
            if (updater.state === "loading") return installed + "  ·  " + qsTr("Checking…")
            if (updater.state === "failed") return installed + "  ·  " + qsTr("Could not check")
            if (updater.state === "ready" && updater.version !== "") return installed + "  ·  " + qsTr("Up to date")
            return installed
        }
        if (id === "releases") return "›"
        if (id === "demoNotes") return updater.demoVersion !== "" ? qsTr("On") : qsTr("Show")
        if (id === "redoSetup") return qsTr("Show")
        if (id === "source") return "github.com/" + updater.repository
        if (id === "license") return "MIT"
        let value = ""
        if (id === "voiceEngine") value = voice.engine === "superwhisper" ? "Superwhisper" : "Voxtype"
        else if (id === "speakSpeed") value = qsTr("%1%").arg(backend.speakSpeed)
        else if (id === "browser") value = backend.webEngine === "firefox" ? (backend.ublock === "ready" ? "Firefox + uBlock" : "Firefox") : "Chromium"
        else if (id === "screensaver") value = minutes(backend.screensaverMinutes)
        else if (id === "sleep") value = minutes(backend.sleepMinutes)
        else if (id === "pause") value = backend.pauseOnLeave ? qsTr("Yes") : qsTr("No")
        else if (id === "wallpaper") value = backend.showWallpaper ? qsTr("On") : qsTr("Off")
        else if (id === "sounds") value = soundName(backend.sounds)
        else if (id === "blur") value = blurName(backend.wallpaperBlur)
        else if (id === "autostart") value = session.busy ? qsTr("…") : session.autostart ? qsTr("On") : qsTr("Off")
        else if (id === "wake") value = backend.wakeToTv ? qsTr("On") : qsTr("Off")
        else if (id === "guide") value = backend.guideButton ? qsTr("On") : qsTr("Off")
        else if (id === "tvPowerOn") value = tv.powerWithPc ? qsTr("On") : qsTr("Off")
        else if (id === "tvPowerOff") value = tv.offOnSleep ? qsTr("On") : qsTr("Off")
        else if (id === "tvRemote") value = tv.remoteControlsCouch ? qsTr("On") : qsTr("Off")
        else if (id === "tvInput") value = qsTr("HDMI %1").arg(tv.hdmiInput)
        else return ""
        return selected ? "‹  " + value + "  ›" : value
    }

    // The Bluetooth list: devices already paired, the search row, and what
    // the search finds.
    readonly property var bluetoothRows: {
        const list = []
        for (const device of system.paired)
            list.push({ kind: "paired", address: device.address, name: device.name, connected: device.connected })
        list.push({ kind: "search" })
        for (const device of system.devices)
            list.push({ kind: "new", address: device.address, name: device.name })
        return list
    }

    readonly property var wifiRows: {
        const list = [{ kind: "radio", name: qsTr("Wi-Fi") }]
        for (const network of system.wifiNetworks)
            list.push({ kind: "network", name: network.ssid, signal: network.signal,
                        secure: network.secure, saved: network.saved, connected: network.active,
                        needsPassword: network.secure && !network.saved && !network.active })
        return list
    }

    function closeDevices() {
        forgetting = ""
        dismissPassword()
        if (wifiView) system.stopWifiScan()
        else if (devicesView === "bluetooth") system.stopScan()
        devicesView = ""
    }

    function wifiStatus(row) {
        if (row.kind === "radio") {
            if (system.wifiFailed === "radio" || system.wifiFailed === "scan")
                return qsTr("Did not work, try again")
            if (system.wifiScanning)
                return qsTr("Searching…")
            return system.wifiOn ? qsTr("On") : qsTr("Off")
        }
        const signal = qsTr("%1%").arg(row.signal)
        if (forgetting === row.name) return qsTr("Press again to forget")
        if (system.wifiTarget === row.name) {
            if (system.wifiBusy === "forget") return qsTr("Forgetting…")
            if (system.wifiBusy === "connect") return qsTr("Connecting…")
            if (system.wifiBusy === "disconnect") return qsTr("Disconnecting…")
            if (system.wifiFailed === "connect" || system.wifiFailed === "disconnect")
                return qsTr("Did not work, try again")
        }
        if (row.needsPassword) return qsTr("Needs a password") + "  ·  " + signal
        const state = row.connected ? qsTr("Connected") : row.saved ? qsTr("Saved") : ""
        return state ? state + "  ·  " + signal : signal
    }

    function open() {
        system.refreshAudio()
        system.refreshWifi()
        voice.detect()
        if (page !== "")
            page = ""
        current = 0
        confirming = ""
        closeDevices()
        mainFlick.contentY = 0
        shown = true
    }
    function openAt(target, row) {
        open()
        page = target
        current = Math.max(0, Math.min(row, rows.length - 1))
    }
    // A page of the panel by name, on the row with that id; Wi-Fi and
    // Bluetooth open from a row of the first page.
    function openOn(target, rowId) {
        const devices = target === "wifi" || target === "bluetooth"
        if (target === "speakLanguages") speaker.loadLanguages()
        openAt(devices ? "" : target, 0)
        const at = rows.findIndex((row) => row.id === (devices ? target : rowId))
        current = Math.max(0, at)
        if (devices && at >= 0) activate(at)
    }
    function openVoice() {
        open()
        page = "voice"
        current = 0
    }
    function close() {
        closeDevices()
        shown = false
    }
    function toggle() { shown ? close() : open() }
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

    function handle(button) {
        if (confirm.shown) { confirm.handle(button); return }
        if (editor.shown) { editor.handle(button); return }
        if (typing) {
            if (passwordKeyboard.byHand) passwordKeyboard.byHand = false
            else passwordKeyboard.handle(button)
            return
        }
        if (devicesView !== "") {
            const count = deviceRows.length
            if (button === Gamepad.Up) pickDevice(wrapStep(deviceIndex, count, -1))
            else if (button === Gamepad.Down) pickDevice(wrapStep(deviceIndex, count, 1))
            else if (button === Gamepad.Accept) activateDevice(deviceIndex)
            else if (button === Gamepad.Options) forgetDevice(deviceIndex)
            else if (button === Gamepad.Back || button === Gamepad.Home) closeDevices()
            return
        }
        const row = rows[current] || {}
        if (pageSwitch.running)
            return
        switch (button) {
        case Gamepad.Up: current = wrapStep(current, rows.length, -1); break
        case Gamepad.Down: current = wrapStep(current, rows.length, 1); break
        case Gamepad.Left: change(row.id, -1); break
        case Gamepad.Right: change(row.id, 1); break
        case Gamepad.Back: case Gamepad.Home: page === "" ? close() : goBack(); break
        case Gamepad.Accept: activate(current); break
        // A goes to the next microphone, as it does for the output.
        case Gamepad.X: case Gamepad.Options:
            if (row.id === "mic") system.toggleMic()
            else if (button === Gamepad.Options && ((row.id || "").startsWith("ai:") || row.id === "webSearch" && backend.searchUrl !== "")) askConfirm(row.id)
            break
        }
    }

    function activate(index) {
        if (!rows[index])
            return
        const id = rows[index].id
        if (["watching", "releases", "screenfit", "tvNetwork"].indexOf(id) >= 0)
            leaving(page, index)
        // On the volume row, A is the speaker icon: mute and unmute.
        if (id === "volume") system.toggleMute()
        else if (id === "mic") system.nextInput()
        else if (id === "output") system.nextOutput()
        else if (id === "bluetooth") { system.refreshBluetooth(); deviceIndex = 0; devicesView = "bluetooth"; deviceFlick.contentY = 0 }
        else if (id === "wifi") { deviceIndex = 0; devicesView = "wifi"; deviceFlick.contentY = 0; system.startWifiScan() }
        else if (id === "update") {
            if (system.updateAvailable) { close(); action(id) }
            else system.checkUpdates()
        }
        else if (id === "voiceState") {
            if (!voice.ready) { close(); action("voice") }
        }
        else if (id.startsWith("language:")) { voice.setLanguage(id.slice(9)); goBack() }
        else if (id === "voicePlace") {
            const cloud = (placeChoice || place) === "cloud"
            placeChoice = ""
            if (cloud !== backend.voiceCloud) backend.voiceCloud = cloud
        }
        else if (id === "speak") {
            if (backend.speakAnswers && !speaker.ready) speaker.setUp()
            else {
                change(id, 1)
                if (backend.speakAnswers && !speaker.ready) speaker.setUp()
            }
        }
        else if (id === "speakVoice") { speaker.loadLanguages(); goTo("speakLanguages", 0) }
        else if (id === "speakRetry") speaker.loadLanguages()
        else if (id.startsWith("speaks:")) {
            speakCode = id.slice(7)
            goTo("speakVoices", Math.max(0, speakChoices.findIndex((entry) => entry.id === speaker.voice)))
        }
        else if (id.startsWith("voice:")) {
            backend.speakAnswers = true
            backend.speakVoice = id.slice(6)
            if (speaker.ready) speaker.sample()
            else speaker.setUp()
        }
        else if (id === "concise" || id === "aiScene" || id === "aiScreen" || id === "speakSpeed") change(id, 1)
        else if (id.startsWith("tool")) return // always on: the note says what it does
        else if (id === "webSearch") editor.ask("search", qsTr("Address of your SearXNG"), false, backend.searchUrl)
        // The one in use, pressed again, rests: nothing said goes to a model.
        else if (id.startsWith("ai:")) backend.aiModel = Number(id.slice(3)) === backend.aiModel ? -1 : Number(id.slice(3))
        else if (id === "aiInstructions") { close(); assistant.editInstructions() }
        else if (id.startsWith("service:")) {
            const service = aiServices[Number(id.slice(8))]
            aiUrl = service.url
            aiToken = ""
            if (service.free) pickModels()
            else if (service.url) goTo("aiToken", 0)
            else editor.ask("address", qsTr("Address of the server"), false)
        }
        else if (id === "tokenPaste") {
            const token = backend.clipboardText()
            // A token is one word; anything else was copied for something else.
            if (token === "" || /\s/.test(token)) backend.operationFailed(qsTr("There is no token in the clipboard"))
            else typed("token", token)
        }
        else if (id === "tokenType") editor.ask("token", qsTr("Token (API key)"), true)
        else if (id === "tokenNone") typed("token", "")
        else if (id === "aiWait") return
        else if (id === "aiRetry") assistant.loadModels(aiUrl, aiToken)
        else if (id === "aiType") editor.ask("model", qsTr("Name of the model"), false)
        else if (id.startsWith("model:")) addModel(id.slice(6))
        else if (rows[index].page) goTo(rows[index].page, 0)
        else if (id === "browser" || id === "voiceEngine" || id === "remote" || id === "screensaver" || id === "sleep" || id === "pause" || id === "wallpaper" || id === "blur" || id === "sounds"
                 || id === "autostart" || id === "wake" || id === "guide") change(id, 1)
        else if (id === "tvVolume") tv.mute()
        else if (id === "tvNetwork") { close(); app.openTvSetup() }
        else if (id === "tvCec") {
            if (!tv.cecInstalled) { close(); action("cec") }
        }
        else if (id === "tvPowerOn" || id === "tvPowerOff" || id === "tvRemote" || id === "tvInput") change(id, 1)
        else if (id === "version") {
            if (updater.available) { close(); action("couchUpdate") }
            else updater.check()
        }
        else if (id === "releases") { close(); action(id) }
        else if (id === "demoNotes") { updater.startDemo(); close() }
        else if (id === "redoSetup") { close(); app.openSetup() }
        else if (id === "source" || id === "license") return
        else if (id === "screenfit") { close(); app.openScreenFit() }
        else if (id === "help") { close(); app.openHelp() }
        else if (id === "tour") { close(); app.openTour() }
        else if (id === "awake") system.toggleStayAwake()
        else if (rows[index].confirm) askConfirm(id)
        else if (id === "suspend" || id === "reboot" || id === "poweroff" || id === "quit") { close(); backend.power(id) }
        else { close(); action(id) }
    }

    // A row that cannot be undone asks first, with Cancel picked.
    function askConfirm(id) {
        confirm.action = id
        if (id === "reboot") confirm.open(qsTr("Restart?"), qsTr("Open apps close and the box starts again."), qsTr("Restart"), false)
        else if (id === "poweroff") confirm.open(qsTr("Shut down?"), qsTr("Open apps close and the box turns off."), qsTr("Shut down"), false)
        else if (id === "quit") confirm.open(qsTr("Quit Couch?"), qsTr("You go back to Omarchy's desktop."), qsTr("Quit"), false)
        else if (id === "webSearch") confirm.open(qsTr("Stop searching the web?"), backend.searchUrl, qsTr("Remove"), true)
        else if (id.startsWith("ai:")) confirm.open(qsTr("Remove this AI model?"), (backend.aiModels[Number(id.slice(3))] || {}).name || "", qsTr("Remove"), true)
        else if (id === "tvForget") confirm.open(qsTr("Forget this TV?"), qsTr("Couch stops controlling it until you pair it again."), qsTr("Forget"), true)
        else if (id === "uninstallKeep") confirm.open(qsTr("Uninstall %1?").arg("Couch"), qsTr("Your settings and sign-ins stay on this PC, in case you install it again."), qsTr("Uninstall"), true)
        else if (id === "uninstallAll") confirm.open(qsTr("Uninstall %1?").arg("Couch"), qsTr("Your tiles, settings, TV pairing, and sign-ins are deleted too. This cannot be undone."), qsTr("Uninstall"), true)
    }
    function confirmed(id) {
        if (id === "tvForget") tv.forget()
        else if (id === "webSearch") { backend.searchUrl = ""; lookup.trySearch("") }
        else if (id.startsWith("ai:")) backend.removeAiModel(Number(id.slice(3)))
        else if (id === "uninstallKeep" || id === "uninstallAll") { close(); backend.uninstallCouch(id === "uninstallAll") }
        else { close(); backend.power(id) }
    }
    // A switch's state, for the rows that are one; undefined for the rest.
    function toggleState(id) {
        switch (id) {
        case "awake": return system.stayAwake
        case "pause": return backend.pauseOnLeave
        case "wallpaper": return backend.showWallpaper
        case "autostart": return session.autostart
        case "wake": return backend.wakeToTv
        case "guide": return backend.guideButton
        case "remote": return backend.remoteKeys
        // On, but with no voice downloaded yet, it is something to set up.
        case "speak": return backend.speakAnswers && !speaker.ready ? undefined : backend.speakAnswers
        case "concise": return backend.conciseAnswers
        case "aiScene": return backend.aiScene
        case "aiScreen": return backend.aiScreen
        case "tvPowerOn": return tv.powerWithPc
        case "tvPowerOff": return tv.offOnSleep
        case "tvRemote": return tv.remoteControlsCouch
        }
        return undefined
    }

    function clickableHints(list) {
        const k = keyNames
        return list.map((hint) => {
            if (hint.action) return hint
            if (hint.key === k.back) return Object.assign({ action: () => handle(Gamepad.Back) }, hint)
            if (hint.key === k.accept || hint.key === k.mute) return Object.assign({ action: () => handle(Gamepad.Accept) }, hint)
            return hint
        })
    }

    // Rows whose value steps left and right; a click on ‹ or › (the left or
    // right half of the value) steps it for the mouse.
    readonly property var steppingRows: ["volume", "browser", "screensaver", "sleep", "pause", "wallpaper", "blur", "sounds",
        "autostart", "wake", "guide", "tvVolume", "tvPowerOn", "tvPowerOff", "tvRemote", "tvInput", "speakSpeed"]

    function activateDevice(index) {
        const row = deviceRows[index]
        if (wifiView) {
            if (!row || system.wifiBusy !== "") return
            if (row.kind === "radio") system.toggleWifi()
            else if (row.connected) system.disconnectWifi(row.name)
            else if (row.needsPassword) {
                passwordNetwork = row.name
                wifiPassword.clear()
                wifiPassword.forceActiveFocus()
            } else system.connectWifi(row.name)
            return
        }
        if (!row || system.busy !== "")
            return
        if (row.kind === "search") system.scanning ? system.stopScan() : system.startScan()
        else if (row.kind === "paired") system.toggleConnection(row.address)
        else system.pair(row.address)
    }

    function deviceStatus(row) {
        if (row.kind === "paired" && forgetting === row.address)
            return qsTr("Press again to forget")
        if (system.busy === row.address)
            return system.busyAction === "forget" ? qsTr("Forgetting…")
                 : system.busyAction === "disconnect" ? qsTr("Disconnecting…")
                 : system.busyAction === "pair" ? qsTr("Pairing…") : qsTr("Connecting…")
        if (system.failed === row.address)
            return qsTr("Did not work, try again")
        if (row.kind === "paired")
            return row.connected ? qsTr("Connected") : qsTr("Not connected")
        return qsTr("Pair")
    }

    // The rest of the screen dims, and a click there closes the panel.
    Rectangle {
        anchors.fill: parent
        color: theme.scrim
        opacity: root.shown ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: root.ms(root.shown ? 180 : 120); easing.type: Easing.OutCubic } }
        MouseArea { anchors.fill: parent; enabled: root.shown; onClicked: root.close() }
    }

    PanelSurface {
        id: panel
        width: Math.min(root.unit * 66.7, parent.width - 2 * gap)
        readonly property real gap: theme.gapsOut * root.unit / 2
        y: gap
        height: Math.max(0, parent.height - 2 * gap)
        // In from the right, a short way, as Omarchy's panels move.
        x: root.shown ? parent.width - width - gap : parent.width - width - gap + root.unit * 3.7
        opacity: root.shown ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: root.ms(root.shown ? 180 : 120); easing.type: Easing.OutCubic } }
        Behavior on x {
            enabled: root.shown || root.closing
            NumberAnimation {
                id: slide
                duration: root.ms(root.shown ? 180 : 120)
                easing.type: Easing.OutCubic
                onRunningChanged: if (!running) root.closing = false
            }
        }
        MouseArea { anchors.fill: parent } // keep clicks inside

        // The main list: the clock on top, the sections in a list that
        // scrolls to keep the picked row in view, and the hints at the foot.
        Item {
            id: mainList
            anchors { fill: parent; margins: root.unit * 3.7 }
            // Crossfades with the device list, each sliding a little.
            opacity: root.devicesView !== "" ? 0 : 1
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: root.ms(180); easing.type: Easing.OutCubic } }
            transform: Translate {
                x: root.devicesView !== "" ? -root.unit * 4 : 0
                Behavior on x { NumberAnimation { duration: root.ms(220); easing.type: Easing.OutCubic } }
            }

            SequentialAnimation {
                id: pageSwitch
                property string target: ""
                property int row: 0
                ParallelAnimation {
                    NumberAnimation { target: pageBody; property: "opacity"; to: 0; duration: root.ms(90); easing.type: Easing.OutCubic }
                    NumberAnimation { target: pageShift; property: "x"; to: -root.pageDirection * root.unit * 4; duration: root.ms(90); easing.type: Easing.OutCubic }
                }
                ScriptAction { script: {
                    // Never point past the new page's rows, even for a moment.
                    root.current = 0
                    root.page = pageSwitch.target
                    root.current = pageSwitch.row
                    root.confirming = ""
                    pageShift.x = root.pageDirection * root.unit * 4
                    mainFlick.contentY = 0
                    // After the new rows are laid out, or their places are all 0.
                    Qt.callLater(mainFlick.follow)
                } }
                ParallelAnimation {
                    NumberAnimation { target: pageBody; property: "opacity"; to: 1; duration: root.ms(180); easing.type: Easing.OutCubic }
                    NumberAnimation { target: pageShift; property: "x"; to: 0; duration: root.ms(220); easing.type: Easing.OutCubic }
                }
            }

            // Where the panel is, then its title. B goes back a page.
            Column {
                id: panelClock
                width: parent.width
                opacity: pageBody.opacity
                spacing: root.unit * 0.4
                Label {
                    // On the first page the path is just Home: how the panel
                    // was opened (combo, button or key) is not worth a line.
                    width: parent.width
                    elide: Text.ElideMiddle
                    text: root.page === "" ? qsTr("Home")
                                           : [qsTr("Quick panel"), root.titleOf(root.pageAbove), root.pageTitle].filter(part => part !== "").join("  ›  ")
                    textFormat: Text.PlainText
                    color: theme.textFaint
                    font.pixelSize: Math.round(root.unit * 2.05)
                    MouseArea { anchors.fill: parent; enabled: root.page !== ""; onClicked: root.goBack() }
                }
                Label {
                    text: root.page === "" ? qsTr("Quick panel") : root.pageTitle
                    textFormat: Text.PlainText
                    color: theme.foreground
                    font.pixelSize: Math.round(root.unit * 3.5)
                    font.weight: Font.ExtraBold
                }
            }

            Flickable {
                id: mainFlick
                anchors { top: panelClock.bottom; topMargin: root.unit * 2.4; bottom: parent.bottom
                          left: parent.left; right: parent.right }
                contentHeight: rowsColumn.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                Behavior on contentY { enabled: !pageSwitch.running; NumberAnimation { duration: root.ms(200); easing.type: Easing.OutCubic } }

                // Keeps the picked row, and its section title, in view.
                function follow() {
                    const item = rowRepeater.itemAt(root.current)
                    if (!item)
                        return
                    const top = root.current === 0 ? 0 : item.y
                    const bottom = item.y + item.height + root.unit
                    if (top < contentY)
                        contentY = top
                    else if (bottom > contentY + height)
                        contentY = Math.min(contentHeight - height, bottom - height)
                }
                Connections { target: root; function onCurrentChanged() { mainFlick.follow() } }

                Item {
                    id: pageBody
                    width: mainFlick.width
                    height: rowsColumn.implicitHeight
                    transform: Translate { id: pageShift }

                    Column {
                        id: rowsColumn
                        // Room for the focus ring, which the scrolling clips.
                        readonly property real ringRoom: Math.max(root.unit * 0.8, theme.borderWidth * 5 + 2)
                        x: ringRoom
                        width: parent.width - 2 * ringRoom
                        topPadding: ringRoom
                        bottomPadding: ringRoom
                        spacing: root.unit * 0.6

                        Repeater {
                            id: rowRepeater
                            // Rows are built only while the panel shows, so
                            // the closed panel costs little memory.
                            model: root.visible ? root.rows : []
                            delegate: Column {
                                id: rowItem
                                readonly property bool selected: index === root.current
                                readonly property bool danger: ["tvForget", "uninstall", "uninstallAll"].indexOf(modelData.id) >= 0
                                readonly property var toggled: root.toggleState(modelData.id)
                                readonly property bool slider: modelData.id === "volume"
                                readonly property bool off: modelData.id === "volume" ? system.muted : modelData.id === "mic" ? system.micMuted : false
                                property alias card: row
                                width: rowsColumn.width
                                spacing: root.unit * 0.6

                                Label {
                                    visible: !!modelData.section
                                    text: modelData.section || ""
                                    color: theme.textFaint
                                    font.pixelSize: Math.round(root.unit * 1.9)
                                    font.weight: Font.Bold
                                    font.capitalization: Font.AllUppercase
                                    font.letterSpacing: root.unit * 0.12
                                    leftPadding: root.unit * 1.6
                                    topPadding: index === 0 ? 0 : root.unit * 1.8
                                }

                                Rectangle {
                                    id: row
                                    width: parent.width
                                    height: root.unit * 6.3
                                    radius: theme.radius
                                    // In a panel nothing grows: the picked row
                                    // only changes its fill and wears the ring.
                                    color: selected ? theme.surfaceStrong : "transparent"
                                    FocusRing { shown: selected; gapColor: theme.panel }

                                    Glyph {
                                        id: rowIcon
                                        visible: !!modelData.icon
                                        anchors { left: parent.left; leftMargin: root.unit * 1.6; verticalCenter: parent.verticalCenter }
                                        width: modelData.icon ? root.unit * 3 : 0
                                        height: width
                                        size: root.unit * 2.8
                                        // The volume row's speaker follows the level, as in
                                        // Omarchy's audio panel.
                                        name: modelData.icon ? modelData.icon + (off ? "-off" : "") : ""
                                        text: modelData.id === "volume" ? system.volumeGlyph : name ? theme.glyph(name) : ""
                                        color: danger || off ? theme.urgent : selected ? theme.foreground : theme.textMuted
                                        MouseArea {
                                            anchors { fill: parent; margins: -root.unit * 1.2 }
                                            enabled: modelData.id === "volume" || modelData.id === "mic"
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: modelData.id === "mic" ? system.toggleMic() : system.toggleMute()
                                        }
                                    }
                                    FitLabel {
                                        id: title
                                        active: selected && root.shown
                                        anchors { left: rowIcon.right; leftMargin: modelData.icon ? root.unit * 1.6 : 0
                                                  right: trailing.left; rightMargin: root.unit * 2; verticalCenter: parent.verticalCenter }
                                        text: modelData.label
                                        textFormat: Text.PlainText
                                        color: danger ? theme.urgent : selected ? theme.foreground : theme.foreground
                                        font.pixelSize: Math.round(root.unit * 2.3)
                                        font.weight: selected ? Font.Bold : Font.Medium
                                    }

                                    // What the row holds: a level, a switch, or a value.
                                    Row {
                                        id: trailing
                                        anchors { right: parent.right; rightMargin: root.unit * 1.8; verticalCenter: parent.verticalCenter }
                                        spacing: root.unit * 1.4
                                        // The volume bar; left and right move it.
                                        Rectangle {
                                            visible: rowItem.slider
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
                                                Behavior on width { NumberAnimation { duration: root.ms(120); easing.type: Easing.OutCubic } }
                                            }
                                        }
                                        FitLabel {
                                            id: value
                                            active: selected && root.shown
                                            visible: text !== "" && rowItem.toggled === undefined
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: Math.min(implicitWidth, row.width * 0.45)
                                            textFormat: Text.PlainText
                                            color: selected ? theme.foreground : theme.textMuted
                                            font.pixelSize: Math.round(root.unit * 2.1)
                                            text: modelData.id === "volume" ? (system.muted ? qsTr("Muted") : system.volume + "%")
                                                : modelData.id === "output" ? (selected && system.outputCount > 1 ? "‹  " + system.output + "  ›" : system.output)
                                                : modelData.id === "mic" ? (selected && system.inputCount > 1 ? "‹  " + root.micText + "  ›" : root.micText)
                                                : root.valueText(modelData.id, selected)
                                        }
                                        // A switch, in the accent when on.
                                        Rectangle {
                                            visible: rowItem.toggled !== undefined
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: root.unit * 5.6
                                            height: root.unit * 3.2
                                            radius: theme.radius > 0 ? height / 2 : 0
                                            color: rowItem.toggled ? theme.accent : theme.surface
                                            border.color: theme.panelBorder
                                            border.width: rowItem.toggled ? 0 : theme.borderWidth
                                            Behavior on color { ColorAnimation { duration: root.ms(120) } }
                                            Rectangle {
                                                width: parent.height - root.unit * 0.8
                                                height: width
                                                radius: theme.radius > 0 ? height / 2 : 0
                                                anchors.verticalCenter: parent.verticalCenter
                                                x: rowItem.toggled ? parent.width - width - root.unit * 0.4 : root.unit * 0.4
                                                color: rowItem.toggled ? theme.accentForeground : theme.textMuted
                                                Behavior on x { NumberAnimation { duration: root.ms(120); easing.type: Easing.OutCubic } }
                                            }
                                        }
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        z: -1
                                        onEntered: if (ApplicationWindow.window.pointerActive) root.current = index
                                        onClicked: (mouse) => {
                                            root.current = index
                                            const id = modelData.id
                                            const v = trailing.mapToItem(this, 0, 0)
                                            // On the volume row a click on the bar sets the level.
                                            if (id === "volume" && mouse.x >= v.x)
                                                system.changeVolume(Math.round(((mouse.x - v.x) / (root.unit * 16.7) * 100 - system.volume) / 5) * 5)
                                            // The output and microphone rows pick the next one, or the one
                                            // before at the left arrow; the microphone's icon mutes.
                                            else if ((id === "mic" && system.inputCount > 1) || (id === "output" && system.outputCount > 1))
                                                root.change(id, mouse.x >= v.x - root.unit * 2 && mouse.x < v.x + root.unit * 3 ? -1 : 1)
                                            else if (root.steppingRows.indexOf(id) >= 0 && rowItem.toggled === undefined && value.text !== "" && mouse.x >= v.x - root.unit * 2)
                                                root.change(id, mouse.x < v.x + trailing.width / 2 ? -1 : 1)
                                            else
                                                root.activate(index)
                                        }
                                        // The wheel scrolls the list. Only over the volume bar
                                        // does it move the level: anywhere else, scrolling past a
                                        // row would change it by mistake.
                                        onWheel: (wheel) => {
                                            const v = trailing.mapToItem(this, 0, 0)
                                            if (modelData.id !== "volume" || wheel.x < v.x || wheel.angleDelta.y === 0) { wheel.accepted = false; return }
                                            root.current = index
                                            root.change("volume", wheel.angleDelta.y > 0 ? 1 : -1)
                                        }
                                    }
                                }
                                // What a row is for, when its name cannot say it all.
                                Label {
                                    visible: !!modelData.note
                                    width: parent.width
                                    text: modelData.note || ""
                                    textFormat: Text.PlainText
                                    wrapMode: Text.Wrap
                                    color: theme.textMuted
                                    font.pixelSize: Math.round(root.unit * 1.8)
                                    leftPadding: root.unit * (modelData.icon ? 6.2 : 1.6)
                                    rightPadding: root.unit * 1.6
                                }
                            }
                        }
                    }
                }
            }

        }

        // Both connection pages use the same rows and selection.
        Flickable {
            id: deviceFlick
            function follow() {
                const row = deviceRepeater.itemAt(root.deviceIndex)
                if (!row) return
                if (root.deviceIndex === 0) contentY = 0
                else if (row.y < contentY) contentY = row.y
                else if (row.y + row.height > contentY + height)
                    contentY = Math.max(0, row.y + row.height - height)
            }
            Connections {
                target: root
                function onDeviceIndexChanged() { Qt.callLater(deviceFlick.follow) }
            }
            opacity: root.devicesView !== "" ? 1 : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: root.ms(180); easing.type: Easing.OutCubic } }
            transform: Translate {
                x: root.devicesView !== "" ? 0 : root.unit * 4
                Behavior on x { NumberAnimation { duration: root.ms(220); easing.type: Easing.OutCubic } }
            }
            anchors { fill: parent; margins: root.unit * 5 }
            contentHeight: btColumn.implicitHeight
            clip: true

            Column {
                id: btColumn
                width: parent.width
                spacing: root.unit * 1.2

                Label {
                    // The ‹ goes back to the panel, for the mouse too.
                    text: "‹  " + (root.wifiView ? qsTr("Wi-Fi") : qsTr("Bluetooth devices"))
                    color: deviceBack.containsMouse ? theme.accent : theme.foreground
                    font.pixelSize: Math.round(root.unit * 3.6)
                    font.weight: Font.Bold
                    bottomPadding: root.unit
                    MouseArea {
                        id: deviceBack
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.closeDevices()
                    }
                }

                Repeater {
                    id: deviceRepeater
                    model: root.visible ? root.deviceRows : []
                    onItemAdded: (index, item) => { if (index === root.deviceIndex) Qt.callLater(deviceFlick.follow) }
                    delegate: Column {
                        width: btColumn.width
                        spacing: root.unit * 1.2
                        readonly property bool selected: index === root.deviceIndex

                        // Section titles before the first row of each kind.
                        Label {
                            visible: (modelData.kind === "paired" && index === 0)
                                  || (modelData.kind === "new" && index > 0 && root.deviceRows[index - 1].kind === "search")
                            text: modelData.kind === "paired" ? qsTr("Your devices") : qsTr("Found nearby")
                            color: theme.textFaint
                            font.pixelSize: Math.round(root.unit * 1.9)
                            topPadding: modelData.kind === "new" ? root.unit : 0
                        }

                        StateSurface {
                            width: parent.width
                            height: root.unit * 7
                            stateRole: selected ? "hover" : modelData.connected ? "selected" : "normal"
                            Behavior on color { ColorAnimation { duration: root.ms(140) } }
                            Row {
                                anchors { left: parent.left; leftMargin: root.unit * 2.2; verticalCenter: parent.verticalCenter }
                                spacing: root.unit * 1.4
                                BusyIndicator {
                                    visible: root.wifiView
                                        ? (modelData.kind === "radio" ? system.wifiScanning || system.wifiBusy === "radio"
                                           : system.wifiBusy !== "" && system.wifiTarget === modelData.name)
                                        : (modelData.kind === "search" && system.scanning || system.busy === modelData.address)
                                    running: visible
                                    width: root.unit * 3.2
                                    height: width
                                    anchors.verticalCenter: parent.verticalCenter
                                }
                                Rectangle { // connected dot
                                    visible: modelData.kind === "paired" && system.busy !== modelData.address
                                          || modelData.kind === "network" && modelData.connected
                                    width: root.unit * 1.1
                                    height: width
                                    radius: theme.radius
                                    anchors.verticalCenter: parent.verticalCenter
                                    color: modelData.connected ? "#5fd068" : "transparent"
                                    border.color: selected ? theme.foreground : theme.textFaint
                                    border.width: modelData.connected ? 0 : Math.max(1, root.unit * 0.15)
                                }
                                Glyph {
                                    visible: modelData.kind === "network" && modelData.secure
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: root.unit * 2
                                    height: width
                                    size: root.unit * 2
                                    name: "lock"
                                }
                                FitLabel {
                                    active: selected && root.shown
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: root.wifiView ? Math.max(0, deviceHint.x - parent.x - x - root.unit)
                                        : btColumn.width - (modelData.kind === "search" ? root.unit * 10 : root.unit * 22)
                                    textFormat: Text.PlainText
                                    text: modelData.kind === "search"
                                        ? (system.scanning ? qsTr("Searching…") : qsTr("Search for new devices"))
                                        : modelData.name
                                    color: theme.foreground
                                    font.pixelSize: Math.round(root.unit * 2.3)
                                    font.weight: selected ? Font.DemiBold : Font.Normal
                                }
                            }
                            FitLabel {
                                active: selected && root.shown
                                id: deviceHint
                                visible: modelData.kind !== "search"
                                width: root.wifiView ? Math.min(implicitWidth, parent.width * 0.55) : implicitWidth
                                anchors { right: parent.right; rightMargin: root.unit * 2.2; verticalCenter: parent.verticalCenter }
                                text: root.wifiView ? root.wifiStatus(modelData) : root.deviceStatus(modelData)
                                color: selected ? theme.foreground
                                     : (root.wifiView ? system.wifiFailed !== ""
                                        && (modelData.kind === "radio" ? system.wifiFailed === "radio" || system.wifiFailed === "scan"
                                            : (system.wifiFailed === "connect" || system.wifiFailed === "disconnect")
                                              && system.wifiTarget === modelData.name)
                                        : system.failed === modelData.address) ? theme.urgent : theme.textMuted
                                font.pixelSize: Math.round(root.unit * 1.9)
                            }
                            MouseArea {
                                anchors.fill: parent
                                hoverEnabled: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                onEntered: if (ApplicationWindow.window.pointerActive) root.pickDevice(index)
                                onClicked: (mouse) => {
                                    root.pickDevice(index)
                                    if (mouse.button === Qt.RightButton) root.forgetDevice(index)
                                    else root.activateDevice(index)
                                }
                            }
                        }
                    }
                }

                // The search could not start (Bluetooth off or missing): say why.
                Label {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    topPadding: root.unit
                    visible: !root.wifiView && system.bluetoothError !== ""
                    text: system.bluetoothError
                    color: theme.urgent
                    font.pixelSize: Math.round(root.unit * 1.9)
                }
                Label {
                    width: parent.width
                    wrapMode: Text.WordWrap
                    topPadding: root.unit
                    visible: !root.wifiView && system.scanning
                    text: qsTr("Put the device in pairing mode: controllers, headphones, speakers, keyboards. It shows up here when it is ready.")
                    color: theme.textFaint
                    font.pixelSize: Math.round(root.unit * 1.9)
                }
                Item { width: 1; height: root.unit }
                KeyHints {
                    width: parent.width
                    unit: root.unit * 0.85
                    spacing: root.unit * 2
                    hints: {
                        const k = root.keyNames
                        const row = root.deviceRows[root.deviceIndex]
                        const back = { key: k.back, label: qsTr("Back"), action: () => root.closeDevices() }
                        const accept = (label) => ({ key: k.accept, label: label, action: () => root.activateDevice(root.deviceIndex) })
                        const forget = root.canForget(row)
                            ? [{ key: k.edit, label: root.forgetting ? qsTr("Confirm forget") : qsTr("Forget"),
                                 action: () => root.forgetDevice(root.deviceIndex) }] : []
                        if (root.wifiView) {
                            if (!row || system.wifiBusy !== "") return [back]
                            const what = row.kind === "radio" ? (system.wifiOn ? qsTr("Turn off") : qsTr("Turn on"))
                                : row.connected ? qsTr("Disconnect") : qsTr("Connect")
                            return [accept(what), ...forget, back]
                        }
                        const what = !row ? qsTr("Choose")
                            : row.kind === "search" ? (system.scanning ? qsTr("Stop searching") : qsTr("Search"))
                            : row.kind === "paired" ? (row.connected ? qsTr("Disconnect") : qsTr("Connect"))
                            : qsTr("Pair")
                        return [accept(what), ...(system.busy === "" ? forget : []), back]
                    }
                }
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        visible: root.askingPassword
        color: theme.scrim

        MouseArea { anchors.fill: parent }

        Column {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.verticalCenter: parent.verticalCenter
            anchors.verticalCenterOffset: -passwordKeyboard.height / 2
            width: Math.min(parent.width - root.unit * 8, root.unit * 70)
            spacing: root.unit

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

            FitLabel {
                active: root.shown
                width: parent.width
                text: root.passwordNetwork
                textFormat: Text.PlainText
                color: theme.foreground
                font.pixelSize: root.unit * 4
                font.bold: true
            }

            CouchTextField {
                id: wifiPassword
                width: parent.width
                placeholderText: qsTr("Password")
                echoMode: root.passwordVisible ? TextInput.Normal : TextInput.Password
                inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                font.pixelSize: root.unit * 2.6
                onKeyboardWanted: passwordKeyboard.byHand = false
                Keys.onReturnPressed: root.submitPassword()
                Keys.onEnterPressed: root.submitPassword()
                Keys.onEscapePressed: root.dismissPassword()
            }

        }

        OnScreenKeyboard {
            id: passwordKeyboard
            property bool byHand: false
            visible: root.askingPassword && !byHand
            onTypedByHand: byHand = true
            anchors { bottom: parent.bottom; left: parent.left; right: parent.right }
            height: implicitHeight
            unit: root.unit
            field: wifiPassword
            password: true
            passwordVisible: root.passwordVisible
            onTogglePassword: root.passwordVisible = !root.passwordVisible
            onDone: root.submitPassword()
            onDismissed: root.dismissPassword()
        }
    }


    // The keys' hints, bottom left as everywhere, while the panel shows.
    HintBar {
        id: panelHints
        anchors { left: parent.left; bottom: parent.bottom; leftMargin: root.unit * 8.9; bottomMargin: root.unit * 4.1 }
        maxWidth: panel.x - root.unit * 11
        unit: root.unit
        opacity: panel.opacity
        visible: root.visible && root.devicesView === "" && !confirm.shown
        // The hints double as buttons for the mouse: the accept and
        // back keys do what they say, a mute key mutes.
        hints: root.clickableHints(mainHints)
        readonly property var mainHints: {
            const k = root.keyNames
            const row = root.rows[root.current] || {}
            const close = { key: k.back, label: root.page === "" ? qsTr("Close") : qsTr("Back") }
            if (row.id === "voiceState")
                return voice.ready ? [close] : [{ key: k.accept, label: qsTr("Set up") }, close]
            if (row.id === "voicePlace")
                return root.placeChoice && root.placeChoice !== root.place
                    ? [{ key: k.accept, label: qsTr("Apply") }, { key: "← →", label: qsTr("Change") }, close]
                    : [{ key: "← →", label: qsTr("Change") }, close]
            if (row.id === "volume" || row.id === "tvVolume")
                return [{ key: "← →", label: qsTr("Volume") }, { key: k.mute, label: qsTr("Mute") }, close]
            if (row.id === "mic")
                return [{ key: "← →", label: qsTr("Change"), action: () => system.nextInput() },
                        { key: k.accept === "A" ? "X" : k.edit, label: system.micMuted ? qsTr("Unmute") : qsTr("Mute"), action: () => system.toggleMic() }, close]
            if (row.id === "output")
                return [{ key: "← →", label: qsTr("Change"), action: () => system.nextOutput() }, close]
            if (row.id === "browser" || row.id === "voiceEngine" || row.id === "screensaver" || row.id === "sleep" || row.id === "pause")
                return [{ key: "← →", label: qsTr("Change") }, close]
            if (row.id === "awake")
                return [{ key: k.accept, label: system.stayAwake ? qsTr("Allow sleep") : qsTr("Keep on") }, close]
            if (row.id === "speakSpeed")
                return [{ key: "← →", label: qsTr("Change") }, close]
            if (row.id === "webSearch")
                return backend.searchUrl === "" ? [{ key: k.accept, label: qsTr("Set up") }, close]
                    : [{ key: k.accept, label: qsTr("Edit") }, { key: k.edit, label: qsTr("Remove"), action: () => root.handle(Gamepad.Options) }, close]
            if ((row.id || "").startsWith("ai:"))
                return [{ key: k.accept, label: Number(row.id.slice(3)) === backend.aiModel ? qsTr("Stop using") : qsTr("Use") },
                        { key: k.edit, label: qsTr("Remove"), action: () => root.handle(Gamepad.Options) }, close]
            if (row.page)
                return [{ key: k.accept, label: qsTr("Open") }, close]
            if (row.confirm)
                return [{ key: k.accept, label: root.confirming === row.id ? qsTr("Confirm") : row.label }, close]
            return [{ key: k.accept, label: qsTr("Choose") }, close]
        }
    }

    // The address, token, or name of an AI model.
    EditTextSheet {
        id: editor
        z: 30
        unit: root.unit
        allowEmpty: false
        missingText: qsTr("Type it first")
        property string what: ""
        function ask(what, title, hidden, value) {
            editor.what = what
            editor.title = title
            editor.secret = hidden
            open(value || "")
        }
        suggest: what === "address" || what === "search" ? "address" : ""
        onSubmitted: (value) => root.typed(what, value)
    }

    ConfirmDialog {
        id: confirm
        unit: root.unit
        property string action: ""
        onAccepted: root.confirmed(action)
    }
}
