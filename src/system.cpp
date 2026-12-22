#include "system.h"

#include <QDir>
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QVariantMap>

#include <algorithm>
#include <csignal>
#include <sys/prctl.h>

namespace {

QString run(const QString &program, const QStringList &arguments, int timeout = 1500) {
    QProcess process;
    // Couch parses all of it, and pactl translates even its JSON.
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("LC_ALL", "C.UTF-8");
    process.setProcessEnvironment(environment);
    process.start(program, arguments);
    if (!process.waitForFinished(timeout)) {
        process.kill();
        return {};
    }
    return QString::fromUtf8(process.readAllStandardOutput());
}

// Output Couch parses is read in the C locale; output it shows as it is
// keeps the user's language (`localized`).
void runAsync(QObject *owner, const QString &program, const QStringList &args,
              int timeout, std::function<void(int, const QString &)> done, bool localized = false) {
    auto *process = new QProcess(owner);
    auto environment = QProcessEnvironment::systemEnvironment();
    if (!localized)
        environment.insert("LC_ALL", "C.UTF-8");
    process->setProcessEnvironment(environment);
    const auto complete = [process, done](int code) {
        process->deleteLater();
        done(code, QString::fromUtf8(process->readAllStandardOutput()));
    };
    QObject::connect(process, &QProcess::finished, owner, [complete](int code, QProcess::ExitStatus status) {
        complete(status == QProcess::NormalExit ? code : -1);
    });
    QObject::connect(process, &QProcess::errorOccurred, owner, [complete](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            complete(-1);
    });
    QTimer::singleShot(timeout, process, [process] {
        if (process->state() != QProcess::NotRunning)
            process->kill();
    });
    process->start(program, args);
}

} // namespace

System::System(QObject *parent) : QObject(parent) {
    // Discovery lists new devices as they answer; ask for the list while it runs.
    m_scanPoll.setInterval(2000);
    connect(&m_scanPoll, &QTimer::timeout, this, &System::listDevices);

    // The weather changes slowly, and wttr.in (which Omarchy's commands
    // ask) is a free service: every half hour, a moment after starting.
    m_weatherPoll.setInterval(30 * 60 * 1000);
    connect(&m_weatherPoll, &QTimer::timeout, this, &System::refreshWeather);
    m_weatherPoll.start();
    QTimer::singleShot(3000, this, &System::refreshWeather);

    m_updatePoll.setInterval(6 * 60 * 60 * 1000);
    connect(&m_updatePoll, &QTimer::timeout, this, &System::checkUpdates);
    QTimer::singleShot(60000, this, [this] {
        if (!m_updatePoll.isActive())
            checkUpdates();
    });

    // The home shows the volume and the mutes, which also change from the
    // keyboard's keys and Omarchy's bar: follow PipeWire's own events, a
    // burst of them read once.
    m_audioSettle.setSingleShot(true);
    m_audioSettle.setInterval(120);
    connect(&m_audioSettle, &QTimer::timeout, this, &System::refreshLevels);
    watchAudio();
    refreshAudio();

    // The home's network glyph, from the same command as Omarchy's bar.
    m_networkPoll.setInterval(10000);
    connect(&m_networkPoll, &QTimer::timeout, this, &System::refreshNetwork);
    m_networkPoll.start();
    refreshNetwork();

    m_wifiPoll.setInterval(10000);
    connect(&m_wifiPoll, &QTimer::timeout, this, [this] { refreshWifi(true); });
    // The Wi-Fi row's hint can wait for the home to be up.
    QTimer::singleShot(3000, this, [this] { refreshWifi(); });
}

QString System::volumeGlyph(int volume, bool muted) {
    // Omarchy's audio panel uses Font Awesome's speakers, the old Waybar
    // set, which read better than Material's at this size in its font.
    char32_t glyph = 0xeee8; // volume_xmark
    if (!muted && volume >= 67)
        glyph = 0xf028; // volume_up
    else if (!muted && volume >= 34)
        glyph = 0xf027; // volume_low (a speaker with one wave)
    else if (!muted && volume > 0)
        glyph = 0xf026; // volume_off (a speaker with no wave)
    return QString(QChar::fromUcs4(glyph));
}

