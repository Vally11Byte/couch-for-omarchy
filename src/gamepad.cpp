#include "gamepad.h"
#include "pointer.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QVariantMap>

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

Gamepad::Gamepad(const QString &inputDirectory, const QString &udevDirectory, QObject *parent,
                 const QString &sysDirectory)
    : QObject(parent), m_inputDirectory(inputDirectory), m_udevDirectory(udevDirectory), m_sysDirectory(sysDirectory) {
    // Controllers come and go (Bluetooth, sleep): the kernel adds and removes
    // their nodes in /dev/input, and the watcher says when. udev fills in its
    // database a moment after the node appears, so look again shortly after.
    m_scan.setSingleShot(true);
    m_scan.setInterval(600);
    connect(&m_scan, &QTimer::timeout, this, &Gamepad::scan);
    m_inputWatcher.addPath(m_inputDirectory);
    connect(&m_inputWatcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        scan();
        m_scan.start();
    });

    // A held direction repeats like a held arrow key: a pause, then faster
    // and faster.
    m_repeat.setSingleShot(false);
    connect(&m_repeat, &QTimer::timeout, this, [this] {
        m_repeat.setInterval(repeatInterval(++m_repeatStep));
        if (!m_directions.isEmpty())
            route(m_directions.last().button);
    });

    m_mouseTimer.setInterval(8);
    m_mouseTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_mouseTimer, &QTimer::timeout, this, &Gamepad::pollMouse);

    m_combo.setSingleShot(true);
    connect(&m_combo, &QTimer::timeout, this, &Gamepad::updateCombos);

    // Batteries drain slowly; a look every half minute is plenty.
    m_battery.setInterval(30000);
    connect(&m_battery, &QTimer::timeout, this, &Gamepad::refreshInfo);
    auto *retry = new QTimer(this);
    retry->setInterval(2000);
    connect(retry, &QTimer::timeout, this, &Gamepad::scan);
    retry->start();
    m_battery.start();
    setReturnCombo(parseCombo({"select", "start"}), 1000);

    scan();
}

Gamepad::~Gamepad() {
    for (const auto &path : m_devices.keys())
        close(path);
}

int Gamepad::repeatInterval(int step) {
    double interval = 110;
    for (int i = 1; i < step && interval > 40; ++i)
        interval *= 0.88;
    return qMax(40, qRound(interval));
}

QList<int> Gamepad::parseCombo(const QStringList &names, QString *unknown) {
    // Letters follow the Xbox layout, which is what evdev's codes describe.
    static const QHash<QString, int> codes{
        {"a", BTN_SOUTH}, {"b", BTN_EAST}, {"x", BTN_WEST}, {"y", BTN_NORTH},
        {"select", BTN_SELECT}, {"back", BTN_SELECT}, {"start", BTN_START},
        {"guide", BTN_MODE}, {"home", BTN_MODE},
        {"l1", BTN_TL}, {"r1", BTN_TR}, {"l2", BTN_TL2}, {"r2", BTN_TR2},
        {"l3", BTN_THUMBL}, {"r3", BTN_THUMBR}};
    QList<int> result;
    for (const auto &name : names) {
        const QString key = name.trimmed().toLower();
        if (!codes.contains(key)) {
            if (unknown)
                *unknown = name;
            return {};
        }
        if (!result.contains(codes.value(key)))
            result << codes.value(key);
    }
    return result;
}

QStringList Gamepad::normalizedCombo(const QStringList &names) {
    const auto codes = parseCombo(names);
    if (codes.isEmpty())
        return {"select", "start"};
    static const QStringList canonical{"a", "b", "x", "y", "select", "start", "guide",
                                       "l1", "r1", "l2", "r2", "l3", "r3"};
    const auto canonicalCodes = parseCombo(canonical);
    QStringList result;
    for (int code : codes)
        result << canonical.at(canonicalCodes.indexOf(code));
    return result;
}

