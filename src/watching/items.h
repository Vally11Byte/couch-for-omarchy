#pragma once

#include "provider.h"

#include <QJsonArray>

namespace WatchItems {
// Only what was left halfway, or everything in the response.
enum Which { Halfway, All };
WatchProvider::Items jellyfin(const QJsonObject &response, const QUrl &server, Which which = Halfway);
WatchProvider::Items kodi(const QJsonObject &response, bool episodes, const QUrl &endpoint = {}, Which which = Halfway);
WatchProvider::Items kodiSeries(const QJsonObject &response, const QUrl &endpoint = {});
// The episode to watch now, out of all those of a series.
std::optional<WatchItem> nextEpisode(WatchProvider::Items episodes);
// What was left halfway, then the next episodes of the other series.
WatchProvider::Items withNext(WatchProvider::Items halfway, const WatchProvider::Items &next);
// Each server's list is newest first already; two together are too.
WatchProvider::Items newest(const QList<WatchProvider::Items> &lists);
// The arguments that give mpv a film's subtitles kept in files of their own.
QList<QJsonArray> subtitleCommands(const QJsonObject &item, const QUrl &server);
WatchProvider::Items visible(const WatchProvider::Items &items, const QJsonObject &dismissed);
WatchProvider::Items sorted(WatchProvider::Items items);
}
