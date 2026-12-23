#include "hyprland.h"
#include "tiles.h"

#include <QFileInfo>

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>

namespace {

QString socketDirectory() {
    return qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/" + qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
}

} // namespace

Hyprland::Hyprland(QObject *parent)
    : QObject(parent), m_signature(qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE")) {
    if (!running())
        return;

    connect(&m_events, &QLocalSocket::readyRead, this, [this] {
        while (m_events.canReadLine()) {
            QString name;
            QStringList fields;
            if (!parseEvent(m_events.readLine(), &name, &fields))
                continue;
            if (name == "openwindow" && fields.size() >= 3) {
                m_clients << QJsonObject{{"address", "0x" + fields.at(0)}, {"class", fields.at(2)}};
                refreshClients();
                emit windowOpened("0x" + fields.at(0), fields.at(2));
            } else if (name == "workspacev2" && fields.size() >= 2) {
                ++m_workspaceRevision;
                m_activeWorkspace = fields.at(1);
                emit workspaceChanged(m_activeWorkspace);
            } else if (name.startsWith("monitoradded") || name.startsWith("monitorremoved")
                       || name.startsWith("createworkspace") || name.startsWith("destroyworkspace")
                       || name.startsWith("moveworkspace")) {
                refreshTopology();
                refreshWorkspace();
                if (name == "monitoradded" && !fields.isEmpty())
                    emit monitorAdded(fields.at(0));
            } else if (name == "fullscreen") {
                refreshClients();
            } else if (name == "focusedmon" || name == "movewindowv2") {
                refreshWorkspace();
                refreshClients();
            } else if (name == "closewindow" && !fields.isEmpty()) {
                const QString window = "0x" + fields.at(0);
                for (qsizetype i = m_clients.size(); i-- > 0;)
                    if (m_clients.at(i).toObject().value("address") == window)
                        m_clients.removeAt(i);
                refreshClients();
                emit windowClosed(window);
            } else if (name == "activewindowv2" && !fields.isEmpty()) {
                m_focused = fields.at(0).isEmpty() ? QString() : "0x" + fields.at(0);
                emit windowFocused(m_focused);
                refreshClients();
            } else if (const QString key = keyboardKey(name, fields); !key.isEmpty()) {
                emit keyboardKeyPressed(key);
            } else if (const QString key = tvKey(name, fields); !key.isEmpty()) {
                emit tvKeyPressed(key);
            } else if (name == "configreloaded") {
                refreshBindings();
                emit configReloaded();
            }
        }
    });
    // Hyprland restarts drop the socket; keep trying until it is back.
    m_reconnect.setInterval(2000);
    m_reconnect.setSingleShot(true);
    connect(&m_reconnect, &QTimer::timeout, this, &Hyprland::connectEvents);
    connect(&m_events, &QLocalSocket::disconnected, &m_reconnect, qOverload<>(&QTimer::start));
    connect(&m_events, &QLocalSocket::errorOccurred, &m_reconnect, qOverload<>(&QTimer::start));
    auto refresh = [this] {
        refreshClients();
        refreshWorkspace();
        refreshTopology();
    };
    connect(&m_events, &QLocalSocket::connected, this, refresh);
    connect(&m_events, &QLocalSocket::connected, this, &Hyprland::refreshBindings);
    connect(&m_poll, &QTimer::timeout, this, refresh);
    m_poll.start(15000);
    connectEvents();
}

void Hyprland::connectEvents() {
    m_events.abort();
    m_events.connectToServer(socketDirectory() + "/.socket2.sock", QIODevice::ReadOnly);
}

void Hyprland::request(QObject *context, const QString &command, std::function<void(QByteArray)> done) {
    if (qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")) {
        QTimer::singleShot(0, context, [done] { done({}); });
        return;
    }
    auto *socket = new QLocalSocket(context);
    auto *deadline = new QTimer(socket);
    deadline->setSingleShot(true);
    auto finish = [socket, deadline, done](bool complete) {
        if (!deadline->isActive())
            return;
        deadline->stop();
        const QByteArray reply = complete ? socket->readAll() : QByteArray();
        socket->deleteLater();
        done(reply);
    };
    connect(socket, &QLocalSocket::connected, socket, [socket, command] { socket->write(command.toUtf8()); });
    connect(socket, &QLocalSocket::disconnected, socket, [finish] { finish(true); });
    connect(socket, &QLocalSocket::errorOccurred, socket, [finish](QLocalSocket::LocalSocketError error) {
        finish(error == QLocalSocket::PeerClosedError);
    });
    connect(deadline, &QTimer::timeout, socket, [socket, done] {
        socket->deleteLater();
        done({});
    });
    deadline->start(1000);
    socket->connectToServer(socketDirectory() + "/.socket.sock");
}

