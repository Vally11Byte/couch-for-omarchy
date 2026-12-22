#include "items.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QFileInfo>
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

}

WatchProvider::Items WatchItems::jellyfin(const QJsonObject &response, const QUrl &server) {
    WatchProvider::Items items;
    for (const auto &value : response.value("Items").toArray()) {
        const auto entry = value.toObject();
        const auto progress = entry.value("UserData").toObject();
        WatchItem item;
        item.provider = "jellyfin";
        item.id = entry.value("Id").toString();
        item.position = progress.value("PlaybackPositionTicks").toDouble() / 10000000;
        item.duration = entry.value("RunTimeTicks").toDouble() / 10000000;
        if (item.id.isEmpty() || item.position <= 0)
            continue;
        item.title = entry.value("Name").toString();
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
        items.append(item);
    }
    return items;
}

WatchProvider::Items WatchItems::kodi(const QJsonObject &response, bool episodes, const QUrl &endpoint) {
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
        if (id < 0 || item.position <= 0)
            continue;
        item.id = (episodes ? "episode:" : "movie:") + QString::number(id);
        item.title = entry.value("label").toString();
        const QString show = entry.value("showtitle").toString();
        if (episodes && !show.isEmpty()) {
            item.subtitle = episodeSubtitle(item.title, entry.value("season").toInt(-1), entry.value("episode").toInt(-1));
            item.episode = episodeLabel(entry.value("season").toInt(-1), entry.value("episode").toInt(-1));
            item.title = show;
        }
        const auto art = entry.value("art").toObject();
        const QString picture = art.value("thumb").toString(art.value("poster").toString(art.value("tvshow.poster").toString()));
        if (picture.startsWith('/') && QFileInfo::exists(picture))
            item.art = QUrl::fromLocalFile(picture);
        else if (picture.startsWith("image://") && !endpoint.isEmpty()) {
            item.art = endpoint;
            item.art.setPath("/image/" + QString::fromLatin1(QUrl::toPercentEncoding(picture)), QUrl::TolerantMode);
        } else if (picture.startsWith("https://") || picture.startsWith("http://") || picture.startsWith("file://")) {
            item.art = QUrl(picture);
        }
        const auto lastPlayed = entry.value("lastplayed").toString();
        item.lastPlayed = QDateTime::fromString(lastPlayed, Qt::ISODate);
        if (!item.lastPlayed.isValid())
            item.lastPlayed = QDateTime::fromString(lastPlayed, "yyyy-MM-dd HH:mm:ss");
        items.append(item);
    }
    return items;
}

WatchProvider::Items WatchItems::sorted(WatchProvider::Items items) {
    std::stable_sort(items.begin(), items.end(), [](const auto &left, const auto &right) {
        return left.lastPlayed > right.lastPlayed;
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
