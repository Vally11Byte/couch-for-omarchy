#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QQueue>
#include <functional>
#include <QLocalSocket>
#include <QRect>
#include <QObject>
#include <QTimer>

// The little of Hyprland that Couch needs: run dispatchers, find its own
// window, and hear when windows open and close.
class Hyprland : public QObject {
    Q_OBJECT

public:
    explicit Hyprland(QObject *parent = nullptr);

    bool running() const { return !m_signature.isEmpty(); }

    // Runs a dispatcher in Hyprland's Lua form (Hyprland with a Lua config,
    // as Omarchy ships it). Requests are queued so steps land in order.
    void dispatch(const QString &lua);
    void reloadConfig();
    // Asks Hyprland for its bindings again; bindingsUpdated follows.
    void refreshBindings();
    void afterDispatch(std::function<void()> done);

    // One request on Hyprland's control socket ("j/clients", "dispatch …"),
    // as hyprctl would send it, without a process; empty without Hyprland.
    static void request(QObject *context, const QString &command, std::function<void(QByteArray)> done);

    // The address ("0x…") of this process's window, or empty.
    QString ownWindow() const;
    void setOwnWindow(const QString &address) { m_ownWindow = address; }
    // The shortcut that closes a window ("Super + W"), read from the user's
    // own bindings by its description, or empty when none says so.
    QString closeShortcut() const;
    static QString shortcutName(int modmask, const QString &key);
    // Every window as (address, class), for finding one an app already had.
    QList<QPair<QString, QString>> clients() const;
    // The process behind a window, or 0.
    qint64 windowPid(const QString &address) const;
    // The name of the workspace a window is on.
    QString windowWorkspace(const QString &address) const;
    // The workspace on screen, by name ("6", or "name:couch" style names
    // come back as "couch"); empty without Hyprland.
    QString activeWorkspace() const;
    // The monitor a workspace is on ("HDMI-A-1"), by its name; empty when
    // the workspace does not exist.
    QString workspaceMonitor(const QString &name) const;
    // The monitors connected now, by name.
    QStringList monitors() const;
    // The class of a window ("steam_app_570"), or empty.
    QString windowClass(const QString &address) const;
    QString windowTitle(const QString &address) const;
    // The keys of a media remote that Couch wants inside apps too, where it
    // has no keyboard: Home opens its panel, the microphone listens, and OK,
    // which few apps know, is Enter. `lines` and `older` are what earlier
    // Couches wrote in Hyprland's files for each, to take back out.
    struct RemoteKey {
        QString key;         // "XF86HomePage"
        QString description; // what tells Couch's binding from another
        QString lines;
        QStringList older;
    };
    static QList<RemoteKey> remoteKeys(const QString &program);
    // A Hyprland file without the remote's keys an earlier Couch wrote in
    // it, for whatever program path; what the user wrote stays.
    static QString withoutRemoteKeys(const QString &lua);
    // What Couch asks of Hyprland, given at run time rather than written in
    // the user's files: its window full screen on its workspace, the blur
    // behind its panels, Super + Alt + T, and the remote's keys named in
    // `remoteKeys`. Running it again first takes back what the last run gave.
    static QString rulesLua(const QString &program, const QStringList &remoteKeys);
    void giveRules(const QString &program, const QStringList &remoteKeys);
    // Takes back what rulesLua gave, as Couch quits: Hyprland would keep it
    // until its next reload, so Couch's keys would work after a quit only
    // sometimes.
    static QString takeBackRulesLua();
    void takeBackRules();
    enum class RemoteBinding { Unknown, Missing, Couch, Conflict };
    RemoteBinding remoteBinding(const RemoteKey &key) const;
    static RemoteBinding remoteBinding(const QJsonArray &bindings, const RemoteKey &key);
    // Apps that want the controller's Guide button for themselves: Steam
    // and its games, and Moonlight, which passes it to Steam on the PC it
    // streams from.
    static bool guideBelongsToApp(const QString &windowClass);
    // The focused window: its address and where it is on screen.
    bool activeWindow(QString *address, QRect *geometry) const;

    // While Couch's keyboard shows over an app, the keys that move on it:
    // arrows, Enter, and Escape, from a keyboard or a remote that acts as one.
    // They come to Couch as events (keyboardKey) and every other key still
    // types into the app. The Lua that takes them, and gives them back.
    static QString keyboardKeysLua(bool take);
    // The key in an event the Lua above sends, or nothing.
    static QString keyboardKey(const QString &name, const QStringList &fields);
    void takeKeyboardKeys(bool take);
    // While the TV shows one of its own apps the volume keys are for it, not
    // for this PC: they come as events (tvKeyPressed). Omarchy's own come
    // back with a reload, which reads whatever the user has them do.
    static QString volumeKeysLua();
    // The window seen on a workspace: the one that covers it, or else the
    // focused one when it is there. Empty when neither is.
    static QJsonObject frontWindow(const QJsonArray &clients, const QString &workspace, const QString &focused);
    QJsonObject frontWindow(const QString &workspace) const { return frontWindow(m_clients, workspace, m_focused); }
    bool hasWindow(const QString &address) const;
    // A remote's power key puts the box to sleep, and the TV with it, while
    // Couch runs; the computer's own power button keeps Omarchy's menu.
    static QString powerKeyLua(bool take);
    // Whether XF86PowerOff is Omarchy's (or Couch's), not another the user gave it.
    bool powerKeyFree() const;
    void takePowerKey(bool take);
    static QString tvKey(const QString &name, const QStringList &fields);
    void takeVolumeKeys(bool take);

    // Splits one line of Hyprland's event socket into its name and fields.
    static bool parseEvent(const QByteArray &line, QString *name, QStringList *fields);

signals:
    void monitorAdded(const QString &name);
    void windowOpened(const QString &address, const QString &windowClass);
    void windowClosed(const QString &address);
    void windowFocused(const QString &address);
    // Hyprland read its config again (a theme switch, a settings change).
    void configReloaded();
    void clientsUpdated();
    void bindingsUpdated();
    void workspaceChanged(const QString &name);
    void keyboardKeyPressed(const QString &key);
    void tvKeyPressed(const QString &key); // "volumeup", "volumedown", "mute", "power"

private:
    void connectEvents();
    void refreshClients();
    void refreshWorkspace();
    void refreshTopology();
    void nextDispatch();
    void enqueue(const QString &command);
    QJsonArray m_clients, m_workspaces, m_monitors, m_bindings;
    bool m_bindingsKnown = false;
    bool m_clientsPending = false, m_clientsDirty = false;
    QString m_focused;
    quint64 m_workspaceRevision = 0;
    struct Dispatch {
        QString command;
        std::function<void()> done;
    };
    QQueue<Dispatch> m_dispatch;
    bool m_dispatching = false;
    QTimer m_poll;

    QString m_signature;
    mutable QString m_ownWindow;  // found once, then known
    QString m_activeWorkspace;    // kept current from workspace events
    QLocalSocket m_events;
    QTimer m_reconnect;
};