void Hyprland::refreshClients() {
    if (m_clientsPending) {
        m_clientsDirty = true;
        return;
    }
    m_clientsPending = true;
    request(this, "j/clients", [this](QByteArray reply) {
        m_clientsPending = false;
        const auto document = QJsonDocument::fromJson(reply);
        if (m_clientsDirty) {
            m_clientsDirty = false;
            refreshClients();
        } else if (document.isArray()) {
            m_clients = document.array();
            emit clientsUpdated();
        }
    });
}

void Hyprland::refreshWorkspace() {
    const quint64 revision = m_workspaceRevision;
    request(this, "j/activeworkspace", [this, revision](QByteArray reply) {
        const QString workspace = QJsonDocument::fromJson(reply).object().value("name").toString();
        if (revision != m_workspaceRevision || workspace.isEmpty() || workspace == m_activeWorkspace)
            return;
        m_activeWorkspace = workspace;
        emit workspaceChanged(workspace);
    });
    const QString focused = m_focused;
    request(this, "j/activewindow", [this, focused](QByteArray reply) {
        const auto document = QJsonDocument::fromJson(reply);
        if (!document.isObject() || focused != m_focused)
            return;
        const QString current = document.object().value("address").toString();
        if (current != m_focused) {
            m_focused = current;
            emit windowFocused(current);
        }
    });
}

void Hyprland::refreshTopology() {
    request(this, "j/workspaces", [this](QByteArray reply) {
        const auto document = QJsonDocument::fromJson(reply);
        if (document.isArray())
            m_workspaces = document.array();
    });
    request(this, "j/monitors", [this](QByteArray reply) {
        const auto document = QJsonDocument::fromJson(reply);
        if (document.isArray())
            m_monitors = document.array();
    });
}

void Hyprland::refreshBindings() {
    request(this, "j/binds", [this](QByteArray reply) {
        const auto document = QJsonDocument::fromJson(reply);
        if (document.isArray()) {
            m_bindings = document.array();
            m_bindingsKnown = true;
        }
        emit bindingsUpdated();
    });
}

QString Hyprland::keyboardKeysLua(bool take) {
    // Enter presses a key on Couch's keyboard when it is let go: fcitx5
    // drops the letters wtype types while another key is still down.
    // Not Escape: the letters Couch types come through wtype, whose first
    // key code is 9, Escape's, and the binding would swallow the letter and
    // hide the keys. A remote's Back hides them through couch.lua instead.
    // Bindings made at run time are gone on a reload, so taking first gives
    // back any left over. If Couch quits with its keyboard up they would hold
    // the arrows for good: the first press with no keyboard showing gives
    // them all back and passes that key on. Holding an arrow repeats it, as
    // anywhere; holding Enter does not press a key again and again.
    QString lua = "function() "
                  "for _, bind in ipairs(COUCH_KEYS or {}) do pcall(function() bind:unbind() end) end "
                  "COUCH_KEYS = nil ";
    if (take)
        lua += "COUCH_KEYS = {} "
               "local function shown() "
               "for _, layer in ipairs(hl.get_layers({ namespace = \"couch-keyboard\" })) do "
               "if layer.mapped then return true end end return false end "
               "for _, key in ipairs({ \"Up\", \"Down\", \"Left\", \"Right\", \"Return\", \"KP_Enter\" }) do "
               "local enter = key == \"Return\" or key == \"KP_Enter\" "
               "table.insert(COUCH_KEYS, hl.bind(key, function() "
               "if shown() then "
               "if enter then COUCH_ENTER = key else hl.dispatch(hl.dsp.event(\"couch-key \" .. key)) end "
               "return end "
               "for _, bind in ipairs(COUCH_KEYS or {}) do pcall(function() bind:unbind() end) end "
               "COUCH_KEYS = nil "
               "hl.dispatch(hl.dsp.send_key_state({ mods = \"\", key = key, state = \"down\" })) "
               "hl.dispatch(hl.dsp.send_key_state({ mods = \"\", key = key, state = \"up\" })) "
               "end, { repeating = not enter, description = \"Couch keyboard \" .. key })) "
               "if enter then "
               "table.insert(COUCH_KEYS, hl.bind(key, function() "
               "if COUCH_ENTER == key then COUCH_ENTER = nil hl.dispatch(hl.dsp.event(\"couch-key \" .. key)) end "
               "end, { release = true, transparent = true, ignore_mods = true, non_consuming = true, "
               "description = \"Couch keyboard \" .. key .. \" let go\" })) end end ";
    return lua + "end";
}

