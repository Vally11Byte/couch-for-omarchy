#include "skills.h"
#include "sounds.h"

#include "assistant.h"
#include "backend.h"
#include "controls.h"
#include "drives.h"
#include "rows.h"
#include "session.h"
#include "speaker.h"
#include "system.h"
#include "tv/tvcontrol.h"
#include "updater.h"
#include "voice.h"
#include "watching/watching.h"

#include <QLocale>

namespace {

using Item = Controls::Item;

QStringList namesOf(const QVariantList &list, const char *key = "name") {
    QStringList names;
    for (const auto &entry : list)
        names << entry.toMap().value(QLatin1String(key)).toString();
    return names;
}

// Looked up again when it is done: the list may have changed since asking.
QVariantMap named(const QVariantList &list, const QString &name, const char *key = "name") {
    for (const auto &entry : list)
        if (entry.toMap().value(QLatin1String(key)).toString() == name)
            return entry.toMap();
    return {};
}

QString flag(bool on) { return on ? "on" : "off"; }

Item toggle(const char *id, const char *about, const char *label, const char *page, const char *row,
            std::function<bool()> value, std::function<void(bool)> set, std::function<bool()> shown = {}) {
    Item item;
    item.kind = Controls::Setting;
    item.id = id;
    item.about = about;
    item.label = label;
    item.page = page;
    item.row = row;
    item.values = [] { return Controls::onOff(); };
    item.value = [value] { return flag(value()); };
    item.run = [set](const QString &to, const QString &) { set(to == "on"); };
    item.shown = shown;
    return item;
}

Item setting(const char *id, const char *about, const char *label, const char *page, const char *row, Controls::Names values,
             std::function<QString()> value, std::function<void(const QString &)> set, std::function<bool()> shown = {}) {
    Item item;
    item.kind = Controls::Setting;
    item.id = id;
    item.about = about;
    item.label = label;
    item.page = page;
    item.row = row;
    item.values = values;
    item.value = value;
    item.run = [set](const QString &to, const QString &) { set(to); };
    item.shown = shown;
    return item;
}

Item action(const char *id, const char *about, std::function<void(const QString &, const QString &)> run) {
    Item item;
    item.kind = Controls::Action;
    item.id = id;
    item.about = about;
    item.run = run;
    return item;
}

QStringList steps(int from, int to, int by) {
    QStringList list;
    for (int i = from; i <= to; i += by)
        list << QString::number(i);
    return list;
}

QString minutes(const QString &value) {
    return value == "0" ? Controls::tr("Never") : Controls::tr("%n min", "", value.toInt());
}

QString percent(const QString &value) { return value + "%"; }

} // namespace

QString Skills::manual() {
    return R"(You are the expert on Couch itself, and explain it when asked. What there is to know:
- The home has sections one above the other: Resume (apps in progress and things to keep watching), Films and TV series (the newest on the user's Jellyfin or Kodi, when one is connected; OK opens the page of a film or series, with its plot, seasons, and episodes, and Watch, Start over, or Mark as watched; See all, at the end, is the whole library, by genre, newest first or by name), Apps, Games, Drives while one is plugged in, Files, and the user's own rows. Up and down change section, left and right move along it, OK (A on a controller) opens. The last tile of a section, +, adds an app, a site, or a TV app.
- Search finds films, series, games, and apps by name, and films and series by genre: the magnifying glass at the top right, or / on a keyboard.
- Holding OK on a tile (Y on a controller, E on a keyboard) opens its menu: move it, change its row, color, or browser, close it, remove it. With a mouse, press and hold a tile and drag it.
- The quick panel has the volume, audio output, microphone, Bluetooth, Wi-Fi, TV, Settings, and Power. It opens with the button at the top right, Home on a remote, Esc on a keyboard, or by holding Select and Start on a controller, also over an app. From there a second press goes back to the home.
- Inside an app, L3 on a controller shows the on-screen keyboard, and a short press of Select turns mouse mode on and off: the left stick moves the pointer, the right one scrolls.
- Voice: hold R3 on a controller or V on a keyboard, speak, and let go; or press a remote's microphone key and speak.
- Asked to put on a film or a series, use COMMAND: do watch: <title>, when Jellyfin or Kodi is connected (it is then in INFO: actions). For a kind of film, or when unsure which one, COMMAND: do find: <genre or words> shows them on the screen. What they have, and what they left halfway, is in INFO: library.
- Back goes back one level. ? or Start opens the page with all the controls.
- Settings has pages for voice and the assistant, web apps, continue watching (Jellyfin and Kodi), the screen, starting and sleeping, the controller and remote, and the release notes. The desktop theme and wallpaper belong to Omarchy, not to Couch.
What only the user can do: type passwords, tokens, and addresses, pair a new Bluetooth device or TV, and drag a tile to another place in its row. For those, show the right screen and say what to press.)";
}

