#pragma once

#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QPointF>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QSocketNotifier>
#include <QTimer>
#include <QVariantList>
#include <functional>

// Reads game controllers straight from evdev, so Couch needs no SDL and keeps
// hearing the controller while another app has focus (that is how the return
// combo brings the TV back). Logind grants the seat's user access to
// joysticks, so no extra group is needed.
class Gamepad : public QObject {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY devicesChanged)
    Q_PROPERTY(bool denied READ denied NOTIFY devicesChanged)
    // Whether the last press came from a controller rather than from a
    // keyboard, which is also what a remote is: hints name its keys.
    Q_PROPERTY(bool inUse READ inUse NOTIFY inUseChanged)
    // One entry per physical controller, in player order:
    // { player, name, battery (-1 when unknown), charging }.
    Q_PROPERTY(QVariantList controllers READ controllers NOTIFY devicesChanged)

public:
    // Y is Options by another name; it comes last so it does not shift the
    // values after it (L1 once shared X's).
    enum Button { Up, Down, Left, Right, Accept, Back, Menu, Home, Options, X, L1, R1, L3, Select, R3, Y = Options };
    Q_ENUM(Button)

    explicit Gamepad(const QString &inputDirectory = "/dev/input", const QString &udevDirectory = "/run/udev/data",
                     QObject *parent = nullptr, const QString &sysDirectory = "/sys/class/input");
    ~Gamepad() override;

    int count() const { return m_players.size(); }
    bool denied() const { return m_denied; }
    bool inUse() const { return m_inUse; }
    void setInUse(bool inUse);
    QVariantList controllers() const;

    // Turns one evdev event into button presses. Public so tests can feed it.
    void handleEvent(const QString &device, int type, int code, int value);

    // The buttons held together for `holdMs` on one controller that bring the
    // TV back from any app. Names are "a", "b", "x", "y", "select", "start",
    // "guide", "l1", "r1", "l2", "r2", "l3", "r3"; an unknown name makes the
    // result empty.
    static QStringList normalizedCombo(const QStringList &names);
    static QHash<int, int> buttonProfile(const QSet<int> &keys, quint16 vendor, quint16 product);
    // A device udev calls a joystick that is really a controller: it has a
    // controller's buttons, and it is not Steam's virtual copy of one.
    static bool isController(const QSet<int> &keys, quint16 vendor, quint16 product);
    // How long a held direction waits before its next step, the `step`th
    // since it started repeating: slower at first, to stop where wanted,
    // then faster, to cross a long row.
    Q_INVOKABLE static int repeatInterval(int step);
    // What a keyboard key names for `omarchy agent look app --keys`, as a
    // button the window's press() knows: Return is Accept, Escape is Back.
    // Other names (Down, Menu, Setup) pass as they are.
    static QString pressForKey(const QString &key);
    static QList<int> parseCombo(const QStringList &names, QString *unknown = nullptr);
    void setAcceptHandler(std::function<bool()> handler) { m_acceptHandler = std::move(handler); }
    // Asked on each Guide press: true makes Guide act like the held return
    // combo (Couch's setting, and no Steam in front), false leaves it a
    // plain Home press.
    void setGuideHandler(std::function<bool()> handler) { m_guideHandler = std::move(handler); }
    void setMouseInput(bool enabled);
    void setReturnCombo(const QList<int> &codes, int holdMs);

    // What sysfs says about the controller behind one event node.
    struct Info {
        QString physical; // the same for every node of one controller
        QString name;
        int battery = -1;
        bool charging = false;
        int navigationControls = 0;
    };
    static Info readInfo(const QString &sysDirectory, const QString &eventName);

signals:
    void pressed(int button);
    // A let go: on a tile, a short press opens it and a long one its menu.
    void acceptReleased();
    void buttonChanged(int button, bool down, const QString &device);
    // Y held deletes for as long as it is down, and so does A on that key.
    void deleteReleased();
    void inUseChanged();
    void returnRequested();
    void mousePressed(int button);
    void mouseButton(int button, bool pressed);
    void mouseMotion(int dx, int dy, int scrollX, int scrollY);
    void devicesChanged();

private:
    struct Device {
        int fd = -1;
        QSocketNotifier *notifier = nullptr;
        QString eventName;
        struct Axis {
            int minimum = -32768, maximum = 32767, raw = 0;
        };
        Axis axes[4];
        QSet<int> down;             // buttons held on this controller
        QElapsedTimer selectPress, comboPress;
        QHash<int, int> buttonMap;
        int navigationControls = 0;
        bool comboFired = false;
        bool acceptConsumed = false;
    };

    void scan();
    void read(const QString &path);
    void close(const QString &path);
    void direction(const QString &path, int control, int current, int negative, int positive);
    void updateRepeat();
    void updateCombos();
    void emitButton(int code);
    void route(int button);
    void updateMouseTimer();
    void pollMouse();
    void mouseClick(const QString &path, int index, bool pressed);
    void refreshInfo();
    bool isJoystick(const QString &eventName) const;

    QString m_inputDirectory, m_udevDirectory, m_sysDirectory;
    QHash<QString, Device> m_devices;
    // Joysticks to udev that are not controllers; not opened again.
    QSet<QString> m_ignored;
    QHash<QString, Device> m_virtual; // state for events fed by tests
    std::function<bool()> m_acceptHandler;
    std::function<bool()> m_guideHandler;
    bool m_mouseInput = false;
    QTimer m_mouseTimer;
    QPointF m_moveRemainder, m_scrollRemainder;
    QSet<QString> m_clickDevices[2];
    bool m_denied = false;
    bool m_inUse = false;
    QTimer m_scan, m_repeat, m_combo, m_battery;
    int m_repeatStep = 0;
    QFileSystemWatcher m_inputWatcher;
    struct Direction {
        QString path;
        int control;
        int button;
    };
    QList<Direction> m_directions;
    int m_holdMs = 1000;
    QList<int> m_returnCombo;
    bool m_comboLatched = false;

    // Player numbers stay with a controller while it is connected and go to
    // the lowest free slot when a new one arrives, like on a console.
    QHash<QString, int> m_players;    // physical id -> player
    QHash<QString, Info> m_info;      // physical id -> latest info
};
