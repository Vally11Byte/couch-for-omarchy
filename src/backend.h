#pragma once

#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QHash>
#include <QSet>
#include <QLocalServer>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QVariantList>

#include <functional>

#include "jobs.h"
#include "hyprland.h"
#include "intents.h"
#include "pointer.h"
#include "assistant.h"
#include "tiles.h"
#include "webprofile.h"

class System;

// Couch's job: show the tiles, start what the user picks full screen, come
// back when it closes or when the user asks for the TV again, and let the
// user add, move, and remove tiles from the couch.
class QProcess;

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList tiles READ tiles NOTIFY tilesChanged)
    Q_PROPERTY(QString configPath READ configPath CONSTANT)
    Q_PROPERTY(QString configError READ configError NOTIFY tilesChanged)
    Q_PROPERTY(QString launching READ launching NOTIFY launchingChanged)
    Q_PROPERTY(QString returnCombo READ returnComboLabel NOTIFY tilesChanged)
    Q_PROPERTY(QString webEngine READ webEngine WRITE setWebEngine NOTIFY tilesChanged)
    Q_PROPERTY(QString ublock READ ublock NOTIFY ublockChanged)
    Q_PROPERTY(QVariantList games READ games NOTIFY gamesChanged)
    // Apps open right now, the one used last first:
    // { name, icon, color, art, thumb }.
    Q_PROPERTY(QVariantList running READ running NOTIFY runningChanged)
    Q_PROPERTY(bool showWallpaper READ showWallpaper WRITE setShowWallpaper NOTIFY tilesChanged)
    Q_PROPERTY(QString sounds READ sounds WRITE setSounds NOTIFY tilesChanged)
    Q_PROPERTY(QString wallpaperBlur READ wallpaperBlur WRITE setWallpaperBlur NOTIFY tilesChanged)
    Q_PROPERTY(bool pauseOnLeave READ pauseOnLeave WRITE setPauseOnLeave NOTIFY tilesChanged)
    // Couch is made for Omarchy and uses its commands; without it, the home
    // says so instead of half working.
    Q_PROPERTY(bool onOmarchy READ onOmarchy CONSTANT)
    Q_PROPERTY(bool screensaver READ screensaver NOTIFY screensaverChanged)
    Q_PROPERTY(int screensaverMinutes READ screensaverMinutes WRITE setScreensaverMinutes NOTIFY tilesChanged)
    Q_PROPERTY(int sleepMinutes READ sleepMinutes WRITE setSleepMinutes NOTIFY tilesChanged)
    // The panel over an app (AppPanel.qml): shown when the return combo is
    // held inside one of Couch's apps, which stays on screen behind it.
    Q_PROPERTY(bool panelShown READ panelShown NOTIFY panelChanged)
    // The user's own close-window shortcut, for the help; empty if unknown.
    Q_PROPERTY(QString closeShortcut READ closeShortcut NOTIFY closeShortcutChanged)
    Q_PROPERTY(bool quitting READ quitting CONSTANT)
    // The app under the panel: its place in `running` (-1 when none).
    Q_PROPERTY(int panelIndex READ panelIndex NOTIFY panelChanged)
    // The page the panel opens on ("" or "help").
    Q_PROPERTY(QString panelStartPage READ panelStartPage NOTIFY panelChanged)
    Q_PROPERTY(bool keyboardShown READ keyboardShown NOTIFY keyboardChanged)
    Q_PROPERTY(bool wakeToTv READ wakeToTv WRITE setWakeToTv NOTIFY tilesChanged)
    Q_PROPERTY(bool guideButton READ guideButton WRITE setGuideButton NOTIFY tilesChanged)
    Q_PROPERTY(bool remoteKeys READ remoteKeys WRITE setRemoteKeys NOTIFY tilesChanged)
    // "superwhisper" or "voxtype", and whether Superwhisper may use its cloud.
    Q_PROPERTY(QString voiceEngine READ voiceEngine WRITE setVoiceEngine NOTIFY tilesChanged)
    Q_PROPERTY(bool voiceCloud READ voiceCloud WRITE setVoiceCloud NOTIFY tilesChanged)
    Q_PROPERTY(bool speakAnswers READ speakAnswers WRITE setSpeakAnswers NOTIFY tilesChanged)
    Q_PROPERTY(QString speakVoice READ speakVoice WRITE setSpeakVoice NOTIFY tilesChanged)
    Q_PROPERTY(int speakSpeed READ speakSpeed WRITE setSpeakSpeed NOTIFY tilesChanged)
    Q_PROPERTY(bool conciseAnswers READ conciseAnswers WRITE setConciseAnswers NOTIFY tilesChanged)
    // The AI models added, as name and server; tokens stay out of the interface.
    Q_PROPERTY(QVariantList aiModels READ aiModels NOTIFY tilesChanged)
    Q_PROPERTY(bool aiScene READ aiScene WRITE setAiScene NOTIFY tilesChanged)
    Q_PROPERTY(bool aiScreen READ aiScreen WRITE setAiScreen NOTIFY tilesChanged)
    Q_PROPERTY(QString appLanguage READ appLanguage WRITE setAppLanguage NOTIFY tilesChanged)
    Q_PROPERTY(QString searchUrl READ searchUrl WRITE setSearchUrl NOTIFY tilesChanged)
    Q_PROPERTY(int aiModel READ aiModel WRITE setAiModel NOTIFY tilesChanged)
    // The interface's size in percent, and the edge margin for overscan in
    // percent of the screen; the home and the panel follow them live.
    Q_PROPERTY(int uiScale READ uiScale WRITE setUiScale NOTIFY tilesChanged)
    Q_PROPERTY(double overscan READ overscan WRITE setOverscan NOTIFY tilesChanged)
    Q_PROPERTY(bool tourDone READ tourDone WRITE setTourDone NOTIFY tilesChanged)
    Q_PROPERTY(QString notesSeen READ notesSeen WRITE setNotesSeen NOTIFY tilesChanged)
    // The first-run offer: what is still to set up in Omarchy for a TV box.
    Q_PROPERTY(bool setupNeeded READ setupNeeded NOTIFY setupChanged)
    // A remote's Home key is bound in Hyprland, so it works inside apps too.
    // sudo waits for a password in a terminal Couch opened.
    Q_PROPERTY(bool passwordAsked READ passwordAsked NOTIFY passwordAskedChanged)
    Q_PROPERTY(bool remoteKeyBound READ remoteKeyBound NOTIFY remoteKeyBoundChanged)
    Q_PROPERTY(bool mouseMode READ mouseMode NOTIFY mouseModeChanged)