void Skills::teach(Controls &controls) const {
    // Copies of the references: the items outlive this object.
    auto *b = &backend;
    auto *s = &system;
    auto *login = &session;
    auto *t = &tv;
    auto *v = &voice;
    auto *sp = &speaker;
    auto *a = &assistant;
    auto *usb = &drives;
    auto *up = &updater;
    auto *r = &rows;
    auto *w = &watching;
    auto *c = &controls;

    // Screens.
    auto screen = [&](const char *id, const char *label, const char *about, std::function<bool()> shown = {}) {
        Item item;
        item.id = id;
        item.label = label;
        item.about = about;
        item.shown = shown;
        item.run = [c, screen = QString(id)](const QString &, const QString &) { emit c->screenRequested(screen, {}); };
        controls.add(item);
    };
    screen("quick-panel", QT_TR_NOOP("Quick panel"), "volume, audio, connections, power");
    screen("settings", QT_TR_NOOP("Settings"), "all of Couch's settings");
    screen("voice-settings", QT_TR_NOOP("Voice and assistant"), "speech recognition, the reading voice, and you, the AI model: its server and instructions");
    screen("assistant-tools", QT_TR_NOOP("Assistant's tools"), "what you can do: web search, knowing what is in use, seeing the screen",
           [b] { return !b->aiModels().isEmpty(); });
    screen("reading-voices", QT_TR_NOOP("Reading voice"), "languages and voices to download for reading answers");
    screen("add-ai-model", QT_TR_NOOP("Add an AI model"), "");
    screen("tv-settings", QT_TR_NOOP("TV"), "what Couch does with the TV");
    screen("tv-setup", QT_TR_NOOP("Smart TV on the network"), "find and pair a TV");
    screen("bluetooth", QT_TR_NOOP("Bluetooth devices"), "pair and connect devices");
    screen("wifi", QT_TR_NOOP("Wi-Fi"), "choose a network and type its password", [s] { return s->wifiPresent(); });
    screen("power", QT_TR_NOOP("Power"), "sleep, restart, shut down, quit Couch");
    screen("size-and-edges", QT_TR_NOOP("Size and edges"), "adjust the size and the borders while looking at them");
    screen("continue-watching", QT_TR_NOOP("Continue watching"), "Jellyfin and Kodi servers");
    screen("controls", QT_TR_NOOP("All the controls"), "every key and button");
    screen("tour", QT_TR_NOOP("Tour of the controls"), "");
    screen("release-notes", QT_TR_NOOP("Release notes"), "what is new in Couch");
    screen("add-app", QT_TR_NOOP("Add an app"), "search and add apps, sites, and TV apps");
    screen("manage-rows", QT_TR_NOOP("Manage rows"), "create, rename, hide, and order the home's rows");
    screen("search", QT_TR_NOOP("Search"), "find a film, a series, a game, or an app by its name");
    const auto connected = [w] { return w->jellyfinEnabled() || w->kodiEnabled(); };
    screen("films", QT_TR_NOOP("Films"), "all of the user's films", connected);
    screen("series", QT_TR_NOOP("TV series"), "all of the user's series, with their seasons and episodes", connected);
    screen("files", QT_TR_NOOP("Files"), "browse videos, music, pictures, and drives");

    // Settings.
    const QStringList away{"0", "2", "5", "10", "20", "30"};
    auto item = setting("screensaver", "minutes without a press before the screensaver, 0 for never", QT_TR_NOOP("Screensaver"), "settings", "screensaver",
        [away] { return away; }, [b] { return QString::number(b->screensaverMinutes()); }, [b](const QString &to) { b->setScreensaverMinutes(to.toInt()); });
    item.named = minutes;
    controls.add(item);
    item = setting("auto-sleep", "minutes without a press before the PC sleeps, 0 for never", QT_TR_NOOP("Auto sleep"), "settings", "sleep",
        [] { return QStringList{"0", "15", "30", "60", "120"}; }, [b] { return QString::number(b->sleepMinutes()); }, [b](const QString &to) { b->setSleepMinutes(to.toInt()); });
    item.named = minutes;
    controls.add(item);
    controls.add(toggle("keep-screen-on", "no screensaver, lock, or sleep at all, for now", QT_TR_NOOP("Keep the screen on"), "", "awake",
        [s] { return s->stayAwake(); }, [s](bool on) { if (on != s->stayAwake()) s->toggleStayAwake(); }));
    item = setting("interface-size", "the size of everything in Couch, in percent", QT_TR_NOOP("Interface size"), "settings", "screenfit",
        [] { return steps(80, 130, 5); }, [b] { return QString::number(b->uiScale()); }, [b](const QString &to) { b->setUiScale(to.toInt()); });
    item.named = percent;
    controls.add(item);
    item = setting("screen-edges", "a border for TVs that cut the edges off, in percent", QT_TR_NOOP("Screen edges"), "settings", "screenfit",
        [] { QStringList list; for (int i = 0; i <= 10; ++i) list << QString::number(i / 2.0); return list; },
        [b] { return QString::number(b->overscan()); }, [b](const QString &to) { b->setOverscan(to.toDouble()); });
    item.named = percent;
    controls.add(item);
    controls.add(toggle("show-wallpaper", "the desktop's wallpaper behind the home", QT_TR_NOOP("Show system wallpaper"), "settings", "wallpaper",
        [b] { return b->showWallpaper(); }, [b](bool on) { b->setShowWallpaper(on); }));
    item = setting("wallpaper-blur", "how blurred the wallpaper is", QT_TR_NOOP("Wallpaper blur"), "settings", "blur",
        [] { return QStringList{"none", "light", "medium", "strong"}; }, [b] { return b->wallpaperBlur(); }, [b](const QString &to) { b->setWallpaperBlur(to); },
        [b] { return b->showWallpaper(); });
    item.named = [](const QString &value) {
        return value == "none" ? Controls::tr("None") : value == "light" ? Controls::tr("Light") : value == "strong" ? Controls::tr("Strong") : Controls::tr("Medium");
    };
    controls.add(item);
    item = setting("sounds", "the short sounds of the buttons and the voice, by style", QT_TR_NOOP("Sounds"), "settings", "sounds",
        [] { return Sounds::styles(); }, [b] { return b->sounds(); }, [b](const QString &to) { b->setSounds(to); });
    item.named = [](const QString &value) {
        return value == "off" ? Controls::tr("Off") : value == "wood" ? Controls::tr("Wood") : value == "neon" ? QString("Neon") : QString("Kalimba");
    };
    controls.add(item);
    item = setting("web-apps-browser", "the browser sites open in; Firefox blocks ads", QT_TR_NOOP("Web apps"), "settings", "browser",
        [] { return QStringList{"firefox", "chromium"}; }, [b] { return b->webEngine(); }, [b](const QString &to) { b->setWebEngine(to); });
    item.named = [](const QString &value) { return QString(value == "firefox" ? "Firefox" : "Chromium"); };
    controls.add(item);
    controls.add(toggle("pause-when-leaving", "pause what plays when leaving an app", QT_TR_NOOP("Pause when leaving an app"), "settings", "pause",
        [b] { return b->pauseOnLeave(); }, [b](bool on) { b->setPauseOnLeave(on); }));
    controls.add(toggle("start-at-login", "Couch starts with the PC", QT_TR_NOOP("Start at login"), "settings", "autostart",
        [login] { return login->autostart(); }, [login](bool on) { login->setAutostart(on); }));
    controls.add(toggle("back-after-sleep", "show Couch when the PC wakes", QT_TR_NOOP("Back to the TV after sleep"), "settings", "wake",
        [b] { return b->wakeToTv(); }, [b](bool on) { b->setWakeToTv(on); }));
    controls.add(toggle("guide-button", "the controller's guide button opens Couch", QT_TR_NOOP("Guide button opens Couch"), "settings", "guide",
        [b] { return b->guideButton(); }, [b](bool on) { b->setGuideButton(on); }));
    controls.add(toggle("remote-keys", "a remote's Home, OK, and Back work inside apps", QT_TR_NOOP("Remote's keys work in apps"), "settings", "remote",
        [b] { return b->remoteKeys(); }, [b](bool on) { b->setRemoteKeys(on); }));

    item = setting("audio-output", "where the sound comes out", QT_TR_NOOP("Audio output"), "", "output",
        [s] { return s->outputs(); }, [s] { return s->output(); }, [s](const QString &to) { s->setOutput(to); });
    item.personal = true;
    controls.add(item);
    item = setting("microphone", "the microphone in use", QT_TR_NOOP("Microphone"), "", "mic",
        [s] { return s->inputs(); }, [s] { return s->input(); }, [s](const QString &to) { s->setInput(to); });
    item.personal = true;
    controls.add(item);
    controls.add(toggle("wifi-on", "the Wi-Fi radio", QT_TR_NOOP("Wi-Fi"), "wifi", "",
        [s] { return s->wifiOn(); }, [s](bool on) { if (on != s->wifiOn()) s->toggleWifi(); }, [s] { return s->wifiPresent(); }));

    // Voice and the assistant itself.
    controls.add(toggle("read-answers", "read answers aloud", QT_TR_NOOP("Read answers aloud"), "voice", "speak",
        [b] { return b->speakAnswers(); }, [b](bool on) { b->setSpeakAnswers(on); }));
    item = setting("reading-speed", "how fast answers are read, in percent", QT_TR_NOOP("Reading speed"), "voice", "speakSpeed",
        [] { return steps(60, 160, 10); }, [b] { return QString::number(b->speakSpeed()); },
        [b, sp](const QString &to) { b->setSpeakSpeed(to.toInt()); sp->sample(); });
    item.named = percent;
    controls.add(item);
    controls.add(toggle("concise-answers", "short answers", QT_TR_NOOP("Concise answers"), "voice", "concise",
        [b] { return b->conciseAnswers(); }, [b](bool on) { b->setConciseAnswers(on); }));
    controls.add(toggle("tell-what-is-open", "you are told what is open and playing, and the user's apps and games", QT_TR_NOOP("Let it know what you are using"), "aiTools", "aiScene",
        [b] { return b->aiScene(); }, [b](bool on) { b->setAiScene(on); }));
    item = setting("speech-recognition", "the program that hears the user", QT_TR_NOOP("Speech recognition"), "voice", "voiceEngine",
        [] { return QStringList{"superwhisper", "voxtype"}; }, [v] { return v->engine(); }, [b](const QString &to) { b->setVoiceEngine(to); });
    item.named = [](const QString &value) { return QString(value == "voxtype" ? "Voxtype" : "Superwhisper"); };
    controls.add(item);
    item = setting("speech-place", "where speech is recognized; cloud sends the user's voice to Superwhisper", QT_TR_NOOP("Where it works"), "voice", "voicePlace",
        [] { return QStringList{"local", "cloud"}; }, [b] { return QString(b->voiceCloud() ? "cloud" : "local"); },
        [b](const QString &to) { b->setVoiceCloud(to == "cloud"); }, [v] { return v->canCloud(); });
    item.named = [](const QString &value) { return value == "cloud" ? Controls::tr("In the cloud") : Controls::tr("On this PC"); };
    controls.add(item);
    item = setting("spoken-language", "the language the user speaks, as a code like it or en; auto for any", QT_TR_NOOP("Voice language"), "voiceLanguage", "",
        [v] { return QStringList{"auto"} + v->languages(); }, [v] { return v->language(); }, [v](const QString &to) { v->setLanguage(to); },
        [v] { return v->ready() && !v->language().isEmpty(); });
    item.named = [](const QString &code) {
        if (code == "auto")
            return Controls::tr("Any language");
        const QString name = QLocale(code).nativeLanguageName();
        return name.isEmpty() ? code : name.left(1).toUpper() + name.mid(1);
    };
    controls.add(item);

    // The TV.
    controls.add(toggle("tv-on-with-pc", "turn the TV on with the PC", QT_TR_NOOP("Turn the TV on with the PC"), "tv", "tvPowerOn",
        [t] { return t->powerWithPc(); }, [t](bool on) { t->setPowerWithPc(on); }, [t] { return t->canPowerOn(); }));
    controls.add(toggle("tv-off-with-pc", "turn the TV off when the PC sleeps", QT_TR_NOOP("Turn the TV off when the PC sleeps"), "tv", "tvPowerOff",
        [t] { return t->offOnSleep(); }, [t](bool on) { t->setOffOnSleep(on); }, [t] { return t->canPowerOff(); }));
    controls.add(toggle("tv-remote", "the TV's own remote controls Couch", QT_TR_NOOP("TV remote controls Couch"), "tv", "tvRemote",
        [t] { return t->remoteControlsCouch(); }, [t](bool on) { t->setRemoteControlsCouch(on); }, [t] { return t->canRemote(); }));
    controls.add(setting("tv-input", "the HDMI input the PC is on", QT_TR_NOOP("The PC's HDMI input"), "tv", "tvInput",
        [] { return QStringList{"1", "2", "3", "4"}; }, [t] { return QString::number(t->hdmiInput()); }, [t](const QString &to) { t->setHdmiInput(to.toInt()); },
        [t] { return t->configured() && t->canInput() && !t->cecReady(); }));

    // Things to do. What can be undone with a word is done at once.
    const auto hasTvVolume = [t] { return t->canVolume(); };
    item = action("tv-louder", "raise the TV's own volume", [t](const QString &, const QString &) { t->volumeUp(); });
    item.shown = hasTvVolume;
    controls.add(item);
    item = action("tv-quieter", "lower the TV's own volume", [t](const QString &, const QString &) { t->volumeDown(); });
    item.shown = hasTvVolume;
    controls.add(item);
    item = action("tv-mute", "mute or unmute the TV", [t](const QString &, const QString &) { t->mute(); });
    item.shown = hasTvVolume;
    controls.add(item);
    item = action("tv-on", "turn the TV on", [t](const QString &, const QString &) { t->powerOn(); });
    item.shown = [t] { return t->canPowerOn(); };
    controls.add(item);
    item = action("tv-off", "turn the TV off", [t](const QString &, const QString &) { t->powerOff(); });
    item.shown = [t] { return t->canPowerOff(); };
    item.asks = true;
    item.question = QT_TR_NOOP("Turn the TV off?");
    controls.add(item);
    item = action("open-on-tv", "open one of the TV's own apps", [t](const QString &name, const QString &) { t->launchApp(named(t->apps(), name).value("id").toString()); });
    item.values = [t] { return namesOf(t->apps()); };
    item.shown = [t] { return t->canApps() && !t->apps().isEmpty(); };
    item.personal = true;
    item.done = QT_TR_NOOP("Opening %1");
    controls.add(item);
    controls.add(action("mute-microphone", "mute the microphone, or turn it back on", [s](const QString &, const QString &) { s->toggleMic(); }));
    controls.add(action("keyboard", "show the on-screen keyboard over the app in front", [b](const QString &, const QString &) { b->showKeyboard(); }));
    controls.add(action("mouse-mode", "turn the controller's mouse mode on or off in the app in front", [b](const QString &, const QString &) { b->toggleMouseMode(); }));
    controls.add(action("terminal", "open a terminal", [b](const QString &, const QString &) { b->openTerminal(); }));
    item = action("open-address", "open a web page in the browser, by its address", [b](const QString &address, const QString &) {
        if (const QString page = Assistant::pageLink(address); page.startsWith("http"))
            b->openAddress(page);
    });
    item.values = [] { return QStringList(); };
    item.free = true;
    controls.add(item);

    // The home's sections, by their names on the screen.
    const auto sectionNames = [](const QVariantList &rows, bool all) {
        const QHash<QString, QString> builtIn{{"apps", Controls::tr("Apps")}, {"games", Controls::tr("Games")}, {"drives", Controls::tr("Drives")},
                                              {"running", Controls::tr("In progress")}, {"watching", Controls::tr("Continue watching")},
                                              {"library-films", Controls::tr("Films")}, {"library-series", Controls::tr("TV series")}};
        QList<QPair<QString, QString>> names;
        for (const auto &entry : rows) {
            const auto row = entry.toMap();
            const QString id = row.value("id").toString(), title = row.value("title").toString();
            if (all || !row.value("automatic").toBool())
                names.append({id, title.isEmpty() ? builtIn.value(id, id) : title});
        }
        return names;
    };
    const auto titles = [](const QList<QPair<QString, QString>> &rows) {
        QStringList list;
        for (const auto &row : rows)
            list << row.second;
        return list;
    };
    const auto rowId = [](const QList<QPair<QString, QString>> &rows, const QString &title) {
        for (const auto &row : rows)
            if (row.second == title)
                return row.first;
        return QString();
    };
    item = action("go-to-section", "go to a section of the home", [=](const QString &title, const QString &) {
        const QString id = title == Controls::tr("Files") ? QString("files") : rowId(sectionNames(r->list(), true), title);
        emit c->screenRequested("section", id == "running" || id == "watching" ? QString("resume") : id);
    });
    item.values = [=] { return titles(sectionNames(r->list(), true)) + QStringList{Controls::tr("Files")}; };
    item.personal = true;
    item.done = "%1";
    controls.add(item);

    item = action("close-app", "close an app in progress", [b](const QString &name, const QString &) {
        const auto open = namesOf(b->running());
        b->closeRunning(int(open.indexOf(name)));
    });
    item.values = [b] { return namesOf(b->running()); };
    item.personal = true;
    item.done = QT_TR_NOOP("Closing %1");
    controls.add(item);

    const auto tileNames = [b](std::function<bool(const QVariantMap &)> fits) {
        QStringList names;
        for (const auto &entry : b->tiles())
            if (fits(entry.toMap()))
                names << entry.toMap().value("name").toString();
        return names;
    };
    const auto tileAt = [b](const QString &name) {
        const auto tile = named(b->tiles(), name);
        return tile.isEmpty() ? -1 : tile.value("tileIndex").toInt();
    };
    item = action("remove-from-home", "take an app or site off the home; it stays installed", [=](const QString &name, const QString &) { b->removeTile(tileAt(name)); });
    item.values = [=] { return tileNames([](const QVariantMap &tile) { return tile.value("action").toString() != "browser"; }); };
    item.personal = item.asks = true;
    item.question = QT_TR_NOOP("Remove %1?");
    controls.add(item);
    item = action("move-to-row", "move an app or site to another row of the home", [=](const QString &name, const QString &row) {
        b->setTileRow(tileAt(name), rowId(sectionNames(r->list(), false), row));
    });
    item.values = [=] { return tileNames([](const QVariantMap &) { return true; }); };
    item.targets = [=] { return titles(sectionNames(r->list(), false)); };
    item.personal = item.asks = true;
    item.question = QT_TR_NOOP("Move %1 to %2?");
    controls.add(item);
    static const QList<QPair<QString, QString>> colors{{"red", "#b3261e"}, {"orange", "#b35c00"}, {"yellow", "#8a7a00"}, {"green", "#167a3a"},
        {"teal", "#0f6e6e"}, {"blue", "#0f5f99"}, {"indigo", "#3b4cc0"}, {"purple", "#5b2fa8"}, {"pink", "#8a2a7a"}, {"gray", "#2a2a30"}};
    item = action("color-tile", "change the color of a tile", [=](const QString &name, const QString &color) {
        for (const auto &one : colors)
            if (one.first == color)
                b->setTileColor(tileAt(name), one.second);
    });
    item.values = [=] { return tileNames([](const QVariantMap &) { return true; }); };
    item.targets = [] { QStringList names; for (const auto &one : colors) names << one.first; return names; };
    item.named = [](const QString &color) {
        const QHash<QString, QString> names{{"red", Controls::tr("red")}, {"orange", Controls::tr("orange")}, {"yellow", Controls::tr("yellow")},
            {"green", Controls::tr("green")}, {"teal", Controls::tr("teal")}, {"blue", Controls::tr("blue")}, {"indigo", Controls::tr("indigo")},
            {"purple", Controls::tr("purple")}, {"pink", Controls::tr("pink")}, {"gray", Controls::tr("gray")}};
        return names.value(color, color);
    };
    item.personal = item.asks = true;
    item.question = QT_TR_NOOP("Make %1 %2?");
    controls.add(item);
    item = action("site-browser", "the browser one site opens in", [=](const QString &name, const QString &engine) { b->setTileEngine(tileAt(name), engine == "default" ? QString() : engine); });
    item.values = [=] { return tileNames([](const QVariantMap &tile) { return tile.value("kind").toString() == "web" && !tile.value("tvPage").toBool(); }); };
    item.targets = [] { return QStringList{"default", "firefox", "chromium"}; };
    item.personal = item.asks = true;
    item.question = QT_TR_NOOP("Open %1 with %2?");
    controls.add(item);

    // An installed app, a known service, or any address.
    const auto addable = [](const QVariantList &list) {
        QVariantList rest;
        for (const auto &entry : list)
            if (!entry.toMap().value("added").toBool())
                rest << entry;
        return rest;
    };
    item = action("add-to-home", "add an installed app, a streaming service, or a site by its address", [=](const QString &name, const QString &) {
        if (const auto service = named(addable(b->webServices()), name); !service.isEmpty()) {
            b->addWeb(name, service.value("url").toString(), service.value("slug").toString(), service.value("color").toString(), service.value("engine").toString());
        } else if (const auto app = named(addable(b->installedApps()), name); !app.isEmpty()) {
            if (const QString builtin = app.value("builtin").toString(); !builtin.isEmpty())
                b->addBuiltin(builtin);
            else
                b->addApp(app.value("id").toString());
        } else if (name.contains('.') && b->validUrl(name)) {
            b->addWeb({}, name);
        } else {
            emit b->operationFailed(Controls::tr("Could not find %1").arg(name));
        }
    });
    item.values = [=] { return namesOf(addable(b->webServices())) + namesOf(addable(b->installedApps())); };
    item.personal = item.asks = item.free = true;
    item.question = QT_TR_NOOP("Add %1 to the home?");
    controls.add(item);
    item = action("new-row", "create a row on the home, with a name", [r](const QString &name, const QString &) { r->edit("new", {}, name.left(40)); });
    item.values = [] { return QStringList(); };
    item.free = item.asks = true;
    item.question = QT_TR_NOOP("Create the row %1?");
    controls.add(item);
    item = action("show-or-hide-row", "hide a row of the home, or show it again", [=](const QString &title, const QString &) { r->edit("visibility", rowId(sectionNames(r->list(), true), title)); });
    item.values = [=] { return titles(sectionNames(r->list(), true)); };
    item.personal = item.asks = true;
    item.question = QT_TR_NOOP("Show or hide the row %1?");
    controls.add(item);
    item = action("watch", "play a film, or the next episode of a series, from the user's own Jellyfin or Kodi library, by its title", [w, b, a = &assistant, v = &voice](const QString &name, const QString &) {
        w->watch(name, [b, a, v, name](const QString &title, const QList<Offer> &choices) {
            if (!choices.isEmpty()) {
                a->offer(choices);
                v->conclude(Assistant::tr("Which one?"), name);
            } else if (title.isEmpty())
                emit b->operationFailed(Controls::tr("Could not find %1").arg(name));
        });
    });
    item.values = [] { return QStringList(); };
    item.free = true;
    item.shown = [w] { return w->jellyfinEnabled() || w->kodiEnabled(); };
    item.done = QT_TR_NOOP("Opening %1");
    controls.add(item);
    item = action("find", "show on the screen what there is by a name or a genre: films, series, games, apps", [c](const QString &words, const QString &) {
        emit c->screenRequested("search", words);
    });
    item.values = [] { return QStringList(); };
    item.free = true;
    item.done = QT_TR_NOOP("Opening %1");
    controls.add(item);
    item = action("keep-watching", "go on with a film or series left halfway", [w](const QString &name, const QString &) {
        const auto one = named(w->items(), name, "title");
        w->play(one.value("provider").toString(), one.value("id").toString());
    });
    item.values = [w] { return namesOf(w->items(), "title"); };
    item.shown = [w] { return !w->items().isEmpty(); };
    item.personal = true;
    item.done = QT_TR_NOOP("Opening %1");
    controls.add(item);

    // Connections. Only what the PC already knows: pairing needs the user.
    const auto pairedNames = [s](int connected) {
        QStringList names;
        for (const auto &entry : s->paired())
            if (connected < 0 || entry.toMap().value("connected").toBool() == bool(connected))
                names << entry.toMap().value("name").toString();
        return names;
    };
    const auto switchDevice = [s](const QString &name, const QString &) { s->toggleConnection(named(s->paired(), name).value("address").toString()); };
    item = action("connect-bluetooth", "connect a paired Bluetooth device", switchDevice);
    item.values = [=] { return pairedNames(0); };
    item.personal = true;
    item.done = QT_TR_NOOP("Connecting %1");
    controls.add(item);
    item = action("disconnect-bluetooth", "disconnect a Bluetooth device", switchDevice);
    item.values = [=] { return pairedNames(1); };
    item.personal = item.asks = true;
    item.question = QT_TR_NOOP("Disconnect %1?");
    controls.add(item);
    item = action("forget-bluetooth", "forget a paired Bluetooth device", [s](const QString &name, const QString &) { s->forgetDevice(named(s->paired(), name).value("address").toString()); });
    item.values = [=] { return pairedNames(-1); };
    item.personal = item.asks = true;
    item.question = QT_TR_NOOP("Forget %1?");
    controls.add(item);
    item = action("connect-wifi", "connect to a Wi-Fi network already saved", [s](const QString &name, const QString &) { s->connectWifi(name); });
    item.values = [s] {
        QStringList names;
        for (const auto &entry : s->wifiNetworks())
            if (const auto network = entry.toMap(); network.value("saved").toBool() && !network.value("active").toBool())
                names << network.value("ssid").toString();
        return names;
    };
    item.shown = [s] { return s->wifiPresent(); };
    item.personal = item.asks = true;
    item.question = QT_TR_NOOP("Connect to %1?");
    controls.add(item);
    item = action("eject", "eject a USB drive", [usb](const QString &name, const QString &) { usb->eject(named(usb->list(), name).value("path").toString()); });
    item.values = [usb] { return namesOf(usb->list()); };
    item.shown = [usb] { return !usb->list().isEmpty(); };
    item.personal = item.asks = true;
    item.question = QT_TR_NOOP("Eject %1?");
    controls.add(item);

    item = action("update-couch", "install the new release of Couch that is out", [up](const QString &, const QString &) { up->update(); });
    item.shown = [up] { return up->available(); };
    item.asks = true;
    item.question = QT_TR_NOOP("Update Couch?");
    controls.add(item);
    item = action("update-system", "update Omarchy, in a terminal", [b](const QString &, const QString &) { b->openSystemUpdate(); });
    item.asks = true;
    item.question = QT_TR_NOOP("Update the system?");
    controls.add(item);
    item = action("quit-couch", "close Couch and go to the desktop", [b](const QString &, const QString &) { b->power("quit"); });
    item.asks = true;
    item.question = QT_TR_NOOP("Quit Couch?");
    controls.add(item);
    controls.add(action("edit-instructions", "open the text with your instructions, for the user to edit", [a](const QString &, const QString &) { a->editInstructions(); }));
}
