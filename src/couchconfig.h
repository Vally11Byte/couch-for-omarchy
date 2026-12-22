#pragma once

#include "tiles.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace CouchConfig {

inline QJsonObject read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (file.exists())
            return {};
        return QJsonDocument::fromJson(Tiles::serialize(Tiles::defaults())).object();
    }
    const auto document = QJsonDocument::fromJson(file.readAll());
    if (document.isArray())
        return {{"tiles", document.array()}};
    return document.object();
}

inline bool write(const QString &path, const QJsonObject &object) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return false;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    // Provider credentials share this file with the tile layout.
    if (!file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner))
        return false;
    const auto json = QJsonDocument(object).toJson();
    return file.write(json) == json.size() && file.commit();
}

}
