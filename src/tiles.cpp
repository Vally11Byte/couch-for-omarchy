#include "gamepad.h"
#include "tiles.h"
#include "sounds.h"

#include <cmath>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>

#include "apps.h"

QString Tile::kind() const {
    if (!tvApp.isEmpty())
        return "tvapp";
    if (launches())
        return action;
    if (!action.isEmpty())
        return "action";
    if (!app.isEmpty())
        return "app";
    if (!url.isEmpty())
        return "web";
    return "command";
}

QString Tile::key() const {
    return kind() + ":" + (action + app + url + command + path + tvApp);
}

namespace {

Tile make(const QString &name, const QString &icon, const QString &color) {
    Tile tile;
    tile.name = name;
    tile.icon = icon;
    tile.color = color;
    return tile;
}

} // namespace

QStringList Tiles::arranged(const QStringList &natural, const QStringList &order) {
    QStringList result;
    for (const auto &key : order)
        if (natural.contains(key) && !result.contains(key))
            result << key;
    qsizetype after = 0; // past everything that comes before this one by itself
    for (const auto &key : natural) {
        if (!result.contains(key))
            result.insert(after, key);
        after = qMax(after, result.indexOf(key) + 1);
    }
    return result;
}

// A short start: the user adds the rest from the + tile.
QList<Tile> Tiles::defaults() {
    Tile moonlight = make("Moonlight", "stream", "#3b4cc0");
    moonlight.command = "moonlight";
    moonlight.row = "games";
    Tile files = make("Files", "folder", "#3a2f14");
    files.action = "files";
    Tile browser = make("Browser", "globe", "#14324a");
    browser.action = "browser";
    return {browser, files, moonlight};
}

QList<Tile> Tiles::parse(const QByteArray &json, QString *error, ParseResult *result) {
    if (error)
        error->clear();
    if (result)
        *result = ParseResult::Valid;
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        if (result)
            *result = ParseResult::InvalidJson;
        if (error)
            *error = parseError.errorString();
        return {};
    }
    const auto value = document.object().value("tiles");
    const QJsonArray array = document.isArray() ? document.array() : value.toArray();
    const auto rows = parseRows(document.object().value("rows").toArray());
    QList<Tile> tiles;
    for (const auto &value : array) {
        const QJsonObject object = value.toObject();
        Tile tile;
        tile.name = object.value("name").toString();
        tile.icon = object.value("icon").toString();
        tile.color = object.value("color").toString("#2a2a30");
        tile.app = object.value("app").toString();
        tile.url = object.value("url").toString();
        tile.engine = object.value("engine").toString();
        tile.command = object.value("command").toString();
        tile.action = object.value("action").toString();
        tile.tvApp = object.value("tvApp").toString();
        tile.fullscreen = object.value("fullscreen").toBool(true);
        if (tile.name.isEmpty() || (tile.command.isEmpty() && tile.action.isEmpty() && tile.app.isEmpty() && tile.url.isEmpty()
                                    && tile.tvApp.isEmpty()))
            continue;
        // Desktop, terminal, settings, and power live in the bar at the top, so
        // the row holds only things to open; older files listed them here.
        if (!tile.action.isEmpty() && tile.action != "browser" && tile.action != "files")
            continue;
        const QString row = object.value("row").toString();
        tile.row = row.isEmpty() ? guessRow(tile) : resolveRow(row, rows);
        if (tile.icon.isEmpty())
            tile.icon = tile.kind() == "web" ? "globe" : tile.kind() == "tvapp" ? "tv" : "play";
        tiles << tile;
    }
    if ((!document.isArray() && !value.isArray()) || (tiles.isEmpty() && !array.isEmpty())) {
        if (result)
            *result = ParseResult::InvalidTiles;
    }
    return tiles;
}