QHash<int, int> Gamepad::buttonProfile(const QSet<int> &keys, quint16 vendor, quint16 product) {
    QHash<int, int> map;
    // The legacy DualShock 3 profile uses Sony's button order on the
    // joystick range. Require the whole range so modern kernels keep evdev's map.
    static const QList<int> dualShock3{
        BTN_SELECT, BTN_THUMBL, BTN_THUMBR, BTN_START, BTN_DPAD_UP, BTN_DPAD_RIGHT, BTN_DPAD_DOWN, BTN_DPAD_LEFT,
        BTN_TL2, BTN_TR2, BTN_TL, BTN_TR, BTN_NORTH, BTN_EAST, BTN_SOUTH, BTN_WEST};
    if (vendor == 0x054c && product == 0x0268 && !keys.contains(BTN_SOUTH)) {
        for (qsizetype i = 0; i < dualShock3.size(); ++i)
            if (keys.contains(BTN_TRIGGER + int(i)))
                map.insert(BTN_TRIGGER + int(i), dualShock3.at(i));
        if (map.size() == dualShock3.size())
            return map;
        map.clear();
    }
    // An Xbox controller over Bluetooth without its own driver numbers its
    // buttons in the order of its report, with C and Z left in the gaps:
    // X lands on North and Y on West, the other way round from where they
    // sit. Only that layout lists C and Z with the face buttons.
    if (keys.contains(BTN_C) && keys.contains(BTN_Z) && keys.contains(BTN_NORTH) && keys.contains(BTN_WEST)
        && keys.contains(BTN_SOUTH) && keys.contains(BTN_EAST)) {
        map.insert(BTN_NORTH, BTN_WEST);
        map.insert(BTN_WEST, BTN_NORTH);
    }
    if (!keys.contains(BTN_SOUTH) && keys.contains(BTN_TRIGGER))
        map.insert(BTN_TRIGGER, BTN_SOUTH);
    if (!keys.contains(BTN_EAST) && keys.contains(BTN_THUMB))
        map.insert(BTN_THUMB, BTN_EAST);
    return map;
}

bool Gamepad::isController(const QSet<int> &keys, quint16 vendor, quint16 product) {
    // Steam keeps virtual pads around whether or not a controller is on,
    // and mirrors real ones into them: counting them shows controllers that
    // are not there, and reading them doubles every press. SDL skips them too.
    if (vendor == 0x28de && product == 0x11ff)
        return false;
    // Keyboards' media and power keys sometimes come tagged as a joystick.
    for (int code = BTN_JOYSTICK; code <= BTN_THUMBR; ++code)
        if (keys.contains(code))
            return true;
    return keys.contains(BTN_DPAD_UP) && keys.contains(BTN_DPAD_DOWN);
}

void Gamepad::setReturnCombo(const QList<int> &codes, int holdMs) {
    holdMs = qBound(100, holdMs, 5000);
    if (QSet<int>(codes.begin(), codes.end()) == QSet<int>(m_returnCombo.begin(), m_returnCombo.end())
        && m_holdMs == holdMs)
        return;
    m_returnCombo = codes;
    m_holdMs = holdMs;
    for (auto *devices : {&m_devices, &m_virtual})
        for (auto &device : *devices)
            device.comboPress.invalidate();
    updateCombos();
}

void Gamepad::updateCombos() {
    int remaining = m_holdMs + 1;
    bool holding = false;
    bool fired = false;
    for (auto *devices : {&m_devices, &m_virtual}) {
        for (auto &device : *devices) {
            if (!device.comboPress.isValid())
                continue;
            holding = true;
            if (device.comboFired)
                continue;
            const int delay = m_holdMs - device.comboPress.elapsed();
            if (delay > 0) {
                remaining = qMin(remaining, delay);
                continue;
            }
            device.comboFired = true;
            fired = true;
        }
    }
    if (!holding) {
        m_combo.stop();
        m_comboLatched = false;
        return;
    }
    if (!m_comboLatched && fired) {
        m_comboLatched = true;
        for (auto *devices : {&m_devices, &m_virtual})
            for (auto &device : *devices)
                if (device.comboPress.isValid())
                    device.comboFired = true;
        emit returnRequested();
    }
    if (remaining <= m_holdMs)
        m_combo.start(remaining);
    else
        m_combo.stop();
}

namespace {

enum Navigation { Directions = 1, Confirm = 2, Cancel = 4 };

constexpr int stickAxes[] = {ABS_X, ABS_Y, ABS_RX, ABS_RY};

QString readFile(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
}

} // namespace

