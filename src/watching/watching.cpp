#include "watching.h"
#include "items.h"
#include "jellyfin.h"
#include "kodi.h"
#include "../couchconfig.h"

#include <QTimer>

Watching::Watching(const QString &path, WatchProvider::Launch launch, QObject *parent)
    : QObject(parent), m_path(path) {
    m_providers.push_back(std::make_unique<Jellyfin>());
    m_providers.push_back(std::make_unique<Kodi>());
    static_cast<Kodi *>(provider("kodi"))->showLocalPlayer = [this] { emit localKodiReady(); };
    for (const auto &entry : m_providers) {
        entry->launch = launch;
        entry->updated = [this] {
            if (m_pending)
                m_refreshAgain = true;
            else
                refresh();
        };
        entry->failure = [this](const QString &message) { emit playbackFailed(message); };
    }
    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &Watching::refresh);
    timer->start(180000);
    reload();
}

WatchProvider *Watching::provider(const QString &id) const {
    for (const auto &entry : m_providers)
        if (entry->id() == id)
            return entry.get();
    return nullptr;
}

void Watching::reload() {
    const auto config = CouchConfig::read(m_path);
    if (config.isEmpty())
        return;
    const auto dismissed = config.value("watchingDismissed").toObject();
    if (m_dismissed != dismissed) {
        m_dismissed = dismissed;
        emit itemsChanged();
    }
    const auto settings = config.value("watching").toObject();
    if (m_settings == settings)
        return;
    m_settings = settings;
    ++m_revision;
    m_pending = 0;
    m_refreshAgain = false;
    m_items.clear();
    m_offline.clear();
    for (const auto &entry : m_providers)
        entry->configure(settings.value(entry->id()).toObject());
    emit settingsChanged();
    emit itemsChanged();
    refresh();
}

void Watching::refresh() {
    if (m_pending)
        return;
    const auto revision = m_revision;
    for (const auto &entry : m_providers) {
        if (!entry->configured())
            continue;
        ++m_pending;
        const QString id = entry->id();
        entry->refresh([this, id, revision](std::optional<WatchProvider::Items> items) {
            if (revision != m_revision)
                return;
            --m_pending;
            if (items) {
                m_items.insert(id, std::move(*items));
                m_offline.removeAll(id);
            } else if (!m_offline.contains(id)) {
                m_offline << id;
            }
            emit itemsChanged();
            if (!m_pending && m_refreshAgain) {
                m_refreshAgain = false;
                QTimer::singleShot(0, this, &Watching::refresh);
            }
        });
    }
}

QVariantList Watching::items() const {
    WatchProvider::Items combined;
    for (const auto &entry : m_providers)
        combined += m_items.value(entry->id());
    QVariantList result;
    for (const auto &item : WatchItems::sorted(WatchItems::visible(combined, m_dismissed)))
        result.append(QVariantMap{{"kind", "watching"}, {"provider", item.provider}, {"id", item.id},
                                  {"name", item.title}, {"title", item.title}, {"subtitle", item.subtitle}, {"episode", item.episode}, {"position", item.position},
                                  {"duration", item.duration}, {"art", item.art.toString()}, {"lastPlayed", item.lastPlayed}});
    return result;
}

void Watching::setMpvInput(std::function<QStringList()> input) {
    static_cast<Jellyfin *>(provider("jellyfin"))->mpvInput = std::move(input);
}

void Watching::dismiss(const QString &id, const QString &itemId) {
    for (const auto &item : m_items.value(id)) {
        if (item.id != itemId)
            continue;
        auto config = CouchConfig::read(m_path);
        if (!config.isEmpty()) {
            auto dismissed = config.value("watchingDismissed").toObject();
            auto positions = dismissed.value(id).toObject();
            positions.insert(itemId, item.position);
            dismissed.insert(id, positions);
            config.insert("watchingDismissed", dismissed);
            if (CouchConfig::write(m_path, config)) {
                reload();
                return;
            }
        }
        emit playbackFailed(tr("Could not save watching settings"));
        return;
    }
}

void Watching::play(const QString &id, const QString &itemId) {
    if (auto *entry = provider(id)) {
        for (const auto &item : m_items.value(id)) {
            if (item.id == itemId) {
                entry->play(item);
                return;
            }
        }
    }
}

QString Watching::jellyfinUrl() const { return m_settings.value("jellyfin").toObject().value("url").toString(); }
QString Watching::kodiUrl() const { return m_settings.value("kodi").toObject().value("url").toString(Kodi::defaultAddress()); }
QString Watching::kodiUser() const { return m_settings.value("kodi").toObject().value("username").toString(); }
bool Watching::jellyfinEnabled() const { return provider("jellyfin")->configured(); }
bool Watching::kodiEnabled() const { return provider("kodi")->configured(); }

void Watching::setStatus(const QString &status, bool busy) {
    m_status = status;
    m_busy = busy;
    emit statusChanged();
}

bool Watching::save(const QString &id, const QJsonObject &settings) {
    auto config = CouchConfig::read(m_path);
    if (config.isEmpty())
        return false;
    auto watching = config.value("watching").toObject();
    if (settings.isEmpty())
        watching.remove(id);
    else
        watching.insert(id, settings);
    config.insert("watching", watching);
    if (!CouchConfig::write(m_path, config))
        return false;
    reload();
    return true;
}

void Watching::signIn(const QString &url, const QString &user, const QString &password) {
    if (m_busy)
        return;
    setStatus(tr("Signing in…"), true);
    static_cast<Jellyfin *>(provider("jellyfin"))->signIn(url, user, password, [this](const QJsonObject &config, const QString &error) {
        if (!error.isEmpty())
            setStatus(error);
        else
            setStatus(save("jellyfin", config) ? tr("Signed in to Jellyfin") : tr("Could not save watching settings"));
    });
}

void Watching::signOut() {
    if (!m_busy)
        setStatus(save("jellyfin", {}) ? tr("Signed out of Jellyfin") : tr("Could not save watching settings"));
}

void Watching::saveKodi(const QString &url, const QString &user, const QString &password, bool enabled) {
    const QString address = url.trimmed().isEmpty() ? Kodi::defaultAddress() : url.trimmed();
    if (!Tiles::validUrl(address) || !QUrl(address).userInfo().isEmpty()) {
        setStatus(tr("Enter a valid HTTP or HTTPS address"));
        return;
    }
    auto settings = m_settings.value("kodi").toObject();
    if (user.isEmpty() || !password.isEmpty() || user != kodiUser())
        settings.insert("password", password);
    settings.insert("url", address);
    settings.insert("username", user);
    settings.insert("enabled", enabled);
    if (!save("kodi", settings)) {
        setStatus(tr("Could not save watching settings"));
    } else if (!enabled) {
        setStatus(tr("Kodi settings saved"));
    } else {
        setStatus(tr("Checking Kodi…"), true);
        static_cast<Kodi *>(provider("kodi"))->check([this](const QString &error) {
            setStatus(error.isEmpty() ? tr("Kodi settings saved") : error);
        });
    }
}
