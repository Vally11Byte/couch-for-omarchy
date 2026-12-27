#include "backend.h"
#include "sounds.h"
#include "voice.h"

#include <QNetworkInterface>
#include <QDBusArgument>
#include <QClipboard>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QDateTime>
#include <QGuiApplication>
#include <QWindow>
#include <QCryptographicHash>
#include <QDir>
#include <QHash>
#include <QFile>
#include <QColor>
#include <QFileInfo>
#include <QImage>
#include <QRegularExpression>
#include <QSettings>
#include <QSet>
#include <QLocalSocket>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>
#include <QNetworkReply>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>
#include <QtConcurrentRun>
#include <QFutureWatcher>
#include <QVariantMap>

#include <cmath>
#include <csignal>

#include "apps.h"
#include "omarchysetup.h"
#include "session.h"
#include "speaker.h"
#include "system.h"
#include "terminal.h"
#include "translator.h"
#include "tv/cec.h"
#include "updater.h"
#include "voice.h"

namespace {

const QString presentation = "omarchy-launch-floating-terminal-with-presentation ";
// Omarchy jobs Couch runs in Omarchy's terminal, by the command it runs,
// so their window can be told apart and Couch hears when they end.
QHash<QString, QString> terminalTasks;

QString terminalTask(const QString &command) {
    return command.startsWith(presentation) ? terminalTasks.value(command.mid(presentation.size())) : QString();
}

QString socketPath() {
    // COUCH_RUNTIME_DIR lets a second Couch run beside the user's (the demo
    // recorder does that) without touching Hyprland's sockets, which live
    // under XDG_RUNTIME_DIR too.
    QString runtime = qEnvironmentVariable("COUCH_RUNTIME_DIR", qEnvironmentVariable("XDG_RUNTIME_DIR"));
    if (runtime.isEmpty())
        runtime = QDir::tempPath();
    return runtime + "/couch.sock";
}

QByteArray readConfig(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QByteArray processCgroup(qint64 pid) {
    return pid > 0 ? readConfig(QString("/proc/%1/cgroup").arg(pid)).trimmed() : QByteArray();
}

bool processInUnit(qint64 pid, const QString &unit) {
    return !unit.isEmpty() && processCgroup(pid).split('/').contains(unit.toUtf8());
}

bool descendsFrom(qint64 pid, qint64 ancestor) {
    while (pid > 1 && ancestor > 0) {
        if (pid == ancestor)
            return true;
        const QByteArray stat = readConfig(QString("/proc/%1/stat").arg(pid));
        const auto end = stat.lastIndexOf(')');
        if (end < 0)
            break;
        const qint64 parent = stat.mid(end + 2).split(' ').value(1).toLongLong();
        if (parent == pid)
            break;
        pid = parent;
    }
    return false;
}

QString address(const QString &window) { return "address:" + window; }

QString iconUrl(const QString &icon) {
    if (icon.isEmpty())
        return "qrc:/icons/play.svg";
    if (!icon.contains('/'))
        return "qrc:/icons/" + icon + ".svg";
    if (icon.startsWith("file:") || icon.startsWith("qrc:"))
        return icon;
    return QUrl::fromLocalFile(icon.startsWith("~/") ? QDir::homePath() + icon.mid(1) : icon).toString();
}

// Moonlight's own icon, when it is installed (see Tiles::shownIcon).
QString moonlightIcon() {
    const QString id = "com.moonlight_stream.Moonlight.desktop";
    const QString path = DesktopApps::find(id);
    return path.isEmpty() ? QString() : DesktopApps::iconPath(DesktopApps::read(path, id).icon);
}

} // namespace

Backend::Backend(const QString &configPath, QObject *parent, const QString &dataDirectory)
    : QObject(parent),
      // Couch's own files follow the XDG variables (a demo runs with its
      // own); Omarchy's are read from where Omarchy keeps them.
      m_configPath(configPath.isEmpty()
                       ? qEnvironmentVariable("XDG_CONFIG_HOME", QDir::homePath() + "/.config") + "/couch/tiles.json"
                       : configPath),
      m_dataDirectory(dataDirectory.isEmpty()
                          ? qEnvironmentVariable("XDG_DATA_HOME", QDir::homePath() + "/.local/share") + "/couch"
                          : dataDirectory),
      m_profile(m_dataDirectory + "/firefox"), m_browserProfile(m_dataDirectory + "/firefox-browser"),
      m_tvProfile(m_dataDirectory + "/firefox-tv", nullptr, true) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(120);
    connect(&m_debounce, &QTimer::timeout, this, &Backend::reload);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_debounce, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_debounce, qOverload<>(&QTimer::start));
    connect(&m_profile, &WebProfile::changed, this, &Backend::ublockChanged);

    m_launchTimeout.setSingleShot(true);
    m_launchTimeout.setInterval(25000);
    connect(&m_launchTimeout, &QTimer::timeout, this, [this] {
        const QString name = m_launching;
        setLaunching({});
        emit launchTimedOut(name);
    });
    m_adoptTimer.setSingleShot(true);
    m_adoptTimer.setInterval(2500);
    connect(&m_adoptTimer, &QTimer::timeout, this, [this] { findLaunchingWindow(true); });
    connect(&m_hyprland, &Hyprland::clientsUpdated, this, [this] { findLaunchingWindow(!m_adoptTimer.isActive()); });
    connect(&m_hyprland, &Hyprland::windowOpened, this, [this](const QString &window, const QString &windowClass) {
        if (windowClass == "couch" && m_waitingForMap >= 0) {
            const bool tv = m_waitingForMap == 1;
            m_waitingForMap = -1;
            // The event names the window: no need to ask Hyprland for it,
            // and nothing to leave behind at start, so straight to the TV.
            m_hyprland.setOwnWindow(window);
            if (tv)
                finishShowTv(false);
            else
                showDesktop();
            return;
        }
        if (windowClass == "org.omarchy.screensaver") {
            m_screensavers.insert(window);
            emit screensaverChanged();
            return;
        }

    });
    connect(&m_hyprland, &Hyprland::configReloaded, this, &Backend::configReloaded);
    // The keyboard over an app takes the keys that move on it while it shows;
    // a reload drops bindings made at run time, so they are taken again.
    connect(this, &Backend::keyboardChanged, this, [this] { m_hyprland.takeKeyboardKeys(keyboardShown()); });
    connect(&m_hyprland, &Hyprland::configReloaded, this, [this] {
        if (keyboardShown())
            m_hyprland.takeKeyboardKeys(true);
        if (m_tvApp)
            m_hyprland.takeVolumeKeys(true);
        m_powerKeyTaken = false;
        m_rulesPending = true; // given once the bindings are read again
    });
    connect(&m_hyprland, &Hyprland::keyboardKeyPressed, this, &Backend::keyboardKey);
    connect(&m_hyprland, &Hyprland::monitorAdded, this, [this](const QString &name) {
        if (!m_wakeTv || name != m_wakeMonitor)
            return;
        // Once Hyprland has laid the windows out on it again.
        QTimer::singleShot(1000, this, [this, revision = m_wakeRevision] {
            if (revision == m_wakeRevision)
                restoreTvAfterWake();
        });
    });
    m_powerPresses.setSingleShot(true);
    connect(&m_powerPresses, &QTimer::timeout, this, [this] {
        if (m_powerCounts && m_powerWakes == m_wakes)
            power("suspend");
    });
    connect(&m_hyprland, &Hyprland::tvKeyPressed, this, [this](const QString &key) {
        if (key == "power")
            sleepFromRemote();
        else
            emit tvKey(key);
    });
    connect(&m_hyprland, &Hyprland::windowClosed, this, [this](const QString &window) {
        if (m_screensavers.remove(window)) {
            if (m_screensavers.isEmpty()) {
                m_sleep.stop();
                noteInput();
                emit screensaverChanged();
            }
            return;
        }
        // The app being watched closed: back to the home, not into whatever
        // window Hyprland focuses next. One closed in the background (from
        // its card) just leaves the row.
        const bool inFront = window == m_focusedWindow;
        if (inFront)
            m_focusedWindow.clear();
        if (window == m_keyboardWindow || window == m_mouseWindow)
            emit appInputTargetChanged();
        if (window == m_keyboardWindow)
            hideKeyboard();
        if (window == m_mouseWindow)
            disableMouseMode();
        if (window == m_panelWindow)
            hidePanel();
        const int at = runningIndex(window);
        if (at < 0)
            return;
        if (!m_running.at(at).thumb.isEmpty())
            QFile::remove(m_running.at(at).thumb);
        const QString key = m_running.at(at).key;
        const QString task = key.startsWith("command:") ? terminalTask(key.mid(8)) : QString();
        m_running.removeAt(at);
        emit runningChanged();
        emit tilesChanged();
        if (!task.isEmpty())
            emit terminalTaskClosed(task);
        QString tv = m_settings.tvWorkspace;
        if (tv.startsWith("name:"))
            tv = tv.mid(5);
        const bool tvWorkspace = m_hyprland.activeWorkspace() == tv;
        if (!m_quitting && (inFront || (tvWorkspace && (!task.isEmpty() || m_running.isEmpty()))))
            showTv();
    });
    // The app in front is the one used last; it leads the "In progress" cards.
    connect(&m_hyprland, &Hyprland::windowFocused, this, [this](const QString &window) {
        if (window != m_focusedWindow) {
            m_focusedWindow = window;
            emit appInputTargetChanged();
        }
        if (!m_resumeBrowser.isEmpty() && window == m_resumeBrowser) {
            m_resumeBrowser.clear();
            enableMouseMode(window);
        }
        if (keyboardShown() && window != m_keyboardWindow)
            hideKeyboard();
        if (mouseMode() && window != m_mouseWindow)
            disableMouseMode();
        for (int i = 0; i < m_running.size(); ++i) {
            if (m_running.at(i).address != window)
                continue;
            m_running[i].used = QDateTime::currentMSecsSinceEpoch();
            if (i > 0) {
                m_running.move(i, 0);
                emit runningChanged();
            }
            return;
        }
    });

    // Idle only counts on the home screen: a film playing in an app is
    // nobody's idle time. Omarchy's own screensaver does the showing.
    m_passwordWatch.setInterval(400);
    connect(&m_passwordWatch, &QTimer::timeout, this, &Backend::watchPassword);
    m_idle.setSingleShot(true);
    connect(&m_idle, &QTimer::timeout, this, [this] {
        // Omarchy's stay-awake (the coffee cup) holds Couch's screensaver too.
        const bool stayAwake = QFileInfo::exists(QDir::homePath() + "/.local/state/omarchy/indicators/stay-awake");
        if (!QGuiApplication::focusWindow() || !m_launching.isEmpty() || stayAwake) {
            noteInput();
            return;
        }
        // Couch's own setting decides on the TV, so it overrides Omarchy's
        // desktop toggle; "Never" in Couch's settings turns it off.
        QProcess::startDetached("omarchy-launch-screensaver", {"force"});
        if (m_settings.sleepMinutes > 0)
            m_sleep.start(m_settings.sleepMinutes * 60000);
    });
    m_sleep.setSingleShot(true);
    connect(&m_sleep, &QTimer::timeout, this, [this] {
        if (screensaver())
            power("suspend");
    });

    // The panel names its app by place in the list, which moves.
    connect(this, &Backend::runningChanged, this, &Backend::panelChanged);
    connect(this, &Backend::runningChanged, this, &Backend::saveRunning);
    connect(this, &Backend::terminalTaskClosed, this, &Backend::packageTaskClosed);
    connect(&m_jobs, &Jobs::finished, this, [this](const QString &task, const QString &name, bool success, bool cancelled) {
        // A package says for itself whether it is there.
        if (task.startsWith("couch-uninstall")) {
            // Its browsers go too when their profiles are being deleted.
            if (success)
                quit(task.endsWith(":data"));
            else if (!cancelled)
                emit operationFailed(tr("%1 was not uninstalled").arg("Couch"));
            return;
        }
        if (!success && !cancelled && !task.startsWith("package-"))
            emit operationFailed(tr("%1 did not finish: check the connection and try again").arg(name));
        emit terminalTaskClosed(task);
    });
    auto restored = std::make_shared<bool>(false);
    connect(&m_hyprland, &Hyprland::clientsUpdated, this, [this, restored] {
        if (!std::exchange(*restored, true))
            restoreRunning();
    });
    connect(&m_hyprland, &Hyprland::workspaceChanged, this, [this](const QString &) {
        rememberWorkspace();
        holdIdle();
        if (m_wakeTv)
            ++m_wakeRevision;
    });
    // The close shortcut is the user's; read again when Hyprland reloads.
    auto readCloseShortcut = [this] {
        const QString shortcut = m_hyprland.closeShortcut();
        if (shortcut != m_closeShortcut) {
            m_closeShortcut = shortcut;
            emit closeShortcutChanged();
        }
    };
    readCloseShortcut();
    connect(&m_hyprland, &Hyprland::bindingsUpdated, this, readCloseShortcut);
    connect(&m_hyprland, &Hyprland::bindingsUpdated, this, &Backend::checkRemoteKey);
    QTimer::singleShot(0, this, &Backend::checkRemoteKey);
    QTimer::singleShot(0, this, &Backend::takeBackHyprlandFiles);
    // The window rule goes before Couch's window opens, so it opens in place;
    // the remote's keys follow once Hyprland's bindings say which are free.
    m_hyprland.giveRules(Session::program(), {});

    reload();
    // The Steam library can take a moment on a big disk; read it once the
    // window is up rather than before.
    auto *steamPoll = new QTimer(this);
    steamPoll->setInterval(10000);
    connect(steamPoll, &QTimer::timeout, this, [this] {
        if (QGuiApplication::focusWindow() && m_focusedWindow == m_hyprland.ownWindow())
            reloadGames();
    });
    steamPoll->start();
    QTimer::singleShot(300, this, &Backend::reloadGames);
    noteInput();
    giveIdleBack();
    QTimer::singleShot(0, this, &Backend::holdIdle);
}

