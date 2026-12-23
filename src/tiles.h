#pragma once

#include <QJsonArray>
#include <QList>
#include <QString>
#include <QStringList>

// One square on the home screen. It runs an installed app (by its desktop
// entry), a web page in a browser, a command line, or one of Couch's own
// actions.
struct Tile {
    QString name;
    QString icon;     // a built-in icon name (see src/icons), or an image path
    QString color;    // the tile's background, "#rrggbb"
    QString app;      // desktop entry id, "org.kde.kdenlive.desktop"
    QString url;      // web page, "https://www.netflix.com"
    QString engine;   // for web tiles: "firefox", "chromium", or empty for the default
    QString command;  // a shell-style command line
    QString action;   // "browser", "files", or "terminal": Couch's own tiles that open an app
    QString tvApp;    // an app on the TV itself, by the TV's own id (TV control)
    QString row = "apps"; // The home row it sits in
    QString path;         // a folder for Files to open (a USB stick); not saved
    bool fullscreen = true;

    QString kind() const;
    // Browser and terminal are Couch's own tiles but start an app, which
    // stays maximized so its toolbars remain on screen.
    bool launches() const { return action == "browser" || action == "files" || action == "terminal"; }
    // Stays the same while the tile is moved or recolored, so a running
    // app can be matched back to its tile.
    QString key() const;
};

// The tile list and its settings, read from and written to
// ~/.config/couch/tiles.json.
class Tiles {
public:
    struct Settings {
        // A named workspace: Omarchy's bar lists only numbered ones and
        // Super + number never lands on it, so it stays the TV's own.
        QString tvWorkspace = "name:couch";
        QString desktopWorkspace = "1";
        // Held together on the controller, these bring the TV back from any
        // app. Not Guide alone: streaming passes Guide to the remote Steam.
        QStringList returnCombo{"select", "start"};
        int returnHoldMs = 1000;
        // The browser for web tiles that do not pick one: "firefox" or "chromium".
        QString webEngine = defaultEngine();
        // Minutes on the home screen without input before Omarchy's
        // screensaver, and after that before the box sleeps; 0 is never.
        int screensaverMinutes = 5;
        int sleepMinutes = 15;
        // Pause what is playing (through MPRIS) when going back to the TV.
        bool pauseOnLeave = true;
        bool showWallpaper = true;
        // How blurred the wallpaper is: none, light, medium, or strong.
        QString wallpaperBlur = "medium";
        // The sounds of Couch's screens: a style of Sounds, or "off".
        QString sounds = "wood";
        // After a resume from sleep, bring the TV's workspace back to the
        // screen (an app opened from Couch stays in front).
        bool wakeToTv = false;
        // The controller's Guide button acts like the held return combo,
        // except while Steam or a Steam game is in front.
        bool guideButton = false;
        // A media remote's keys work inside apps, through Couch's Hyprland file.
        bool remoteKeys = true;
        // What turns speech into text: "voxtype" or "superwhisper", whose
        // cloud is used only when it was picked here.
        QString voiceEngine = "superwhisper";
        bool voiceCloud = false;
        // Couch reads its answers aloud: with which Piper voice (empty for
        // the interface's language), and how fast, in percent.
        bool speakAnswers = true;
        QString speakVoice;
        // Picked at the first run, before speech recognition is set up: it
        // is given to it once, when it is ready.
        QString speechLanguage;
        // Couch's own language, picked at the first run; empty follows Omarchy.
        QString appLanguage;
        int speakSpeed = 100;
        bool conciseAnswers = true;
        // The AI models the user added, and the one that answers (-1: none).
        struct AiModel { QString url, token, model; };
        QList<AiModel> aiModels;
        int aiModel = -1;
        // The model may know what is open and playing; and the SearXNG
        // server it searches the web with.
        bool aiScene = true;
        // The model may ask for a picture of the screen; off until the user
        // knows the model can see pictures.
        bool aiScreen = false;
        QString searchUrl;
        // The whole interface's size, in percent (80-130), and a margin
        // kept clear at every edge for TVs that crop the picture (overscan),
        // in percent of the screen (0-5, half steps).
        int uiScale = 100;
        double overscan = 0;
        // The first-run tour has been seen (or skipped).
        bool tourDone = false;
        // The first-run offer to set up Hyprland and Omarchy's idle lock was answered.
        bool setupAsked = false;
        // Omarchy's idle settings, once zeroed by the first run, put back.
        bool idleGivenBack = false;
        // Apps installed from the + page (desktop file id → package): only
        // these can be uninstalled from Couch.
        QHash<QString, QString> couchPackages;
        // The order the user gave the tiles and Steam's games, by key; what
        // was never moved is not here.
        QStringList order;
        // The release whose notes were last read (or skipped) on the home.
        QString notesSeen;
    };