public:
    explicit Backend(const QString &configPath = {}, QObject *parent = nullptr, const QString &dataDirectory = {});

    QVariantList tiles() const;
    QString configPath() const { return m_configPath; }
    QString configError() const { return m_configError; }
    QString launching() const { return m_launching; }
    Tiles::Settings settings() const { return m_settings; }
    QList<Tile> tileList() const { return m_tiles; }
    QString returnComboLabel() const;
    QString webEngine() const { return m_settings.webEngine; }
    void setWebEngine(const QString &engine);
    QString ublock() const { return m_profile.ublock(); }
    QVariantList games() const { return m_games; }
    QVariantList running() const;
    bool pauseOnLeave() const { return m_settings.pauseOnLeave; }
    static bool onOmarchy();
    void setPauseOnLeave(bool on);
    // How Kodi, which the desktop's media controls do not reach, is told to
    // play or pause; it answers whether it could.
    // What has to happen before the PC sleeps (the TV turned off); it then
    // calls the function it is given.
    void setBeforeSleep(std::function<void(std::function<void()>)> before) { m_beforeSleep = std::move(before); }
    void setKodiMedia(std::function<void(const QString &, std::function<void(bool)>)> media) { m_kodiMedia = std::move(media); }
    bool showWallpaper() const { return m_settings.showWallpaper; }
    void setShowWallpaper(bool on);
    QString wallpaperBlur() const { return m_settings.wallpaperBlur; }
    void setWallpaperBlur(const QString &blur);
    QString sounds() const { return m_settings.sounds; }
    void setSounds(const QString &style);
    bool screensaver() const { return !m_screensavers.isEmpty(); }
    int screensaverMinutes() const { return m_settings.screensaverMinutes; }
    int sleepMinutes() const { return m_settings.sleepMinutes; }
    void setScreensaverMinutes(int minutes);
    void setSleepMinutes(int minutes);
    bool panelShown() const { return m_panelShown; }
    QString panelStartPage() const { return m_panelStartPage; }
    Q_INVOKABLE void showHelp();
    QString closeShortcut() const { return m_closeShortcut; }
    bool quitting() const { return m_quitting; }
    // Leaving Couch on purpose (Quit, or its window closed): with
    // closeApps, the apps it opened are asked to close first, since they
    // would otherwise be left on a workspace nobody sees.
    Q_INVOKABLE void quit(bool closeApps);
    int panelIndex() const;
    bool keyboardShown() const { return !m_keyboardWindow.isEmpty(); }
    bool wakeToTv() const { return m_settings.wakeToTv; }
    void setWakeToTv(bool on);
    bool guideButton() const { return m_settings.guideButton; }
    bool remoteKeys() const { return m_settings.remoteKeys; }
    // On adds the keys that are missing (Hyprland::remoteKeys) to couch.lua,
    // off takes them away.
    void setRemoteKeys(bool on);
    QString voiceEngine() const { return m_settings.voiceEngine; }
    void setVoiceEngine(const QString &engine);
    bool voiceCloud() const { return m_settings.voiceCloud; }
    void setVoiceCloud(bool on);
    bool speakAnswers() const { return m_settings.speakAnswers; }
    void setSpeakAnswers(bool on);
    QString speakVoice() const { return m_settings.speakVoice; }
    QString speechLanguage() const { return m_settings.speechLanguage; }
    QString appLanguage() const { return m_settings.appLanguage; }
    void setAppLanguage(const QString &language);
    Q_INVOKABLE void setSpeechLanguage(const QString &language);
    void setSpeakVoice(const QString &voice);
    int speakSpeed() const { return m_settings.speakSpeed; }
    void setSpeakSpeed(int percent);
    bool conciseAnswers() const { return m_settings.conciseAnswers; }
    void setConciseAnswers(bool on);
    QVariantList aiModels() const;
    int aiModel() const { return m_settings.aiModel; }
    void setAiModel(int index);
    bool aiScene() const { return m_settings.aiScene; }
    bool aiScreen() const { return m_settings.aiScreen; }
    // A picture of the window in front as JPEG, small enough for a model;
    // empty if it cannot be taken.
    void captureScreen(std::function<void(QByteArray)> done);
    void setAiScene(bool on);
    void setAiScreen(bool on);
    QString searchUrl() const { return m_settings.searchUrl; }
    void setSearchUrl(const QString &url);
    // What is open and playing, for the assistant; `done` within a second.
    void scene(std::function<void(const Assistant::Scene &)> done);
    // Adds a model and makes it the one that answers.
    Q_INVOKABLE void addAiModel(const QString &url, const QString &token, const QString &model);
    Q_INVOKABLE void removeAiModel(int index);
    // A token is long: copied on the desktop, it is pasted here.
    Q_INVOKABLE QString clipboardText() const;
    // Opens a text file in Omarchy's editor, as an app over Couch.
    void editText(const QString &path, const QString &name);
    void setGuideButton(bool on);
    int uiScale() const { return m_settings.uiScale; }
    void setUiScale(int percent);
    double overscan() const { return m_settings.overscan; }
    void setOverscan(double percent);
    bool tourDone() const { return m_settings.tourDone; }
    void setTourDone(bool done);
    QString notesSeen() const { return m_settings.notesSeen; }
    void setNotesSeen(const QString &version);
    // The first-run questions not yet answered or skipped.
    bool setupNeeded() const;
    // No window rule or shortcut for Couch in Hyprland yet.
    // Omarchy would still lock or start its screensaver while the
    // controller is in use, since its idle timer does not see it.
    // Writes ~/.config/hypr/couch.lua (loaded from hyprland.lua) and/or
    // turns off Omarchy's idle lock and screensaver; either way the offer
    // is not shown again.
    Q_INVOKABLE void finishSetup(bool hyprland);
    // Installs and downloads in the background.
    Jobs *jobs() { return &m_jobs; }
    bool passwordAsked() const { return m_passwordAsked; }
    // A film in one of the TV's own apps is no time for the screensaver, or
    // for a sleep that turns the TV off.
    void setTvApp(bool shown);
    // Installs what an HDMI-CEC adapter needs.
    Q_INVOKABLE void openCecSetup();
    // The start of this PC's address at home ("192.168.1."), to type less.
    Q_INVOKABLE QString lanPrefix() const;
    bool remoteKeyBound() const { return m_remoteKeyBound; }
    // YouTube's TV page is in front, which the controller drives with keys.
    bool tvPageInFront() const;
    // The Guide button acts like the return combo, unless the app in front
    // wants it itself: Steam and its games, and Moonlight, which passes it
    // to Steam on the PC it streams from.
    bool guideForCouch() const;
    void remoteMedia(const QString &key);
    // logind's word that the machine is about to sleep (true) or woke up.
    void sleeping(bool before);
    bool mouseMode() const { return !m_mouseWindow.isEmpty(); }
    void checkPointer();
    Pointer &pointer() { return m_pointer; }
    Q_INVOKABLE void showKeyboard();
    Q_INVOKABLE void hideKeyboard();
    Q_INVOKABLE void toggleMouseMode();

    // A second `couch` hands its request to the running one.
    static QString instanceLockPath();
    bool listen();
    static bool sendToRunning(const QString &request);

    Q_INVOKABLE void activate(int index);
    Q_INVOKABLE void openTerminal();
    Q_INVOKABLE void openSystemUpdate();
    // Couch's own update when it needs the password: bin/install in a terminal.
    void openCouchInstall(const QString &command);
    // Runs one of Voice's setups (Voice::setupNeeded), in the background.
    Q_INVOKABLE void openVoiceSetup(const QString &task);
    // Voxtype set up English only while Couch speaks another language:
    // switch it to the multilingual model and that language.
    Q_INVOKABLE void openVoiceLanguage(const QString &language);
    // What to tell the user; empty when nothing by that name can be opened.
    // Opens what has this name, or asks which one of several.
    QString openByVoice(const QString &name);
    QString executeVoice(Intents::Action action, const QString &argument, System &system);
    // Files, opened in a folder (a USB stick's), covering the screen like the others.
    Q_INVOKABLE void openFolder(const QString &name, const QString &path);
    // A page of the web, in the browser of the home's sites.
    Q_INVOKABLE void openAddress(const QString &address);
    // Any program (mpv on a file, an image viewer) opened like a tile: full
    // screen on the TV, listed under In progress, and Home again when it closes.
    // An app's window already open (Kodi started outside Couch), by its
    // class: brought to the TV full screen. False when there is none.
    Q_INVOKABLE bool focusApp(const QString &windowClass);
    Q_INVOKABLE void openCommand(const QString &name, const QString &icon, const QStringList &arguments);
    Q_INVOKABLE bool playGame(const QString &id);
    Q_INVOKABLE void reloadGames();

    // Any input on the home screen; it holds the screensaver off.
    Q_INVOKABLE void noteInput();
    // Ends the screensaver; true when one was showing, so the press that
    // woke the screen does nothing else.
    Q_INVOKABLE bool wake();
    Q_INVOKABLE void power(const QString &what);
    Q_INVOKABLE void showDesktop();
    Q_INVOKABLE void showTv();
    // Leaves the TV's workspace for the one used before it (or the desktop
    // one), so closing Couch does not strand the screen on an empty one.
    void leaveWorkspace();
    void prepareUi(std::function<void()> ready);
    // At start: show the TV as soon as Hyprland maps Couch's window (or go
    // to the desktop, for `couch desktop`).
    void showWhenMapped(bool tv);

    // What can be added, for the + screen.
    Q_INVOKABLE QVariantList installedApps() const;
    Q_PROPERTY(QVariantList packages READ packages NOTIFY packagesChanged)
    // Packages to install, as Omarchy finds them: pacman's search, the
    // closest names first. The results come in packages.
    Q_INVOKABLE void searchPackages(const QString &words);
    QVariantList packages() const { return m_packages; }
    // Installs in Omarchy's terminal; once it closes, the app's tile goes
    // to `row`. Already installed, the tile goes there at once.
    Q_INVOKABLE void installPackage(const QString &package, const QString &row = {});
    // Only what Couch installed, so nothing the system needs goes this way.
    Q_INVOKABLE QString couchPackage(const QString &app) const { return m_settings.couchPackages.value(app); }
    Q_INVOKABLE void uninstallApp(const QString &app);
    // Couch itself, with bin/uninstall; it quits once that is done.
    Q_INVOKABLE void uninstallCouch(bool deleteData);
    // What the job runs, for bash; `source` is the checkout Couch was built from.
    static QByteArray uninstallScript(const QString &source, qint64 pid, bool deleteData);
    Q_INVOKABLE QVariantList webServices() const;
    Q_INVOKABLE bool validUrl(const QString &url) const { return Tiles::validUrl(normalizeUrl(url)); }

    // Editing the tiles. Each change is saved to the config file at once.
    // `row` is "apps" or "games"; empty lets Couch decide.
    Q_INVOKABLE void addApp(const QString &id, const QString &row = {});
    Q_INVOKABLE void addWeb(const QString &name, const QString &url, const QString &iconSlug = {},
                            const QString &color = {}, const QString &engine = {}, const QString &row = {});
    // A tile that opens one of the TV's own apps ("Netflix (TV)"), in 4K
    // and HDR where the TV can, through TV control.
    // `slug` names the service's logo in Dashboard Icons, when it has one.
    Q_INVOKABLE void addTvApp(const QString &id, const QString &name, const QString &row = {}, const QString &slug = {});
    Q_INVOKABLE void addBuiltin(const QString &action, const QString &row = {});
    Q_INVOKABLE void setTileRow(int index, const QString &row);
    Q_INVOKABLE void removeTile(int index);
    // A home row's keys in the user's order, and keeping a new one.
    Q_INVOKABLE QStringList arranged(const QStringList &natural) const { return Tiles::arranged(natural, m_settings.order); }
    Q_INVOKABLE bool arrange(const QStringList &row);
    Q_INVOKABLE void setTileColor(int index, const QString &color);
    Q_INVOKABLE void setTileEngine(int index, const QString &engine);
    Q_INVOKABLE void closeApp(int index);
    Q_INVOKABLE void resume(int index);
    Q_INVOKABLE void closeRunning(int index);
    // For an app that ignores Close: the window's process is asked to end,
    // and killed if it is still there a few seconds later.
    Q_INVOKABLE void forceCloseRunning(int index);
    Q_INVOKABLE void forceCloseApp(int index);

    // The return combo held while another window is in front: over one of
    // Couch's apps it opens the panel, and held again (or anywhere else) it
    // brings the TV back.
    Q_INVOKABLE void returnFromApp();
    Q_INVOKABLE void hidePanel();
    // Leaves the panel for the home screen.
    Q_INVOKABLE void panelHome();

    static QString normalizeUrl(const QString &url);