QString Hyprland::keyboardKey(const QString &name, const QStringList &fields) {
    static const QStringList keys{"Up", "Down", "Left", "Right", "Return", "KP_Enter", "Escape"};
    if (name != "custom" || fields.size() != 1 || !fields.first().startsWith("couch-key "))
        return {};
    const QString key = fields.first().mid(10);
    return keys.contains(key) ? key : QString();
}

QString Hyprland::volumeKeysLua() {
    // Should Couch be gone without giving them back, they are the PC's.
    return "function() "
           "for key, act in pairs({ XF86AudioRaiseVolume = { \"volumeup\", \"raise\" }, "
           "XF86AudioLowerVolume = { \"volumedown\", \"lower\" }, XF86AudioMute = { \"mute\", \"mute-toggle\" } }) do "
           "hl.unbind(key) "
           "hl.bind(key, function() "
           "for _, window in ipairs(hl.get_windows()) do "
           "if window.class == \"couch\" then hl.dispatch(hl.dsp.event(\"couch-tv \" .. act[1])) return end end "
           "hl.dispatch(hl.dsp.exec_cmd(\"omarchy-audio-output-volume \" .. act[2])) "
           "end, { repeating = act[1] ~= \"mute\", description = \"Couch TV \" .. act[1] }) end end";
}

QString Hyprland::tvKey(const QString &name, const QStringList &fields) {
    static const QStringList keys{"volumeup", "volumedown", "mute", "power"};
    if (name != "custom" || fields.size() != 1 || !fields.first().startsWith("couch-tv "))
        return {};
    const QString key = fields.first().mid(9);
    return keys.contains(key) ? key : QString();
}

QString Hyprland::powerKeyLua(bool take) {
    const QString menu = "hl.dsp.exec_cmd(\"omarchy-menu toggle system\")";
    if (!take)
        return "function() hl.unbind(\"XF86PowerOff\") "
               "hl.bind(\"XF86PowerOff\", " + menu + ", { description = \"Power menu\" }) end";
    return "function() "
           "local own = { \"power-button\", \"power-button-1\", \"gpio-keys\", \"gpio-keys-1\", \"gpio-keys-2\", "
           "\"video-bus\", \"at-translated-set-2-keyboard\", \"intel-hid-events\" } "
           "hl.unbind(\"XF86PowerOff\") "
           "hl.bind(\"XF86PowerOff\", " + menu + ", { description = \"Power menu\", device = { inclusive = true, list = own } }) "
           "hl.bind(\"XF86PowerOff\", function() "
           "for _, window in ipairs(hl.get_windows()) do "
           "if window.class == \"couch\" then hl.dispatch(hl.dsp.event(\"couch-tv power\")) return end end "
           "hl.dispatch(" + menu + ") "
           "end, { description = \"Power menu, or sleep from Couch's remote\", device = { inclusive = false, list = own } }) end";
}

bool Hyprland::powerKeyFree() const {
    return remoteBinding(RemoteKey{"XF86PowerOff", "Power menu", {}, {}}) == RemoteBinding::Couch;
}

void Hyprland::takePowerKey(bool take) {
    if (running())
        dispatch(powerKeyLua(take));
}

void Hyprland::takeVolumeKeys(bool take) {
    if (!running())
        return;
    if (take)
        dispatch(volumeKeysLua());
    else
        reloadConfig();
}

void Hyprland::takeKeyboardKeys(bool take) {
    if (running())
        dispatch(keyboardKeysLua(take));
}

bool Hyprland::parseEvent(const QByteArray &line, QString *name, QStringList *fields) {
    const QString text = QString::fromUtf8(line).trimmed();
    const int split = text.indexOf(">>");
    if (split <= 0)
        return false;
    *name = text.left(split);
    // Titles may contain commas, so only split off the leading fields.
    *fields = text.mid(split + 2).split(',');
    if (fields->size() > 4) {
        QStringList joined = fields->mid(0, 3);
        joined << fields->mid(3).join(',');
        *fields = joined;
    }
    return true;
}