QString System::networkGlyph(const QString &kind, int signal) {
    if (kind == "wifi") {
        // Material's Wi-Fi strengths, empty to full, in fifths.
        static const char32_t strengths[] = {0xf092f, 0xf091f, 0xf0922, 0xf0925, 0xf0928};
        const int index = qBound(0, (qMax(0, signal) + 19) / 20 - 1, 4);
        return QString(QChar::fromUcs4(strengths[index]));
    }
    if (kind == "ethernet")
        return QString(QChar::fromUcs4(0xf0200));
    return QString(QChar::fromUcs4(0xf092e)); // wifi_strength_off_outline
}

void System::parseNetworkStatus(const QString &text, QString *kind, int *signal) {
    const QStringList parts = text.trimmed().split('\t');
    const QString first = parts.value(0);
    *kind = first == "wifi" || first == "ethernet" ? first : QString("disconnected");
    bool ok = false;
    const int value = parts.value(2).toInt(&ok);
    *signal = *kind == "wifi" && ok ? qBound(0, value, 100) : -1;
}

void System::refreshNetwork() {
    runAsync(this, "omarchy-network-status", {}, 5000, [this](int code, const QString &output) {
        QString kind;
        int signal = -1;
        parseNetworkStatus(code == 0 ? output : QString(), &kind, &signal);
        if (kind != m_networkKind || signal != m_networkSignal) {
            m_networkKind = kind;
            m_networkSignal = signal;
            emit networkChanged();
        }
    });
}

bool System::audioEventMatters(const QString &line) {
    // "Event 'change' on sink #56", "Event 'new' on source #80", "Event
    // 'change' on server #-1" (the default device moved). Clients and
    // streams come and go with every sound and never change these.
    static const QRegularExpression expression(R"(^Event '(change|new|remove)' on (sink|source|server) )");
    return expression.match(line).hasMatch();
}

void System::watchAudio() {
    auto *process = m_audioWatch = new QProcess(this);
    process->setStandardErrorFile(QProcess::nullDevice());
    process->setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGTERM); });
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process] {
        bool devicesChanged = false;
        while (process->canReadLine()) {
            const QString line = QString::fromUtf8(process->readLine()).trimmed();
            if (audioEventMatters(line))
                m_audioSettle.start();
            devicesChanged |= line.startsWith("Event 'new' on source ") || line.startsWith("Event 'remove' on source ")
                || line.startsWith("Event 'change' on server ");
        }
        if (devicesChanged)
            refreshAudio();
    });
    // PipeWire restarts (an update, a crash): listen again a moment later.
    const auto again = [this, process] {
        if (m_audioWatch != process)
            return;
        m_audioWatch = nullptr;
        process->deleteLater();
        QTimer::singleShot(5000, this, [this] { watchAudio(); refreshAudio(); });
    };
    connect(process, &QProcess::finished, this, again);
    connect(process, &QProcess::errorOccurred, this, [again](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            again();
    });
    process->start("pactl", {"subscribe"});
}

// Volume and both mutes, without waiting: what the home shows.
void System::refreshLevels() {
    refreshLevel();
    runAsync(this, "wpctl", {"get-volume", "@DEFAULT_AUDIO_SOURCE@"}, 3000, [this](int code, const QString &output) {
        int volume = 0;
        bool muted = false;
        if (code == 0 && parseVolume(output, &volume, &muted) && muted != m_micMuted) {
            m_micMuted = muted;
            emit audioChanged();
        }
    });
}

System::~System() {
    if (m_audioWatch) {
        m_audioWatch->disconnect(this);
        m_audioWatch->kill();
    }

}

// "Volume: 0.45 [MUTED]" from wpctl.
bool System::parseVolume(const QString &text, int *volume, bool *muted) {
    static const QRegularExpression expression(R"(Volume:\s*([0-9.]+)(\s*\[MUTED\])?)");
    const auto match = expression.match(text);
    if (!match.hasMatch())
        return false;
    *volume = qRound(match.captured(1).toDouble() * 100);
    *muted = match.hasCaptured(2) && !match.captured(2).isEmpty();
    return true;
}

void System::refreshAudio() {
    refreshAudio({});
}