void Backend::noteInput() {
    if (m_settings.screensaverMinutes > 0 && !m_tvApp)
        m_idle.start(m_settings.screensaverMinutes * 60000);
    else
        m_idle.stop();
}

void Backend::setTvApp(bool shown) {
    if (shown != m_tvApp) {
        m_tvApp = shown;
        m_hyprland.takeVolumeKeys(shown);
    }
    if (shown)
        m_sleep.stop();
    noteInput();
}

bool Backend::wake() {
    if (m_screensavers.isEmpty())
        return false;
    for (const auto &window : m_screensavers)
        m_hyprland.dispatch(QString(R"(hl.dsp.window.close({ window = "%1" }))").arg(address(window)));
    m_sleep.stop();
    noteInput();
    return true;
}

void Backend::setScreensaverMinutes(int minutes) {
    m_settings.screensaverMinutes = qBound(0, minutes, 240);
    noteInput();
    save();
}

void Backend::setSleepMinutes(int minutes) {
    m_settings.sleepMinutes = qBound(0, minutes, 1440);
    save();
}

void Backend::reloadGames() {
    if (m_gameScanPending)
        return;
    m_gameScanPending = true;
    auto *scan = new QFutureWatcher<QList<SteamGame>>(this);
    connect(scan, &QFutureWatcherBase::finished, this, [this, scan] {
        m_gameScanPending = false;
        QVariantList games;
        for (const auto &game : scan->result())
            games << QVariantMap{{"id", game.id}, {"name", game.name},
                                 {"art", game.art.isEmpty() ? QString() : QUrl::fromLocalFile(game.art).toString()}};
        scan->deleteLater();
        if (games != m_games) {
            m_games = games;
            emit gamesChanged();
        }
    });
    scan->setFuture(QtConcurrent::run([] {
        return QStandardPaths::findExecutable("steam").isEmpty() ? QList<SteamGame>() : SteamLibrary::games();
    }));
}

bool Backend::playGame(const QString &id) {
    static const QRegularExpression digits("^[0-9]+$");
    if (!digits.match(id).hasMatch())
        return false;
    if (QStandardPaths::findExecutable("steam").isEmpty()) {
        emit operationFailed(tr("Steam is not installed"));
        reloadGames();
        return false;
    }
    QString name = id;
    for (const auto &game : m_games)
        if (game.toMap().value("id") == id)
            name = game.toMap().value("name").toString();
    Tile tile;
    tile.name = name;
    tile.command = "steam steam://rungameid/" + id;
    // Games pick their own full screen; forcing it fights their launchers.
    tile.fullscreen = false;
    if (!launch(tile))
        return false;
    for (const auto &game : m_games)
        if (game.toMap().value("id") == id && !m_launching.isEmpty())
            m_launchingArt = game.toMap().value("art").toString();
    return true;
}

void Backend::reload() {
    const auto paths = m_watcher.files() + m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);
    // Made now if missing, so the first file written into it (by the rows
    // or provider editors, or by hand) is seen.
    const QString directory = QFileInfo(m_configPath).absolutePath();
    if (QDir().mkpath(directory))
        m_watcher.addPath(directory);

    m_configError.clear();
    QFile file(m_configPath);
    if (file.open(QIODevice::ReadOnly)) {
        m_watcher.addPath(m_configPath);
        const QByteArray json = file.readAll();
        m_configRevision = json;
        Tiles::ParseResult result;
        const QList<Tile> tiles = Tiles::parse(json, nullptr, &result);
        if (result != Tiles::ParseResult::Valid) {
            // Keep what is on screen rather than going blank on a typo.
            m_configError = result == Tiles::ParseResult::InvalidJson ? tr("Invalid JSON in the Couch configuration")
                                                                      : tr("Invalid tile list in the Couch configuration");
            if (!m_loadedConfig)
                m_tiles = Tiles::defaults();
        } else {
            m_tiles = tiles;
            m_settings = Tiles::parseSettings(json);
            m_loadedConfig = true;
        }
    } else {
        m_configRevision.clear();
        m_tiles = Tiles::defaults();
        m_settings = {};
    }
    // A web tile added while offline, or whose icon could not be found
    // then, still shows the globe: look once more each time Couch starts.
    for (const auto &tile : std::as_const(m_tiles)) {
        if (tile.url.isEmpty() || tile.icon != "globe" || m_iconRetried.contains(tile.key()))
            continue;
        m_iconRetried.insert(tile.key());
        QString slug;
        for (const auto &service : DesktopApps::webCatalog())
            if (QUrl(service.url).host() == QUrl(tile.url).host())
                slug = service.iconSlug;
        fetchIcon(tile.key(), DesktopApps::webIconSources(tile.url, slug));
    }
    // A new screensaver time counts from now.
    noteInput();
    emit tilesChanged();
}

// Check again immediately before replacement in case an editor saved while
// Couch was preparing the new contents.
bool Backend::writeConfig(const QByteArray &expected, const QByteArray &updated, bool reportConflict) {
    QDir().mkpath(QFileInfo(m_configPath).absolutePath());
    QSaveFile file(m_configPath);
    if (!file.open(QIODevice::WriteOnly)
        || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        || file.write(updated) != updated.size()) {
        emit operationFailed(tr("Could not save Couch settings"));
        return false;
    }
    if (readConfig(m_configPath) != expected) {
        if (reportConflict)
            emit operationFailed(tr("Couch settings changed on disk. Try again."));
        return false;
    }
    if (!file.commit()) {
        emit operationFailed(tr("Could not save Couch settings"));
        return false;
    }
    return true;
}

bool Backend::save() {
    const QByteArray existing = readConfig(m_configPath);
    if (Tiles::ownedConfig(existing) != Tiles::ownedConfig(m_configRevision)) {
        m_tiles = Tiles::parse(m_configRevision);
        m_settings = Tiles::parseSettings(m_configRevision);
        reload();
        emit operationFailed(tr("Couch settings changed on disk. Try again."));
        return false;
    }
    const QByteArray updated = Tiles::merge(existing, m_tiles, m_settings);
    if (!writeConfig(existing, updated, true)) {
        m_tiles = m_configRevision.isEmpty() ? Tiles::defaults() : Tiles::parse(m_configRevision);
        m_settings = Tiles::parseSettings(m_configRevision);
        reload();
        return false;
    }
    m_configRevision = updated;
    m_configError.clear();
    emit tilesChanged();
    return true;
}

QString Backend::windowFor(const QString &key) const {
    for (const auto &app : m_running)
        if (app.key == key)
            return app.address;
    return {};
}

QVariantList Backend::running() const {
    QVariantList list;
    for (const auto &app : m_running) {
        // The thumbnail's file is rewritten in place, so its URL carries the
        // time it was taken to get past the image cache.
        const QString thumb = app.thumb.isEmpty() || !QFileInfo::exists(app.thumb) ? QString()
            : QUrl::fromLocalFile(app.thumb).toString() + "?" + QString::number(QFileInfo(app.thumb).lastModified().toMSecsSinceEpoch());
        list << QVariantMap{{"key", app.key}, {"name", app.name}, {"icon", app.icon}, {"color", app.color},
                            {"art", app.art}, {"thumb", thumb}, {"opened", app.opened}};
    }
    return list;
}

void Backend::resume(int index) {
    if (index < 0 || index >= m_running.size())
        return;
    emit somethingOpened();
    cancelReturn();
    const auto &app = m_running.at(index);
    const QString window = app.address;
    m_resumeBrowser = app.key == "browser:browser" ? window : QString();
    if (!m_resumeBrowser.isEmpty() && window == m_focusedWindow) {
        m_resumeBrowser.clear();
        enableMouseMode(window);
    }
    m_hyprland.dispatch(QString(R"(hl.dsp.focus({ window = "%1" }))").arg(address(window)));
}

void Backend::closeRunning(int index) {
    if (index < 0 || index >= m_running.size())
        return;
    closeWindow(m_running.at(index).address);
}

void Backend::closeWindow(const QString &window) {
    m_hyprland.dispatch(QString(R"(hl.dsp.window.close({ window = "%1" }))").arg(address(window)));
}

// Makes a window the app Couch just started: tracked for "In progress",
// and shown the way its tile asks. `existing` is a window the app already
// had before (a single-instance app raises it instead of opening one), so
// it is first brought to the TV's workspace.
void Backend::findLaunchingWindow(bool allowExisting) {
    if (m_launching.isEmpty())
        return;
    static const QRegularExpression steam(R"(^steam steam://rungameid/([0-9]+)$)");
    const QString steamId = steam.match(m_launchingTile.command).captured(1);
    const QString own = m_hyprland.ownWindow();
    QString existing;
    for (const auto &[window, cls] : m_hyprland.clients()) {
        // Steam's own window is never a game, but it is Steam's tile's.
        if (window.isEmpty() || window == own || cls == "couch" || (cls == "steam" && !steamId.isEmpty())
            || runningIndex(window) >= 0)
            continue;
        const bool wasOpen = m_prelaunchWindows.contains(window);
        const auto pid = m_hyprland.windowPid(window);
        const bool sameUnit = processInUnit(pid, m_launchUnit) || descendsFrom(pid, m_launcherPid);
        const bool classMatch = Tiles::matchesLaunchClass(cls, m_launchingHints, steamId);
        // A Firefox already open with this profile makes the new window
        // itself, so it is not a child of what was just started.
        const bool sameProfile = !wasOpen && !m_launchProfile.isEmpty() && pid > 0
            && readConfig(QString("/proc/%1/cmdline").arg(pid)).split('\0').contains(QFile::encodeName(m_launchProfile));
        // A game in gamescope has gamescope's window class; Steam tells
        // which game it is in the environment it starts it with.
        bool steamProcess = false;
        if (!steamId.isEmpty() && pid > 0) {
            const auto environment = readConfig(QString("/proc/%1/environ").arg(pid)).split('\0');
            steamProcess = environment.contains("SteamAppId=" + steamId.toUtf8())
                || environment.contains("SteamGameId=" + steamId.toUtf8());
        }
        bool sameFlatpak = false;
        if (!wasOpen && !m_launchFlatpak.isEmpty() && pid > 0) {
            // Flatpak can move the sandbox to its own scope. Its manifest
            // identifies it independently of the window class.
            const QString path = QString("/proc/%1/root/.flatpak-info").arg(pid);
            if (QFileInfo::exists(path)) {
                QSettings info(path, QSettings::IniFormat);
                sameFlatpak = info.value("Application/name").toString() == m_launchFlatpak;
            }
        }
        if (!wasOpen && (steamId.isEmpty() ? sameUnit || sameFlatpak || sameProfile || classMatch : steamProcess || classMatch)) {
            adoptWindow(window, false);
            return;
        }
        // The game already running: Steam does not open it again, so the
        // tile goes back to it.
        if (wasOpen && (classMatch || steamProcess))
            existing = window;
    }
    if (allowExisting && !existing.isEmpty() && m_launchingTile.kind() != "terminal"
        && terminalTask(m_launchingTile.command).isEmpty())
        adoptWindow(existing, true);
}


