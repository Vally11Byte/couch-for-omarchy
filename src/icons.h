#pragma once

#include <QQuickImageProvider>

// Couch's line icons in any color: "image://icon/<name>/<color>" draws
// icons/<name>.svg with its white strokes and fills in <color>, so an icon
// can turn dark on a light accent like the text beside it.
// The screen as it was a moment ago: "image://snapshot/<n>". A theme switch
// lays it over the new colors and fades it out.
class SnapshotProvider : public QQuickImageProvider {
public:
    SnapshotProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &, QSize *size, const QSize &) override {
        if (size)
            *size = image.size();
        return image;
    }
    QImage image;
};

class IconProvider : public QQuickImageProvider {
public:
    IconProvider();
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};
