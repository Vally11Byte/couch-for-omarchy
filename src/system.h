#pragma once

#include <QHash>
#include <QProcess>
#include <QObject>
#include <QQueue>
#include <QTimer>
#include <QVariantList>

#include <functional>

// The box itself, for the quick panel: volume, audio output, and Bluetooth
// pairing, through Omarchy's commands where it has them. Controllers'
// batteries belong to the Gamepad.
class System : public QObject {
    Q_OBJECT
    Q_PROPERTY(int volume READ volume NOTIFY audioChanged)
    Q_PROPERTY(bool muted READ muted NOTIFY audioChanged)
    Q_PROPERTY(QString output READ output NOTIFY audioChanged)
    Q_PROPERTY(int outputCount READ outputCount NOTIFY audioChanged)
    Q_PROPERTY(bool micMuted READ micMuted NOTIFY audioChanged)
    Q_PROPERTY(QString input READ input NOTIFY audioChanged)
    Q_PROPERTY(int inputCount READ inputCount NOTIFY audioChanged)
    // Glyphs of the theme's Nerd Font, the ones Omarchy's own bar and
    // panels pick, so the home's corner matches the desktop's.
    Q_PROPERTY(QString volumeGlyph READ volumeGlyph NOTIFY audioChanged)
    Q_PROPERTY(QString networkGlyph READ networkGlyph NOTIFY networkChanged)
    Q_PROPERTY(bool online READ online NOTIFY networkChanged)
    // Omarchy's "stay awake" (the coffee cup): no screensaver, lock, or sleep.
    Q_PROPERTY(bool stayAwake READ stayAwake NOTIFY audioChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY bluetoothChanged)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY bluetoothChanged)
    // Paired devices: { address, name, connected }.
    Q_PROPERTY(QVariantList paired READ paired NOTIFY bluetoothChanged)
    // The device an action is running on, which action, and the last one
    // that did not work.
    Q_PROPERTY(QString busy READ busy NOTIFY bluetoothChanged)
    Q_PROPERTY(QString busyAction READ busyAction NOTIFY bluetoothChanged)
    Q_PROPERTY(QString failed READ failed NOTIFY bluetoothChanged)
    Q_PROPERTY(QString bluetoothError READ bluetoothError NOTIFY bluetoothChanged)

    // Omarchy's own weather line and icon, as its bar shows them; empty
    // until known, and when Omarchy has no weather.
    Q_PROPERTY(QString weather READ weather NOTIFY weatherChanged)
    Q_PROPERTY(QString weatherIcon READ weatherIcon NOTIFY weatherChanged)
    Q_PROPERTY(bool updateAvailable READ updateAvailable NOTIFY updatesChanged)
    Q_PROPERTY(bool updateChecked READ updateChecked NOTIFY updatesChanged)
    Q_PROPERTY(bool checkingUpdates READ checkingUpdates NOTIFY updatesChanged)
    Q_PROPERTY(bool updateCheckFailed READ updateCheckFailed NOTIFY updatesChanged)
    Q_PROPERTY(QString updateSummary READ updateSummary NOTIFY updatesChanged)

    Q_PROPERTY(bool wifiPresent READ wifiPresent NOTIFY wifiChanged)
    Q_PROPERTY(bool wifiOn READ wifiOn NOTIFY wifiChanged)
    Q_PROPERTY(bool wifiScanning READ wifiScanning NOTIFY wifiChanged)
    Q_PROPERTY(QString wifiConnected READ wifiConnected NOTIFY wifiChanged)
    Q_PROPERTY(QVariantList wifiNetworks READ wifiNetworks NOTIFY wifiChanged)
    Q_PROPERTY(QString wifiBusy READ wifiBusy NOTIFY wifiChanged)
    Q_PROPERTY(QString wifiTarget READ wifiTarget NOTIFY wifiChanged)
    Q_PROPERTY(QString wifiFailed READ wifiFailed NOTIFY wifiChanged)