// The input device behind /dev/input/eventN sits at sys/eventN/device; its
// parent is the HID device, and a controller's battery hangs off that same
// parent as a power supply.
Gamepad::Info Gamepad::readInfo(const QString &sysDirectory, const QString &eventName) {
    Info info;
    const QString input = sysDirectory + "/" + eventName + "/device";
    info.name = readFile(input + "/name");
    const QString parent = QFileInfo(input + "/device").canonicalFilePath();
    // Bluetooth controllers carry their address in uniq; wired ones share a
    // phys prefix ("usb-0000:00:14.0-2/input0") across their nodes.
    const QString uniq = readFile(input + "/uniq");
    const QString phys = readFile(input + "/phys").section("/input", 0, 0);
    info.physical = !uniq.isEmpty() ? uniq : !phys.isEmpty() ? phys : !parent.isEmpty() ? parent : eventName;

    if (!parent.isEmpty()) {
        const QString supplies = parent + "/power_supply";
        for (const auto &name : QDir(supplies).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const QString supply = supplies + "/" + name;
            bool ok = false;
            int capacity = readFile(supply + "/capacity").toInt(&ok);
            if (!ok) {
                static const QHash<QString, int> levels{{"Critical", 5}, {"Low", 20}, {"Normal", 60}, {"High", 85}, {"Full", 100}};
                const QString level = readFile(supply + "/capacity_level");
                if (!levels.contains(level))
                    continue;
                capacity = levels.value(level);
            }
            info.battery = qBound(0, capacity, 100);
            const QString status = readFile(supply + "/status");
            info.charging = status == "Charging" || (status == "Full" && capacity >= 100);
            break;
        }
    }
    return info;
}

// Groups the open nodes into controllers, keeps player numbers steady, and
// reads names and batteries.
void Gamepad::refreshInfo() {
    const auto before = m_players.size();
    QHash<QString, Info> info;
    QStringList order;
    for (auto it = m_devices.begin(); it != m_devices.end(); ++it) {
        Info node = readInfo(m_sysDirectory, it.value().eventName);
        node.navigationControls = it.value().navigationControls;
        if (!info.contains(node.physical)) {
            info.insert(node.physical, node);
            order << node.physical;
        } else {
            auto &controller = info[node.physical];
            controller.navigationControls |= node.navigationControls;
            if (controller.battery >= 0 || node.battery < 0)
                continue;
            info[node.physical].battery = node.battery;
            info[node.physical].charging = node.charging;
        }
    }
    for (const auto &physical : m_players.keys())
        if (!info.contains(physical))
            m_players.remove(physical);
    for (const auto &physical : order) {
        if (m_players.contains(physical))
            continue;
        int player = 1;
        const auto taken = m_players.values();
        while (taken.contains(player))
            ++player;
        m_players.insert(physical, player);
    }
    m_info = info;
    // One that connects is about to be used.
    const bool more = m_players.size() > before;
    emit devicesChanged();
    if (more || m_players.isEmpty())
        setInUse(more);
}

void Gamepad::setInUse(bool inUse) {
    if (m_inUse == inUse)
        return;
    m_inUse = inUse;
    emit inUseChanged();
}

QVariantList Gamepad::controllers() const {
    QList<QPair<int, QString>> sorted;
    for (auto it = m_players.begin(); it != m_players.end(); ++it)
        sorted << qMakePair(it.value(), it.key());
    std::sort(sorted.begin(), sorted.end());
    QVariantList list;
    for (const auto &[player, physical] : sorted) {
        const Info info = m_info.value(physical);
        list << QVariantMap{{"player", player}, {"name", info.name},
                            {"battery", info.battery}, {"charging", info.charging},
                            {"navigationLimited", info.navigationControls != (Directions | Confirm | Cancel)}};
    }
    return list;
}

// udev marks every game controller with ID_INPUT_JOYSTICK; reading its
// database avoids opening keyboards and mice at all.
bool Gamepad::isJoystick(const QString &eventName) const {
    struct stat info;
    const QByteArray path = (m_inputDirectory + "/" + eventName).toLocal8Bit();
    if (::stat(path.constData(), &info) != 0)
        return false;
    QFile data(QString("%1/c%2:%3").arg(m_udevDirectory).arg(major(info.st_rdev)).arg(minor(info.st_rdev)));
    if (!data.open(QIODevice::ReadOnly))
        return false;
    return data.readAll().contains("E:ID_INPUT_JOYSTICK=1");
}