void Hyprland::enqueue(const QString &command) {
    if (!running())
        return;
    m_dispatch.enqueue({command, {}});
    if (!m_dispatching)
        nextDispatch();
}

void Hyprland::nextDispatch() {
    m_dispatching = !m_dispatch.isEmpty();
    if (!m_dispatching)
        return;
    auto job = m_dispatch.dequeue();
    if (job.command.isEmpty()) {
        job.done();
        nextDispatch();
    } else {
        request(this, job.command, [this](QByteArray) { nextDispatch(); });
    }
}

void Hyprland::afterDispatch(std::function<void()> done) {
    m_dispatch.enqueue({{}, std::move(done)});
    if (!m_dispatching)
        nextDispatch();
}

void Hyprland::dispatch(const QString &lua) {
    enqueue("dispatch " + lua);
}

void Hyprland::reloadConfig() {
    enqueue("reload");
}

QString Hyprland::activeWorkspace() const {
    return m_activeWorkspace;
}

bool Hyprland::activeWindow(QString *address, QRect *geometry) const {
    if (!running())
        return false;
    QJsonObject window;
    for (const auto &entry : m_clients) {
        const auto client = entry.toObject();
        if (client.value("address").toString() == m_focused) {
            window = client;
            break;
        }
    }
    const QJsonArray at = window.value("at").toArray(), size = window.value("size").toArray();
    if (window.value("address").toString().isEmpty() || at.size() < 2 || size.size() < 2)
        return false;
    *address = window.value("address").toString();
    *geometry = QRect(at.at(0).toInt(), at.at(1).toInt(), size.at(0).toInt(), size.at(1).toInt());
    return true;
}

QString Hyprland::windowWorkspace(const QString &address) const {
    if (!running())
        return {};
    for (const auto &value : m_clients) {
        const QJsonObject client = value.toObject();
        if (client.value("address").toString() == address)
            return client.value("workspace").toObject().value("name").toString();
    }
    return {};
}

QString Hyprland::workspaceMonitor(const QString &name) const {
    if (!running())
        return {};
    for (const auto &value : m_workspaces) {
        const QJsonObject workspace = value.toObject();
        if (workspace.value("name").toString() == name)
            return workspace.value("monitor").toString();
    }
    return {};
}

QJsonObject Hyprland::frontWindow(const QJsonArray &clients, const QString &workspace, const QString &focused) {
    QJsonObject front;
    for (const auto &value : clients) {
        const QJsonObject client = value.toObject();
        if (client.value("workspace").toObject().value("name").toString() != workspace)
            continue;
        if (client.value("fullscreen").toInt() > 0)
            return client;
        if (client.value("address").toString() == focused)
            front = client;
    }
    return front;
}

bool Hyprland::hasWindow(const QString &address) const {
    return std::any_of(m_clients.cbegin(), m_clients.cend(), [&address](const QJsonValue &client) {
        return client.toObject().value("address").toString() == address;
    });
}

QStringList Hyprland::monitors() const {
    QStringList names;
    if (!running())
        return names;
    for (const auto &value : m_monitors)
        names << value.toObject().value("name").toString();
    return names;
}

QString Hyprland::windowTitle(const QString &address) const {
    if (!running())
        return {};
    for (const auto &value : m_clients)
        if (value.toObject().value("address").toString() == address)
            return value.toObject().value("title").toString();
    return {};
}

QString Hyprland::windowClass(const QString &address) const {
    for (const auto &[window, windowClass] : clients())
        if (window == address)
            return windowClass;
    return {};
}