public:
    struct AudioDevice {
        QString name, label, id;
    };
    // The outputs or microphones to choose from, out of pactl's JSON list. A
    // jack with nothing plugged in is left out, since the system refuses it,
    // and so is `skip`; the one in use always stays.
    static QList<AudioDevice> audioDevices(const QByteArray &json, const QString &current, const QString &skip = {});

    explicit System(QObject *parent = nullptr);
    ~System() override;

    int volume() const { return m_volume; }
    bool muted() const { return m_muted; }
    QString output() const { return m_outputs.label(); }
    int outputCount() const { return m_outputs.devices.size(); }
    bool micMuted() const { return m_micMuted; }
    QString input() const { return m_inputs.label(); }
    int inputCount() const { return m_inputs.devices.size(); }
    bool stayAwake() const;
    static QString stayAwakeFile();
    bool scanning() const { return m_scanning; }
    QVariantList devices() const { return m_devices; }
    QVariantList paired() const { return m_paired; }
    QString busy() const { return m_busy; }
    QString busyAction() const { return m_busyAction; }
    QString failed() const { return m_failed; }
    QString bluetoothError() const { return m_bluetoothError; }

    Q_INVOKABLE void refreshAudio();
    void enableMicrophone(std::function<void(bool)> done);
    Q_INVOKABLE void changeVolume(int step);
    Q_INVOKABLE void toggleMute();
    void setVolume(int volume);
    void setMuted(bool muted);
    // The outputs and microphones by the names the panel shows, and one of them.
    QStringList outputs() const { return labels(m_outputs); }
    QStringList inputs() const { return labels(m_inputs); }
    void setOutput(const QString &label) { chooseDevice(m_outputs, label); }
    void setInput(const QString &label) { chooseDevice(m_inputs, label); }
    // The next output or microphone, or the previous one with -1.
    Q_INVOKABLE void nextOutput(int direction = 1);
    Q_INVOKABLE void toggleMic();
    Q_INVOKABLE void nextInput(int direction = 1);
    Q_INVOKABLE void toggleStayAwake();

    Q_INVOKABLE void startScan();
    Q_INVOKABLE void stopScan();
    Q_INVOKABLE void refreshBluetooth();
    Q_INVOKABLE void forgetDevice(const QString &address);
    Q_INVOKABLE void pair(const QString &address);
    Q_INVOKABLE void toggleConnection(const QString &address);

    QString weather() const { return m_weather; }
    QString weatherIcon() const { return m_weatherIcon; }
    bool updateAvailable() const { return !m_updateSummary.isEmpty(); }
    bool updateChecked() const { return m_updateChecked; }
    bool checkingUpdates() const { return m_checkingUpdates; }
    bool updateCheckFailed() const { return m_updateCheckFailed; }
    QString updateSummary() const { return m_updateSummary; }
    Q_INVOKABLE void checkUpdates();
    void recheckUpdates();

    bool wifiPresent() const { return m_wifiPresent; }
    bool wifiOn() const { return m_wifiOn; }
    bool wifiScanning() const { return m_wifiScanning; }
    QString wifiConnected() const { return m_wifiConnected; }
    QVariantList wifiNetworks() const { return m_wifiNetworks; }
    QString wifiBusy() const { return m_wifiBusy; }
    QString wifiTarget() const { return m_wifiTarget; }
    QString wifiFailed() const { return m_wifiFailed; }
    Q_INVOKABLE void refreshWifi();
    Q_INVOKABLE void startWifiScan();
    Q_INVOKABLE void stopWifiScan();
    Q_INVOKABLE void toggleWifi();
    Q_INVOKABLE void connectWifi(const QString &ssid);
    Q_INVOKABLE void forgetWifi(const QString &ssid);
    Q_INVOKABLE void disconnectWifi(const QString &ssid);
    Q_INVOKABLE void connectWithPassword(const QString &ssid, const QString &password);

    // Parsers, public for the tests.
    static bool parseVolume(const QString &text, int *volume, bool *muted);
    static QVariantList parseDevices(const QString &text, const QStringList &known);
    static QVariantList parsePaired(const QString &paired, const QString &connected);

    QString volumeGlyph() const { return volumeGlyph(m_volume, m_muted); }
    QString networkGlyph() const { return networkGlyph(m_networkKind, m_networkSignal); }
    bool online() const { return m_networkKind != "disconnected"; }
    static QString volumeGlyph(int volume, bool muted);
    static QString networkGlyph(const QString &kind, int signal);
    // `omarchy-network-status`: "wifi<TAB>name<TAB>signal<TAB>frequency",
    // "ethernet<TAB>device", or "disconnected".
    static void parseNetworkStatus(const QString &text, QString *kind, int *signal);
    // Whether a `pactl subscribe` line can change the volume or a mute.
    static bool audioEventMatters(const QString &line);
    static QString parseUpdateSummary(const QString &text, int exitCode);
    static QStringList parseNmcliFields(const QString &line);
    static QList<QPair<QString, QString>> parseWifiProfiles(const QString &text);
    static QVariantList parseWifiNetworks(const QString &text, const QHash<QString, QString> &saved,
                                          QHash<QString, QString> *activeDevices = nullptr);

