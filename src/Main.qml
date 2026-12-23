import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Shapes
import Couch

// The window. It shows at once in the theme's background while the home
// (Home.qml) loads behind it; then the opening plays: a light in the accent
// blooms from the middle, and the home cascades in (Home.intro). Animators
// run on Qt's render thread, so it all stays smooth while loading.
ApplicationWindow {
    id: app
    // Right-to-left languages mirror the whole window: the Translator
    // sets the application's direction from Omarchy's language registry.
    Binding { target: app.contentItem; property: "LayoutMirroring.enabled"; value: Qt.application.layoutDirection === Qt.RightToLeft }
    Binding { target: app.contentItem; property: "LayoutMirroring.childrenInherit"; value: true }
    width: 1280
    height: 720
    visible: true
    visibility: Window.FullScreen
    title: "Couch"
    color: theme.glassy ? "transparent" : theme.background

    // Closed from outside (the user's close-window shortcut, whatever key
    // it is): the same as Quit, so open apps are not left behind unseen.
    onClosing: (close) => {
        if (backend.quitting)
            return
        close.accepted = false
        backend.power("quit")
    }

    font.family: theme.fontFamily
    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent

    // Sheets read this to tell a real mouse move from content moving under
    // a resting pointer.
    readonly property bool voiceKeyEnabled: active && home.item && home.item.voiceKeyEnabled
    readonly property bool pointerActive: home.item ? home.item.pointerActive : false

    // A screen over the home that takes every press (the tour, size and
    // edges); the home ignores input while one shows.
    readonly property bool overlayShown: setup.shown || tour.shown || screenFit.shown || tvSetup.shown || passwordOpen
    function openScreenFit() { screenFit.open() }
    function openTvSetup() { tvSetup.open() }
    function openHelp() { if (home.item) home.item.openHelp() }
    function openTour() { tour.open() }
    // Before the assistant opens another screen; the first run stays.
    function closeOverlays() {
        if (screenFit.shown) screenFit.hide()
        if (tour.shown) tour.hide()
        if (tvSetup.shown) { if (tv.pairing) tv.cancelPairing(); tvSetup.hide() }
        return !setup.shown
    }
    // Asked again later, it is the first run again: the home steps aside
    // and makes its entrance once more when the questions are answered.
    property bool tourAgain: false
    function openSetup() { firstRun = true; tourAgain = true; bloom.opacity = 0; setup.open(true) }
    // A controller press by name ("Down", "R1"), for the offscreen check.
    function press(name) {
        if (passwordSheet.shown) { if (Gamepad[name] !== undefined) passwordSheet.handle(Gamepad[name]); return }
        if (name === "Tour") { tour.open(); return }
        if (name === "Setup") { openSetup(); return }
        if (name === "Releases" && home.item) { home.item.openSystem("releases"); return }
        if (name === "Search" && home.item) { home.item.openScreen("search", ""); return }
        if ((name === "Films" || name === "Series") && home.item) { home.item.openScreen(name.toLowerCase(), ""); return }
        if (name === "Watching" && home.item) { home.item.openSystem("watching"); return }
        if (screenFit.shown) { if (Gamepad[name] !== undefined) screenFit.handle(Gamepad[name]); return }
        if (setup.shown) { if (Gamepad[name] !== undefined) setup.handle(Gamepad[name]); return }
        if (tour.shown && Gamepad[name] !== undefined) { tour.handle(Gamepad[name]); return }
        if (home.item && Gamepad[name] !== undefined) home.item.handle(Gamepad[name])
    }

    // Called from C++ when the theme is about to change.
    function crossfade() {
        if (home.item)
            home.item.crossfade()
    }

    // The opening waits for two things: the home loaded, and the screen
    // actually on the TV (Hyprland shows the window a moment after it
    // exists). Without Hyprland's word it goes after a while anyway.
    property bool onScreen: false
    Connections {
        target: backend
        function onTvShown() { app.onScreen = true }
    }
    Timer { interval: 2500; running: !app.onScreen; onTriggered: app.onScreen = true }
    readonly property bool begin: home.status === Loader.Ready && onScreen
    // The first time, the questions come first and the home stays hidden:
    // it makes its entrance once they are answered, then the tour.
    property bool firstRun: false
    onBeginChanged: {
        if (!begin) return
        waiting.stop()
        if (backend.setupNeeded) { firstRun = true; bloom.opacity = 0; setup.open() }
        else opening()
    }
    function opening() { bloomIn.start(); home.item.intro(); firstRunDelay.start() }
    Timer { id: firstRunDelay; interval: theme.motion ? 1400 : 300; onTriggered: app.startTour() }
    function startTour() {
        if (!backend.tourDone || tourAgain) tour.open()
        else afterTour()
        tourAgain = false
    }
    // Asked to set up an AI model: its page, once the tour is over.
    function afterTour() {
        if (!setup.wantsAi) return
        setup.wantsAi = false
        if (home.item && backend.aiModels.length === 0) home.item.openScreen("add-ai-model", "")
    }
    function setupFinished() {
        if (!firstRun) { startTour(); return }
        firstRun = false
        opening()
    }

    // On a slow machine the home can take a while: after a short moment
    // the light shows small in the middle and breathes, so the screen is
    // plainly working; when the home is ready it swells into the opening.
    Timer {
        interval: 350
        running: app.onScreen && home.status !== Loader.Ready
        onTriggered: if (!app.begin) waiting.start()
    }
    SequentialAnimation {
        id: waiting
        OpacityAnimator { target: bloom; from: 0; to: 0.9; duration: theme.motion ? 400 : 0; easing.type: Easing.OutCubic }
        SequentialAnimation {
            loops: Animation.Infinite
            ScaleAnimator { target: bloom; from: 0.15; to: 0.22; duration: 900; easing.type: Easing.InOutSine }
            ScaleAnimator { target: bloom; from: 0.22; to: 0.15; duration: 900; easing.type: Easing.InOutSine }
        }
    }

    Loader {
        id: home
        // The edge margin for TVs that crop the picture (overscan).
        anchors.fill: parent
        anchors.leftMargin: app.width * backend.overscan / 100
        anchors.rightMargin: app.width * backend.overscan / 100
        anchors.topMargin: app.height * backend.overscan / 100
        anchors.bottomMargin: app.height * backend.overscan / 100
        asynchronous: true
        source: "qrc:/Home.qml"
        focus: true
        visible: !app.firstRun
    }

    // A media remote's Home and Back keys, while Couch is in front: Home is
    // the held return combo, Back is B. (Inside apps, Home reaches Couch
    // through a Hyprland binding running `couch panel`.)
    Shortcut { sequence: "Home Page"; context: Qt.ApplicationShortcut; onActivated: gamepad.returnRequested() }
    Shortcut {
        // The screens over the home, and the panel over an app, have their own.
        enabled: !app.overlayShown && !backend.panelShown
        sequence: "Back"
        context: Qt.ApplicationShortcut
        onActivated: if (home.item) home.item.handle(Gamepad.Back)
    }

    TvSetup { id: tvSetup; onShownChanged: if (!shown && home.item) home.item.returnToPanel() }
    Tour { id: tour; onShownChanged: if (!shown) app.afterTour() }
    Setup { id: setup; screenFit: screenFit; onFinished: app.setupFinished() }
    // Over the first-run questions, which open it as one of their pages.
    ScreenFit { id: screenFit; onShownChanged: if (!shown && home.item) home.item.returnToPanel() }

    JobCard {
        unit: app.height / 100 * backend.uiScale / 100
        anchors { top: parent.top; horizontalCenter: parent.horizontalCenter
                  topMargin: app.height * backend.overscan / 100 + unit * 3 }
        allowed: app.homeAlone
    }

    // An install needs the password: asked here, where a remote can type it,
    // once nothing else is on the home's place.
    readonly property bool homeAlone: begin && !firstRun && !setup.shown && !tour.shown && !screenFit.shown && !tvSetup.shown && !firstRunDelay.running
    readonly property bool passwordDue: jobs.asking && homeAlone
    onPasswordDueChanged: Qt.callLater(askPassword)
    // Until the press that closes it has been handled everywhere: the home
    // reads the same press after it.
    property bool passwordOpen: false
    function askPassword() {
        if (passwordDue && !passwordSheet.shown) {
            passwordOpen = true
            passwordSheet.note = jobs.name
            passwordSheet.open("")
            passwordSheet.missing = jobs.wrong
        } else if (!jobs.asking && passwordSheet.shown) {
            passwordSheet.close()
        }
    }
    EditTextSheet {
        id: passwordSheet
        z: 900
        unit: app.height / 100 * backend.uiScale / 100
        title: qsTr("This PC's password")
        secret: true
        allowEmpty: false
        missingText: jobs.wrong ? qsTr("Wrong password, try again") : qsTr("Type it first")
        onSubmitted: (value) => jobs.answer(value)
        onShownChanged: if (!shown) Qt.callLater(() => {
            if (passwordSheet.shown) return
            app.passwordOpen = false
            if (jobs.asking) jobs.cancel()
        })
    }
    Connections {
        target: gamepad
        enabled: passwordSheet.shown
        function onPressed(button) { if (app.active) passwordSheet.handle(button) }
        function onReturnRequested() { if (app.active) passwordSheet.dismiss() }
    }

    // The mouse's back button goes back wherever Couch is, like B. It sits
    // on top and takes only that button, so clicks still reach everything.
    MouseArea {
        anchors.fill: parent
        z: 1000
        acceptedButtons: Qt.BackButton
        onPressed: {
            if (passwordSheet.shown) passwordSheet.dismiss()
            else if (screenFit.shown) screenFit.close()
            else if (setup.shown) setup.back()
            else if (tvSetup.shown) tvSetup.back()
            else if (!tour.shown && home.item) home.item.escapeBack()
        }
    }

    // The bloom: a soft radial light in the accent that swells from the
    // middle of the screen and fades as the home's own light takes over.
    Shape {
        id: bloom
        anchors.centerIn: parent
        width: Math.max(app.width, app.height) * 1.6
        height: width
        scale: 0.15
        opacity: 0
        preferredRendererType: Shape.CurveRenderer
        readonly property color tint: Qt.color(theme.accent)
        ShapePath {
            strokeWidth: -1
            fillGradient: RadialGradient {
                centerX: bloom.width / 2; centerY: bloom.height / 2
                focalX: centerX; focalY: centerY
                centerRadius: bloom.width / 2; focalRadius: 0
                GradientStop { position: 0.0; color: Qt.rgba(bloom.tint.r, bloom.tint.g, bloom.tint.b, 0.55) }
                GradientStop { position: 0.35; color: Qt.rgba(bloom.tint.r, bloom.tint.g, bloom.tint.b, 0.18) }
                GradientStop { position: 1.0; color: "transparent" }
            }
            PathAngleArc { centerX: bloom.width / 2; centerY: bloom.height / 2; radiusX: bloom.width / 2; radiusY: bloom.height / 2; sweepAngle: 360 }
        }
    }
    ParallelAnimation {
        id: bloomIn
        ScaleAnimator { target: bloom; to: 1; duration: theme.motion ? 700 : 0; easing.type: Easing.OutCubic }
        SequentialAnimation {
            OpacityAnimator { target: bloom; to: 1; duration: theme.motion ? 180 : 0; easing.type: Easing.OutCubic }
            OpacityAnimator { target: bloom; from: 1; to: 0; duration: theme.motion ? 620 : 0; easing.type: Easing.InOutQuad }
        }
    }
}