QList<Hyprland::RemoteKey> Hyprland::remoteKeys(const QString &program) {
    // Down and up apart, so holding the key holds the one it stands for.
    const QString held = "o.bind_hold(\"%1\",\n"
                         "  \"%2\", function() hl.dispatch(hl.dsp.send_key_state({ mods = \"\", key = %3, state = \"down\" })) end,\n"
                         "  \"%2 let go\", function() hl.dispatch(hl.dsp.send_key_state({ mods = \"\", key = %3, state = \"up\" })) end)\n";
    // The same, but while Couch's keyboard shows over an app the key is for
    // it: Hyprland passes it to Couch as an event, as with the arrows.
    const QString forKeyboard =
        "local function couch_keyboard_shown()\n"
        "  for _, layer in ipairs(hl.get_layers({ namespace = \"couch-keyboard\" })) do\n"
        "    if layer.mapped then return true end\n"
        "  end\n"
        "  return false\n"
        "end\n"
        "local %4 = false\n"
        "o.bind_hold(\"%1\",\n"
        "  \"%2\", function()\n"
        "    %4 = couch_keyboard_shown()\n"
        "    if %4 then hl.dispatch(hl.dsp.event(\"couch-key %5\")) return end\n"
        "    hl.dispatch(hl.dsp.send_key_state({ mods = \"\", key = %3, state = \"down\" }))\n"
        "  end,\n"
        "  \"%2 let go\", function()\n"
        "    if not %4 then hl.dispatch(hl.dsp.send_key_state({ mods = \"\", key = %3, state = \"up\" })) end\n"
        "  end)\n";
    // OK presses a key on Couch's keyboard when it is let go: fcitx5 drops
    // the letters wtype types while another key is still down.
    const QString onRelease =
        "local function couch_keyboard_shown()\n"
        "  for _, layer in ipairs(hl.get_layers({ namespace = \"couch-keyboard\" })) do\n"
        "    if layer.mapped then return true end\n"
        "  end\n"
        "  return false\n"
        "end\n"
        "local %4 = false\n"
        "o.bind_hold(\"%1\",\n"
        "  \"%2\", function()\n"
        "    %4 = couch_keyboard_shown()\n"
        "    if not %4 then hl.dispatch(hl.dsp.send_key_state({ mods = \"\", key = %3, state = \"down\" })) end\n"
        "  end,\n"
        "  \"%2 let go\", function()\n"
        "    if %4 then hl.dispatch(hl.dsp.event(\"couch-key %5\")) return end\n"
        "    hl.dispatch(hl.dsp.send_key_state({ mods = \"\", key = %3, state = \"up\" }))\n"
        "  end)\n";
    const QString backWindow = "local function couch_back()\n"
                               "  local window = hl.get_active_window()\n"
                               "  return window and window.class == \"" + Tiles::tvPageClass() + "\" and \"Escape\" or \"XF86Back\"\n"
                               "end\n";
    return {
        {"XF86HomePage", "Couch home",
         QString("\n-- Couch: a remote's Home key opens Couch's panel from any app, like\n"
                 "-- holding Select + Start on the controller.\n"
                 "o.bind(\"XF86HomePage\", \"Couch home\", \"%1 panel\")\n").arg(program), {}},
        {"XF86VoiceCommand", "Couch voice",
         QString("\n-- Couch: a remote's microphone key listens for a command.\n"
                 "o.bind(\"XF86VoiceCommand\", \"Couch voice\", \"%1 voice toggle\")\n").arg(program), {}},
        {"XF86Select", "Couch OK",
         "\n-- Couch: a remote's OK key is Enter, and presses a key on Couch's keyboard.\n"
             + onRelease.arg("XF86Select", "Couch OK", "\"Return\"", "couch_ok_on_keyboard", "Return"),
         {"\n-- Couch: a remote's OK key is Enter.\n" + held.arg("XF86Select", "Couch OK", "\"Return\""),
          "\n-- Couch: a remote's OK key is Enter, and presses a key on Couch's keyboard.\n"
              + forKeyboard.arg("XF86Select", "Couch OK", "\"Return\"", "couch_ok_on_keyboard", "Return")}},
        // Firefox takes Back as the page before, which YouTube's TV page
        // does not follow: there it is Escape, and itself everywhere else.
        {"XF86Back", "Couch Back",
         "\n-- Couch: a remote's Back key goes back in YouTube TV too, and closes\n"
         "-- Couch's keyboard.\n" + backWindow
             + forKeyboard.arg("XF86Back", "Couch Back", "couch_back()", "couch_back_on_keyboard", "Escape"),
         {"\n-- Couch: a remote's Back key goes back in YouTube TV too.\n" + backWindow
              + held.arg("XF86Back", "Couch Back", "couch_back()")}},
    };
}

