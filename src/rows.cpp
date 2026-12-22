#include "rows.h"
#include "couchconfig.h"

#include <QUuid>

Rows::Rows(const QString &path, QObject *parent) : QObject(parent), m_path(path) {
    reload();
}

void Rows::reload() {
    const auto array = CouchConfig::read(m_path).value("rows").toArray();
    if (m_rows == array)
        return;
    m_rows = array;
    emit changed();
}

QVariantList Rows::list() const {
    QVariantList result;
    const auto builtIns = Tiles::builtInRows();
    for (const auto &row : Tiles::parseRows(m_rows))
        result.append(QVariantMap{{"id", row.id}, {"title", row.title}, {"hidden", row.hidden}, {"icon", row.icon},
                                  {"builtIn", builtIns.contains(row.id)},
                                  {"automatic", Tiles::automaticRows().contains(row.id)}});
    return result;
}

bool Rows::edit(const QString &action, const QString &id, const QString &title) {
    auto config = CouchConfig::read(m_path);
    if (config.isEmpty())
        return false;
    auto rows = Tiles::parseRows(config.value("rows").toArray());
    int at = 0;
    while (at < rows.size() && rows[at].id != id)
        ++at;
    if (action == "new" && !title.trimmed().isEmpty()) {
        rows.append({"r-" + QUuid::createUuid().toString(QUuid::Id128), title.trimmed(), false, {}});
    } else if (at == rows.size()) {
        return false;
    } else if (action == "rename") {
        rows[at].title = title.trimmed();
    } else if (action == "icon" && Tiles::rowIcons().contains(title)) {
        rows[at].icon = title == "row" ? QString() : title;
    } else if (action == "visibility") {
        rows[at].hidden = !rows[at].hidden;
    } else if (action == "up" && at > 0) {
        rows.swapItemsAt(at, at - 1);
    } else if (action == "down" && at + 1 < rows.size()) {
        rows.swapItemsAt(at, at + 1);
    } else if (action == "delete" && !Tiles::builtInRows().contains(id)) {
        rows.removeAt(at);
        auto tiles = config.value("tiles").toArray();
        for (qsizetype i = 0; i < tiles.size(); ++i) {
            auto tile = tiles.at(i).toObject();
            if (tile.value("row").toString() == id) {
                tile.insert("row", "apps");
                tiles.replace(i, tile);
            }
        }
        config.insert("tiles", tiles);
    } else {
        return false;
    }
    config.insert("rows", Tiles::serializeRows(rows));
    if (!CouchConfig::write(m_path, config))
        return false;
    reload();
    return true;
}