void Backend::adoptWindow(const QString &window, bool existing) {
    m_adoptTimer.stop();
    QString tv = m_settings.tvWorkspace;
    if (tv.startsWith("name:"))
        tv = tv.mid(5);
    if (existing || m_hyprland.windowWorkspace(window) != tv) {
        m_hyprland.dispatch(QString(R"(hl.dsp.window.move({ workspace = "%1", window = "%2" }))")
                                .arg(m_settings.tvWorkspace, address(window)));
        m_hyprland.dispatch(QString(R"(hl.dsp.focus({ window = "%1" }))").arg(address(window)));
    }
    Running app;
    app.address = window;
    app.key = m_launchingKey;
    app.name = m_launchingTile.name;
    app.icon = iconUrl(Tiles::shownIcon(m_launchingTile, moonlightIcon()));
    app.color = m_launchingTile.color;
    app.art = m_launchingArt;
    app.used = QDateTime::currentMSecsSinceEpoch();
    app.opened = app.used;
    m_running.prepend(app);
    emit runningChanged();
    if (app.key.startsWith("command:") && !terminalTask(app.key.mid(8)).isEmpty())
        m_passwordWatch.start();
    if (m_launchMode == "covered") {
        // The whole screen for the window, but the app is not told it is
        // full screen: a browser keeps its address bar and tabs, which
        // its own full screen would hide.
        m_hyprland.dispatch(
            QString(R"(hl.dsp.window.fullscreen_state({ internal = 2, client = 0, window = "%1" }))")
                .arg(address(window)));
    } else if (!m_launchMode.isEmpty()) {
        m_hyprland.dispatch(
            QString(R"(hl.dsp.window.fullscreen({ mode = "%1", action = "set", window = "%2" }))")
                .arg(m_launchMode, address(window)));
    }
    if (m_launchingTile.kind() == "browser") {
        if (window == m_focusedWindow)
            enableMouseMode(window);
        else
            m_resumeBrowser = window;
    }
    setLaunching({});
    emit tilesChanged();
}

void Backend::quit(bool closeApps) {
    m_quitting = true;
    if (closeApps)
        for (const auto &app : std::as_const(m_running))
            m_hyprland.dispatch(QString(R"(hl.dsp.window.close({ window = "%1" }))").arg(address(app.address)));
    // Nothing left to pick up: an app that ignores the close stays a plain
    // desktop window, as any app would.
    QFile::remove(runningFile());
    leaveWorkspace();
    if (m_tvApp)
        m_hyprland.takeVolumeKeys(false);
    takePowerKey(false);
    m_hyprland.takeBackRules();
    // Off the screen at once: the window would otherwise stay up, still,
    // until Hyprland has answered and Couch has wound down, which reads
    // as the box freezing.
    for (QWindow *window : QGuiApplication::topLevelWindows())
        window->hide();
    m_hyprland.afterDispatch([] { QTimer::singleShot(0, qApp, &QCoreApplication::quit); });
    QTimer::singleShot(2000, qApp, &QCoreApplication::quit);
}

QString Backend::runningFile() const {
    const QString runtime = qEnvironmentVariable("COUCH_RUNTIME_DIR", qEnvironmentVariable("XDG_RUNTIME_DIR"));
    return runtime.isEmpty() ? QString() : runtime + "/couch-running.json";
}

void Backend::saveRunning() {
    if (m_quitting || runningFile().isEmpty())
        return;
    QJsonArray list;
    for (const auto &app : std::as_const(m_running))
        list << QJsonObject{{"address", app.address}, {"key", app.key}, {"name", app.name}, {"icon", app.icon},
                            {"color", app.color}, {"art", app.art}, {"thumb", app.thumb}, {"used", app.used},
                            {"opened", app.opened}};
    QSaveFile file(runningFile());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(list).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void Backend::restoreRunning() {
    QFile file(runningFile());
    if (runningFile().isEmpty() || !file.open(QIODevice::ReadOnly))
        return;
    // Only windows still open now; addresses are never reused while
    // Hyprland runs, so a match is the same window.
    QSet<QString> open;
    for (const auto &client : m_hyprland.clients())
        open.insert(client.first);
    for (const auto &value : QJsonDocument::fromJson(file.readAll()).array()) {
        const QJsonObject object = value.toObject();
        Running app;
        app.address = object.value("address").toString();
        if (!open.contains(app.address) || runningIndex(app.address) >= 0)
            continue;
        app.key = object.value("key").toString();
        app.name = object.value("name").toString();
        app.icon = object.value("icon").toString();
        app.color = object.value("color").toString();
        app.art = object.value("art").toString();
        app.used = object.value("used").toInteger();
        app.opened = object.value("opened").toInteger(app.used);
        const QString thumb = object.value("thumb").toString();
        if (QFileInfo(thumb).isFile())
            app.thumb = thumb;
        m_running << app;
    }
    if (!m_running.isEmpty())
        emit runningChanged();
}

int Backend::runningIndex(const QString &window) const {
    for (int i = 0; i < m_running.size(); ++i)
        if (m_running.at(i).address == window)
            return i;
    return -1;
}

void Backend::forceCloseRunning(int index) {
    if (index >= 0 && index < m_running.size())
        forceClose(m_running.at(index).address);
}

void Backend::forceCloseApp(int index) {
    if (index >= 0 && index < m_tiles.size())
        forceClose(windowFor(m_tiles.at(index).key()));
}

// The window's own process, not its systemd scope: a Steam game shares
// Steam's, and ending Steam with it would be a surprise.
void Backend::forceClose(const QString &window) {
    if (window.isEmpty())
        return;
    const qint64 pid = m_hyprland.windowPid(window);
    if (pid <= 1 || pid == QCoreApplication::applicationPid())
        return;
    ::kill(pid_t(pid), SIGTERM);
    QTimer::singleShot(3000, this, [this, window, pid] {
        // Still open and still the same process: it ignored the request.
        if (runningIndex(window) >= 0 && m_hyprland.windowPid(window) == pid)
            ::kill(pid_t(pid), SIGKILL);
    });
}

int Backend::panelIndex() const {
    return m_panelShown ? runningIndex(m_panelWindow) : -1;
}

QString Backend::appInputTarget() const {
    if (m_panelShown)
        return m_panelWindow;
    QString window;
    QRect geometry;
    if (m_hyprland.activeWindow(&window, &geometry) && window != m_hyprland.ownWindow())
        return window;
    return {};
}

QString Backend::lanPrefix() const {
    for (const auto &interface : QNetworkInterface::allInterfaces()) {
        // Not the bridges of containers and virtual machines.
        static const QRegularExpression real("^(en|eth|wl)");
        if (!interface.flags().testFlag(QNetworkInterface::IsRunning) || !real.match(interface.name()).hasMatch())
            continue;
        for (const auto &entry : interface.addressEntries())
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol && !entry.ip().isLinkLocal())
                return entry.ip().toString().section('.', 0, 2) + '.';
    }
    return "192.168.1.";
}

void Backend::showKeyboard() {
    const QString window = appInputTarget();
    if (window.isEmpty())
        return;
    hidePanel();
    if (m_keyboardWindow != window) {
        m_keyboardWindow = window;
        emit keyboardChanged();
    }
}

void Backend::hideKeyboard() {
    if (!keyboardShown())
        return;
    m_keyboardWindow.clear();
    emit keyboardChanged();
}

void Backend::toggleMouseMode() {
    const QString window = appInputTarget();
    hidePanel();
    if (mouseMode())
        disableMouseMode();
    else
        enableMouseMode(window);
}

void Backend::enableMouseMode(const QString &window) {
    if (window.isEmpty() || window == m_mouseWindow)
        return;
    disableMouseMode();
    if (!m_pointer.open()) {
        emit pointerUnavailable();
        return;
    }
    m_mouseWindow = window;
    emit mouseModeChanged();
}

void Backend::checkPointer() {
    if (mouseMode() && !m_pointer.isOpen()) {
        disableMouseMode();
        emit pointerUnavailable();
    }
}

void Backend::disableMouseMode() {
    if (!mouseMode())
        return;
    m_mouseWindow.clear();
    m_pointer.releaseButtons();
    emit mouseModeChanged();
}

void Backend::returnFromApp() {
    if (keyboardShown()) {
        hideKeyboard();
        return;
    }
    if (m_panelShown) {
        panelHome();
        return;
    }
    QString window;
    QRect geometry;
    if (m_hyprland.activeWindow(&window, &geometry) && runningIndex(window) >= 0) {
        m_panelWindow = window;
        m_panelStartPage.clear();
        m_panelShown = true;
        emit panelChanged();
        return;
    }
    showTv();
}

// The help, where the user is: over an app, the panel opens on its Help
// page so the app stays on screen; on the TV, the home's help on Voice.
void Backend::showHelp() {
    QString window;
    QRect geometry;
    if (m_hyprland.activeWindow(&window, &geometry) && runningIndex(window) >= 0) {
        m_panelWindow = window;
        m_panelStartPage = "help";
        m_panelShown = true;
        emit panelChanged();
        return;
    }
    showTv();
    emit helpRequested("voice");
}

void Backend::hidePanel() {
    if (!m_panelShown)
        return;
    m_panelShown = false;
    emit panelChanged();
    // The app behind gets its keyboard back.
    if (runningIndex(m_panelWindow) >= 0)
        m_hyprland.dispatch(QString(R"(hl.dsp.focus({ window = "%1" }))").arg(address(m_panelWindow)));
    m_panelWindow.clear();
}

void Backend::panelHome() {
    m_panelShown = false;
    m_panelWindow.clear();
    emit panelChanged();
    // The card's picture is taken of the app, so the panel goes first.
    QTimer::singleShot(80, this, &Backend::showTv);
}

bool Backend::onOmarchy() {
    return !QStandardPaths::findExecutable("omarchy-launch-webapp").isEmpty()
        && !qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE").isEmpty();
}

void Backend::setWallpaperBlur(const QString &blur) {
    static const QStringList blurs{"none", "light", "medium", "strong"};
    if (!blurs.contains(blur) || blur == m_settings.wallpaperBlur)
        return;
    m_settings.wallpaperBlur = blur;
    save();
}

void Backend::setSounds(const QString &style) {
    if (!Sounds::styles().contains(style) || style == m_settings.sounds)
        return;
    m_settings.sounds = style;
    save();
}

void Backend::setShowWallpaper(bool on) {
    if (on == m_settings.showWallpaper)
        return;
    m_settings.showWallpaper = on;
    save();
}

void Backend::setWakeToTv(bool on) {
    if (on == m_settings.wakeToTv)
        return;
    m_settings.wakeToTv = on;
    save();
}

void Backend::setGuideButton(bool on) {
    if (on == m_settings.guideButton)
        return;
    m_settings.guideButton = on;
    save();
}

void Backend::setVoiceEngine(const QString &engine) {
    if (engine == m_settings.voiceEngine)
        return;
    m_settings.voiceEngine = engine;
    save();
}

void Backend::setVoiceCloud(bool on) {
    if (on == m_settings.voiceCloud)
        return;
    m_settings.voiceCloud = on;
    save();
}

void Backend::setSpeakAnswers(bool on) {
    if (on == m_settings.speakAnswers)
        return;
    m_settings.speakAnswers = on;
    save();
}

void Backend::setSpeakVoice(const QString &voice) {
    if (voice == m_settings.speakVoice)
        return;
    m_settings.speakVoice = voice;
    save();
}

void Backend::setSpeakSpeed(int percent) {
    if (percent == m_settings.speakSpeed)
        return;
    m_settings.speakSpeed = percent;
    save();
}

void Backend::setConciseAnswers(bool on) {
    if (on == m_settings.conciseAnswers)
        return;
    m_settings.conciseAnswers = on;
    save();
}

QVariantList Backend::aiModels() const {
    QVariantList list;
    for (const auto &model : m_settings.aiModels)
        list << QVariantMap{{"name", model.model}, {"host", QUrl(model.url).host()}};
    return list;
}

void Backend::setAiModel(int index) {
    index = qBound(-1, index, int(m_settings.aiModels.size()) - 1);
    if (index == m_settings.aiModel)
        return;
    m_settings.aiModel = index;
    save();
}

void Backend::setAppLanguage(const QString &language) {
    if (language == m_settings.appLanguage)
        return;
    m_settings.appLanguage = language;
    save();
}

void Backend::setSpeechLanguage(const QString &language) {
    if (language == m_settings.speechLanguage)
        return;
    m_settings.speechLanguage = language;
    save();
}

void Backend::setAiScreen(bool on) {
    if (on == m_settings.aiScreen)
        return;
    m_settings.aiScreen = on;
    save();
}