QString Hyprland::withoutRemoteKeys(const QString &lua) {
    QString text = lua;
    // Home and the microphone name the program, wherever it was then.
    static const QRegularExpression launches(
        "\\n?-- Couch: a remote's (?:Home|microphone) key[^\\n]*\\n(?:--[^\\n]*\\n)*"
        "o\\.bind\\(\"XF86(?:HomePage|VoiceCommand)\", \"Couch (?:home|voice)\", \"[^\"\\n]*\"\\)\\n");
    text.remove(launches);
    for (const auto &key : remoteKeys("couch"))
        for (const auto &block : QStringList{key.lines} + key.older) {
            text.remove(block);
            text.remove(block.mid(1)); // without the blank line above, which may be gone
        }
    return text;
}

namespace {

QString luaString(const QString &text) {
    QString escaped = text;
    escaped.replace("\\", "\\\\").replace("\"", "\\\"").replace("\n", "\\n");
    return "\"" + escaped + "\"";
}

} // namespace

namespace {

// Rules come back as objects to switch off, bindings to unbind; each is
// tried as both, so the list needs no kinds.
const char *const takeBack = "  for _, item in ipairs(COUCH_RULES or {}) do\n"
                             "    pcall(function() item:unbind() end)\n"
                             "    pcall(function() item:set_enabled(false) end)\n"
                             "  end\n"
                             "  COUCH_RULES = {}\n";

} // namespace

QString Hyprland::takeBackRulesLua() {
    return QString("function()\n") + takeBack + "end";
}

void Hyprland::takeBackRules() {
    if (running())
        dispatch(takeBackRulesLua());
}

QString Hyprland::rulesLua(const QString &program, const QStringList &remoteKeys) {
    QString lua = QString("function()\n") + takeBack +
                  "  local function keep(item) table.insert(COUCH_RULES, item) end\n"
                  "  local program = " + luaString(program) + "\n"
                  "  keep(hl.window_rule({ match = { class = \"couch\" }, workspace = \"name:couch silent\", fullscreen = true }))\n"
                  // In Glassy what is behind Couch's panels is blurred, as behind
                  // Omarchy's. Above ignore_alpha are the panels, below it the
                  // light veil over the rest of the app, which stays sharp.
                  "  keep(hl.layer_rule({ match = { namespace = \"^couch-(panel|keyboard|mouse|voice)$\" }, blur = true, ignore_alpha = 0.5 }))\n"
                  "  keep(hl.bind(\"SUPER + ALT + T\", hl.dsp.exec_cmd(program .. \" panel\"), { description = \"Couch\" }))\n";
    if (remoteKeys.isEmpty())
        return lua + "end";
    // Down and up apart, so holding a key holds the one it stands for; the
    // release runs only after its own press, like Omarchy's bind_hold.
    lua += "  local function shown()\n"
           "    for _, layer in ipairs(hl.get_layers({ namespace = \"couch-keyboard\" })) do\n"
           "      if layer.mapped then return true end\n"
           "    end\n"
           "    return false\n"
           "  end\n"
           "  local function hold(key, description, press, release)\n"
           "    local held = false\n"
           "    keep(hl.bind(key, function() held = true press() end, { description = description }))\n"
           "    keep(hl.bind(key, function() if held then held = false release() end end,\n"
           "      { description = description .. \" let go\", release = true, transparent = true, ignore_mods = true, non_consuming = true }))\n"
           "  end\n"
           "  local function key(name, state) hl.dispatch(hl.dsp.send_key_state({ mods = \"\", key = name, state = state })) end\n";
    if (remoteKeys.contains("XF86HomePage"))
        lua += "  keep(hl.bind(\"XF86HomePage\", hl.dsp.exec_cmd(program .. \" panel\"), { description = \"Couch home\" }))\n";
    if (remoteKeys.contains("XF86VoiceCommand"))
        lua += "  keep(hl.bind(\"XF86VoiceCommand\", hl.dsp.exec_cmd(program .. \" voice toggle\"), { description = \"Couch voice\" }))\n";
    // OK is Enter, and presses a key on Couch's keyboard over an app when let
    // go: fcitx5 drops the letters wtype types while another key is down.
    if (remoteKeys.contains("XF86Select"))
        lua += "  local ok_on_keyboard = false\n"
               "  hold(\"XF86Select\", \"Couch OK\", function()\n"
               "    ok_on_keyboard = shown()\n"
               "    if not ok_on_keyboard then key(\"Return\", \"down\") end\n"
               "  end, function()\n"
               "    if ok_on_keyboard then hl.dispatch(hl.dsp.event(\"couch-key Return\")) else key(\"Return\", \"up\") end\n"
               "  end)\n";
    // Back closes Couch's keyboard, and goes back in YouTube's TV page too,
    // where Firefox's own Back does not reach the page.
    if (remoteKeys.contains("XF86Back"))
        lua += "  local function back()\n"
               "    local window = hl.get_active_window()\n"
               "    return window and window.class == \"" + Tiles::tvPageClass() + "\" and \"Escape\" or \"XF86Back\"\n"
               "  end\n"
               "  local back_on_keyboard = false\n"
               "  hold(\"XF86Back\", \"Couch Back\", function()\n"
               "    back_on_keyboard = shown()\n"
               "    if back_on_keyboard then hl.dispatch(hl.dsp.event(\"couch-key Escape\")) else key(back(), \"down\") end\n"
               "  end, function()\n"
               "    if not back_on_keyboard then key(back(), \"up\") end\n"
               "  end)\n";
    return lua + "end";
}

