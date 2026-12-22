#include "icons.h"

#include <QColor>
#include <QFile>
#include <QPainter>
#include <QRegularExpression>
#include <QSvgRenderer>

IconProvider::IconProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}

QImage IconProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize) {
    const QString name = id.section('/', 0, 0);
    // Colors come as names or as hex without the "#", which would end the URL.
    QString spec = id.section('/', 1, 1);
    static const QRegularExpression hex("^[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$");
    if (hex.match(spec).hasMatch())
        spec.prepend('#');
    const QColor color(spec.isEmpty() ? QStringLiteral("white") : spec);
    const QSize target = requestedSize.isValid() && !requestedSize.isEmpty() ? requestedSize : QSize(64, 64);
    if (size)
        *size = target;

    QImage image(target, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QFile file(":/icons/" + name + ".svg");
    if (!file.open(QIODevice::ReadOnly) || !color.isValid())
        return image;
    // The icons are drawn in "white"; the requested color takes its place.
    QByteArray svg = file.readAll();
    svg.replace("\"white\"", "\"" + color.name().toLatin1() + "\"");
    QSvgRenderer renderer(svg);
    QPainter painter(&image);
    renderer.render(&painter);
    return image;
}
