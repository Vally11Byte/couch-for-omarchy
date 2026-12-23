#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QStringList>

// The short sounds of Couch's own screens and of the voice. Couch works them
// out itself, a few decaying notes each, so there are no files to ship.
class Sounds : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList styles READ styles CONSTANT)

public:
    enum Sound { Move, Open, Back, Listen, Heard, Question, Error };

    explicit Sounds(QObject *parent = nullptr) : QObject(parent) {}

    // "wood", "kalimba", "neon", or "off".
    static QStringList styles() { return {"wood", "kalimba", "neon", "off"}; }
    void setStyle(const QString &style) { m_style = style; }
    void play(Sound sound);
    // The sound of a button (Gamepad's) on one of Couch's screens.
    Q_INVOKABLE void pressed(int button);

    // 16-bit samples of one channel; empty for "off".
    static QByteArray samples(const QString &style, Sound sound);
    static int milliseconds(const QString &style, Sound sound);
    // A held arrow moves many times a second: only its first steps sound.
    // `since` is the time from the step before, negative for none.
    static bool heldArrow(qint64 since) { return since >= 0 && since < 130; }
    static constexpr int rate = 48000;

private:
    QString m_style = "wood";
    QHash<QString, QByteArray> m_ready;
    QElapsedTimer m_moved;
    int m_playing = 0;
};