void Gamepad::scan() {
    bool changed = false;
    bool denied = false;
    const QStringList names = QDir(m_inputDirectory).entryList({"event*"}, QDir::System);
    for (const auto &name : names) {
        const QString path = m_inputDirectory + "/" + name;
        if (m_devices.contains(path) || m_ignored.contains(path) || !isJoystick(name))
            continue;
        const int fd = ::open(path.toLocal8Bit().constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            denied |= errno == EACCES || errno == EPERM;
            continue;
        }
        Device device;
        device.fd = fd;
        device.eventName = name;
        for (int i = 0; i < 4; ++i) {
            input_absinfo abs{};
            if (::ioctl(fd, EVIOCGABS(stickAxes[i]), &abs) == 0 && abs.maximum > abs.minimum)
                device.axes[i] = {abs.minimum, abs.maximum, abs.value};
        }
        input_id id{};
        ::ioctl(fd, EVIOCGID, &id);
        unsigned char keyBits[(KEY_MAX + 8) / 8]{};
        unsigned char axisBits[(ABS_MAX + 8) / 8]{};
        ::ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keyBits), keyBits);
        ::ioctl(fd, EVIOCGBIT(EV_ABS, sizeof axisBits), axisBits);
        QSet<int> keys;
        for (int code = BTN_MISC; code <= KEY_MAX; ++code)
            if (keyBits[code / 8] & (1 << (code % 8)))
                keys.insert(code);
        if (!isController(keys, id.vendor, id.product)) {
            ::close(fd);
            m_ignored.insert(path);
            continue;
        }
        device.buttonMap = buttonProfile(keys, id.vendor, id.product);
        for (int mapped : std::as_const(device.buttonMap))
            keys.insert(mapped);
        const auto hasAxis = [&](int code) { return axisBits[code / 8] & (1 << (code % 8)); };
        const bool directions = (keys.contains(BTN_DPAD_UP) && keys.contains(BTN_DPAD_DOWN)
            && keys.contains(BTN_DPAD_LEFT) && keys.contains(BTN_DPAD_RIGHT))
            || (hasAxis(ABS_HAT0X) && hasAxis(ABS_HAT0Y)) || (hasAxis(ABS_X) && hasAxis(ABS_Y));
        device.navigationControls = (directions ? Directions : 0) | (keys.contains(BTN_SOUTH) ? Confirm : 0)
            | (keys.contains(BTN_EAST) ? Cancel : 0);
        device.notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
        connect(device.notifier, &QSocketNotifier::activated, this, [this, path] { read(path); });
        m_devices.insert(path, device);
        updateMouseTimer();
        changed = true;
    }
    // A node number can come back as another device.
    m_ignored.removeIf([](const QString &path) { return !QFileInfo::exists(path); });
    // Forget controllers whose node went away (unplugged, powered off).
    for (const auto &path : m_devices.keys()) {
        if (!QFileInfo::exists(path)) {
            close(path);
            changed = true;
        }
    }
    if (denied != m_denied) {
        m_denied = denied;
        changed = true;
    }
    if (changed)
        refreshInfo();
}

void Gamepad::close(const QString &path) {
    Device device = m_devices.take(path);
    if (device.down.contains(BTN_THUMBR))
        emit buttonChanged(R3, false, path);
    for (int i = 0; i < 2; ++i)
        mouseClick(path, i, false);
    updateMouseTimer();
    delete device.notifier;
    if (device.fd >= 0)
        ::close(device.fd);
    const bool ownedRepeat = !m_directions.isEmpty() && m_directions.last().path == path;
    m_directions.removeIf([&](const Direction &held) { return held.path == path; });
    if (ownedRepeat)
        updateRepeat();
    updateCombos();
}

void Gamepad::read(const QString &path) {
    if (!m_devices.contains(path))
        return;
    input_event events[64];
    for (;;) {
        const ssize_t bytes = ::read(m_devices.value(path).fd, events, sizeof events);
        if (bytes <= 0) {
            if (bytes == 0 || (errno != EAGAIN && errno != EINTR)) {
                close(path);
                refreshInfo();
            }
            return;
        }
        for (size_t i = 0; i < size_t(bytes) / sizeof(input_event); ++i)
            handleEvent(path, events[i].type, events[i].code, events[i].value);
    }
}

void Gamepad::updateRepeat() {
    m_repeatStep = 0;
    if (m_directions.isEmpty())
        m_repeat.stop();
    else
        m_repeat.start(380);
}

