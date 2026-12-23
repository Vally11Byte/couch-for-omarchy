#include "items.h"
#include "../intents.h"

#include <QCollator>
#include <QCoreApplication>
#include <QJsonArray>
#include <QFileInfo>
#include <QRegularExpression>
#include <QUrlQuery>
#include <algorithm>

namespace {

QString episodeSubtitle(const QString &title, int season, int episode) {
    if (season < 0 || episode < 0)
        return title;
    return QCoreApplication::translate("Watching", "S%1 E%2 · %3").arg(season).arg(episode).arg(title);
}

// The episode alone, for the title of a home card: "Andor · S2 E5".
QString episodeLabel(int season, int episode) {
    if (season < 0 || episode < 0)
        return {};
    return QCoreApplication::translate("Watching", "S%1 E%2").arg(season).arg(episode);
}

QDateTime kodiDate(const QString &text) {
    const auto date = QDateTime::fromString(text, Qt::ISODate);
    return date.isValid() ? date : QDateTime::fromString(text, "yyyy-MM-dd HH:mm:ss");
}

QUrl kodiArt(const QString &picture, const QUrl &endpoint) {
    if (picture.startsWith('/') && QFileInfo::exists(picture))
        return QUrl::fromLocalFile(picture);
    if (picture.startsWith("image://") && !endpoint.isEmpty()) {
        QUrl art = endpoint;
        art.setPath("/image/" + QString::fromLatin1(QUrl::toPercentEncoding(picture)), QUrl::TolerantMode);
        return art;
    }
    if (picture.startsWith("https://") || picture.startsWith("http://") || picture.startsWith("file://"))
        return QUrl(picture);
    return {};
}

// Dates that are missing go last, in the order they came.
bool later(const QDateTime &left, const QDateTime &right) {
    return left.isValid() && (!right.isValid() || left > right);
}

}

QUrl WatchItems::kodiPicture(const QString &picture, const QUrl &endpoint) { return kodiArt(picture, endpoint); }

WatchProvider::Items WatchItems::jellyfin(const QJsonObject &response, const QUrl &server, Which which) {
    WatchProvider::Items items;
    for (const auto &value : response.value("Items").toArray()) {
        const auto entry = value.toObject();
        const auto progress = entry.value("UserData").toObject();
        WatchItem item;
        item.provider = "jellyfin";
        item.id = entry.value("Id").toString();
        item.position = progress.value("PlaybackPositionTicks").toDouble() / 10000000;
        item.duration = entry.value("RunTimeTicks").toDouble() / 10000000;
        // An episode a server only knows about has no file to play.
        if (item.id.isEmpty() || (which == Halfway && item.position <= 0) || entry.value("LocationType") == "Virtual")
            continue;
        item.title = item.name = entry.value("Name").toString();
        const QString type = entry.value("Type").toString();
        item.type = type == "Series" ? WatchItem::Series : type == "Episode" ? WatchItem::Episode : WatchItem::Film;
        item.watched = progress.value("Played").toBool();
        item.year = entry.value("ProductionYear").toInt();
        item.genres = entry.value("Genres").toVariant().toStringList();
        item.series = entry.value("SeriesId").toString();
        item.season = entry.value("ParentIndexNumber").toInt(-1);
        item.number = entry.value("IndexNumber").toInt(-1);
        item.added = QDateTime::fromString(entry.value("DateLastMediaAdded").toString(entry.value("DateCreated").toString()), Qt::ISODate);
        const QString series = entry.value("SeriesName").toString();
        if (!series.isEmpty()) {
            item.subtitle = episodeSubtitle(item.title, entry.value("ParentIndexNumber").toInt(-1),
                                            entry.value("IndexNumber").toInt(-1));
            item.episode = episodeLabel(entry.value("ParentIndexNumber").toInt(-1), entry.value("IndexNumber").toInt(-1));
            item.title = series;
        }
        item.lastPlayed = QDateTime::fromString(progress.value("LastPlayedDate").toString(), Qt::ISODate);
        const auto images = entry.value("ImageTags").toObject();
        item.art = server;
        if (images.contains("Primary"))
            item.art.setPath(server.path() + "/Items/" + item.id + "/Images/Primary");
        else if (const auto seriesId = entry.value("SeriesId").toString(); !seriesId.isEmpty())
            item.art.setPath(server.path() + "/Items/" + seriesId + "/Images/Backdrop/0");
        else
            item.art = QUrl();
        // Posters come much larger than a tile.
        if (which == All && !item.art.isEmpty())
            item.art.setQuery("maxHeight=720");
        items.append(item);
    }
    return items;
}