void Backend::captureScreen(std::function<void(QByteArray)> done) {
    QString window;
    QRect geometry;
    QStringList arguments{"-t", "jpeg", "-q", "80"};
    if (m_hyprland.activeWindow(&window, &geometry) && geometry.width() > 0) {
        // About 1280 wide: enough to read a face or a title, few tokens.
        arguments << "-g" << QString("%1,%2 %3x%4").arg(geometry.x()).arg(geometry.y()).arg(geometry.width()).arg(geometry.height())
                  << "-s" << QString::number(qMin(1.0, 1280.0 / geometry.width()), 'f', 3);
    } else {
        arguments << "-s" << "0.5";
    }
    arguments << "-";
    auto *grim = new QProcess(this);
    auto once = std::make_shared<bool>(false);
    auto finish = [grim, once, done](const QByteArray &jpeg) {
        if (*once)
            return;
        *once = true;
        grim->deleteLater();
        done(jpeg);
    };
    connect(grim, &QProcess::finished, this, [grim, finish](int code, QProcess::ExitStatus status) {
        finish(code == 0 && status == QProcess::NormalExit ? grim->readAllStandardOutput() : QByteArray());
    });
    connect(grim, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish({});
    });
    QTimer::singleShot(5000, grim, [grim, finish] {
        grim->kill();
        finish({});
    });
    grim->start("grim", arguments);
}

void Backend::setAiScene(bool on) {
    if (on == m_settings.aiScene)
        return;
    m_settings.aiScene = on;
    save();
}

void Backend::setSearchUrl(const QString &url) {
    if (url == m_settings.searchUrl)
        return;
    m_settings.searchUrl = url;
    save();
}

void Backend::scene(std::function<void(const Assistant::Scene &)> done) {
    auto scene = std::make_shared<Assistant::Scene>();
    if (const int front = runningIndex(m_focusedWindow); front >= 0)
        scene->front = m_running.at(front).name;
    if (!m_focusedWindow.isEmpty() && m_focusedWindow != m_hyprland.ownWindow()) {
        scene->title = m_hyprland.windowTitle(m_focusedWindow);
        if (scene->front.isEmpty())
            scene->front = m_hyprland.windowClass(m_focusedWindow);
    }
    for (const auto &app : std::as_const(m_running))
        scene->open << app.name;

    // What the players say is on, asked all at once.
    const auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        done(*scene);
        return;
    }
    const QString daemon = "org.freedesktop.DBus";
    const auto list = QDBusMessage::createMethodCall(daemon, "/org/freedesktop/DBus", daemon, "ListNames");
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(list, 800), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, bus, scene, done] {
        const QDBusPendingReply<QStringList> reply = *watcher;
        watcher->deleteLater();
        QStringList services = reply.isValid() ? reply.value() : QStringList();
        services.removeIf([](const QString &service) { return !service.startsWith("org.mpris.MediaPlayer2."); });
        if (services.isEmpty()) {
            done(*scene);
            return;
        }
        auto pending = std::make_shared<int>(services.size());
        for (const auto &service : std::as_const(services)) {
            auto ask = QDBusMessage::createMethodCall(service, "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "GetAll");
            ask << QString("org.mpris.MediaPlayer2.Player");
            auto *player = new QDBusPendingCallWatcher(bus.asyncCall(ask, 800), this);
            connect(player, &QDBusPendingCallWatcher::finished, this, [player, service, scene, pending, done] {
                const QDBusPendingReply<QVariantMap> reply = *player;
                player->deleteLater();
                if (reply.isValid()) {
                    const auto properties = reply.value();
                    const auto metadata = qdbus_cast<QVariantMap>(properties.value("Metadata"));
                    const QString line = Assistant::playing(properties.value("PlaybackStatus").toString(), metadata.value("xesam:title").toString(),
                                                 metadata.value("xesam:artist").toStringList(), metadata.value("xesam:album").toString(),
                                                 service.section('.', 3, 3));
                    if (!line.isEmpty())
                        properties.value("PlaybackStatus").toString() == "Playing" ? scene->playing.prepend(line) : scene->playing.append(line);
                }
                if (--*pending == 0)
                    done(*scene);
            });
        }
    });
}

void Backend::addAiModel(const QString &url, const QString &token, const QString &model) {
    if (url.isEmpty() || model.isEmpty())
        return;
    // The same model again is a new token for it.
    for (qsizetype i = 0; i < m_settings.aiModels.size(); ++i) {
        auto &known = m_settings.aiModels[i];
        if (known.url == url && known.model == model) {
            known.token = token;
            m_settings.aiModel = int(i);
            save();
            return;
        }
    }
    m_settings.aiModels.append({url, token, model});
    m_settings.aiModel = int(m_settings.aiModels.size()) - 1;
    save();
}

void Backend::removeAiModel(int index) {
    if (index < 0 || index >= m_settings.aiModels.size())
        return;
    m_settings.aiModels.removeAt(index);
    // Removing the one in use turns the assistant off: which of the others
    // hears what is said is the user's to pick.
    if (m_settings.aiModel == index)
        m_settings.aiModel = -1;
    else if (m_settings.aiModel > index)
        --m_settings.aiModel;
    save();
}

QString Backend::clipboardText() const {
    return QGuiApplication::clipboard()->text().trimmed();
}

void Backend::editText(const QString &path, const QString &name) {
    if (path.isEmpty() || path.contains('\''))
        return;
    Tile editor;
    editor.name = name;
    editor.icon = "file";
    editor.command = "omarchy-launch-editor '" + path + "'";
    launch(editor);
}

bool Backend::tvPageInFront() const {
    return runningIndex(m_focusedWindow) >= 0 && m_hyprland.windowClass(m_focusedWindow) == Tiles::tvPageClass();
}

void Backend::closeOnceBehind(const QStringList &windows, int tries) {
    QTimer::singleShot(500, this, [this, windows, tries] {
        // Closing the one in front would go back to the home.
        const bool replaced = runningIndex(m_focusedWindow) >= 0 && !windows.contains(m_focusedWindow);
        if (replaced) {
            for (const auto &window : windows)
                closeWindow(window);
        } else if (tries > 0) {
            closeOnceBehind(windows, tries - 1);
        }
    });
}

void Backend::setUiScale(int percent) {
    percent = qBound(80, percent, 130);
    if (percent == m_settings.uiScale)
        return;
    m_settings.uiScale = percent;
    save();
}

void Backend::setOverscan(double percent) {
    percent = qBound(0.0, std::round(percent * 2) / 2, 5.0);
    if (qFuzzyCompare(percent + 1, m_settings.overscan + 1))
        return;
    m_settings.overscan = percent;
    save();
}

void Backend::setTourDone(bool done) {
    if (done == m_settings.tourDone)
        return;
    m_settings.tourDone = done;
    save();
}

void Backend::setNotesSeen(const QString &version) {
    if (version == m_settings.notesSeen)
        return;
    m_settings.notesSeen = version;
    save();
}

bool Backend::guideForCouch() const {
    if (!m_settings.guideButton)
        return false;
    return !Hyprland::guideBelongsToApp(m_hyprland.windowClass(m_focusedWindow));
}

namespace {

// The installed `couch` when there is one, else this very build.
QString couchProgram() {
    return Session::program();
}

QString configDirectory() {
    return qEnvironmentVariable("XDG_CONFIG_HOME", QDir::homePath() + "/.config");
}

QByteArray readFile(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool writeFile(const QString &path, const QByteArray &data) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}


} // namespace

bool Backend::setupNeeded() const {
    return !m_settings.setupAsked;
}

void Backend::finishSetup(bool hyprland) {
    // The window rule only places windows as they open: this one moves to
    // the TV's workspace now.
    if (hyprland) {
        const QString window = m_hyprland.ownWindow();
        if (!window.isEmpty()) {
            m_hyprland.dispatch(QString(R"(hl.dsp.window.move({ workspace = "%1", window = "%2" }))")
                                    .arg(m_settings.tvWorkspace, address(window)));
            reclaimFullscreen();
        }
    }
    m_settings.setupAsked = true;
    save();
    emit setupChanged();
}

// Couch's first run once set Omarchy's idle lock and screensaver to 0 for
// good, so a desktop with Couch closed never locked. Put back once: Couch
// now holds idle off only while it is on screen (holdIdle).
void Backend::giveIdleBack() {
    if (m_settings.idleGivenBack)
        return;
    m_settings.idleGivenBack = true;
    save();
    if (!m_settings.setupAsked)
        return;
    const QString path = configDirectory() + "/omarchy/shell.json";
    const QByteArray settings = OmarchySetup::withIdleBack(readFile(path));
    if (!settings.isEmpty() && writeFile(path, settings))
        QProcess::startDetached("omarchy-shell", {"shell", "reloadConfig"});
}

// Omarchy's idle timer sees only the keyboard and the mouse: on the TV it
// would start the screensaver, or lock, under a controller in use or a film.
// While Couch's workspace is on screen, Couch asks it to wait, the way a
// video player does, and keeps time itself; anywhere else Omarchy's own
// settings apply. The shell drops the request if Couch quits or crashes.
void Backend::holdIdle() {
    QString tv = m_settings.tvWorkspace;
    if (tv.startsWith("name:"))
        tv = tv.mid(5);
    const bool hold = m_hyprland.running() && m_hyprland.activeWorkspace() == tv;
    if (hold == m_holdingIdle)
        return;
    m_holdingIdle = hold;
    auto call = [](const QString &method, const QVariantList &arguments) {
        QDBusMessage message = QDBusMessage::createMethodCall("org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver",
                                                              "org.freedesktop.ScreenSaver", method);
        message.setArguments(arguments);
        return QDBusConnection::sessionBus().asyncCall(message);
    };
    if (!hold) {
        if (m_idleCookie)
            call("UnInhibit", {m_idleCookie});
        m_idleCookie = 0;
        return;
    }
    auto *watcher = new QDBusPendingCallWatcher(call("Inhibit", {QString("Couch"), tr("Couch is on the TV")}), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, call](QDBusPendingCallWatcher *watcher) {
        watcher->deleteLater();
        const QDBusPendingReply<uint> reply = *watcher;
        if (reply.isError())
            return;
        // Left the TV's workspace while the answer was on its way.
        if (!m_holdingIdle || m_idleCookie)
            call("UnInhibit", {reply.value()});
        else
            m_idleCookie = reply.value();
    });
}

void Backend::checkRemoteKey() {
    const auto home = Hyprland::remoteKeys(Session::program()).first();
    const auto state = m_hyprland.remoteBinding(home);
    const bool bound = state == Hyprland::RemoteBinding::Couch;
    if (bound != m_remoteKeyBound) {
        m_remoteKeyBound = bound;
        emit remoteKeyBoundChanged();
    }
    // Nothing is known, so nothing is given, without a Hyprland to ask.
    if (m_rulesPending && state != Hyprland::RemoteBinding::Unknown)
        giveHyprlandRules();
}

void Backend::giveHyprlandRules() {
    m_rulesPending = false;
    // Only the remote's keys nothing else has: one the user gave another
    // job keeps it.
    QStringList keys;
    if (m_settings.remoteKeys)
        for (const auto &key : Hyprland::remoteKeys(couchProgram()))
            if (m_hyprland.remoteBinding(key) != Hyprland::RemoteBinding::Conflict)
                keys << key.key;
    m_hyprland.giveRules(couchProgram(), keys);
    takePowerKey(m_settings.remoteKeys && m_hyprland.powerKeyFree());
    // So the help's Home key and the Settings' check see them.
    QTimer::singleShot(300, &m_hyprland, &Hyprland::refreshBindings);
}

void Backend::takeBackHyprlandFiles() {
    if (!m_hyprland.running())
        return;
    const QString hypr = configDirectory() + "/hypr";
    bool changed = false;
    // The remote's keys an earlier Couch wrote in the user's own bindings.lua.
    const QString bindingsPath = hypr + "/bindings.lua";
    const QString bindings = QString::fromUtf8(readFile(bindingsPath));
    const QString cleaned = Hyprland::withoutRemoteKeys(bindings);
    if (cleaned != bindings && writeFile(bindingsPath, cleaned.toUtf8()))
        changed = true;
    // Couch's own couch.lua goes, with the line loading it, unless the user
    // added something of their own there.
    const QString couchPath = hypr + "/couch.lua";
    if (QFileInfo::exists(couchPath)) {
        const QString couch = QString::fromUtf8(readFile(couchPath));
        const QString rest = OmarchySetup::withoutCouchRules(couch);
        if (OmarchySetup::onlyComments(rest)) {
            if (QFile::remove(couchPath)) {
                const QString mainPath = hypr + "/hyprland.lua";
                const QString main = QString::fromUtf8(readFile(mainPath));
                const QString unloaded = OmarchySetup::withoutCouchFile(main);
                if (unloaded != main)
                    writeFile(mainPath, unloaded.toUtf8());
                changed = true;
            }
        } else if (rest != couch && writeFile(couchPath, rest.toUtf8())) {
            changed = true;
        }
    }
    if (changed)
        m_hyprland.reloadConfig();
}

