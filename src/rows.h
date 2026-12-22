#pragma once

#include "tiles.h"

#include <QObject>
#include <QVariantList>

class Rows : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList list READ list NOTIFY changed)
public:
    explicit Rows(const QString &path, QObject *parent = nullptr);
    QVariantList list() const;
    // "icon" takes the glyph's name in place of a title.
    Q_INVOKABLE bool edit(const QString &action, const QString &id = {}, const QString &title = {});
    Q_PROPERTY(QStringList icons READ icons CONSTANT)
    QStringList icons() const { return Tiles::rowIcons(); }
    void reload();

signals:
    void changed();

private:
    QString m_path;
    QJsonArray m_rows;
};