Tiles::Settings Tiles::parseSettings(const QByteArray &json) {
    Settings settings;
    const QJsonObject object = QJsonDocument::fromJson(json).object();
    // Workspaces may be written as numbers or as names.
    auto read = [&](const char *key, QString &target) {
        const QJsonValue value = object.value(key);
        if (value.isDouble())
            target = QString::number(value.toInt());
        else if (value.isString() && !value.toString().isEmpty())
            target = value.toString();
    };
    read("tvWorkspace", settings.tvWorkspace);
    // Couch used workspace 10 before it had a named one of its own.
    if (settings.tvWorkspace == "10")
        settings.tvWorkspace = "name:couch";
    read("desktopWorkspace", settings.desktopWorkspace);
    if (object.value("returnCombo").isArray()) {
        QStringList combo;
        for (const auto &value : object.value("returnCombo").toArray())
            combo << value.toString();
        settings.returnCombo = Gamepad::normalizedCombo(combo);
    }
    settings.returnHoldMs = object.value("returnHoldMs").toInt(settings.returnHoldMs);
    settings.screensaverMinutes = qBound(0, object.value("screensaverMinutes").toInt(settings.screensaverMinutes), 240);
    settings.sleepMinutes = qBound(0, object.value("sleepMinutes").toInt(settings.sleepMinutes), 1440);
    settings.showWallpaper = object.value("showWallpaper").toBool(settings.showWallpaper);
    static const QStringList blurs{"none", "light", "medium", "strong"};
    if (const QString blur = object.value("wallpaperBlur").toString(); blurs.contains(blur))
        settings.wallpaperBlur = blur;
    if (const QString sounds = object.value("sounds").toString(); Sounds::styles().contains(sounds))
        settings.sounds = sounds;
    settings.pauseOnLeave = object.value("pauseOnLeave").toBool(settings.pauseOnLeave);
    settings.wakeToTv = object.value("wakeToTv").toBool(settings.wakeToTv);
    settings.guideButton = object.value("guideButton").toBool(settings.guideButton);
    settings.remoteKeys = object.value("remoteKeys").toBool(settings.remoteKeys);
    settings.voiceCloud = object.value("voiceCloud").toBool(settings.voiceCloud);
    if (const QString voice = object.value("voiceEngine").toString(); voice == "voxtype" || voice == "superwhisper")
        settings.voiceEngine = voice;
    settings.speakAnswers = object.value("speakAnswers").toBool(settings.speakAnswers);
    settings.speakVoice = object.value("speakVoice").toString();
    settings.speechLanguage = object.value("speechLanguage").toString();
    settings.appLanguage = object.value("appLanguage").toString();
    settings.speakSpeed = qBound(60, object.value("speakSpeed").toInt(settings.speakSpeed), 160);
    settings.conciseAnswers = object.value("conciseAnswers").toBool(settings.conciseAnswers);
    for (const auto &value : object.value("aiModels").toArray()) {
        const auto model = value.toObject();
        settings.aiModels.append({model.value("url").toString(), model.value("token").toString(), model.value("model").toString()});
    }
    settings.aiModel = qBound(-1, object.value("aiModel").toInt(settings.aiModel), int(settings.aiModels.size()) - 1);
    settings.aiScene = object.value("aiScene").toBool(settings.aiScene);
    settings.aiScreen = object.value("aiScreen").toBool(settings.aiScreen);
    settings.searchUrl = object.value("searchUrl").toString();
    settings.uiScale = qBound(80, object.value("uiScale").toInt(settings.uiScale), 130);
    settings.overscan = qBound(0.0, std::round(object.value("overscan").toDouble(settings.overscan) * 2) / 2, 5.0);
    settings.tourDone = object.value("tourDone").toBool(settings.tourDone);
    settings.setupAsked = object.value("setupAsked").toBool(settings.setupAsked);
    settings.idleGivenBack = object.value("idleGivenBack").toBool();
    const QJsonObject packages = object.value("couchPackages").toObject();
    for (auto it = packages.begin(); it != packages.end(); ++it)
        if (DesktopApps::validPackage(it.value().toString()))
            settings.couchPackages.insert(it.key(), it.value().toString());
    settings.notesSeen = object.value("notesSeen").toString();
    for (const auto &key : object.value("order").toArray())
        if (!key.toString().isEmpty())
            settings.order << key.toString();
    const QString engine = object.value("webEngine").toString();
    if (engine == "firefox" || engine == "chromium")
        settings.webEngine = engine;
    return settings;
}