WatchProvider::Items WatchItems::kodi(const QJsonObject &response, bool episodes, const QUrl &endpoint, Which which) {
    WatchProvider::Items items;
    const auto entries = response.value("result").toObject().value(episodes ? "episodes" : "movies").toArray();
    for (const auto &value : entries) {
        const auto entry = value.toObject();
        const auto resume = entry.value("resume").toObject();
        const int id = entry.value(episodes ? "episodeid" : "movieid").toInt(-1);
        WatchItem item;
        item.provider = "kodi";
        item.position = resume.value("position").toDouble();
        item.duration = resume.value("total").toDouble();
        if (item.duration <= 0)
            item.duration = entry.value("runtime").toDouble();
        if (id < 0 || (which == Halfway && item.position <= 0))
            continue;
        item.type = episodes ? WatchItem::Episode : WatchItem::Film;
        item.watched = entry.value("playcount").toInt() > 0;
        if (episodes && entry.contains("tvshowid"))
            item.series = "tvshow:" + QString::number(entry.value("tvshowid").toInt());
        item.year = entry.value("year").toInt();
        item.genres = entry.value("genre").toVariant().toStringList();
        item.season = entry.value("season").toInt(-1);
        item.number = entry.value("episode").toInt(-1);
        item.id = (episodes ? "episode:" : "movie:") + QString::number(id);
        item.title = item.name = entry.value("label").toString();
        const QString show = entry.value("showtitle").toString();
        if (episodes && !show.isEmpty()) {
            item.subtitle = episodeSubtitle(item.title, entry.value("season").toInt(-1), entry.value("episode").toInt(-1));
            item.episode = episodeLabel(entry.value("season").toInt(-1), entry.value("episode").toInt(-1));
            item.title = show;
        }
        const auto art = entry.value("art").toObject();
        QString picture = art.value("thumb").toString(art.value("poster").toString(art.value("tvshow.poster").toString()));
        // The row of films stands its pictures upright.
        if (!episodes && which == All)
            picture = art.value("poster").toString(picture);
        item.art = kodiArt(picture, endpoint);
        item.lastPlayed = kodiDate(entry.value("lastplayed").toString());
        item.added = kodiDate(entry.value("dateadded").toString());
        items.append(item);
    }
    return items;
}

WatchProvider::Items WatchItems::kodiSeries(const QJsonObject &response, const QUrl &endpoint) {
    WatchProvider::Items items;
    for (const auto &value : response.value("result").toObject().value("tvshows").toArray()) {
        const auto entry = value.toObject();
        const int id = entry.value("tvshowid").toInt(-1);
        if (id < 0)
            continue;
        const auto art = entry.value("art").toObject();
        WatchItem item;
        item.provider = "kodi";
        item.type = WatchItem::Series;
        item.id = "tvshow:" + QString::number(id);
        item.title = entry.value("label").toString();
        item.watched = entry.value("playcount").toInt() > 0;
        item.year = entry.value("year").toInt();
        item.genres = entry.value("genre").toVariant().toStringList();
        item.art = kodiArt(art.value("poster").toString(art.value("thumb").toString()), endpoint);
        item.lastPlayed = kodiDate(entry.value("lastplayed").toString());
        item.added = kodiDate(entry.value("dateadded").toString());
        items.append(item);
    }
    return items;
}

WatchProvider::Items WatchItems::inOrder(WatchProvider::Items episodes) {
    std::stable_sort(episodes.begin(), episodes.end(), [](const auto &left, const auto &right) {
        return left.season != right.season ? left.season < right.season : left.number < right.number;
    });
    return episodes;
}

WatchProvider::Items WatchItems::arranged(WatchProvider::Items items, bool byName, const QString &genre) {
    if (!genre.isEmpty())
        items.removeIf([&](const WatchItem &item) { return !item.genres.contains(genre, Qt::CaseInsensitive); });
    if (!byName) {
        std::stable_sort(items.begin(), items.end(), [](const auto &left, const auto &right) { return later(left.added, right.added); });
        return items;
    }
    // "The Matrix" is under M.
    static const QRegularExpression article("^(?:the|il|lo|la|i|gli|le|l) ");
    QList<QPair<QString, WatchItem>> named;
    for (const auto &item : std::as_const(items))
        named.append({Intents::folded(item.title).remove(article), item});
    QCollator collator;
    collator.setNumericMode(true); // Alien 2 before Alien 10
    std::stable_sort(named.begin(), named.end(), [&](const auto &left, const auto &right) { return collator.compare(left.first, right.first) < 0; });
    for (qsizetype i = 0; i < items.size(); ++i)
        items[i] = named.at(i).second;
    return items;
}

