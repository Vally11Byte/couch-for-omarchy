#include "watching.h"
#include "items.h"
#include "jellyfin.h"
#include "kodi.h"
#include "../couchconfig.h"
#include "../intents.h"

#include <QTimer>
#include <algorithm>
#include <memory>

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
    m_films.clear();
    m_series.clear();
    m_genres.clear();
    emit genresChanged();
    search({});
    m_choosing = false;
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
        if (m_genres.value(entry->id()).isEmpty())
            entry->genres([this, id = entry->id(), revision](const QStringList &names) {
                if (revision != m_revision || names.isEmpty())
                    return;
                m_genres.insert(id, names);
                emit genresChanged();
            });
        ++m_pending;
        const QString id = entry->id();
        entry->refresh([this, id, revision](WatchProvider::Shelves shelves) {
            if (revision != m_revision)
                return;
            --m_pending;
            if (shelves.films)
                m_films.insert(id, std::move(*shelves.films));
            if (shelves.series)
                m_series.insert(id, std::move(*shelves.series));
            if (shelves.watching) {
                m_items.insert(id, std::move(*shelves.watching));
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

namespace {
QVariantList tiles(const WatchProvider::Items &items, const QString &kind) {
    QVariantList result;
    for (const auto &item : items)
        result.append(QVariantMap{{"kind", kind}, {"provider", item.provider}, {"id", item.id},
                                  {"name", item.title}, {"title", item.title}, {"subtitle", item.subtitle}, {"episode", item.episode}, {"position", item.position},
                                  {"duration", item.duration}, {"art", item.art.toString()}, {"lastPlayed", item.lastPlayed},
                                  {"watched", item.watched}, {"series", item.type == WatchItem::Series}});
    return result;
}
}

QVariantList Watching::films() const { return tiles(WatchItems::newest({m_films.value("jellyfin"), m_films.value("kodi")}), "library"); }
QVariantList Watching::series() const { return tiles(WatchItems::newest({m_series.value("jellyfin"), m_series.value("kodi")}), "library"); }

QVariantList Watching::found() const { return tiles(m_found.value("jellyfin") + m_found.value("kodi"), "library"); }

QStringList Watching::genres() const {
    QStringList all;
    for (const auto &list : m_genres)
        for (const auto &name : list)
            if (!name.isEmpty() && !all.contains(name, Qt::CaseInsensitive))
                all << name;
    all.sort(Qt::CaseInsensitive);
    return all;
}

QString Watching::genreIn(const QStringList &genres, const QString &words) {
    const QString wanted = Intents::folded(words);
    QString begun;
    for (const auto &name : genres) {
        const QString genre = Intents::folded(name);
        if (genre == wanted)
            return name;
        // Half typed, it is already on its way.
        if (begun.isEmpty() && wanted.size() >= 3 && genre.startsWith(wanted))
            begun = name;
    }
    return begun;
}

void Watching::search(const QString &words) {
    const auto search = ++m_search;
    m_searching = 0;
    m_found.clear();
    const QString wanted = words.simplified();
    if (!wanted.isEmpty()) {
        for (const auto &entry : m_providers) {
            if (!entry->configured())
                continue;
            const auto ask = [&](const QString &text, WatchProvider::By by) {
                ++m_searching;
                entry->search(text, by, [this, search, id = entry->id()](const std::optional<WatchProvider::Items> &items) {
                    if (search != m_search)
                        return;
                    --m_searching;
                    auto &found = m_found[id];
                    for (const auto &item : items.value_or(WatchProvider::Items()))
                        if (std::none_of(found.cbegin(), found.cend(), [&](const WatchItem &one) { return one.id == item.id; }))
                            found << item;
                    emit foundChanged();
                });
            };
            ask(wanted, WatchProvider::Name);
            if (const QString genre = genreIn(m_genres.value(entry->id()), wanted); !genre.isEmpty())
                ask(genre, WatchProvider::Genre);
        }
    }
    emit foundChanged();
}

QVariantList Watching::items() const {
    WatchProvider::Items combined;
    for (const auto &entry : m_providers)
        combined += m_items.value(entry->id());
    return tiles(WatchItems::sorted(WatchItems::visible(combined, m_dismissed)), "watching");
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
    auto *entry = provider(id);
    if (!entry)
        return;
    const auto known = m_items.value(id) + m_films.value(id) + m_series.value(id) + m_found.value(id);
    const auto item = std::find_if(known.cbegin(), known.cend(), [&](const WatchItem &one) { return one.id == itemId; });
    if (item != known.cend())
        start(*item);
}

void Watching::kodiMedia(const QString &method, std::function<void(bool)> done) {
    static_cast<Kodi *>(provider("kodi"))->media(method, std::move(done));
}

void Watching::watch(const QString &spoken, std::function<void(const QString &)> done) {
    const auto wanted = Intents::title(spoken);
    if (wanted.name.isEmpty() || (!jellyfinEnabled() && !kodiEnabled()))
        return done({});
    // The servers look for the words as they are; the longest one alone also
    // finds a title that was heard or is written a little differently.
    QStringList queries{wanted.name};
    const auto words = wanted.name.split(' ');
    const QString longest = *std::max_element(words.cbegin(), words.cend(), [](const auto &a, const auto &b) { return a.size() < b.size(); });
    if (words.size() > 1 && longest.size() >= 4)
        queries << longest;
    struct Search { int pending = 0; WatchProvider::Items items; };
    const auto search = std::make_shared<Search>();
    // What was left halfway comes first: it goes on from there.
    for (const auto &entry : m_providers)
        search->items += m_items.value(entry->id());
    for (const auto &entry : m_providers) {
        search->items += m_films.value(entry->id()) + m_series.value(entry->id());
        search->pending += entry->configured() ? queries.size() : 0;
    }
    for (const auto &entry : m_providers) {
        if (!entry->configured())
            continue;
        for (const auto &query : std::as_const(queries)) {
            entry->search(query, WatchProvider::Name, [this, search, wanted, done, revision = m_revision](const std::optional<WatchProvider::Items> &items) {
                search->items += items.value_or(WatchProvider::Items());
                if (--search->pending || revision != m_revision)
                    return;
                WatchProvider::Items candidates;
                QStringList titles;
                for (const auto &item : std::as_const(search->items)) {
                    if (wanted.kind != Intents::Title::Any && (wanted.kind == Intents::Title::Film) != (item.type == WatchItem::Film))
                        continue;
                    candidates << item;
                    titles << item.title;
                }
                const auto match = Intents::matchTitle(wanted.name, titles);
                // Not said to be a film, it has to be plainly this title.
                if (match.index < 0 || match.confidence < (wanted.library ? 0.72 : 0.85))
                    return done({});
                start(candidates.at(match.index));
                done(candidates.at(match.index).title);
            });
        }
    }
}

void Watching::start(const WatchItem &item) {
    auto *entry = provider(item.provider);
    if (!entry)
        return;
    if (item.type != WatchItem::Series) {
        entry->play(item);
        return;
    }
    if (m_choosing)
        return;
    m_choosing = true;
    entry->episodes(item, [this, entry, revision = m_revision](const std::optional<WatchProvider::Items> &episodes) {
        if (revision != m_revision)
            return;
        m_choosing = false;
        if (const auto next = WatchItems::nextEpisode(episodes.value_or(WatchProvider::Items())))
            entry->play(*next);
        else
            emit playbackFailed(tr("Could not find an episode to play"));
    });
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