QByteArray Tiles::serialize(const QList<Tile> &tiles, const Settings &settings) {
    QJsonArray array;
    for (const auto &tile : tiles) {
        QJsonObject object{{"name", tile.name}, {"icon", tile.icon}, {"color", tile.color}};
        auto put = [&](const char *key, const QString &value) {
            if (!value.isEmpty())
                object.insert(key, value);
        };
        put("app", tile.app);
        put("url", tile.url);
        put("engine", tile.engine);
        put("command", tile.command);
        put("action", tile.action);
        put("tvApp", tile.tvApp);
        put("row", tile.row);
        if (!tile.fullscreen)
            object.insert("fullscreen", false);
        array << object;
    }
    QJsonArray models;
    for (const auto &model : settings.aiModels)
        models << QJsonObject{{"url", model.url}, {"token", model.token}, {"model", model.model}};
    return QJsonDocument(QJsonObject{{"webEngine", settings.webEngine},
                                     {"tvWorkspace", settings.tvWorkspace},
                                     {"desktopWorkspace", settings.desktopWorkspace},
                                     {"returnCombo", QJsonArray::fromStringList(settings.returnCombo)},
                                     {"returnHoldMs", settings.returnHoldMs},
                                     {"screensaverMinutes", settings.screensaverMinutes},
                                     {"sleepMinutes", settings.sleepMinutes},
                                     {"pauseOnLeave", settings.pauseOnLeave},
                                     {"showWallpaper", settings.showWallpaper},
                                     {"wallpaperBlur", settings.wallpaperBlur},
                                     {"sounds", settings.sounds},
                                     {"wakeToTv", settings.wakeToTv},
                                     {"guideButton", settings.guideButton},
                                     {"remoteKeys", settings.remoteKeys},
                                     {"voiceEngine", settings.voiceEngine},
                                     {"voiceCloud", settings.voiceCloud},
                                     {"speakAnswers", settings.speakAnswers},
                                     {"speakVoice", settings.speakVoice},
                                     {"speechLanguage", settings.speechLanguage},
                                     {"appLanguage", settings.appLanguage},
                                     {"speakSpeed", settings.speakSpeed},
                                     {"conciseAnswers", settings.conciseAnswers},
                                     {"aiModels", models},
                                     {"aiModel", settings.aiModel},
                                     {"aiScene", settings.aiScene},
                                     {"aiScreen", settings.aiScreen},
                                     {"searchUrl", settings.searchUrl},
                                     {"uiScale", settings.uiScale},
                                     {"overscan", settings.overscan},
                                     {"tourDone", settings.tourDone},
                                     {"setupAsked", settings.setupAsked},
                                     {"idleGivenBack", settings.idleGivenBack},
                                     {"couchPackages", [&settings] {
                                          QJsonObject packages;
                                          for (auto it = settings.couchPackages.begin(); it != settings.couchPackages.end(); ++it)
                                              packages.insert(it.key(), it.value());
                                          return packages;
                                      }()},
                                     {"notesSeen", settings.notesSeen},
                                     {"order", QJsonArray::fromStringList(settings.order)},
                                     {"tiles", array}})
        .toJson();
}

QJsonObject Tiles::ownedConfig(const QByteArray &json) {
    const auto document = QJsonDocument::fromJson(json);
    auto result = document.object();
    static const auto keys = QJsonDocument::fromJson(serialize({}, {})).object().keys();
    for (const auto &key : result.keys())
        if (!keys.contains(key))
            result.remove(key);
    if (document.isArray())
        result.insert("tiles", document.array());
    return result;
}