void System::refreshAudio(std::function<void(bool)> done) {
    const auto revision = ++m_audioRevision;
    auto *query = new QFutureWatcher<QStringList>(this);
    connect(query, &QFutureWatcherBase::finished, this, [this, query, revision, done] {
        const auto result = query->result();
        query->deleteLater();
        int micVolume = 0;
        bool micMuted = false;
        const bool micKnown = parseVolume(result.at(3), &micVolume, &micMuted);
        const auto sources = QJsonDocument::fromJson(result.at(4).toUtf8());
        const QString defaultSource = result.at(5).trimmed();
        bool microphoneOn = false;
        for (const auto &value : sources.array()) {
            const QString name = value.toObject().value("name").toString();
            if (!name.isEmpty() && name == defaultSource && !name.endsWith(".monitor"))
                microphoneOn = micKnown && !micMuted;
        }
        if (revision == m_audioRevision) {
            parseVolume(result.at(0), &m_volume, &m_muted);
            const auto take = [](AudioChoice &choice, const QList<AudioDevice> &devices, const QString &current) {
                if (devices.isEmpty() && current.isEmpty())
                    return;
                choice.devices = devices;
                // While a change is under way, what was picked stays shown.
                if (choice.busy)
                    return;
                choice.current = current;
                if (choice.tried == current)
                    choice.tried.clear();
            };
            const QString defaultSink = result.at(2).trimmed();
            // A speaker tuning stands in front of the real speakers: picking
            // those would only go around it.
            take(m_outputs, audioDevices(result.at(1).toUtf8(), defaultSink, result.at(6).trimmed()), defaultSink);
            take(m_inputs, audioDevices(result.at(4).toUtf8(), defaultSource), defaultSource);
            if (micKnown)
                m_micMuted = micMuted;
            emit audioChanged();
        }
        if (done)
            done(microphoneOn);
    });
    // PipeWire may start after Couch. Bound each command and keep the UI
    // responsive even while the server is absent.
    query->setFuture(QtConcurrent::run([] {
        return QStringList{run("wpctl", {"get-volume", "@DEFAULT_AUDIO_SINK@"}),
                           run("pactl", {"--format=json", "list", "sinks"}),
                           run("pactl", {"get-default-sink"}),
                           run("wpctl", {"get-volume", "@DEFAULT_AUDIO_SOURCE@"}),
                           run("pactl", {"--format=json", "list", "sources"}),
                           run("pactl", {"get-default-source"}),
                           run("omarchy-audio-tuning", {"fronted-sink"})};
    }));
}

void System::systemAction(const QString &command, const QStringList &args, std::function<void(bool)> done) {
    runAsync(this, command, args, 5000, [this, done](int code, const QString &) {
        if (code != 0)
            emit operationFailed(tr("Could not change the system setting"));
        done(code == 0);
    });
}

void System::enableMicrophone(std::function<void(bool)> done) {
    refreshAudio([this, done](bool on) {
        if (on || m_inputs.devices.isEmpty() || !m_micMuted) {
            done(on);
            return;
        }
        systemAction("omarchy-audio-input-mute", {}, [this, done](bool ok) {
            refreshAudio([done, ok](bool on) { done(ok && on); });
        });
    });
}

void System::changeVolume(int step) {
    enqueueAudioControl({QString("%1%2").arg(step < 0 ? '-' : '+').arg(qAbs(step))});
}

void System::setVolume(int volume) {
    enqueueAudioControl({"set-sink-volume", QString::number(qBound(0, volume, 100)) + '%'});
}

void System::setMuted(bool muted) {
    enqueueAudioControl({"set-sink-mute", muted ? "1" : "0"});
}

void System::enqueueAudioControl(const QStringList &arguments) {
    m_audioControls.enqueue(arguments);
    if (m_audioControls.size() == 1)
        applyAudioControl();
}

void System::applyAudioControl() {
    // Finish each change before the next one reads the sink's volume.
    const auto done = [this](int, const QString &) {
        m_audioControls.dequeue();
        if (m_audioControls.isEmpty())
            refreshLevel();
        else
            applyAudioControl();
    };
    const QStringList arguments = m_audioControls.head();
    if (arguments.size() == 1) {
        runAsync(this, "omarchy-audio-output-volume", arguments, 5000, done);
        return;
    }
    // Omarchy exposes relative volume and mute-toggle. Use the same physical
    // sink for absolute volume and explicit mute states, including with DSP.
    runAsync(this, "omarchy-audio-output-sink", {}, 5000, [this, done, arguments](int code, const QString &output) {
        const QString sink = output.trimmed();
        if (code == 0 && !sink.isEmpty())
            runAsync(this, "pactl", {arguments.at(0), sink, arguments.at(1)}, 5000, done);
        else
            done(code, output);
    });
}