void Backend::setRemoteKeys(bool on) {
    if (on == m_settings.remoteKeys)
        return;
    const auto keys = Hyprland::remoteKeys(couchProgram());
    if (m_hyprland.remoteBinding(keys.first()) == Hyprland::RemoteBinding::Unknown) {
        emit operationFailed(tr("Could not check the remote's keys"));
        return;
    }
    m_settings.remoteKeys = on;
    save();
    giveHyprlandRules();
    QTimer::singleShot(2000, this, [this, on, keys] {
        if (on != m_settings.remoteKeys)
            return;
        using Binding = Hyprland::RemoteBinding;
        QList<Binding> state;
        for (const auto &key : keys)
            state << m_hyprland.remoteBinding(key);
        if (on && state.contains(Binding::Missing))
            emit operationFailed(tr("Could not activate the remote's keys"));
        else if (on && state.contains(Binding::Conflict))
            emit operationFailed(tr("Some of the remote's keys are already assigned"));
        else if (!on && state.contains(Binding::Couch))
            emit operationFailed(tr("Some of the remote's keys are set in Hyprland's own files"));
    });
}

void Backend::takePowerKey(bool take) {
    if (take == m_powerKeyTaken)
        return;
    m_powerKeyTaken = take;
    m_hyprland.takePowerKey(take);
}

// The TV goes off by itself as the box goes to sleep (TvControl::sleeping).
void Backend::sleepFromRemote() {
    // Held down, a remote's key comes many times a second, and each press
    // would wake the box again: sleep once, when they stop. The press that
    // woke the box may be this same key, so none counts just after a wake.
    if (!m_powerPresses.isActive()) {
        m_powerWakes = m_wakes;
        m_powerCounts = !m_awake.isValid() || m_awake.elapsed() > 5000;
    }
    m_powerPresses.start(600);
}

void Backend::sleeping(bool before) {
    if (!before) {
        ++m_wakes;
        m_awake.start();
    }
    if (!m_hyprland.running())
        return;
    QString tv = m_settings.tvWorkspace;
    if (tv.startsWith("name:"))
        tv = tv.mid(5);
    if (before) {
        // Only when the TV is what is on screen: from the desktop, waking
        // up stays on the desktop.
        // A sleep asked of Couch is the TV's too, wherever the focus is.
        const bool fromCouch = m_sleepAsked.isValid() && m_sleepAsked.elapsed() < 30000;
        m_wakeTv = m_settings.wakeToTv && (m_hyprland.activeWorkspace() == tv || fromCouch);
        m_wakeMonitor = m_wakeTv ? m_hyprland.workspaceMonitor(tv) : QString();
        const QJsonObject front = m_wakeTv ? m_hyprland.frontWindow(tv) : QJsonObject();
        m_wakeWindow = front.value("address").toString();
        m_wakeFullscreen = front.value("fullscreen").toInt();
        m_wakeFullscreenClient = front.value("fullscreenClient").toInt();
        pauseEverything(); // for a sleep Couch did not start
        return;
    }
    if (!m_wakeTv)
        return;
    // A TV switched off while the box slept comes back as a new monitor a
    // few seconds after the wake, and Hyprland may have moved the TV's
    // workspace elsewhere meanwhile; try again as it shows up.
    m_wakeRestored = false;
    const auto revision = ++m_wakeRevision;
    for (int delay : {1500, 5000, 12000})
        QTimer::singleShot(delay, this, [this, revision] {
            if (revision == m_wakeRevision && !m_wakeRestored)
                restoreTvAfterWake();
        });
    // Coming on, the TV drops the connection and takes it again, and its
    // windows lose the whole screen: they are put back as it returns.
    QTimer::singleShot(60000, this, [this, revision] {
        if (revision == m_wakeRevision)
            m_wakeTv = false;
    });
}

void Backend::restoreTvAfterWake() {
    if (!m_wakeTv)
        return;
    if (!m_wakeMonitor.isEmpty() && !m_hyprland.monitors().contains(m_wakeMonitor))
        return;
    m_wakeRestored = true;
    const QString workspace = m_settings.tvWorkspace;
    QString name = workspace;
    if (name.startsWith("name:"))
        name = name.mid(5);
    if (!m_wakeMonitor.isEmpty() && m_hyprland.monitors().contains(m_wakeMonitor)
        && m_hyprland.workspaceMonitor(name) != m_wakeMonitor)
        m_hyprland.dispatch(QString(R"(hl.dsp.workspace.move({ workspace = "%1", monitor = "%2" }))")
                                .arg(workspace, m_wakeMonitor));
    if (m_hyprland.activeWorkspace() != name)
        m_hyprland.dispatch(QString(R"(hl.dsp.focus({ workspace = "%1" }))").arg(workspace));
    // What was in front covers the screen again, as it did: the home, or an
    // app that is still open.
    if (m_wakeWindow.isEmpty() || m_wakeWindow == m_hyprland.ownWindow() || !m_hyprland.hasWindow(m_wakeWindow)) {
        reclaimFullscreen();
        return;
    }
    m_hyprland.dispatch(QString(R"(hl.dsp.focus({ window = "%1" }))").arg(address(m_wakeWindow)));
    if (m_wakeFullscreen > 0)
        m_hyprland.dispatch(
            QString(R"(hl.dsp.window.fullscreen_state({ internal = %1, client = %2, action = "set", window = "%3" }))")
                .arg(m_wakeFullscreen).arg(m_wakeFullscreenClient).arg(address(m_wakeWindow)));
}

// Every player on this PC, so a film does not go on while the TV is off, nor
// start by itself on waking.
void Backend::pauseEverything() {
    if (m_kodiMedia)
        m_kodiMedia("Pause", [](bool) {});
    const auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;
    const QString daemon = "org.freedesktop.DBus";
    auto *watcher = new QDBusPendingCallWatcher(
        bus.asyncCall(QDBusMessage::createMethodCall(daemon, "/org/freedesktop/DBus", daemon, "ListNames"), 1500), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [watcher, bus] {
        const QDBusPendingReply<QStringList> reply = *watcher;
        watcher->deleteLater();
        if (!reply.isValid())
            return;
        for (const auto &service : reply.value())
            if (service.startsWith("org.mpris.MediaPlayer2."))
                bus.asyncCall(QDBusMessage::createMethodCall(service, "/org/mpris/MediaPlayer2",
                                                             "org.mpris.MediaPlayer2.Player", "Pause"), 1500);
    });
}

void Backend::setPauseOnLeave(bool on) {
    if (on == m_settings.pauseOnLeave)
        return;
    m_settings.pauseOnLeave = on;
    save();
}

void Backend::pauseMedia(const QString &window) {
    mediaCommand("Pause", true, window);
}

void Backend::remoteMedia(const QString &key) {
    static const QHash<QString, QString> methods{{"play", "Play"}, {"pause", "Pause"}, {"stop", "Stop"}};
    if (methods.contains(key))
        mediaCommand(methods.value(key));
}

void Backend::mediaCommand(const QString &method, bool onlyPlaying, const QString &window) {
    QString target = window.isEmpty() ? m_focusedWindow : window;
    if (target == m_hyprland.ownWindow() && !m_running.isEmpty())
        target = m_running.first().address;
    const auto pid = m_hyprland.windowPid(target);
    // An add-on can give Kodi the desktop's controls: they are the second try.
    if (m_kodiMedia && m_hyprland.windowClass(target).contains("kodi", Qt::CaseInsensitive))
        m_kodiMedia(method, [this, method, onlyPlaying, pid](bool done) {
            if (!done)
                mprisCommand(method, onlyPlaying, pid);
        });
    else
        mprisCommand(method, onlyPlaying, pid);
}

void Backend::mprisCommand(const QString &method, bool onlyPlaying, qint64 pid) {
    const auto bus = QDBusConnection::sessionBus();
    auto unavailable = [this, onlyPlaying] {
        if (!onlyPlaying)
            emit operationFailed(tr("No media player is available for this app"));
    };
    if (pid <= 0 || !bus.isConnected()) {
        unavailable();
        return;
    }
    const QString daemon = "org.freedesktop.DBus";
    const auto list = QDBusMessage::createMethodCall(daemon, "/org/freedesktop/DBus", daemon, "ListNames");
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(list, 1500), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, bus, method, pid, daemon, unavailable] {
        const QDBusPendingReply<QStringList> reply = *watcher;
        watcher->deleteLater();
        struct Lookup { int pending = 0; QStringList matching; };
        auto lookup = std::make_shared<Lookup>();
        QStringList services = reply.isValid() ? reply.value() : QStringList();
        services.removeIf([](const QString &service) { return !service.startsWith("org.mpris.MediaPlayer2."); });
        lookup->pending = services.size();
        if (!lookup->pending) {
            unavailable();
            return;
        }
        for (const auto &service : services) {
            auto owner = QDBusMessage::createMethodCall(daemon, "/org/freedesktop/DBus", daemon, "GetConnectionUnixProcessID");
            owner << service;
            auto *probe = new QDBusPendingCallWatcher(bus.asyncCall(owner, 1500), this);
            connect(probe, &QDBusPendingCallWatcher::finished, this, [this, probe, bus, lookup, service, pid, method, unavailable] {
                const QDBusPendingReply<uint> reply = *probe;
                probe->deleteLater();
                if (reply.isValid() && reply.value() == pid)
                    lookup->matching << service;
                if (--lookup->pending)
                    return;
                if (lookup->matching.size() != 1) {
                    unavailable();
                    return;
                }
                const auto command = QDBusMessage::createMethodCall(lookup->matching.first(), "/org/mpris/MediaPlayer2",
                                                                   "org.mpris.MediaPlayer2.Player", method);
                auto *sent = new QDBusPendingCallWatcher(bus.asyncCall(command, 1500), this);
                connect(sent, &QDBusPendingCallWatcher::finished, this, [sent, unavailable] {
                    if (sent->isError())
                        unavailable();
                    sent->deleteLater();
                });
            });
        }
    });
}

QVariantList Backend::tiles() const {
    QVariantList list;
    const QString moonlight = moonlightIcon();
    for (const auto &tile : m_tiles) {
        list << QVariantMap{{"name", tile.name},
                            {"key", tile.key()},
                            {"tileIndex", list.size()},
                            {"row", tile.row},
                            {"icon", iconUrl(Tiles::shownIcon(tile, moonlight))},
                            {"color", tile.color},
                            {"kind", tile.kind()},
                            {"action", tile.action},
                            {"app", tile.app},
                            {"url", tile.url},
                            {"engine", tile.engine},
                            {"tvPage", Tiles::tvPage(tile.url)},
                            {"available", Tiles::available(tile, m_settings.webEngine)},
                            {"running", !windowFor(tile.key()).isEmpty()}};
    }
    return list;
}

QString Backend::returnComboLabel() const {
    QStringList names;
    for (const auto &name : m_settings.returnCombo) {
        const QString key = name.trimmed().toLower();
        names << (key.size() <= 2 ? key.toUpper() : key.left(1).toUpper() + key.mid(1));
    }
    return names.join(" + ");
}

void Backend::setWebEngine(const QString &engine) {
    if ((engine != "firefox" && engine != "chromium") || engine == m_settings.webEngine)
        return;
    m_settings.webEngine = engine;
    if (engine == "firefox") {
        m_profile.prepare();
        m_browserProfile.prepare();
    }
    save();
}

void Backend::setLaunching(const QString &name) {
    if (name.isEmpty()) {
        m_launchTimeout.stop();
        m_adoptTimer.stop();
        ++m_launchRevision;
        m_launchingKey.clear();
        m_launchingArt.clear();
    }
    if (m_launching == name)
        return;
    m_launching = name;
    emit launchingChanged();
}

void Backend::activate(int index) {
    if (index >= 0 && index < m_tiles.size())
        launch(m_tiles.at(index));
}

// The terminal opens from the bar at the top, not from a tile.
void Backend::openTerminal() {
    Tile terminal;
    terminal.name = tr("Terminal");
    terminal.action = "terminal";
    launch(terminal);
}

void Backend::openSystemUpdate() {
    openTerminalTask("omarchy-update", tr("Update system"), "restart");
}

void Backend::openCouchInstall(const QString &command) {
    openTerminalTask("couch-install", tr("Update Couch"), "update", command);
}