QByteArray Tiles::patchIcon(const QByteArray &json, const QString &key, const QString &icon, const QString &tint) {
    const auto document = QJsonDocument::fromJson(json);
    auto config = document.object();
    auto entries = document.isArray() ? document.array() : config.value("tiles").toArray();
    bool changed = false;
    for (qsizetype i = 0; i < entries.size(); ++i) {
        auto entry = entries.at(i).toObject();
        const auto tile = parse(QJsonDocument(QJsonArray{entry}).toJson());
        if (tile.isEmpty() || tile.first().key() != key || (tile.first().icon != "globe" && tile.first().icon != "tv"))
            continue;
        entry["icon"] = icon;
        if (tile.first().color == "#2a2a30")
            entry["color"] = tint;
        entries.replace(i, entry);
        changed = true;
    }
    if (!changed)
        return {};
    if (document.isArray())
        return QJsonDocument(entries).toJson();
    config["tiles"] = entries;
    return QJsonDocument(config).toJson();
}

QByteArray Tiles::merge(const QByteArray &existing, const QList<Tile> &tiles, const Settings &settings) {
    QJsonObject object = QJsonDocument::fromJson(existing).object();
    const QJsonObject ours = QJsonDocument::fromJson(serialize(tiles, settings)).object();
    for (auto it = ours.begin(); it != ours.end(); ++it)
        object.insert(it.key(), it.value());
    return QJsonDocument(object).toJson();
}

QStringList Tiles::builtInRows() {
    return {"running", "watching", "library-films", "library-series", "drives", "apps", "games"};
}

QList<Tiles::Row> Tiles::parseRows(const QJsonArray &array) {
    QList<Row> rows;
    QSet<QString> seen;
    for (const auto &value : array) {
        const auto object = value.toObject();
        const QString id = object.value("id").toString();
        if (!validRowId(id) || seen.contains(id))
            continue;
        const QString icon = object.value("icon").toString();
        rows.append({id, object.value("title").toString(), object.value("hidden").toBool(),
                     rowIcons().contains(icon) ? icon : QString()});
        seen.insert(id);
    }
    for (const auto &id : builtInRows())
        if (!seen.contains(id))
            rows.append({id, {}, false, {}});
    return rows;
}

QJsonArray Tiles::serializeRows(const QList<Row> &rows) {
    QJsonArray array;
    for (const auto &row : rows) {
        QJsonObject object{{"id", row.id}};
        if (!row.title.isEmpty())
            object.insert("title", row.title);
        if (row.hidden)
            object.insert("hidden", true);
        if (!row.icon.isEmpty())
            object.insert("icon", row.icon);
        array.append(object);
    }
    return array;
}

QString Tiles::resolveRow(const QString &id, const QList<Row> &rows) {
    if (automaticRows().contains(id))
        return "apps";
    for (const auto &row : rows)
        if (row.id == id)
            return id;
    return "apps";
}

bool Tiles::validRowId(const QString &row) {
    return !row.trimmed().isEmpty();
}

QString Tiles::defaultEngine(const QStringList &paths) {
    return QStandardPaths::findExecutable("firefox", paths).isEmpty() ? "chromium" : "firefox";
}

QString Tiles::engineFor(const Tile &tile, const QString &defaultEngine) {
    if (tvPage(tile.url))
        return "firefox"; // a running Chromium would not take a TV's name
    return tile.engine == "firefox" || tile.engine == "chromium" ? tile.engine : defaultEngine;
}

QString Tiles::youtubeSearch(const QString &words, bool tv) {
    return (tv ? "https://www.youtube.com/tv#/search?q=" : "https://www.youtube.com/results?search_query=")
        + QString::fromLatin1(QUrl::toPercentEncoding(words));
}

bool Tiles::tvPage(const QString &url) {
    const QUrl parsed(url);
    return (parsed.host() == "www.youtube.com" || parsed.host() == "youtube.com")
        && (parsed.path() == "/tv" || parsed.path() == "/tv/");
}