void System::refreshLevel() {
    runAsync(this, "wpctl", {"get-volume", "@DEFAULT_AUDIO_SINK@"}, 3000, [this](int code, const QString &output) {
        if (code == 0 && parseVolume(output, &m_volume, &m_muted))
            emit audioChanged();
    });
}

void System::toggleMute() {
    enqueueAudioControl({"mute-toggle"});
}

QList<System::AudioDevice> System::audioDevices(const QByteArray &json, const QString &current, const QString &skip) {
    QList<AudioDevice> devices;
    for (const auto &value : QJsonDocument::fromJson(json).array()) {
        const auto device = value.toObject();
        const QString name = device.value("name").toString();
        if (name.isEmpty() || name.endsWith(".monitor"))
            continue;
        const auto ports = device.value("ports").toArray();
        const bool plugged = ports.isEmpty() || std::any_of(ports.begin(), ports.end(), [](const QJsonValue &port) {
            return port.toObject().value("availability").toString() != "not available";
        });
        if (name != current && (!plugged || name == skip))
            continue;
        devices << AudioDevice{name, device.value("description").toString(),
                               device.value("properties").toObject().value("object.id").toString()};
    }
    return devices;
}

QString System::AudioChoice::label() const {
    for (const auto &device : devices)
        if (device.name == current)
            return device.label;
    return {};
}

QStringList System::labels(const AudioChoice &choice) {
    QStringList list;
    for (const auto &device : choice.devices)
        list << device.label;
    return list;
}

void System::chooseDevice(AudioChoice &choice, const QString &label) {
    for (const auto &device : std::as_const(choice.devices)) {
        if (device.label != label)
            continue;
        choice.current = choice.tried = device.name;
        emit audioChanged();
        if (!choice.busy)
            applyDevice(choice);
        return;
    }
}

void System::stepDevice(AudioChoice &choice, int direction) {
    const auto at = [&choice](const QString &name) {
        for (qsizetype i = 0; i < choice.devices.size(); ++i)
            if (choice.devices.at(i).name == name)
                return i;
        return qsizetype(-1);
    };
    const auto count = choice.devices.size();
    if (count < 2)
        return;
    qsizetype from = at(choice.tried);
    if (from < 0)
        from = at(choice.current);
    const auto next = from < 0 ? 0 : (from + (direction < 0 ? count - 1 : 1)) % count;
    // Shown at once; quick presses move on from here, and only the last one
    // is applied after the change under way.
    choice.current = choice.tried = choice.devices.at(next).name;
    emit audioChanged();
    if (!choice.busy)
        applyDevice(choice);
}

// Omarchy's commands also move the streams already playing or recording.
void System::applyDevice(AudioChoice &choice) {
    const QString name = choice.current;
    QString id;
    for (const auto &device : std::as_const(choice.devices))
        if (device.name == name)
            id = device.id;
    choice.busy = true;
    systemAction(choice.command, {id, name}, [this, &choice, name](bool) {
        if (choice.current != name) {
            applyDevice(choice);
            return;
        }
        choice.busy = false;
        refreshAudio();
    });
}

// Moves to another output (HDMI, headphones, a Bluetooth speaker).
void System::nextOutput(int direction) {
    stepDevice(m_outputs, direction);
}

// Omarchy keeps the choice as a file; reading it is how its bar knows too.
QString System::stayAwakeFile() {
    return QDir::homePath() + "/.local/state/omarchy/indicators/stay-awake";
}

bool System::stayAwake() const {
    return QFileInfo::exists(stayAwakeFile());
}

void System::toggleStayAwake() {
    systemAction("omarchy-toggle-idle", {"toggle"}, [this](bool) { emit audioChanged(); });
}

void System::toggleMic() {
    systemAction("omarchy-audio-input-mute", {}, [this](bool) { refreshAudio(); });
}

void System::nextInput(int direction) {
    stepDevice(m_inputs, direction);
}