void Hyprland::giveRules(const QString &program, const QStringList &remoteKeys) {
    if (running())
        dispatch(rulesLua(program, remoteKeys));
}

Hyprland::RemoteBinding Hyprland::remoteBinding(const RemoteKey &key) const {
    return m_bindingsKnown ? remoteBinding(m_bindings, key) : RemoteBinding::Unknown;
}

Hyprland::RemoteBinding Hyprland::remoteBinding(const QJsonArray &bindings, const RemoteKey &key) {
    bool found = false;
    for (const auto &value : bindings) {
        const auto bind = value.toObject();
        if (bind.value("key").toString().compare(key.key, Qt::CaseInsensitive) != 0
            || bind.value("modmask").toInt() != 0 || !bind.value("submap").toString().isEmpty())
            continue;
        // Bindings made in Lua do not say what they run, so the description
        // is what tells.
        if (!bind.value("description").toString().startsWith(key.description))
            return RemoteBinding::Conflict;
        found = true;
    }
    return found ? RemoteBinding::Couch : RemoteBinding::Missing;
}

bool Hyprland::guideBelongsToApp(const QString &windowClass) {
    const QString name = windowClass.toLower();
    return name == "steam" || name.startsWith("steam_app_") || name == "steamwebhelper"
        || name.contains("moonlight") || name == "gamescope";
}

QString Hyprland::shortcutName(int modmask, const QString &key) {
    // Hyprland's modifier bits, in the order Omarchy writes them.
    static const QList<QPair<int, QString>> modifiers{{64, "Super"}, {4, "Ctrl"}, {8, "Alt"}, {1, "Shift"}};
    QStringList parts;
    for (const auto &[bit, name] : modifiers)
        if (modmask & bit)
            parts << name;
    if (key.isEmpty())
        return {};
    parts << (key.size() == 1 ? key.toUpper() : key);
    return parts.join(" + ");
}

QString Hyprland::closeShortcut() const {
    if (!running())
        return {};
    // Omarchy describes every binding; the one that closes windows is
    // "Close window". The first one listed is the one its docs show.
    for (const auto &value : m_bindings) {
        const QJsonObject bind = value.toObject();
        if (bind.value("description").toString().compare("Close window", Qt::CaseInsensitive) == 0
            && bind.value("submap").toString().isEmpty())
            return shortcutName(bind.value("modmask").toInt(), bind.value("key").toString());
    }
    return {};
}

QList<QPair<QString, QString>> Hyprland::clients() const {
    QList<QPair<QString, QString>> list;
    if (!running())
        return list;
    for (const auto &value : m_clients) {
        const QJsonObject client = value.toObject();
        list.append({client.value("address").toString(), client.value("class").toString()});
    }
    return list;
}

qint64 Hyprland::windowPid(const QString &address) const {
    if (!running())
        return 0;
    for (const auto &value : m_clients) {
        const QJsonObject client = value.toObject();
        if (client.value("address").toString() == address)
            return client.value("pid").toInteger();
    }
    return 0;
}

QString Hyprland::ownWindow() const {
    if (!running())
        return {};
    // The window lives as long as Couch does, so one lookup is enough.
    if (!m_ownWindow.isEmpty())
        return m_ownWindow;
    const qint64 pid = QCoreApplication::applicationPid();
    for (const auto &value : m_clients) {
        const QJsonObject client = value.toObject();
        if (client.value("pid").toInteger() == pid)
            return m_ownWindow = client.value("address").toString();
    }
    return {};
}