QString Tiles::guessRow(const Tile &tile) {
    static const QStringList gaming{"moonlight", "steamlink", "com.valvesoftware.SteamLink", "steam",
                                    "geforcenow", "play.geforcenow.com", "xbox.com/play", "retroarch", "heroic", "lutris"};
    const QString text = (tile.command + " " + tile.app + " " + tile.url).toLower();
    for (const auto &word : gaming)
        if (text.contains(word.toLower()))
            return "games";
    return "apps";
}

bool Tiles::validUrl(const QString &url) {
    const QUrl parsed(url, QUrl::StrictMode);
    return parsed.isValid() && (parsed.scheme() == "https" || parsed.scheme() == "http") && !parsed.host().isEmpty();
}

QStringList Tiles::scopeArguments(const QStringList &command, const QString &unit, const QString &entry) {
    QStringList words = command;
    if (!entry.isEmpty())
        words = QStringList{"gio", "launch", entry} + command.mid(1);
    return QStringList{"--user", "--scope", "--collect", "--quiet", "--expand-environment=no", "--slice=app-graphical.slice", "--unit=" + unit, "--"} + words;
}

QStringList Tiles::commandLine(const Tile &tile, const QString &defaultEngine, const QString &firefoxProfile,
                               const QString &browserProfile) {
    const QString kind = tile.kind();
    if (kind == "terminal")
        return {"omarchy-launch-terminal"};
    if (kind == "files") {
        // A folder of its own (a USB stick) opens there.
        if (!tile.path.isEmpty())
            return {"nautilus", "--new-window", tile.path};
        return {"omarchy-launch-nautilus"};
    }
    if (kind == "browser") {
        // A profile of its own: Firefox's kiosk mode covers every window of
        // a process, and browsing needs the address bar.
        if (defaultEngine == "firefox")
            return {"firefox", "--profile", browserProfile.isEmpty() ? firefoxProfile + "-browser" : browserProfile, "--new-window"};
        return {"chromium", "--new-window"};
    }
    if (kind == "app") {
        // Steam opens in Big Picture, made for the TV and the controller;
        // a Steam already open switches to it.
        if (tile.app == "steam.desktop" || tile.app == "com.valvesoftware.Steam.desktop")
            return {tile.app, "steam://open/bigpicture"};
        return {tile.app}; // scopeArguments turns an entry's id into a command
    }
    if (kind == "web") {
        // Firefox has no app mode, but kiosk is what a TV wants anyway: full
        // screen, no toolbars. Its own profile keeps the TV's logins and
        // uBlock apart from the desktop Firefox; a running instance of that
        // profile opens the page in a new window.
        if (tvPage(tile.url))
            return {"firefox", "--profile", firefoxProfile + "-tv", "--name", tvPageClass(), "--kiosk", "--new-window", tile.url};
        if (engineFor(tile, defaultEngine) == "firefox")
            return {"firefox", "--profile", firefoxProfile, "--kiosk", "--new-window", tile.url};
        return {"omarchy-launch-webapp", tile.url};
    }
    if (kind != "command")
        return {};
    if (tile.command == "moonlight" && QStandardPaths::findExecutable("moonlight").isEmpty()) {
        const QString id = "com.moonlight_stream.Moonlight.desktop";
        if (!DesktopApps::find(id).isEmpty())
            return {id};
    }
    return QProcess::splitCommand(tile.command);
}

QString Tiles::shownIcon(const Tile &tile, const QString &moonlightIcon) {
    if (tile.command == "moonlight" && tile.icon == "stream" && !moonlightIcon.isEmpty())
        return moonlightIcon;
    return tile.icon;
}