void Gamepad::direction(const QString &path, int control, int current, int negative, int positive) {
    const auto matches = [&](const Direction &held) { return held.path == path && held.control == control; };
    const auto held = std::find_if(m_directions.cbegin(), m_directions.cend(), matches);
    const int button = current < 0 ? negative : current > 0 ? positive : -1;
    if ((held == m_directions.cend() && button < 0) || (held != m_directions.cend() && held->button == button))
        return;
    const bool ownedRepeat = held != m_directions.cend() && held == std::prev(m_directions.cend());
    m_directions.removeIf(matches);
    // The newest input owns repeat. Releasing it hands repeat back to the
    // previous input only if that control is still held.
    if (button >= 0)
        m_directions.append({path, control, button});
    if (ownedRepeat || button >= 0)
        updateRepeat();
    if (button >= 0) {
        setInUse(true);
        route(button);
    }
}

void Gamepad::handleEvent(const QString &path, int type, int code, int value) {
    Device &device = m_devices.contains(path) ? m_devices[path] : m_virtual[path];

    if (type == EV_ABS) {
        switch (code) {
        case ABS_HAT0X:
            direction(path, code, value, Left, Right);
            break;
        case ABS_HAT0Y:
            direction(path, code, value, Up, Down);
            break;
        case ABS_X:
        case ABS_Y:
        case ABS_RX:
        case ABS_RY: {
            const int axisIndex = std::find(std::begin(stickAxes), std::end(stickAxes), code) - std::begin(stickAxes);
            auto &axis = device.axes[axisIndex];
            axis.raw = value;
            if (m_mouseInput) {
                updateMouseTimer();
                break;
            }
            if (axisIndex >= 2)
                break;
            // Menus still need a deliberate push about half-way out.
            const double analog = Pointer::normalize(value, axis.minimum, axis.maximum);
            const int position = analog < -0.5 ? -1 : analog > 0.5 ? 1 : 0;
            if (code == ABS_X)
                direction(path, code, position, Left, Right);
            else
                direction(path, code, position, Up, Down);
            break;
        }
        }
        return;
    }

    if (type != EV_KEY || value == 2) // 2 is the kernel's own autorepeat
        return;

    code = device.buttonMap.value(code, code);
    if (value == 1)
        setInUse(true);
    else if (code == BTN_NORTH || code == BTN_SOUTH)
        emit deleteReleased();

    // A voice prompt takes precedence over both UI activation and mouse clicks.
    if (code == BTN_SOUTH) {
        if (value == 1 && m_acceptHandler && m_acceptHandler()) {
            device.acceptConsumed = true;
            return;
        }
        if (device.acceptConsumed) {
            device.acceptConsumed = false;
            return;
        }
    }

    const bool rightStickChanged = code == BTN_THUMBR && device.down.contains(code) != (value == 1);

    // Track held buttons per controller for the return combo, so two
    // players each holding half of it never trigger it. Its buttons act on
    // release instead of press, and not at all once the combo has fired, so
    // holding Select + Start does not also open the help.
    const bool shortSelect = code == BTN_SELECT && value == 0 && device.selectPress.isValid()
        && device.selectPress.elapsed() < m_holdMs && !device.comboFired;
    if (value == 1 || code == BTN_SELECT) {
        device.selectPress.invalidate();
        if (code == BTN_SELECT && value == 1 && device.down.isEmpty())
            device.selectPress.start();
    }
    const bool inCombo = m_returnCombo.contains(code);
    if (value == 1)
        device.down.insert(code);
    else
        device.down.remove(code);
    if (rightStickChanged)
        emit buttonChanged(R3, value == 1, path);
    if (inCombo) {
        const auto held = [&device](int c) { return device.down.contains(c); };
        const bool all = !m_returnCombo.isEmpty() && std::all_of(m_returnCombo.begin(), m_returnCombo.end(), held);
        if (value == 1 && all && !device.comboPress.isValid()) {
            device.comboPress.start();
            device.comboFired |= m_comboLatched;
            updateCombos();
        } else if (value == 0) {
            device.comboPress.invalidate();
            updateCombos();
            const bool fired = device.comboFired;
            if (std::none_of(m_returnCombo.begin(), m_returnCombo.end(), held))
                device.comboFired = false;
            if (!fired && code != BTN_SELECT) {
                emitButton(code);
                if (code == BTN_SOUTH)
                    emit acceptReleased();
            }
            if (shortSelect)
                emit pressed(Select);
        }
        return;
    }

    if (code == BTN_SELECT) {
        if (shortSelect)
            emit pressed(Select);
        return;
    }
    if (m_mouseInput && (code == BTN_SOUTH || code == BTN_WEST)) {
        mouseClick(path, code == BTN_SOUTH ? 0 : 1, value == 1);
        return;
    }

    static const QHash<int, int> dpad{{BTN_DPAD_UP, Up}, {BTN_DPAD_DOWN, Down},
                                     {BTN_DPAD_LEFT, Left}, {BTN_DPAD_RIGHT, Right}};
    if (dpad.contains(code)) {
        direction(path, code, value, -1, dpad.value(code));
        return;
    }

    if (value == 1)
        emitButton(code);
    else if (code == BTN_SOUTH)
        emit acceptReleased();
}