// "Device AA:BB:CC:DD:EE:FF Name" lines; devices already paired are left
// out, and ones that only show an address are not worth offering.
QVariantList System::parseDevices(const QString &text, const QStringList &known) {
    QVariantList devices;
    static const QRegularExpression line(R"(^Device\s+([0-9A-F:]{17})\s+(.+)$)", QRegularExpression::MultilineOption);
    auto it = line.globalMatch(text);
    while (it.hasNext()) {
        const auto match = it.next();
        const QString address = match.captured(1), name = match.captured(2).trimmed();
        if (known.contains(address) || QString(name).replace('-', ':') == address)
            continue;
        devices << QVariantMap{{"address", address}, {"name", name}};
    }
    return devices;
}

// The devices this box already knows, each with whether it is connected now.
QVariantList System::parsePaired(const QString &paired, const QString &connected) {
    QVariantList devices;
    static const QRegularExpression line(R"(^Device\s+([0-9A-F:]{17})\s+(.+)$)", QRegularExpression::MultilineOption);
    auto it = line.globalMatch(paired);
    while (it.hasNext()) {
        const auto match = it.next();
        devices << QVariantMap{{"address", match.captured(1)},
                               {"name", match.captured(2).trimmed()},
                               {"connected", connected.contains(match.captured(1))}};
    }
    return devices;
}

void System::refreshBluetooth() {
    const auto revision = ++m_bluetoothRevision;
    runAsync(this, "bluetoothctl", {"devices", "Paired"}, 1500, [this, revision](int result, const QString &paired) {
        if (revision != m_bluetoothRevision || result != 0)
            return;
        runAsync(this, "bluetoothctl", {"devices", "Connected"}, 1500, [this, revision, paired](int result, const QString &connected) {
            if (revision != m_bluetoothRevision || result != 0)
                return;
            m_paired = parsePaired(paired, connected);
            m_known.clear();
            for (const auto &device : m_paired)
                m_known << device.toMap().value("address").toString();
            emit bluetoothChanged();
        });
    });
}

void System::startScan() {
    if (m_scanning)
        return;
    const auto revision = ++m_scanRevision;
    m_scanning = true;
    m_devices.clear();
    m_bluetoothError.clear();
    emit bluetoothChanged();
    runAsync(this, "omarchy-bluetooth-power", {"on"}, 5000, [this, revision](int result, const QString &) {
        if (revision != m_scanRevision)
            return;
        if (result != 0) {
            m_bluetoothError = tr("Could not start Bluetooth discovery");
            stopScan();
            return;
        }
        refreshBluetooth();
        m_scanPoll.start();
        listDevices();
        runAsync(this, "bluetoothctl", {"--timeout", "60", "scan", "on"}, 62000,
                 [this, revision](int code, const QString &) {
            if (revision != m_scanRevision)
                return;
            if (code != 0)
                m_bluetoothError = tr("Could not start Bluetooth discovery");
            stopScan();
        });
    });
}

void System::stopScan() {
    if (!m_scanning)
        return;
    ++m_scanRevision;
    m_scanning = false;
    m_scanPoll.stop();
    runAsync(this, "bluetoothctl", {"scan", "off"}, 1500, [](int, const QString &) {});
    emit bluetoothChanged();
}

void System::listDevices() {
    if (!m_scanning || m_listingBluetooth)
        return;
    m_listingBluetooth = true;
    const auto revision = m_scanRevision;
    runAsync(this, "bluetoothctl", {"devices"}, 1500, [this, revision](int result, const QString &output) {
        m_listingBluetooth = false;
        if (revision == m_scanRevision && result == 0) {
            m_devices = parseDevices(output, m_known);
            emit bluetoothChanged();
        }
    });
}