void Backend::openVoiceSetup(const QString &task) {
    // The first run asks for speech recognition and a reading voice at once:
    // one job does both, one after the other.
    if (m_voiceSetups.contains(task))
        return;
    m_voiceSetups << task;
    if (m_voiceSetups.size() > 1)
        return;
    // Speech recognition first looks at what is already there, so the two
    // may ask a moment apart.
    QTimer::singleShot(1200, this, [this] {
        // One that fails does not keep the other from its turn, and each may
        // leave its own shell as it likes.
        QByteArray script = "failed=0\n";
        for (const auto &task : std::as_const(m_voiceSetups))
            script += "(\n" + (task.startsWith("piper:") ? Speaker::setupScript(task.mid(6)) : Voice::setupScript(task))
                + "\n) || failed=1\n";
        m_voiceSetups.clear();
        m_jobs.run("voice-setup", tr("Set up voice"), script + "exit $failed\n");
    });
}

void Backend::openCecSetup() {
    m_jobs.run("cec-setup", tr("HDMI-CEC adapter"), Cec::setupScript());
}

QString Backend::terminalFile() {
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    // It goes in a shell command as it is.
    static const QRegularExpression plain("^/[A-Za-z0-9/._-]+$");
    return plain.match(runtime).hasMatch() ? runtime + "/couch-terminal" : QString();
}

// Someone with a remote cannot type a password, nor know that Couch has a
// keyboard: it comes by itself when sudo asks, and goes once it is let in.
void Backend::watchPassword() {
    bool open = false;
    for (const auto &app : std::as_const(m_running))
        open = open || (app.key.startsWith("command:") && !terminalTask(app.key.mid(8)).isEmpty());
    const bool asked = open && Terminal::asksPassword(terminalFile());
    if (!open)
        m_passwordWatch.stop();
    if (asked == m_passwordAsked)
        return;
    m_passwordAsked = asked;
    emit passwordAskedChanged();
    if (asked)
        showKeyboard();
    else
        hideKeyboard();
}

void Backend::openVoiceLanguage(const QString &language) {
    const QString code = language;
    if (!Voice::validLanguage(code))
        return;
    // Omarchy's default is base.en, English only. base understands every
    // language; Voxtype's own commands change it, keeping the rest of the
    // user's config, and the service restarts to load it.
    m_jobs.run("voxtype-language", tr("Voice language"),
                     QString("voxtype config set whisper.model base && voxtype config set whisper.language %1"
                             " && voxtype setup --download --no-post-install"
                             " && systemctl --user try-restart voxtype.service").arg(code).toUtf8());
}

void Backend::openTerminalTask(const QString &task, const QString &name, const QString &icon, const QString &command) {
    const QString run = Terminal::job(command.isEmpty() ? task : command, terminalFile());
    terminalTasks.insert(run, task);
    Tile tile;
    tile.name = name;
    tile.icon = icon;
    // No color: its card takes the theme's, see Home's runningItems.
    tile.command = presentation + run;
    // Omarchy floats presentation terminals, which would open under the TV.
    tile.fullscreen = true;
    QFile::remove(terminalFile()); // an earlier job's
    launch(tile);
}

void Backend::openFolder(const QString &name, const QString &path) {
    if (!QFileInfo(path).isDir())
        return;
    Tile files;
    files.name = name;
    files.action = "files";
    files.path = path;
    launch(files);
}

void Backend::openAddress(const QString &address) {
    const QUrl url(address);
    if (url.scheme() != "https" && url.scheme() != "http")
        return;
    Tile page;
    page.name = url.host();
    page.url = url.toString();
    launch(page);
}

bool Backend::focusApp(const QString &windowClass) {
    const QString wanted = windowClass.toLower();
    if (wanted.isEmpty())
        return false;
    const QString own = m_hyprland.ownWindow();
    for (const auto &[window, cls] : m_hyprland.clients()) {
        if (window == own || !cls.toLower().contains(wanted))
            continue;
        if (wanted == "kodi" && runningIndex(window) < 0) {
            Running app;
            app.address = window;
            app.key = "command:kodi";
            app.name = "Kodi";
            app.icon = iconUrl("play");
            app.used = QDateTime::currentMSecsSinceEpoch();
            app.opened = app.used;
            m_running.prepend(app);
            emit runningChanged();
        }
        m_hyprland.dispatch(QString(R"(hl.dsp.window.move({ workspace = "%1", window = "%2" }))")
                                .arg(m_settings.tvWorkspace, address(window)));
        m_hyprland.dispatch(QString(R"(hl.dsp.focus({ window = "%1" }))").arg(address(window)));
        m_hyprland.dispatch(QString(R"(hl.dsp.window.fullscreen({ mode = "fullscreen", action = "set", window = "%1" }))")
                                .arg(address(window)));
        return true;
    }
    return false;
}

void Backend::openCommand(const QString &name, const QString &icon, const QStringList &arguments) {
    if (arguments.isEmpty())
        return;
    QStringList quoted;
    for (const QString &word : arguments) {
        QString escaped = word;
        escaped.replace('"', "\"\"\"");
        quoted << '"' + escaped + '"';
    }
    Tile tile;
    tile.name = name;
    tile.icon = icon;
    tile.command = quoted.join(' ');
    launch(tile);
}

bool Backend::launch(const Tile &tile) {
    emit somethingOpened();
    if (tile.kind() == "tvapp") {
        emit tvAppRequested(tile.tvApp, tile.name);
        return true;
    }
    if (!Tiles::available(tile, m_settings.webEngine)) {
        emit launchFailed(tile.name);
        return false;
    }

    cancelReturn();
    // An app already open from this tile comes back where it was.
    const QString open = windowFor(tile.key());
    if (!open.isEmpty()) {
        m_hyprland.dispatch(QString(R"(hl.dsp.focus({ window = "%1" }))").arg(address(open)));
        if (tile.kind() == "browser") {
            if (m_focusedWindow == open)
                enableMouseMode(open);
            else
                m_resumeBrowser = open;
        }
        return true;
    }

    const bool firefox = tile.kind() == "web" && Tiles::engineFor(tile, m_settings.webEngine) == "firefox";
    if (firefox)
        (Tiles::tvPage(tile.url) ? m_tvProfile : m_profile).prepare();
    if (tile.kind() == "browser" && m_settings.webEngine == "firefox")
        m_browserProfile.prepare();
    QStringList words = Tiles::commandLine(tile, m_settings.webEngine, m_profile.directory(), m_browserProfile.directory());
    if (words.isEmpty())
        return false;

    const bool presentationTask = !terminalTask(tile.command).isEmpty();
    const QString program = presentationTask ? words.takeFirst() : QString("systemd-run");
    if (QStandardPaths::findExecutable(program).isEmpty()) {
        emit launchError(tile.name, tr("Required launcher %1 is unavailable").arg(program));
        return false;
    }
    const QString profile = words.value(0) == "firefox" && words.value(1) == "--profile" ? words.value(2) : QString();
    const QString unit = "app-couch-" + QUuid::createUuid().toString(QUuid::Id128) + ".scope";
    QString flatpak, entry;
    if (words.value(0) == "flatpak" && words.value(1) == "run")
        flatpak = words.value(2);
    else if (words.value(0).endsWith(".desktop")) {
        const QString id = words.value(0).chopped(8);
        entry = DesktopApps::find(words.value(0));
        if (entry.contains("/flatpak/exports/") || tile.command == "moonlight")
            flatpak = id;
    }
    if (!presentationTask)
        words = Tiles::scopeArguments(words, unit, entry);
    m_launchMode = tile.launches() ? "covered" : tile.fullscreen ? "fullscreen" : "";
    setLaunching(tile.name);
    const auto revision = ++m_launchRevision;
    m_launchingKey = tile.key();
    m_launchingTile = tile;
    m_launchUnit = presentationTask ? QString() : unit;
    m_launchFlatpak = flatpak;
    m_launchProfile = profile;
    m_launcherPid = 0;
    m_launchingHints = Tiles::windowClassHints(tile);
    if (presentationTask)
        m_launchingHints = {"org.omarchy.terminal"};
    else if (tile.kind() == "terminal")
        m_launchingHints = {"org.omarchy.terminal", "ghostty", "alacritty", "kitty", "foot"};
    else if (tile.kind() == "files")
        m_launchingHints = {"org.gnome.nautilus"};
    m_prelaunchWindows.clear();
    for (const auto &client : m_hyprland.clients())
        m_prelaunchWindows.insert(client.first);
    m_launchTimeout.start(Tiles::launchWaitMs(tile));
    if (!m_launchingHints.isEmpty())
        m_adoptTimer.start();

    QProcess launcher;
    launcher.setProgram(program);
    launcher.setArguments(words);
    launcher.setStandardOutputFile(QProcess::nullDevice());
    launcher.setStandardErrorFile(QProcess::nullDevice());
    if (!launcher.startDetached(&m_launcherPid)) {
        setLaunching({});
        emit launchError(tile.name, tr("The application launcher failed"));
        return false;
    }
    // Steam may hand the request to its already-running client. Its game
    // can open after the small launcher scope has exited normally. An app
    // started over D-Bus is never in the scope at all.
    if (!presentationTask && flatpak.isEmpty() && !tile.command.startsWith("steam ") && !DesktopApps::busActivated(entry)) {
        QTimer::singleShot(3500, this, [this, revision, unit, name = tile.name] {
            if (revision != m_launchRevision)
                return;
            auto *probe = new QProcess(this);
            probe->setStandardErrorFile(QProcess::nullDevice());
            connect(probe, &QProcess::finished, this, [this, probe, revision, name](int, QProcess::ExitStatus status) {
                const auto result = probe->readAllStandardOutput();
                probe->deleteLater();
                if (revision != m_launchRevision || status != QProcess::NormalExit || result.isEmpty())
                    return;
                const bool dead = result.contains("ActiveState=failed") || result.contains("ActiveState=inactive")
                    || result.contains("LoadState=not-found");
                if (!dead)
                    return;
                findLaunchingWindow(true);
                if (revision == m_launchRevision) {
                    setLaunching({});
                    emit launchError(name, tr("The application launcher failed"));
                }
            });
            connect(probe, &QProcess::errorOccurred, probe, [probe](QProcess::ProcessError error) {
                if (error == QProcess::FailedToStart)
                    probe->deleteLater();
            });
            QTimer::singleShot(1500, probe, [probe] { probe->kill(); });
            probe->start("systemctl", {"--user", "show", "-p", "ActiveState,Result,LoadState", unit});
        });
    }
    return true;
}

QString Backend::openByVoice(const QString &name) {
    struct Found { QString name; Tile tile; QString game, art; };
    QList<Found> found;
    QStringList names, keys;
    // The same thing twice (a tile and the app or game it is) counts once,
    // the home's first; on the TV and on this PC, it is two.
    const auto add = [&](const Found &one) {
        const QString key = Intents::folded(one.name);
        if (keys.contains(key))
            return;
        keys << key;
        names << one.name;
        found << one;
    };
    QSet<QString> onPc;
    for (const auto &tile : m_tiles)
        if (tile.tvApp.isEmpty())
            onPc << Intents::folded(tile.name);
    for (const auto &entry : m_games)
        onPc << Intents::folded(entry.toMap().value("name").toString());
    for (const auto &tile : m_tiles) {
        const bool twin = !tile.tvApp.isEmpty() && onPc.contains(Intents::folded(tile.name))
            && !Intents::folded(tile.name).endsWith(" tv");
        add({twin ? tile.name + " TV" : tile.name, tile, {}, {}});
    }
    for (const auto &entry : m_games) {
        const auto game = entry.toMap();
        add({game.value("name").toString(), {}, game.value("id").toString(), game.value("art").toString()});
    }
    // Something on the home of exactly that name: no need to scan the apps.
    if (Intents::match(name, names).confidence < 1) {
        const QString language = Translator::readLanguage(QDir::homePath() + "/.config/omarchy/language");
        for (const auto &entry : DesktopApps::list(language)) {
            if (entry.id == "couch.desktop")
                continue;
            Tile tile;
            tile.name = entry.name;
            tile.app = entry.id;
            tile.icon = entry.icon;
            add({tile.name, tile, {}, {}});
        }
    }
    const auto open = [this](const Found &one) {
        const bool opened = one.game.isEmpty() ? launch(one.tile) : playGame(one.game);
        return opened ? tr("Opening %1").arg(one.name) : tr("Could not open %1").arg(one.name);
    };
    const QList<int> choices = Intents::choices(name, names);
    if (choices.isEmpty())
        return {};
    if (choices.size() == 1)
        return open(found.at(choices.first()));
    const QString moonlight = moonlightIcon();
    QList<Offer> offers;
    for (const int index : choices) {
        const Found one = found.at(index);
        Offer offer;
        offer.name = one.name;
        offer.icon = one.game.isEmpty();
        offer.image = offer.icon ? iconUrl(Tiles::shownIcon(one.tile, moonlight)) : one.art;
        offer.color = one.tile.color;
        offer.pick = [open, one] { return open(one); };
        offers << offer;
    }
    emit choicesOffered(offers);
    return tr("Which one?");
}