bool Tiles::available(const Tile &tile, const QString &defaultEngine, const QStringList &flatpakRoots) {
    const QString kind = tile.kind();
    // A TV app is the TV's to open; TvControl says when it cannot.
    if (kind == "action" || kind == "tvapp")
        return true;
    if (kind == "terminal")
        return true;
    if (kind == "browser")
        return !QStandardPaths::findExecutable(defaultEngine == "firefox" ? "firefox" : "chromium").isEmpty();
    if (kind == "files")
        return true;
    if (kind == "app")
        return !DesktopApps::find(tile.app).isEmpty();
    if (kind == "web") {
        const bool firefox = engineFor(tile, defaultEngine) == "firefox";
        // Chromium-based web apps are Omarchy's own; Firefox has to be there.
        return !firefox || !QStandardPaths::findExecutable("firefox").isEmpty();
    }
    if (tile.command == "moonlight" && !DesktopApps::find("com.moonlight_stream.Moonlight.desktop").isEmpty())
        return true;
    const QStringList words = QProcess::splitCommand(tile.command);
    if (words.isEmpty() || QStandardPaths::findExecutable(words.first()).isEmpty())
        return false;
    if (words.first() == "flatpak" && words.size() >= 3 && words.at(1) == "run") {
        const QStringList roots = !flatpakRoots.isEmpty()
            ? flatpakRoots
            : QStringList{QDir::homePath() + "/.local/share/flatpak/app", "/var/lib/flatpak/app"};
        for (const auto &root : roots)
            if (QFileInfo::exists(root + "/" + words.at(2)))
                return true;
        return false;
    }
    return true;
}

// Names a tile's windows may carry as their class: the desktop entry's id
// and StartupWMClass, or the command's program. Web apps and Couch's own
// actions always open a new window, so they need none.
QStringList Tiles::windowClassHints(const Tile &tile) {
    QStringList hints;
    if (tile.kind() == "app") {
        QString id = tile.app;
        id.chop(id.endsWith(".desktop") ? 8 : 0);
        hints << id;
        QFile file(DesktopApps::find(tile.app));
        if (file.open(QIODevice::ReadOnly)) {
            for (const auto &line : QString::fromUtf8(file.readAll()).split('\n'))
                if (line.startsWith("StartupWMClass="))
                    hints << line.mid(15).trimmed();
        }
    } else if (tile.kind() == "command") {
        const QStringList words = QProcess::splitCommand(tile.command);
        // A Steam game takes longer than Steam to show; Steam's own window
        // must never be taken for it.
        if (!words.isEmpty() && words.first() == "steam")
            return {};
        if (!words.isEmpty())
            hints << QFileInfo(words.first()).fileName();
        // "flatpak run com.example.App" names its window after the app id.
        if (words.size() >= 3 && words.at(0) == "flatpak" && words.at(1) == "run")
            hints << words.last();
    }
    hints.removeAll(QString());
    for (auto &hint : hints)
        hint = hint.toLower();
    return hints;
}

int Tiles::launchWaitMs(const Tile &tile) {
    // Steam, and a Steam game, may first wait for Steam to start, update,
    // and prepare shaders: the window can take well over half a minute.
    static const QRegularExpression steam(R"(^steam steam://rungameid/[0-9]+$)");
    const bool client = tile.app == "steam.desktop" || tile.app == "com.valvesoftware.Steam.desktop";
    return client || steam.match(tile.command).hasMatch() ? 120000 : 25000;
}

bool Tiles::matchesLaunchClass(const QString &windowClass, const QStringList &hints, const QString &steamId) {
    if (!steamId.isEmpty())
        return windowClass.compare("steam_app_" + steamId, Qt::CaseInsensitive) == 0;
    const QString name = windowClass.toLower();
    if (name.isEmpty())
        return false;
    for (const auto &hint : hints) {
        const QString expected = hint.toLower();
        if (name == expected || (!expected.contains('.') && name.section('.', -1) == expected))
            return true;
    }
    return false;
}

// "com.moonlight_stream.Moonlight" is the window of "moonlight"; a hint
// matches the class or one of its dotted parts.
bool Tiles::matchesWindowClass(const QString &windowClass, const QStringList &hints) {
    const QString name = windowClass.toLower();
    if (name.isEmpty())
        return false;
    for (const auto &hint : hints) {
        if (name == hint || name.split('.').contains(hint) || name.split('.').last() == hint.split('.').last()
            || (hint.size() >= 4 && name.contains(hint)))
            return true;
    }
    return false;
}