signals:
    void audioChanged();
    void operationFailed(const QString &message);
    void bluetoothChanged();
    void updatesChanged();
    void weatherChanged();
    void networkChanged();
    void wifiChanged();

private:
    void refreshLevel();
    void refreshLevels();
    void watchAudio();
    void enqueueAudioControl(const QStringList &arguments);
    void applyAudioControl();
    void listDevices();
    void refreshAudio(std::function<void(bool)> done);
    void systemAction(const QString &command, const QStringList &args, std::function<void(bool)> done);
    quint64 m_audioRevision = 0, m_bluetoothRevision = 0, m_scanRevision = 0;
    bool m_listingBluetooth = false;
    QString m_bluetoothError;
    void deviceAction(const QString &action, const QString &address);

    void nmcli(const QStringList &args, std::function<void(bool, const QString &)> done, int wait = 5);
    void refreshWifi(bool rescan);
    void readWifiProfiles(const QList<QPair<QString, QString>> &profiles, qsizetype index,
                          QHash<QString, QString> names);
    void listWifiNetworks(const QHash<QString, QString> &profiles);
    void finishWifiRefresh();
    void wifiAction(const QString &action, const QString &ssid, const QStringList &args);

    void refreshWeather();
    void refreshNetwork();
    QTimer m_networkPoll;
    QString m_networkKind = "disconnected";
    int m_networkSignal = -1;
    QTimer m_weatherPoll;
    QString m_weather, m_weatherIcon;

    QTimer m_updatePoll;
    QString m_updateSummary;
    bool m_updateChecked = false;
    bool m_checkingUpdates = false, m_updateCheckFailed = false, m_recheckUpdates = false;

    QTimer m_wifiPoll;
    bool m_wifiPresent = false, m_wifiOn = false, m_wifiRefreshing = false, m_wifiScanning = false;
    bool m_wifiRescanPending = false, m_wifiActionFinished = false;
    QString m_wifiConnected, m_wifiBusy, m_wifiTarget, m_wifiFailed;
    QVariantList m_wifiNetworks;
    QHash<QString, QString> m_wifiProfiles, m_wifiActiveDevices;
    std::function<void()> m_pendingWifiAction;

    QQueue<QStringList> m_audioControls;
    QProcess *m_audioWatch = nullptr;
    QTimer m_audioSettle;
    int m_volume = 0;
    bool m_muted = false;
    bool m_micMuted = false;
    struct AudioChoice {
        QString command; // Omarchy's, taking an id and a name
        QList<AudioDevice> devices;
        QString current;
        // The last one asked for, until the system takes it: stepping goes
        // on from there, so one it refuses cannot hold up the others.
        QString tried;
        bool busy = false;
        QString label() const;
    };
    void stepDevice(AudioChoice &choice, int direction);
    void chooseDevice(AudioChoice &choice, const QString &label);
    static QStringList labels(const AudioChoice &choice);
    void applyDevice(AudioChoice &choice);
    AudioChoice m_outputs{"omarchy-audio-output-set-default", {}, {}, {}};
    AudioChoice m_inputs{"omarchy-audio-input-set-default", {}, {}, {}};

    bool m_scanning = false;
    QVariantList m_devices;
    QStringList m_known;
    QVariantList m_paired;
    QString m_busy, m_busyAction, m_failed;
    QTimer m_scanPoll;
};