void System::deviceAction(const QString &action, const QString &address) {
    static const QRegularExpression valid("^(?:[0-9A-F]{2}:){5}[0-9A-F]{2}$");
    if (!valid.match(address).hasMatch() || !m_busy.isEmpty())
        return;
    m_busy = address;
    m_busyAction = action;
    m_failed.clear();
    emit bluetoothChanged();
    auto finish = [this, action, address](bool worked) {
        m_busy.clear();
        m_busyAction.clear();
        if (!worked)
            m_failed = address;
        if (worked && action == "pair")
            stopScan();
        refreshBluetooth();
        listDevices();
        emit bluetoothChanged();
    };
    auto runAction = [this, action, address, finish](int powerResult, const QString &) {
        if (powerResult != 0) {
            finish(false);
            return;
        }
        runAsync(this, "omarchy-bluetooth-device", {action, address}, 45000,
                 [this, action, address, finish](int result, const QString &) {
            if (result != 0) {
                finish(false);
                return;
            }
            if (action == "forget") {
                runAsync(this, "bluetoothctl", {"devices", "Paired"}, 1500, [address, finish](int result, const QString &output) {
                    finish(result == 0 && !output.contains("Device " + address, Qt::CaseInsensitive));
                });
                return;
            }
            runAsync(this, "bluetoothctl", {"info", address}, 1500, [action, finish](int result, const QString &output) {
                const bool connected = output.contains("Connected: yes");
                const bool verified = output.contains("Connected:")
                    && (action == "disconnect" ? !connected : connected);
                finish(result == 0 && verified && (action != "pair" || output.contains("Paired: yes")));
            });
        });
    };
    if (action == "connect" || action == "pair")
        runAsync(this, "omarchy-bluetooth-power", {"on"}, 5000, runAction);
    else
        runAction(0, {});
}

void System::pair(const QString &address) { deviceAction("pair", address); }
void System::forgetDevice(const QString &address) { deviceAction("forget", address); }

void System::toggleConnection(const QString &address) {
    for (const auto &device : m_paired) {
        const auto entry = device.toMap();
        if (entry.value("address").toString() == address) {
            deviceAction(entry.value("connected").toBool() ? "disconnect" : "connect", address);
            return;
        }
    }
}

QString System::parseUpdateSummary(const QString &text, int exitCode) {
    if (exitCode != 0)
        return {};
    for (const auto &line : text.split('\n')) {
        const QString summary = line.trimmed();
        if (!summary.isEmpty())
            return summary;
    }
    return {};
}

void System::refreshWeather() {
    runAsync(this, "omarchy-weather-status", {}, 15000, [this](int code, const QString &output) {
        const QString weather = code == 0 ? output.trimmed() : QString();
        if (weather != m_weather) {
            m_weather = weather;
            emit weatherChanged();
        }
    }, true);
    runAsync(this, "omarchy-weather-icon", {}, 15000, [this](int code, const QString &output) {
        const QString icon = code == 0 ? output.trimmed() : QString();
        if (icon != m_weatherIcon) {
            m_weatherIcon = icon;
            emit weatherChanged();
        }
    });
}

void System::checkUpdates() {
    if (m_checkingUpdates)
        return;
    m_updatePoll.start();
    m_checkingUpdates = true;
    emit updatesChanged();
    runAsync(this, "omarchy-update-available", {}, 120000, [this](int code, const QString &output) {
        const QString summary = parseUpdateSummary(output, code);
        m_updateChecked = true;
        m_updateCheckFailed = (code != 0 || summary.isEmpty())
                           && !(code == 1 && output.trimmed() == "Omarchy is up to date");
        if (!m_updateCheckFailed)
            m_updateSummary = summary;
        m_checkingUpdates = false;
        if (m_recheckUpdates) {
            m_recheckUpdates = false;
            checkUpdates();
        } else {
            emit updatesChanged();
        }
    });
}

void System::recheckUpdates() {
    if (m_checkingUpdates)
        m_recheckUpdates = true;
    else
        checkUpdates();
}

QStringList System::parseNmcliFields(const QString &line) {
    QStringList fields{QString()};
    for (qsizetype i = 0; i < line.size(); ++i) {
        const QChar ch = line.at(i);
        if (ch == ':')
            fields.append(QString());
        else if (ch == '\\' && i + 1 < line.size())
            fields.last().append(line.at(++i));
        else
            fields.last().append(ch);
    }
    return fields;
}

QList<QPair<QString, QString>> System::parseWifiProfiles(const QString &text) {
    QList<QPair<QString, QString>> profiles;
    for (const auto &line : text.split('\n', Qt::SkipEmptyParts)) {
        const auto fields = parseNmcliFields(line);
        if (fields.size() == 3 && (fields.first() == "802-11-wireless" || fields.first() == "wifi")
            && !fields.at(1).isEmpty() && !fields.at(2).isEmpty())
            profiles.append({fields.at(1), fields.at(2)});
    }
    return profiles;
}

