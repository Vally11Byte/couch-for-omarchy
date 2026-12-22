#pragma once

#include "provider.h"

namespace WatchItems {
WatchProvider::Items jellyfin(const QJsonObject &response, const QUrl &server);
WatchProvider::Items kodi(const QJsonObject &response, bool episodes, const QUrl &endpoint = {});
WatchProvider::Items visible(const WatchProvider::Items &items, const QJsonObject &dismissed);
WatchProvider::Items sorted(WatchProvider::Items items);
}