std::optional<WatchItem> WatchItems::nextEpisode(WatchProvider::Items episodes) {
    // Specials are not part of the story, unless there is nothing else.
    const auto special = [](const WatchItem &item) { return item.season == 0; };
    if (!std::all_of(episodes.cbegin(), episodes.cend(), special))
        episodes.erase(std::remove_if(episodes.begin(), episodes.end(), special), episodes.end());
    if (episodes.isEmpty())
        return {};
    episodes = inOrder(std::move(episodes));
    // From the one played last: itself when left halfway, or the first one
    // after it not seen yet. Seen episodes may carry no date; then the last
    // of them counts.
    qsizetype last = -1;
    for (qsizetype i = 0; i < episodes.size(); ++i) {
        const auto &item = episodes.at(i);
        if ((item.watched || item.position > 0) && (last < 0 || !later(episodes.at(last).lastPlayed, item.lastPlayed)))
            last = i;
    }
    if (last >= 0 && episodes.at(last).position > 0)
        return episodes.at(last);
    for (qsizetype step = 1; step <= episodes.size(); ++step) {
        const auto &item = episodes.at((last + step) % episodes.size());
        if (!item.watched)
            return item;
    }
    return episodes.first(); // all seen: again from the start
}

WatchProvider::Items WatchItems::withNext(WatchProvider::Items halfway, const WatchProvider::Items &next) {
    for (const auto &item : next) {
        const bool there = std::any_of(halfway.cbegin(), halfway.cend(), [&](const WatchItem &other) {
            return other.id == item.id || (!item.series.isEmpty() && other.series == item.series);
        });
        if (!there)
            halfway << item;
    }
    return halfway;
}

WatchProvider::Items WatchItems::newest(const QList<WatchProvider::Items> &lists) {
    WatchProvider::Items all;
    int filled = 0;
    for (const auto &list : lists) {
        filled += !list.isEmpty();
        all += list;
    }
    if (filled > 1)
        std::stable_sort(all.begin(), all.end(), [](const auto &left, const auto &right) { return later(left.added, right.added); });
    return all;
}

QList<QJsonArray> WatchItems::subtitleCommands(const QJsonObject &item, const QUrl &server) {
    QList<QJsonArray> commands;
    const auto source = item.value("MediaSources").toArray().first().toObject();
    const int chosen = source.value("DefaultSubtitleStreamIndex").toInt(-1);
    for (const auto &value : source.value("MediaStreams").toArray()) {
        const auto stream = value.toObject();
        // Those inside the file mpv finds by itself.
        if (stream.value("Type") != "Subtitle" || !stream.value("IsExternal").toBool() || !stream.value("IsTextSubtitleStream").toBool())
            continue;
        const QString codec = stream.value("Codec").toString().toLower();
        const QString format = codec == "ass" || codec == "ssa" ? codec : codec == "webvtt" || codec == "vtt" ? "vtt" : "srt";
        const int index = stream.value("Index").toInt();
        QUrl url = server;
        url.setPath(server.path() + QString("/Videos/%1/%2/Subtitles/%3/0/Stream.%4")
                                        .arg(item.value("Id").toString(), source.value("Id").toString()).arg(index).arg(format));
        // The one the user's Jellyfin settings pick is shown at once.
        commands << QJsonArray{"sub-add", url.toString(QUrl::FullyEncoded), index == chosen ? "select" : "auto",
                               stream.value("DisplayTitle").toString(), stream.value("Language").toString()};
    }
    return commands;
}

WatchProvider::Items WatchItems::sorted(WatchProvider::Items items) {
    std::stable_sort(items.begin(), items.end(), [](const auto &left, const auto &right) {
        return later(left.lastPlayed, right.lastPlayed);
    });
    return items;
}

WatchProvider::Items WatchItems::visible(const WatchProvider::Items &items, const QJsonObject &dismissed) {
    WatchProvider::Items result;
    for (const auto &item : items) {
        const auto position = dismissed.value(item.provider).toObject().value(item.id);
        if (!position.isDouble() || position.toDouble() != item.position)
            result << item;
    }
    return result;
}

WatchProvider::Items WatchItems::distinct(const WatchProvider::Items &items) {
    WatchProvider::Items result;
    QStringList keys;
    QList<int> years;
    for (const auto &item : items) {
        const bool film = item.type == WatchItem::Film;
        // An episode goes by its series' title.
        const QString key = (film ? "film " : "series ") + Intents::folded(item.title);
        const int year = film ? item.year : 0;
        bool known = false;
        for (qsizetype i = 0; i < keys.size() && !known; ++i) {
            known = keys[i] == key && (!years[i] || !year || years[i] == year);
            // The first may not say its year: the second tells it.
            if (known && !years[i] && year) {
                years[i] = year;
                result[i].year = year;
            }
        }
        if (known)
            continue;
        keys << key;
        years << year;
        result << item;
    }
    return result;
}