signals:
    void tilesChanged();
    // `couch panel` (a key bound in Hyprland, a remote's Home key): the
    // same as holding the return combo.
    void returnRequested();
    // A TV app tile was opened; TvControl opens it on the TV.
    void tvAppRequested(const QString &id, const QString &name);
    void remoteKeyBoundChanged();
    void passwordAskedChanged();
    void setupChanged();
    void launchingChanged();
    void ublockChanged();
    void settingsRequested();
    void powerRequested();
    void launchFailed(const QString &name);
    void launchError(const QString &name, const QString &reason);
    void launchTimedOut(const QString &name);
    void operationFailed(const QString &message);
    void tileAdded(int index);
    void packagesChanged();
    void gamesChanged();
    void screensaverChanged();
    void runningChanged();
    // Hyprland reloaded its config (a theme switch does that too).
    void configReloaded();
    // The TV came forward; fromApp when the user left an app for it.
    void tvShown(bool fromApp);
    void panelChanged();
    void closeShortcutChanged();
    // Asked to quit while apps are open: the home asks what to do.
    void quitRequested();
    // The home's help, opened on one of its sections.
    void helpRequested(const QString &section);
    void keyboardChanged();
    // Arrows, Enter, or Escape pressed for Couch's keyboard over an app.
    void keyboardKey(const QString &key);
    // A volume key while the TV shows one of its own apps.
    void tvKey(const QString &key);
    void mouseModeChanged();
    void pointerUnavailable();
    void appInputTargetChanged();
    void terminalTaskClosed(const QString &task);
    void voiceSentenceReceived(const QString &sentence);
    // A name said fits several things; and something was opened.
    void choicesOffered(const QList<Offer> &offers);
    void somethingOpened();
    void voiceHoldRequested(bool down);
    void voiceToggleRequested();