    static QList<Tile> defaults();
    // A row's keys in the user's order. `natural` is the row as Couch would
    // line it up; what the user never placed goes after all that comes before
    // it there, so a new app lands last, ahead of a Browser left at the end.
    static QStringList arranged(const QStringList &natural, const QStringList &order);
    // Firefox when it is installed (uBlock Origin, Widevine), else Chromium,
    // which Omarchy ships. `paths` replaces PATH, for tests.
    static QString defaultEngine(const QStringList &paths = {});
    enum class ParseResult { Valid, InvalidJson, InvalidTiles };
    static QList<Tile> parse(const QByteArray &json, QString *error = nullptr, ParseResult *result = nullptr);
    static Settings parseSettings(const QByteArray &json);
    static QByteArray serialize(const QList<Tile> &tiles, const Settings &settings);
    static QByteArray serialize(const QList<Tile> &tiles) { return serialize(tiles, Settings()); }
    // Writes tiles and settings over an existing file's JSON, keeping the
    // keys Couch's other parts own there (rows, watching) untouched.
    static QJsonObject ownedConfig(const QByteArray &json);
    static QByteArray patchIcon(const QByteArray &json, const QString &key, const QString &icon, const QString &tint);
    static QByteArray merge(const QByteArray &existing, const QList<Tile> &tiles, const Settings &settings);
    struct Row {
        QString id;
        QString title;
        bool hidden = false;
        // A glyph name from rowIcons(); empty for the default one.
        QString icon;
    };
    // The glyphs a row can wear, by Theme::glyphFor name.
    static QStringList rowIcons() {
        return {"row", "star", "heart", "kids", "film", "tv", "music", "podcast", "gamepad", "trophy",
                "sport", "book", "school", "news", "globe", "compass", "food", "home", "work", "photo"};
    }
    static QStringList builtInRows();
    // The rows Couch fills by itself (open apps, Continue watching, plugged-in
    // drives). A tile never goes in one: it would sit among things it is not.
    static QStringList automaticRows() { return {"running", "watching", "library-films", "library-series", "drives"}; }
    static QList<Row> parseRows(const QJsonArray &array);
    static QJsonArray serializeRows(const QList<Row> &rows);
    static QString resolveRow(const QString &id, const QList<Row> &rows);
    static bool validRowId(const QString &row);

    // Whether a tile can run here: its program, desktop entry, or browser
    // exists (and, for "flatpak run <id>", the Flatpak is installed).
    static bool available(const Tile &tile, const QString &defaultEngine = "firefox",
                          const QStringList &flatpakRoots = {});

    // The program and arguments that start a tile, given the default engine
    // and the Firefox profile Couch keeps for the TV.
    static QStringList commandLine(const Tile &tile, const QString &defaultEngine, const QString &firefoxProfile,
                                   const QString &browserProfile = {});

    // systemd-run's arguments that start a command in a scope of its own,
    // which tells its windows apart and whether it is still running. It is
    // systemd's own, so it works whether or not Omarchy's session uses uwsm.
    // `entry` is the desktop file the command names by id, if it does.
    static QStringList scopeArguments(const QStringList &command, const QString &unit, const QString &entry = {});

    static QString engineFor(const Tile &tile, const QString &defaultEngine);
    static bool validUrl(const QString &url);
    // YouTube's interface for TVs, made for arrows, OK, and Back. It opens
    // only in a browser that says it is a TV, so it has a profile of its own.
    static bool tvPage(const QString &url);
    // YouTube's results for these words, on that page or on the ordinary site.
    static QString youtubeSearch(const QString &words, bool tv);
    static QString tvPageClass() { return "couch-youtube-tv"; }
    // Where a tile goes when its file does not say: streaming and cloud
    // gaming are games.
    static QString guessRow(const Tile &tile);
    // The icon a tile shows. Couch's first Moonlight tile has a line icon;
    // once Moonlight is installed (`moonlightIcon`, its image file) the
    // tile shows the app's own icon, as tiles added from the + screen do.
    static QString shownIcon(const Tile &tile, const QString &moonlightIcon);
    // What a tile's windows may be called (lowercase classes), to find the
    // window a single-instance app raises instead of opening a new one.
    static QStringList windowClassHints(const Tile &tile);
    // How long to wait for a launched tile's window, in milliseconds.
    static int launchWaitMs(const Tile &tile);
    static bool matchesLaunchClass(const QString &windowClass, const QStringList &hints, const QString &steamId);
    static bool matchesWindowClass(const QString &windowClass, const QStringList &hints);
};