QVariantList System::parseWifiNetworks(const QString &text, const QHash<QString, QString> &saved,
                                       QHash<QString, QString> *activeDevices) {
    QHash<QString, QVariantMap> networks;
    if (activeDevices)
        activeDevices->clear();
    for (const auto &line : text.split('\n', Qt::SkipEmptyParts)) {
        const auto fields = parseNmcliFields(line);
        if (fields.size() != 5 || fields.at(1).isEmpty())
            continue;
        const QString ssid = fields.at(1);
        bool validSignal = false;
        const int signal = fields.at(2).toInt(&validSignal);
        if (!validSignal || signal < 0 || signal > 100)
            continue;
        const bool active = fields.at(0) == "*";
        const QString security = fields.at(3);
        if (active && activeDevices)
            activeDevices->insert(ssid, fields.at(4));
        auto &network = networks[ssid];
        // The strongest access point gives the signal, but another one
        // with the same name may be the one we are connected to.
        const bool connected = active || network.value("active").toBool();
        if (network.isEmpty() || signal > network.value("signal").toInt())
            network = {{"ssid", ssid}, {"signal", signal}, {"saved", saved.contains(ssid)},
                       {"secure", !security.isEmpty() && security != "--"}};
        network.insert("active", connected);
    }
    auto sorted = networks.values();
    std::sort(sorted.begin(), sorted.end(), [](const QVariantMap &a, const QVariantMap &b) {
        for (const auto *key : {"active", "saved"})
            if (a.value(key) != b.value(key))
                return a.value(key).toBool();
        if (a.value("signal") != b.value("signal"))
            return a.value("signal").toInt() > b.value("signal").toInt();
        return a.value("ssid").toString() < b.value("ssid").toString();
    });
    QVariantList result;
    for (const auto &network : sorted)
        result << network;
    return result;
}

void System::nmcli(const QStringList &args, std::function<void(bool, const QString &)> done, int wait) {
    QStringList options{"-t", "-e", "yes", "--wait", QString::number(wait)};
    runAsync(this, "nmcli", options + args, (wait + 2) * 1000,
             [done](int code, const QString &output) { done(code == 0, output); });
}

void System::refreshWifi() { refreshWifi(false); }

void System::startWifiScan() {
    m_wifiPoll.start();
    m_wifiRescanPending = true;
    refreshWifi(true);
}

void System::stopWifiScan() {
    m_wifiPoll.stop();
    m_wifiRescanPending = false;
    m_wifiScanning = false;
    emit wifiChanged();
}

void System::refreshWifi(bool rescan) {
    if (m_wifiRefreshing || (!m_wifiBusy.isEmpty() && !m_wifiActionFinished))
        return;
    rescan = rescan || m_wifiRescanPending;
    m_wifiRescanPending = false;
    m_wifiRefreshing = true;
    nmcli({"-f", "TYPE", "device", "status"}, [this, rescan](bool ok, const QString &output) {
        if (!ok) {
            finishWifiRefresh();
            return;
        }
        m_wifiPresent = output.split('\n').contains("wifi");
        if (!m_wifiPresent) {
            m_wifiOn = false;
            finishWifiRefresh();
            return;
        }
        nmcli({"radio", "wifi"}, [this, rescan](bool ok, const QString &output) {
            if (!ok) {
                finishWifiRefresh();
                return;
            }
            m_wifiOn = output.trimmed() == "enabled";
            if (!m_wifiOn) {
                finishWifiRefresh();
                return;
            }
            nmcli({"-f", "TYPE,UUID,NAME", "connection", "show"}, [this, rescan](bool ok, const QString &output) {
                const auto profiles = parseWifiProfiles(output);
                const auto names = ok ? QHash<QString, QString>() : m_wifiProfiles;
                if ((rescan || m_wifiRescanPending) && m_wifiPoll.isActive() && !m_pendingWifiAction) {
                    m_wifiRescanPending = false;
                    m_wifiScanning = true;
                    emit wifiChanged();
                    nmcli({"device", "wifi", "rescan"}, [this, profiles, names](bool ok, const QString &) {
                        if (!ok && m_wifiFailed.isEmpty())
                            m_wifiFailed = "scan";
                        else if (ok && m_wifiFailed == "scan")
                            m_wifiFailed.clear();
                        readWifiProfiles(profiles, 0, names);
                    });
                } else {
                    readWifiProfiles(profiles, 0, names);
                }
            });
        });
    });
}

