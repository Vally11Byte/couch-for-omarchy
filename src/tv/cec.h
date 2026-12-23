#pragma once

#include <QObject>
#include <QProcess>
#include <QTimer>

// HDMI-CEC through a USB adapter (Pulse-Eight and the like), by way of
// libcec's own `cec-client`, run as a child process: Couch needs libcec
// neither to build nor to run, and works as before without it. Couch joins
// the HDMI bus as a playback device, so the TV's remote can drive it and it
// can turn the TV on, put it in standby, and ask for its input.
class Cec : public QObject {
    Q_OBJECT

public:
    explicit Cec(QObject *parent = nullptr);
    ~Cec() override;

    // cec-client is installed (the adapter itself shows once it answers).
    static bool installed();
    // The adapter's port also needs a udev rule, to be opened by the user.
    static bool allowed();
    // Installs both, in a terminal: only for who has an adapter.
    static QByteArray setupScript();
    // An adapter answered and the bus is up.
    bool ready() const { return m_ready; }
    void start();
    void stop();

    void powerOn() { command("on 0"); }
    void standby() { command("standby 0"); }
    // Makes the PC the TV's active source: the TV switches to its input.
    bool activeSource() { return command("as"); }
    void volumeUp() { command("volup"); }
    void volumeDown() { command("voldown"); }
    void mute() { command("mute"); }

    // A remote key from one line of cec-client's log, as Couch names keys
    // ("up", "ok", "back", "home", "play"...), or empty. Pure, for tests.
    static QString keyFromLine(const QString &line);

signals:
    void readyChanged();
    // A key on the TV's remote: "up", "down", "left", "right", "ok",
    // "back", "home", "play", "pause", "stop".
    void keyPressed(const QString &key);

private:
    bool command(const QByteArray &line);
    void onOutput();

    QProcess m_process;
    QByteArray m_pending;
    bool m_ready = false, m_stopping = false;
    int m_failures = 0;
    QTimer m_restart;
};