QString Backend::executeVoice(Intents::Action action, const QString &argument, System &system) {
    switch (action) {
    case Intents::Open:
    case Intents::Resume:
        return openByVoice(argument);
    case Intents::YouTube: {
        Tile search;
        search.name = "YouTube";
        search.icon = "film";
        // The page for TVs, which a remote can drive, unless the YouTube on
        // the home is the ordinary site.
        bool onTv = !QStandardPaths::findExecutable("firefox").isEmpty();
        for (const auto &tile : m_tiles) {
            const auto host = QUrl(tile.url).host();
            if (host == "youtube.com" || host.endsWith(".youtube.com")) {
                search = tile;
                onTv = Tiles::tvPage(tile.url);
                break;
            }
        }
        search.url = Tiles::youtubeSearch(argument, onTv);
        // One YouTube TV at a time: the video of the one before would keep
        // playing behind the results.
        QStringList before;
        for (const auto &app : std::as_const(m_running))
            if (onTv && m_hyprland.windowClass(app.address) == Tiles::tvPageClass())
                before << app.address;
        if (!launch(search))
            return tr("Could not open %1").arg(search.name);
        if (!before.isEmpty())
            closeOnceBehind(before, 20);
        return tr("Searching YouTube");
    }
    case Intents::Volume: system.setVolume(argument.toInt()); return tr("Setting volume to %1%").arg(argument.toInt());
    case Intents::Louder: system.changeVolume(5); return tr("Raising volume");
    case Intents::Quieter: system.changeVolume(-5); return tr("Lowering volume");
    case Intents::Mute: system.setMuted(true); return tr("Muting");
    case Intents::Unmute: system.setMuted(false); return tr("Unmuting");
    case Intents::Home: showTv(); return tr("Going home");
    case Intents::Help: showHelp(); return tr("Here is what you can say");
    case Intents::Close: {
        const int index = runningIndex(m_focusedWindow);
        if (index >= 0)
            closeRunning(index);
        else if (!m_focusedWindow.isEmpty() && m_focusedWindow != m_hyprland.ownWindow())
            closeWindow(m_focusedWindow);
        else
            return tr("No app to close");
        return tr("Closing app");
    }
    case Intents::Desktop: showDesktop(); return tr("Showing desktop");
    case Intents::Pause: mediaCommand("Pause"); return tr("Pausing media");
    case Intents::Play: mediaCommand("Play"); return tr("Resuming media");
    case Intents::Shutdown: power("poweroff"); return tr("Shutting down");
    case Intents::Restart: power("reboot"); return tr("Restarting");
    case Intents::Sleep: power("suspend"); return tr("Going to sleep");
    case Intents::Unknown:
    case Intents::Yes:
    case Intents::No:
        return tr("Sorry, I didn't get that");
    }
    return {};
}

void Backend::closeApp(int index) {
    if (index < 0 || index >= m_tiles.size())
        return;
    const QString window = windowFor(m_tiles.at(index).key());
    if (window.isEmpty())
        return;
    m_hyprland.dispatch(QString(R"(hl.dsp.window.close({ window = "%1" }))").arg(address(window)));
}

void Backend::power(const QString &what) {
    if (what == "quit") {
        if (m_running.isEmpty())
            quit(false);
        else
            emit quitRequested();
        return;
    }
    // Omarchy closes apps properly before rebooting or shutting down, and
    // suspends the way its own menu does.
    if (what == "reboot" || what == "poweroff") {
        QProcess::startDetached("omarchy-system", {what == "reboot" ? "reboot" : "shutdown"});
    } else if (what == "suspend") {
        m_sleepAsked.start();
        pauseEverything();
        const auto suspend = [] { QProcess::startDetached("systemctl", {"suspend"}); };
        if (m_beforeSleep)
            m_beforeSleep(suspend);
        else
            suspend();
    }
}

void Backend::cancelReturn() {
    ++m_showGeneration;
    ++m_wakeRevision;
    m_showing = false;
    m_wakeTv = false;
    m_resumeBrowser.clear();
}

void Backend::showDesktop() {
    cancelReturn();
    m_waitingForMap = -1;
    hideKeyboard();
    disableMouseMode();
    const QString workspace = m_settings.desktopWorkspace;
    m_hyprland.dispatch(QString(R"(hl.dsp.focus({ workspace = "%1" }))").arg(workspace));
}

// Brings the Couch window forward on its own workspace and makes it full
// screen again, since an app that took full screen leaves it tiled.
void Backend::showTv() {
    if (m_showing)
        return;
    m_resumeBrowser.clear();
    hideKeyboard();
    disableMouseMode();
    noteInput();
    // Leaving one of Couch's apps: keep a picture of where it was for its
    // card, and pause what it plays, before the TV covers it.
    QString window;
    QRect geometry;
    int at = -1;
    if (m_hyprland.activeWindow(&window, &geometry))
        for (int i = 0; i < m_running.size(); ++i)
            if (m_running.at(i).address == window)
                at = i;
    if (at < 0) {
        finishShowTv(false);
        return;
    }
    if (m_settings.pauseOnLeave)
        pauseMedia(window);
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/thumbs";
    QDir().mkpath(folder);
    const QString path = folder + "/" + window.mid(2) + ".jpg";
    m_running[at].thumb = path;
    m_showing = true;
    const int generation = ++m_showGeneration;
    auto *grim = new QProcess(this);
    // A small picture is plenty for a card and quick to take.
    const QString area = QString("%1,%2 %3x%4").arg(geometry.x()).arg(geometry.y()).arg(geometry.width()).arg(geometry.height());
    connect(grim, &QProcess::finished, grim, &QObject::deleteLater);
    connect(grim, &QProcess::errorOccurred, grim, [grim](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            grim->deleteLater();
    });
    auto done = [this, generation] {
        if (!m_showing || generation != m_showGeneration)
            return;
        m_showing = false;
        emit runningChanged();
        finishShowTv(true);
    };
    connect(grim, &QProcess::finished, this, done);
    connect(grim, &QProcess::errorOccurred, this, done);
    QTimer::singleShot(800, grim, [grim, done] {
        grim->kill();
        done();
    });
    grim->start("grim", {"-g", area, "-s", "0.35", "-t", "jpeg", "-q", "75", path});
}

void Backend::showWhenMapped(bool tv) {
    m_waitingForMap = tv ? 1 : 0;
    // Without Hyprland's events (or if they never say), go anyway.
    QTimer::singleShot(1500, this, [this] {
        if (m_waitingForMap < 0)
            return;
        const bool tv = m_waitingForMap == 1;
        m_waitingForMap = -1;
        tv ? showTv() : showDesktop();
    });
}

// The screen goes to the TV first; what only tidies up comes after.
void Backend::finishShowTv(bool fromApp) {
    rememberWorkspace();
    const QString window = m_hyprland.ownWindow();
    if (!window.isEmpty())
        m_hyprland.dispatch(QString(R"(hl.dsp.focus({ window = "%1" }))").arg(address(window)));
    emit tvShown(fromApp);
    claimWorkspace();
    reclaimFullscreen();
}

// Remembers the workspace on screen before the TV takes it, so closing
// Couch can give it back (Hyprland's own "previous" is not available from
// its Lua dispatchers).
void Backend::prepareUi(std::function<void()> ready) {
    Hyprland::request(this, "j/activeworkspace", [this, ready](QByteArray reply) {
        const QString current = QJsonDocument::fromJson(reply).object().value("name").toString();
        rememberWorkspace(current);
        ready();
    });
}

void Backend::rememberWorkspace() {
    rememberWorkspace(m_hyprland.activeWorkspace());
}

void Backend::rememberWorkspace(const QString &current) {
    QString tv = m_settings.tvWorkspace;
    if (tv.startsWith("name:"))
        tv = tv.mid(5);
    if (!current.isEmpty() && current != tv)
        m_returnWorkspace = current;
}

void Backend::leaveWorkspace() {
    if (!m_hyprland.running())
        return;
    // Only when the screen is on the TV's workspace; closing Couch from
    // elsewhere should not move anyone. (By now its window may be gone, so
    // the workspace is what tells.)
    QString tv = m_settings.tvWorkspace;
    if (tv.startsWith("name:"))
        tv = tv.mid(5);
    if (m_hyprland.activeWorkspace() != tv)
        return;
    const QString target = m_returnWorkspace.isEmpty() ? m_settings.desktopWorkspace : m_returnWorkspace;
    // quit() lets the dispatcher send this before stopping the event loop.
    m_hyprland.dispatch(QString(R"(hl.dsp.focus({ workspace = "%1" }))").arg(target));
}

void Backend::claimWorkspace() {
    const QString window = m_hyprland.ownWindow();
    if (window.isEmpty())
        return;
    const QString workspace = m_settings.tvWorkspace;
    // Already there (the window rule put it there): moving would only drop
    // its full screen for a moment.
    QString name = workspace;
    if (name.startsWith("name:"))
        name = name.mid(5);
    if (m_hyprland.windowWorkspace(window) == name)
        return;
    m_hyprland.dispatch(QString(R"(hl.dsp.window.move({ workspace = "%1", window = "%2" }))")
                               .arg(workspace, address(window)));
}

// Focus, then full screen, each after the move before it has landed, so
// the window never shows tiled in between.
void Backend::reclaimFullscreen() {
    const QString window = m_hyprland.ownWindow();
    if (window.isEmpty())
        return;
    m_hyprland.dispatch(QString(R"(hl.dsp.focus({ window = "%1" }))").arg(address(window)));
    m_hyprland.dispatch(
        QString(R"(hl.dsp.window.fullscreen({ mode = "fullscreen", action = "set", window = "%1" }))")
            .arg(address(window)));
}


QVariantList Backend::installedApps() const {
    const QString language = Translator::readLanguage(QDir::homePath() + "/.config/omarchy/language");
    QSet<QString> added;
    for (const auto &tile : m_tiles)
        if (!tile.app.isEmpty())
            added.insert(tile.app);
    QVariantList list;
    // Couch's own Browser and Files come first, like apps of their own.
    for (const QString action : {"browser", "files"}) {
        bool present = false;
        for (const auto &tile : m_tiles)
            present |= tile.action == action;
        list << QVariantMap{{"name", action == "browser" ? tr("Browser") : tr("Files")},
                            {"builtin", action},
                            {"icon", action == "browser" ? "qrc:/icons/globe.svg" : "qrc:/icons/folder.svg"},
                            {"added", present}};
    }
    for (const auto &app : DesktopApps::list(language)) {
        if (app.id == "couch.desktop")
            continue;
        list << QVariantMap{{"id", app.id},
                            {"name", app.name},
                            {"icon", app.icon.isEmpty() ? QString("qrc:/icons/play.svg") : QUrl::fromLocalFile(app.icon).toString()},
                            {"added", added.contains(app.id)},
                            {"game", app.game}};
    }
    return list;
}

QVariantList Backend::webServices() const {
    // YouTube and YouTube TV are two services of one site.
    const auto site = [](const QString &url) { return QUrl(url).host() + (Tiles::tvPage(url) ? "/tv" : ""); };
    QSet<QString> added;
    for (const auto &tile : m_tiles)
        if (!tile.url.isEmpty())
            added.insert(site(tile.url));
    QVariantList list;
    for (const auto &service : DesktopApps::webCatalog()) {
        list << QVariantMap{{"name", service.name},
                            {"url", service.url},
                            {"slug", service.iconSlug},
                            {"color", service.color},
                            {"engine", service.engine},
                            {"game", service.game},
                            {"added", added.contains(site(service.url))}};
    }
    return list;
}

QString Backend::normalizeUrl(const QString &url) {
    QString text = url.trimmed();
    if (!text.isEmpty() && !text.contains("://"))
        text.prepend("https://");
    return text;
}

void Backend::searchPackages(const QString &words) {
    const int search = ++m_packageSearch;
    m_packageWords = words.simplified();
    QStringList terms;
    for (const auto &word : m_packageWords.split(' ', Qt::SkipEmptyParts))
        terms << QRegularExpression::escape(word);
    if (terms.isEmpty() || m_packageWords.size() < 2) {
        m_packages.clear();
        emit packagesChanged();
        return;
    }
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process, search] {
        process->deleteLater();
        if (search != m_packageSearch)
            return;
        m_packages.clear();
        for (const auto &result : DesktopApps::parsePackageSearch(process->readAllStandardOutput(), m_packageWords).mid(0, 60))
            m_packages << QVariantMap{{"name", result.name},
                                      {"package", result.name},
                                      {"text", result.text},
                                      {"repo", result.repo},
                                      {"installed", result.installed},
                                      {"installing", m_installing.contains(result.name)}};
        emit packagesChanged();
    });
    connect(process, &QProcess::errorOccurred, process, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            process->deleteLater();
    });
    process->start("pacman", QStringList{"-Ss", "--"} + terms);
}