void Gamepad::emitButton(int code) {
    switch (code) {
    case BTN_SOUTH: emit pressed(Accept); break;
    case BTN_EAST: route(Back); break;
    case BTN_START: emit pressed(Menu); break;
    case BTN_MODE:
        // A combo that already uses Guide keeps it to itself.
        if (!m_returnCombo.contains(BTN_MODE) && m_guideHandler && m_guideHandler())
            emit returnRequested();
        else
            emit pressed(Home);
        break;
    case BTN_NORTH: emit pressed(Y); break;
    case BTN_WEST: emit pressed(X); break;
    case BTN_TL: emit pressed(L1); break;
    case BTN_TR: emit pressed(R1); break;
    case BTN_THUMBL: emit pressed(L3); break;
    }
}

void Gamepad::route(int button) {
    if (m_mouseInput)
        emit mousePressed(button);
    else
        emit pressed(button);
}

void Gamepad::setMouseInput(bool enabled) {
    if (enabled == m_mouseInput)
        return;
    m_mouseInput = enabled;
    m_repeat.stop();
    m_directions.clear();
    m_moveRemainder = m_scrollRemainder = {};
    for (int i = 0; i < 2; ++i) {
        if (!m_clickDevices[i].isEmpty()) {
            m_clickDevices[i].clear();
            emit mouseButton(i, false);
        }
    }
    updateMouseTimer();
}

void Gamepad::mouseClick(const QString &path, int index, bool pressed) {
    auto &devices = m_clickDevices[index];
    const bool wasPressed = !devices.isEmpty();
    if (pressed)
        devices.insert(path);
    else
        devices.remove(path);
    if (wasPressed != !devices.isEmpty())
        emit mouseButton(index, !devices.isEmpty());
}

void Gamepad::updateMouseTimer() {
    const bool moving = m_mouseInput && std::any_of(m_devices.cbegin(), m_devices.cend(), [](const Device &device) {
        return std::any_of(std::begin(device.axes), std::end(device.axes), [](const Device::Axis &axis) {
            return Pointer::velocity(Pointer::normalize(axis.raw, axis.minimum, axis.maximum)) != 0;
        });
    });
    if (moving && !m_mouseTimer.isActive())
        m_mouseTimer.start();
    else if (!moving)
        m_mouseTimer.stop();
}

void Gamepad::pollMouse() {
    for (const auto &device : std::as_const(m_devices)) {
        double speed[4];
        for (int i = 0; i < 4; ++i) {
            const auto &axis = device.axes[i];
            speed[i] = Pointer::velocity(Pointer::normalize(axis.raw, axis.minimum, axis.maximum));
        }
        m_moveRemainder += QPointF(speed[0], speed[1]) * 18;
        m_scrollRemainder += QPointF(speed[2], -speed[3]) * 12;
    }
    // Keep fractional steps so a small deflection still moves smoothly.
    const QPoint move(int(m_moveRemainder.x()), int(m_moveRemainder.y()));
    const QPoint scroll(int(m_scrollRemainder.x()), int(m_scrollRemainder.y()));
    m_moveRemainder -= move;
    m_scrollRemainder -= scroll;
    if (!move.isNull() || !scroll.isNull())
        emit mouseMotion(move.x(), move.y(), scroll.x(), scroll.y());
}

QString Gamepad::pressForKey(const QString &key) {
    static const QHash<QString, QString> keys{{"Return", "Accept"}, {"Enter", "Accept"}, {"Space", "Accept"},
                                              {"Escape", "Back"}, {"Backspace", "Back"}, {"Tab", "R1"},
                                              {"Backtab", "L1"}, {"F1", "Options"}};
    return keys.value(key, key);
}