void System::readWifiProfiles(const QList<QPair<QString, QString>> &profiles, qsizetype index,
                              QHash<QString, QString> names) {
    if (m_pendingWifiAction) {
        finishWifiRefresh();
        return;
    }
    if (index == profiles.size()) {
        listWifiNetworks(names);
        return;
    }
    // A connection profile can be renamed without changing which SSID it joins.
    const auto &profile = profiles.at(index);
    nmcli({"-m", "tabular", "-g", "802-11-wireless.ssid", "connection", "show", "uuid", profile.first},
          [this, profiles, index, names = std::move(names)](bool ok, const QString &output) mutable {
        const QString ssid = parseNmcliFields(output.section('\n', 0, 0)).first();
        if (ok && !ssid.isEmpty() && !names.contains(ssid))
            names.insert(ssid, profiles.at(index).first);
        readWifiProfiles(profiles, index + 1, std::move(names));
    });
}

void System::listWifiNetworks(const QHash<QString, QString> &profiles) {
    nmcli({"-f", "IN-USE,SSID,SIGNAL,SECURITY,DEVICE", "device", "wifi", "list", "--rescan", "no"},
          [this, profiles](bool ok, const QString &output) {
        if (ok) {
            m_wifiProfiles = profiles;
            m_wifiNetworks = parseWifiNetworks(output, m_wifiProfiles, &m_wifiActiveDevices);
            m_wifiConnected.clear();
            if (!m_wifiNetworks.isEmpty()) {
                const auto first = m_wifiNetworks.first().toMap();
                if (first.value("active").toBool())
                    m_wifiConnected = first.value("ssid").toString();
            }
        }
        finishWifiRefresh();
    });
}

void System::finishWifiRefresh() {
    if (!m_wifiOn) {
        m_wifiNetworks.clear();
        m_wifiConnected.clear();
        m_wifiActiveDevices.clear();
    }
    if (m_wifiActionFinished) {
        m_wifiActionFinished = false;
        m_wifiBusy.clear();
    }
    m_wifiRefreshing = false;
    m_wifiScanning = false;
    emit wifiChanged();
    auto action = std::move(m_pendingWifiAction);
    m_pendingWifiAction = {};
    if (action)
        action();
    else if (m_wifiRescanPending)
        refreshWifi(true);
}

void System::wifiAction(const QString &action, const QString &ssid, const QStringList &args) {
    if (!m_wifiBusy.isEmpty())
        return;
    m_wifiBusy = action;
    m_wifiTarget = ssid;
    m_wifiFailed.clear();
    emit wifiChanged();
    const auto run = [this, action, args] {
        nmcli(args, [this, action](bool ok, const QString &) {
            m_wifiActionFinished = true;
            if (!ok)
                m_wifiFailed = action;
            refreshWifi(action == "radio");
        }, 30);
    };
    if (m_wifiRefreshing)
        m_pendingWifiAction = run;
    else
        run();
}

void System::toggleWifi() {
    if (m_wifiPresent)
        wifiAction("radio", {}, {"radio", "wifi", m_wifiOn ? "off" : "on"});
}

void System::connectWifi(const QString &ssid) {
    if (!m_wifiOn || m_wifiActiveDevices.contains(ssid))
        return;
    for (const auto &entry : m_wifiNetworks) {
        const auto network = entry.toMap();
        if (network.value("ssid").toString() != ssid)
            continue;
        if (m_wifiProfiles.contains(ssid))
            wifiAction("connect", ssid, {"connection", "up", "uuid", m_wifiProfiles.value(ssid)});
        else if (!network.value("secure").toBool())
            wifiAction("connect", ssid, {"device", "wifi", "connect", ssid});
        return;
    }
}

void System::connectWithPassword(const QString &ssid, const QString &password) {
    if (m_wifiOn && !ssid.isEmpty() && !password.isEmpty() && !m_wifiActiveDevices.contains(ssid))
        wifiAction("connect", ssid, {"device", "wifi", "connect", ssid, "password", password});
}

void System::disconnectWifi(const QString &ssid) {
    const QString device = m_wifiActiveDevices.value(ssid);
    if (!device.isEmpty())
        wifiAction("disconnect", ssid, {"device", "disconnect", device});
}

void System::forgetWifi(const QString &ssid) {
    const QString uuid = m_wifiProfiles.value(ssid);
    if (!uuid.isEmpty())
        wifiAction("forget", ssid, {"connection", "delete", "uuid", uuid});
}