void Backend::installPackage(const QString &package, const QString &row) {
    if (!DesktopApps::validPackage(package) || m_installing.contains(package))
        return;
    bool installed = false;
    for (const auto &value : std::as_const(m_packages))
        if (value.toMap().value("name") == package)
            installed = value.toMap().value("installed").toBool();
    const QString target = Tiles::validRowId(row) ? row : QString();
    if (installed) {
        addPackageTile(package, target);
        return;
    }
    m_installing.insert(package, target);
    searchPackages(m_packageWords); // to show it installing
    // Omarchy's way: no password for the apps it curates, its sudo for the
    // rest. Asked first whether it is one of those: with no terminal its own
    // command would ask in the desktop's window, which a remote cannot use.
    m_jobs.run("package-install:" + package, tr("Installing %1").arg(package),
               QString("package=%1\n"
                       "if pkcheck --action-id \"org.omarchy.pkg-add-curated.${package//-/_}\" --process $$ >/dev/null 2>&1; then\n"
                       "  omarchy-pkg-add-curated \"$package\"\n"
                       "else\n"
                       "  omarchy-pkg-add \"$package\"\n"
                       "fi\n").arg(package).toUtf8());
}

void Backend::uninstallApp(const QString &app) {
    const QString package = couchPackage(app);
    if (!DesktopApps::validPackage(package))
        return;
    m_jobs.run("package-remove:" + package, tr("Uninstalling %1").arg(package), "omarchy-pkg-drop " + package.toUtf8());
}

QByteArray Backend::uninstallScript(const QString &source, qint64 pid, bool deleteData) {
    QString program = source + "/bin/uninstall";
    program.replace("'", "'\\''");
    return QString("'%1' --from-couch %2 %3\n")
        .arg(program, QString::number(pid), deleteData ? "--delete-data" : "--keep-data").toUtf8();
}

void Backend::uninstallCouch(bool deleteData) {
    if (!Updater::removable())
        return;
    m_jobs.run(deleteData ? "couch-uninstall:data" : "couch-uninstall", tr("Uninstalling %1").arg("Couch"),
               uninstallScript(Updater::source(), QCoreApplication::applicationPid(), deleteData));
}

// The package's own launcher on the home, in the row it was asked for.
void Backend::addPackageTile(const QString &package, const QString &row) {
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process, package, row](int code) {
        process->deleteLater();
        const QStringList launchers = DesktopApps::launchersIn(process->readAllStandardOutput());
        if (code != 0) {
            emit operationFailed(tr("%1 was not installed").arg(package));
            return;
        }
        if (launchers.isEmpty()) {
            emit operationFailed(tr("%1 is installed, but has no app to open").arg(package));
            return;
        }
        // Its main one: named after the package, if one is.
        QString id = launchers.first();
        for (const auto &launcher : launchers)
            if (launcher.contains(package, Qt::CaseInsensitive))
                id = launcher;
        for (const auto &tile : std::as_const(m_tiles))
            if (tile.app == id) {
                emit operationFailed(tr("%1 is already on the home").arg(tile.name));
                return;
            }
        m_settings.couchPackages.insert(id, package);
        addApp(id, row);
    });
    process->start("pacman", {"-Ql", "--", package});
}

void Backend::packageTaskClosed(const QString &task) {
    const QString package = task.section(':', 1);
    if (!DesktopApps::validPackage(package))
        return;
    if (task.startsWith("package-install:") && m_installing.contains(package)) {
        addPackageTile(package, m_installing.take(package));
    } else if (task.startsWith("package-remove:")) {
        auto *process = new QProcess(this);
        connect(process, &QProcess::finished, this, [this, process, package](int code) {
            process->deleteLater();
            if (code == 0) {
                emit operationFailed(tr("%1 was not uninstalled").arg(package));
                return;
            }
            // Gone: its tiles would only lead nowhere now.
            const QStringList apps = m_settings.couchPackages.keys(package);
            for (const auto &app : apps)
                m_settings.couchPackages.remove(app);
            for (int i = int(m_tiles.size()) - 1; i >= 0; --i)
                if (apps.contains(m_tiles.at(i).app))
                    m_tiles.removeAt(i);
            save();
        });
        process->start("pacman", {"-Q", "--", package});
    }
    searchPackages(m_packageWords);
}

void Backend::addApp(const QString &id, const QString &row) {
    const QString path = DesktopApps::find(id);
    if (path.isEmpty())
        return;
    const QString language = Translator::readLanguage(QDir::homePath() + "/.config/omarchy/language");
    const AppEntry entry = DesktopApps::read(path, id, language);
    if (entry.id.isEmpty())
        return;
    Tile tile;
    tile.name = entry.name;
    tile.app = id;
    tile.icon = DesktopApps::iconPath(entry.icon);
    if (tile.icon.isEmpty())
        tile.icon = "play";
    tile.color = DesktopApps::tintFor(tile.icon).name();
    tile.row = Tiles::validRowId(row) ? row : entry.game ? "games" : Tiles::guessRow(tile);
    int at = m_tiles.size();
    m_tiles.insert(at, tile);
    if (!save())
        return;
    emit tileAdded(at);
}

void Backend::addWeb(const QString &name, const QString &url, const QString &iconSlug, const QString &color,
                     const QString &engine, const QString &row) {
    const QString clean = normalizeUrl(url);
    if (!Tiles::validUrl(clean))
        return;
    const QUrl parsed(clean);
    Tile tile;
    tile.name = name.trimmed().isEmpty() ? parsed.host().remove(QRegularExpression("^www\\.")) : name.trimmed();
    tile.url = clean;
    tile.engine = engine;
    tile.icon = "globe";
    tile.color = color.isEmpty() ? "#2a2a30" : color;
    tile.row = Tiles::validRowId(row) ? row : Tiles::guessRow(tile);
    int at = m_tiles.size();
    m_tiles.insert(at, tile);
    if (!save())
        return;
    emit tileAdded(at);

    // The real icon arrives in a moment; the globe stands in until then.
    fetchIcon(tile.key(), DesktopApps::webIconSources(clean, iconSlug));
}

// Tries each address in turn and puts the first image that loads on the
// tile, tinting it when the tile has no color of its own yet.
void Backend::fetchIcon(const QString &key, const QStringList &urls) {
    if (urls.isEmpty())
        return;
    const bool page = urls.first().startsWith("page:");
    QNetworkRequest request{QUrl(page ? urls.first().mid(5) : urls.first())};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(10000);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Mozilla/5.0 (X11; Linux x86_64) Couch");
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, key, urls, page] {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        if (page) {
            // The page names its icon; that goes first, then the rest.
            const QString icon = reply->error() == QNetworkReply::NoError ? DesktopApps::touchIconFrom(data, reply->url()) : QString();
            fetchIcon(key, icon.isEmpty() ? urls.mid(1) : QStringList{icon} + urls.mid(1));
            return;
        }
        QImage image;
        if (reply->error() != QNetworkReply::NoError || !image.loadFromData(data) || image.width() < 48) {
            fetchIcon(key, urls.mid(1));
            return;
        }
        const QString folder = m_dataDirectory + "/icons";
        QDir().mkpath(folder);
        const QString name = QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex().left(16);
        const QString path = folder + "/" + name + ".png";
        if (!image.save(path, "PNG"))
            return;
        const QString tint = DesktopApps::tintFor(path).name();
        for (int attempt = 0; attempt < 2; ++attempt) {
            const QByteArray base = readConfig(m_configPath);
            const QByteArray patched = Tiles::patchIcon(base, key, path, tint);
            if (patched.isEmpty())
                return;
            if (writeConfig(base, patched, false)) {
                reload();
                return;
            }
            if (readConfig(m_configPath) == base)
                return;
        }
        emit operationFailed(tr("Couch settings changed on disk. Try again."));
    });
}

void Backend::addTvApp(const QString &id, const QString &name, const QString &row, const QString &slug) {
    if (id.isEmpty() || name.isEmpty())
        return;
    for (const auto &tile : std::as_const(m_tiles))
        if (tile.tvApp == id)
            return;
    Tile tile;
    tile.name = tr("%1 (TV)").arg(name);
    tile.tvApp = id;
    tile.icon = "tv";
    tile.color = "#1d2633";
    tile.row = Tiles::validRowId(row) ? row : "apps";
    m_tiles << tile;
    if (!save())
        return;
    emit tileAdded(m_tiles.size() - 1);
    // The service's own logo replaces the TV icon when it arrives.
    if (!slug.isEmpty())
        fetchIcon(tile.key(), {"https://cdn.jsdelivr.net/gh/homarr-labs/dashboard-icons/png/" + slug + ".png"});
}

// Browser or terminal, put back from the + screen after being removed.
void Backend::addBuiltin(const QString &action, const QString &row) {
    for (Tile tile : Tiles::defaults()) {
        if (tile.action != action || !tile.launches())
            continue;
        if (Tiles::validRowId(row))
            tile.row = row;
        int at = m_tiles.size();
        m_tiles.insert(at, tile);
        if (save())
            emit tileAdded(at);
        return;
    }
}

void Backend::removeTile(int index) {
    if (index < 0 || index >= m_tiles.size())
        return;
    m_settings.order.removeAll(m_tiles.at(index).key());
    m_tiles.removeAt(index);
    save();
}

bool Backend::arrange(const QStringList &row) {
    for (const auto &key : row)
        m_settings.order.removeAll(key);
    m_settings.order += row;
    return save();
}

void Backend::setTileRow(int index, const QString &row) {
    if (index < 0 || index >= m_tiles.size() || !Tiles::validRowId(row) || Tiles::automaticRows().contains(row))
        return;
    m_tiles[index].row = row;
    // Its place in the row it left means nothing in the new one.
    m_settings.order.removeAll(m_tiles.at(index).key());
    save();
}

void Backend::setTileColor(int index, const QString &color) {
    if (index < 0 || index >= m_tiles.size() || !QColor::isValidColorName(color))
        return;
    m_tiles[index].color = QColor(color).name();
    save();
}

void Backend::setTileEngine(int index, const QString &engine) {
    if (index < 0 || index >= m_tiles.size() || m_tiles.at(index).kind() != "web")
        return;
    m_tiles[index].engine = engine == "firefox" || engine == "chromium" ? engine : QString();
    save();
}

QString Backend::instanceLockPath() {
    return socketPath() + ".lock";
}

bool Backend::listen() {
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    // The caller holds the instance lock. Probe first for clients from an
    // older version, which did not use that lock.
    if (sendToRunning({}))
        return false;
    QLocalServer::removeServer(socketPath());
    if (!m_server.listen(socketPath()))
        return false;
    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *client = m_server.nextPendingConnection()) {
            client->setReadBufferSize(8193);
            connect(client, &QLocalSocket::readyRead, this, [this, client] {
                QByteArray request;
                if (client->canReadLine()) {
                    request = client->readLine(8193).trimmed();
                } else {
                    // Older Couch clients sent these three commands without a newline.
                    request = client->peek(8193);
                    if (request != "tv" && request != "desktop" && request != "panel") {
                        if (request.size() > 8192)
                            client->abort();
                        return;
                    }
                    client->readAll();
                }
                if (request.size() < 8192) {
                    if (request == "desktop")
                        showDesktop();
                    else if (request == "panel")
                        emit returnRequested();
                    else if (request == "tv")
                        showTv();
                    else if (request == "voice start" || request == "voice stop")
                        emit voiceHoldRequested(request == "voice start");
                    else if (request == "voice toggle")
                        emit voiceToggleRequested();
                    else if (request.startsWith("do "))
                        emit voiceSentenceReceived(QString::fromUtf8(request.mid(3)));
                }
                client->disconnectFromServer();
            });
            connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
        }
    });
    if (m_settings.webEngine == "firefox") {
        m_profile.prepare();
        m_browserProfile.prepare();
    }
    return true;
}

bool Backend::sendToRunning(const QString &request) {
    QLocalSocket socket;
    socket.connectToServer(socketPath());
    if (!socket.waitForConnected(300))
        return false;
    if (request.isEmpty())
        return true;
    socket.write(request.toUtf8() + '\n');
    socket.flush();
    if (socket.bytesToWrite() && !socket.waitForBytesWritten(300))
        return false;
    if (socket.state() != QLocalSocket::UnconnectedState)
        socket.waitForDisconnected(300);
    return true;
}
