#include "sounds.h"

#include "gamepad.h"

#include <QGuiApplication>
#include <QList>
#include <QProcess>
#include <QTimer>
#include <cmath>

namespace {

struct Partial { double ratio, amount, decay; };
struct Note {
    double start, frequency, length, volume;
    double decay;     // how fast it dies away, per second
    double bend = 0;  // where the pitch ends, as a power of e
};
struct Voicing {
    QList<Partial> partials;
    double detune = 0; // a second, slightly sharper tone: neon's hum
    double echo = 0;
};

Voicing voicing(const QString &style) {
    if (style == "kalimba")
        return {{{1, 1, 1}, {2, .12, 1.5}, {5.8, .25, 7}}};
    if (style == "neon") {
        // A sawtooth of seven harmonics.
        Voicing neon{{}, .012, .28};
        for (int k = 1; k <= 7; ++k)
            neon.partials << Partial{double(k), .275 / k, 1};
        return neon;
    }
    return {{{1, 1, 1}, {2.76, .35, 3}, {5.4, .12, 6}}};
}

QList<Note> notes(const QString &style, Sounds::Sound sound) {
    if (style == "wood") {
        const auto tap = [](double at, double pitch, double volume = .22) { return Note{at, pitch, .07, volume, 55}; };
        switch (sound) {
        case Sounds::Move: return {{0, 620, .05, .12, 80}};
        case Sounds::Open: return {tap(0, 520), tap(.045, 780)};
        case Sounds::Back: return {tap(0, 780, .18), tap(.045, 520, .18)};
        case Sounds::Listen: return {tap(0, 660), tap(.08, 990, .24)};
        case Sounds::Heard: return {tap(0, 990), tap(.08, 660)};
        case Sounds::Question: return {tap(0, 660), tap(.09, 660), tap(.18, 880, .24)};
        case Sounds::Error: return {{0, 240, .1, .32, 35}, {.11, 200, .1, .32, 35}};
        }
    }
    if (style == "kalimba") {
        const auto pluck = [](double at, double pitch, double volume = .18) { return Note{at, pitch, .32, volume, 12}; };
        switch (sound) {
        case Sounds::Move: return {{0, 659, .07, .063, 45}};
        case Sounds::Open: return {pluck(0, 659, .144), pluck(.06, 988)};
        case Sounds::Back: return {pluck(0, 988, .126), pluck(.06, 659, .126)};
        case Sounds::Listen: return {pluck(0, 784), pluck(.1, 1175)};
        case Sounds::Heard: return {pluck(0, 1175, .144), pluck(.1, 784, .144)};
        case Sounds::Question: return {pluck(0, 659), pluck(.11, 784), pluck(.22, 1175)};
        case Sounds::Error: return {pluck(0, 330, .234), pluck(.13, 277, .234)};
        }
    }
    if (style == "neon") {
        const auto hum = [](double at, double pitch, double length = .14, double volume = .17, double bend = 0) {
            return Note{at, pitch, length, volume, 16, bend};
        };
        switch (sound) {
        case Sounds::Move: return {hum(0, 330, .045, .07)};
        case Sounds::Open: return {hum(0, 220, .16, .2, .7)};
        case Sounds::Back: return {hum(0, 440, .16, .17, -.7)};
        case Sounds::Listen: return {hum(0, 330), hum(.08, 494, .16)};
        case Sounds::Heard: return {hum(0, 494), hum(.08, 330, .16)};
        case Sounds::Question: return {hum(0, 294), hum(.1, 392), hum(.2, 587, .18)};
        case Sounds::Error: return {hum(0, 110, .13, .28), hum(.15, 98, .2, .28, -.25)};
        }
    }
    return {};
}
}

QByteArray Sounds::samples(const QString &style, Sound sound) {
    const QList<Note> score = notes(style, sound);
    if (score.isEmpty())
        return {};
    const Voicing tone = voicing(style);
    // A click is too short for an echo.
    const int delay = tone.echo > 0 && sound != Move ? int(.07 * rate) : 0;
    double end = 0;
    for (const auto &note : score)
        end = std::max(end, note.start + note.length);
    QList<double> wave(int(end * rate) + 3 * delay + rate / 100, 0.0);
    for (const auto &note : score) {
        double turn = 0;
        const int from = int(note.start * rate), length = int(note.length * rate);
        for (int i = 0; i < length; ++i) {
            const double t = double(i) / rate;
            // In and out softly: a sudden edge is heard as a click.
            const double edge = std::min(1.0, t / .003) * std::min(1.0, (note.length - t) / .012);
            turn += 2 * M_PI * note.frequency * std::exp(note.bend * t / note.length) / rate;
            double value = 0;
            for (const auto &partial : tone.partials) {
                double part = std::sin(turn * partial.ratio);
                if (tone.detune > 0)
                    part += std::sin(turn * partial.ratio * (1 + tone.detune));
                value += partial.amount * part * std::exp(-t * note.decay * partial.decay);
            }
            wave[from + i] += note.volume * edge * value;
        }
    }
    for (int i = delay; delay && i < wave.size(); ++i)
        wave[i] += tone.echo * wave[i - delay];
    // What is left of the echo fades rather than stopping short.
    const int fade = rate / 100;
    for (int i = 0; i < fade; ++i)
        wave[wave.size() - 1 - i] *= double(i) / fade;

    QByteArray bytes(wave.size() * 2, Qt::Uninitialized);
    for (qsizetype i = 0; i < wave.size(); ++i) {
        const auto value = qint16(std::clamp(wave[i], -1.0, 1.0) * 32767);
        bytes[2 * i] = char(value & 0xff);
        bytes[2 * i + 1] = char((value >> 8) & 0xff);
    }
    return bytes;
}

int Sounds::milliseconds(const QString &style, Sound sound) {
    return int(samples(style, sound).size() / 2 * 1000 / rate);
}

void Sounds::pressed(int button) {
    switch (button) {
    case Gamepad::Up:
    case Gamepad::Down:
    case Gamepad::Left:
    case Gamepad::Right:
    case Gamepad::L1:
    case Gamepad::R1: {
        const bool held = heldArrow(m_moved.isValid() ? m_moved.elapsed() : -1);
        m_moved.start();
        if (!held)
            play(Move);
        break;
    }
    case Gamepad::Back:
    case Gamepad::Home: play(Back); break;
    default: play(Open);
    }
}

void Sounds::play(Sound sound) {
    // Tests and photos of the screens stay silent; and with several still
    // playing, one more would only be noise.
    if (m_style == "off" || QGuiApplication::platformName() == "offscreen" || m_playing >= 4)
        return;
    const QString key = m_style + QString::number(sound);
    if (!m_ready.contains(key))
        m_ready.insert(key, samples(m_style, sound));
    auto *player = new QProcess(this);
    player->setStandardOutputFile(QProcess::nullDevice());
    player->setStandardErrorFile(QProcess::nullDevice());
    ++m_playing;
    const auto done = [this, player] {
        --m_playing;
        player->deleteLater();
    };
    connect(player, &QProcess::finished, this, done);
    connect(player, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            done();
    });
    // With no sound server it would wait for one.
    QTimer::singleShot(3000, player, [player] { player->kill(); });
    player->start("pw-play", {"--raw", "--format", "s16", "--channels", "1", "--rate", QString::number(rate),
                              "--latency", "20ms", "--media-role", "Notification", "-"});
    player->write(m_ready.value(key));
    player->closeWriteChannel();
}