private:
    void reload();
    bool launch(const Tile &tile);
    bool save();
    bool writeConfig(const QByteArray &expected, const QByteArray &updated, bool reportConflict);
    void cancelReturn();
    void rememberWorkspace();
    void rememberWorkspace(const QString &current);
    void fetchIcon(const QString &key, const QStringList &urls);
    void claimWorkspace();
    void reclaimFullscreen();
    void findLaunchingWindow(bool allowExisting);
    void setLaunching(const QString &name);
    QString windowFor(const QString &key) const;
    void finishShowTv(bool fromApp);
    void pauseMedia(const QString &window);
    void mediaCommand(const QString &method, bool onlyPlaying = false, const QString &window = {});
    void mprisCommand(const QString &method, bool onlyPlaying, qint64 pid);
    std::function<void(const QString &, std::function<void(bool)>)> m_kodiMedia;
    std::function<void(std::function<void()>)> m_beforeSleep;
    void openTerminalTask(const QString &task, const QString &name, const QString &icon, const QString &command = {});
    void closeWindow(const QString &window);
    void forceClose(const QString &window);
    int runningIndex(const QString &window) const;
    void adoptWindow(const QString &window, bool existing);
    // "In progress" outlives Couch: kept in a file in the runtime folder so
    // a Couch started again (after a crash) picks its apps up again.
    QString runningFile() const;
    void saveRunning();
    void restoreRunning();
    QString appInputTarget() const;
    void enableMouseMode(const QString &window);
    void disableMouseMode();

    QString m_configPath;
    QString m_dataDirectory;
    QString m_configError;
    QByteArray m_configRevision;
    bool m_loadedConfig = false;
    QList<Tile> m_tiles;
    Tiles::Settings m_settings;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QStringList m_voiceSetups;
    Jobs m_jobs;

    Hyprland m_hyprland;
    WebProfile m_profile, m_browserProfile, m_tvProfile;
    QNetworkAccessManager m_network;
    QLocalServer m_server;
    QString m_launching, m_launchingKey;
    Tile m_launchingTile;
    QString m_launchingArt;
    QString m_launchMode = "fullscreen"; // or "covered" (full screen the app is not told of), or empty to leave it
    QTimer m_launchTimeout;
    QString m_closeShortcut;
    bool m_quitting = false;
    QString m_panelStartPage;
    QTimer m_adoptTimer;           // for apps that raise the window they have
    QSet<QString> m_prelaunchWindows;
    QString m_launchUnit, m_launchFlatpak, m_launchProfile, m_resumeBrowser;
    qint64 m_launcherPid = 0;
    bool m_gameScanPending = false;
    quint64 m_launchRevision = 0;
    QStringList m_launchingHints;  // what the launching app's windows are called
    // An app Couch started, while its window is open.
    struct Running {
        QString address, key, name, icon, color, art, thumb;
        qint64 used = 0;
        qint64 opened = 0; // when Couch saw it open, for "open for 40 min"
    };
    QList<Running> m_running; // the one used last first
    void holdIdle();
    void packageTaskClosed(const QString &task);
    void addPackageTile(const QString &package, const QString &row);
    QVariantList m_packages;
    QString m_packageWords;
    int m_packageSearch = 0;              // the newest search; older answers are dropped
    QHash<QString, QString> m_installing; // package → the row its tile goes to
    void giveIdleBack();
    bool m_holdingIdle = false;
    uint m_idleCookie = 0;
    bool m_showing = false;
    int m_waitingForMap = -1; // at start: 1 show the TV, 0 the desktop, -1 done
    QString m_returnWorkspace; // where the screen was before the TV took it
    int m_showGeneration = 0; // tells a late grim from the current one
    QVariantList m_games;
    QTimer m_idle, m_sleep;
    QSet<QString> m_iconRetried;       // web tiles whose icon was looked for again this run
    QSet<QString> m_screensavers;      // its windows, one per monitor
    bool m_panelShown = false;
    Pointer m_pointer;
    QString m_keyboardWindow, m_mouseWindow, m_focusedWindow;
    QString m_panelWindow;             // the app under the panel
    bool m_remoteKeyBound = false;
    static QString terminalFile();
    void watchPassword();
    QTimer m_passwordWatch;
    bool m_passwordAsked = false;
    bool m_tvApp = false, m_powerKeyTaken = false;
    QElapsedTimer m_awake; // since the last wake-up
    quint64 m_wakes = 0, m_powerWakes = 0;
    QTimer m_powerPresses;
    bool m_powerCounts = false;
    void takePowerKey(bool take);
    void sleepFromRemote();
    // Before sleeping: the TV was on screen, on this monitor, with Couch's
    // own window in front (not one of its apps).
    bool m_wakeTv = false, m_wakeRestored = false;
    QString m_wakeWindow; // in front on the TV as the box went to sleep
    int m_wakeFullscreen = 0, m_wakeFullscreenClient = 0;
    QElapsedTimer m_sleepAsked;
    void pauseEverything();
    QString m_wakeMonitor;
    quint64 m_wakeRevision = 0;
    void restoreTvAfterWake();
    void checkRemoteKey();
    // Closes these windows as soon as another app is in front of them.
    void closeOnceBehind(const QStringList &windows, int tries);
    // Brings couch.lua up to date with the settings; `create` writes it even
    // when it is gone, which is how the user undoes it.
    // Couch's rules go to Hyprland at run time, again after each reload,
    // since a reload drops them; what earlier Couches wrote in Hyprland's
    // files is taken back out once.
    void giveHyprlandRules();
    void takeBackHyprlandFiles();
    bool m_rulesPending = true;
};
